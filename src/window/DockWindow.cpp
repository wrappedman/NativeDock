#include "common/WinCompat.h"
#include "window/DockWindow.h"
#include "window/DockDropTarget.h"
#include "settings/SettingsWindow.h"
#include "settings/SystemApps.h"
#include "display/DisplayManager.h"
#include "shortcut/ShortcutManager.h"
#include "util/Platform.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <dwmapi.h>
#include "common/SdkFallbacks.h"
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <ole2.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace NativeDock {

namespace {
    constexpr wchar_t kWindowClassName[] = L"NativeDockWindowClass";
    constexpr wchar_t kWindowTitle[] = L"NativeDock";

    constexpr UINT_PTR TIMER_ANIM = 1;
    constexpr UINT_PTR TIMER_PROCESS = 2;
    constexpr UINT_PTR TIMER_HIDE_DELAY = 3;
    constexpr UINT_PTR TIMER_POLL = 4;
    constexpr UINT_PTR TIMER_LAUNCH_CHECK = 5;
    constexpr UINT_PTR TIMER_REPOSITION = 6;
    constexpr UINT_PTR TIMER_CURSOR = 8;
    constexpr UINT_PTR TIMER_DIAG = 9;      // one-shot: "window created but nothing drawn" check
    constexpr UINT_PTR TIMER_CLOCK = 10;    // redraws the dock when the clock & date entry changes

    constexpr UINT ID_OPEN = 41001;
    constexpr UINT ID_CHANGE_ICON = 41002;
    constexpr UINT ID_MOVE_LEFT = 41003;
    constexpr UINT ID_MOVE_RIGHT = 41004;
    constexpr UINT ID_SETTINGS = 41006;
    constexpr UINT ID_REMOVE = 41007;
    constexpr UINT ID_SHOW_IN_FOLDER = 41008;
    constexpr UINT ID_KEEP_IN_DOCK = 41009;
    constexpr UINT ID_QUIT = 41010;
    constexpr UINT ID_EDIT = 41011;
    constexpr UINT ID_ADD_APP = 41012;
    constexpr UINT ID_TOGGLE_DOCK = 41013;
    constexpr UINT ID_RELOAD = 41014;
    constexpr UINT ID_EXIT = 41015;
    constexpr UINT ID_WINDOW_FIRST = 42000;   // + index into m_menuWindows
    constexpr UINT ID_SYSAPP_FIRST = 43000;   // + index into SystemApps()

    constexpr int kDragThresholdPx = 4;

    std::wstring MenuSafe(const std::wstring& s) {
        std::wstring out;
        out.reserve(s.size() + 4);
        for (wchar_t c : s) {
            if (c == L'&') out += L"&&"; else out += c;
        }
        return out;
    }

    std::wstring TrimMiddle(const std::wstring& s, size_t maxLen) {
        if (s.size() <= maxLen) return s;
        const size_t half = maxLen / 2 - 1;
        return s.substr(0, half) + L"\u2026" + s.substr(s.size() - half);
    }
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
DockWindow::DockWindow(HINSTANCE hInstance, ConfigManager& config)
    : m_hInstance(hInstance), m_config(config) {
    m_renderer = std::make_unique<DockRenderer>(m_config, m_iconMgr, m_anim);
    m_settingsWindow = std::make_unique<SettingsWindow>(m_hInstance, m_config, [this]() {
        ApplySettings();
    });
}

DockWindow::~DockWindow() {
    Shutdown();
}

void DockWindow::Shutdown() {
    RestoreTaskbarIfNeeded();
    m_tray.Shutdown();
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (m_dropTarget) {
            RevokeDragDrop(m_hwnd);
            m_dropTarget->Release();
            m_dropTarget = nullptr;
        }
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
}

bool DockWindow::Create() {
    m_startupError.clear();

    ND_STEP(L"IconManager::Initialize (WIC factory)");
    if (!m_iconMgr.Initialize()) {
        m_startupError = L"IconManager::Initialize failed (Windows Imaging Component unavailable).";
        ND_LOGE(m_startupError);
        return false;
    }

    ND_STEP(L"RegisterClassEx(NativeDockWindowClass)");
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;   // no CS_DROPSHADOW: it outlines the whole (mostly transparent) window
    wc.lpfnWndProc = DockWindow::WindowProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;
    const ATOM atom = RegisterClassExW(&wc);
    if (!atom && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        m_startupError = L"RegisterClassEx failed, error " + std::to_wstring(GetLastError());
        ND_LOGE(m_startupError);
        return false;
    }
    ND_LOGI(L"window class registered (atom " + std::to_wstring(atom) + L")");

    ND_STEP(L"DwmIsCompositionEnabled");
    // WS_EX_NOREDIRECTIONBITMAP: per-pixel alpha straight from the flip-model swap chain.
    // Per-pixel transparency relies on DWM composition. Without it (classic theme, Server Core-like
    // sessions) - and in --safe mode - the dock is drawn opaque on a solid background.
    BOOL composed = FALSE;
    const HRESULT compHr = DwmIsCompositionEnabled(&composed);
    m_composed = SUCCEEDED(compHr) && composed && !m_safeMode;
    ND_LOGI(Format(L"DwmIsCompositionEnabled hr=0x%08lX composed=%d -> per-pixel alpha %ls",
                   static_cast<unsigned long>(compHr), static_cast<int>(composed),
                   m_composed ? L"ON (WS_EX_NOREDIRECTIONBITMAP + premultiplied swap chain)" : L"OFF (opaque window)"));

    ND_STEP(L"choose presentation (probe the driver)");
    std::wstring presDetail;
    const DockRenderer::Presentation presentation = DockRenderer::DecidePresentation(m_renderMode, m_composed, m_safeMode, &presDetail);
    m_layered = (presentation == DockRenderer::Presentation::Layered);
    ND_LOGI(std::wstring(L"presentation: ") + (m_layered ? L"layered window (WS_EX_LAYERED + UpdateLayeredWindow)"
                                                          : L"swap chain") + L" - " + presDetail);

    ND_STEP(L"CreateWindowEx");
    DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_ACCEPTFILES;
    if (m_layered) exStyle |= WS_EX_LAYERED;                 // per-pixel alpha via UpdateLayeredWindow
    else if (m_composed) exStyle |= WS_EX_NOREDIRECTIONBITMAP;   // alpha straight from the flip-model swap chain
    m_hwnd = CreateWindowExW(
        exStyle, kWindowClassName, kWindowTitle, WS_POPUP,
        0, 0, 320, 96, nullptr, nullptr, m_hInstance, this);
    if (!m_hwnd) {
        m_startupError = L"CreateWindowEx failed, error " + std::to_wstring(GetLastError());
        ND_LOGE(m_startupError);
        return false;
    }
    ND_LOGI(Format(L"window created: hwnd=%p exStyle=0x%08lX style=0x%08lX dpi=%u",
                   static_cast<void*>(m_hwnd), static_cast<unsigned long>(exStyle),
                   static_cast<unsigned long>(GetWindowLongPtrW(m_hwnd, GWL_STYLE)), CurrentDpi()));
    m_dpi = CurrentDpi();

    ND_STEP(L"DwmExtendFrameIntoClientArea / window attributes");
    HRESULT frameHr = S_OK;
    if (m_composed && !m_layered) {
        // Sheet-of-glass: lets Direct2D pixels with alpha 0 be transparent and click-through.
        MARGINS margins = { -1, -1, -1, -1 };
        frameHr = DwmExtendFrameIntoClientArea(m_hwnd, &margins);
        ND_LOGHR("DwmExtendFrameIntoClientArea", frameHr);
    }
    const int corner = DWMWCP_DONOTROUND;   // Windows 11 only; ignored elsewhere (value is a DWORD-sized enum)
    DwmSetWindowAttribute(m_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    constexpr DWORD kNoBorder = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(m_hwnd, DWMWA_BORDER_COLOR, &kNoBorder, sizeof(kNoBorder));

    ND_STEP(L"DockRenderer::Initialize (D2D + DirectWrite factories)");
    m_renderer->SetTransparentWindow(m_composed);
    m_renderer->SetPresentation(presentation);
    m_renderer->SetPreferredSwapChain(m_renderMode);
    if (m_renderMode != DockRenderer::SwapChainMode::Auto) {
        ND_LOGI(std::wstring(L"swap chain path forced by --render: ") + DockRenderer::SwapChainModeName(m_renderMode));
    }
    if (!m_renderer->Initialize(m_hwnd)) {
        m_startupError = L"DockRenderer::Initialize: " + m_renderer->LastError();
        ND_LOGE(m_startupError);
        return false;   // ApplicationCore shows the message box with this text and the log path
    }

    ND_STEP(L"DockRenderer::Resize (creates the D3D11 device + swap chain on first use)");
    {
        // The window may have received WM_SIZE before the renderer was initialised.
        RECT cr{};
        GetClientRect(m_hwnd, &cr);
        m_renderer->Resize(static_cast<UINT>(std::max(0L, cr.right)), static_cast<UINT>(std::max(0L, cr.bottom)));
    }

    ND_STEP(L"register OLE drop target + timers");
    m_renderer->SetBlur(m_config.Settings().backgroundBlur && m_composed && m_accentAvailable && !m_layered);
    RegisterDropTarget();
    m_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
    SetTimer(m_hwnd, TIMER_CURSOR, 50, nullptr);   // click-through bookkeeping (see UpdateInputTransparency)
    SetTimer(m_hwnd, TIMER_DIAG, 3000, nullptr);   // did we ever present a frame?

    ND_STEP(L"TrayManager::Initialize");
    if (!m_tray.Initialize(m_hwnd, m_hInstance)) {
        ND_LOGW(L"tray icon unavailable");
    } else {
        ND_LOGI(L"tray icon created");
    }

    ND_STEP(L"ProcessMonitor::Refresh");
    m_procMon.Refresh();

    ND_STEP(L"ApplySettings (layout, position, size)");
    ApplySettings();
    {
        const auto& s = m_config.Settings();
        ND_LOGI(Format(L"settings: autoHide=%ls (hide after %d ms) position=%d alignment=%d edgeMargin=%d alwaysOnTop=%ls "
                       L"iconSize=%.0f spacing=%.0f minDockLength=%.0f magnify=%ls x%.1f range=%.1f "
                       L"blur=%ls opacity=%.2f cornerRadius=%.0f showSettingsButton=%ls hideTaskbar=%ls monitor=%d items=%u",
                       s.autoHide ? L"yes" : L"no", s.hideDelayMs, static_cast<int>(s.position), static_cast<int>(s.alignment),
                       s.edgeMargin, s.alwaysOnTop ? L"yes" : L"no",
                       static_cast<double>(s.iconSize), static_cast<double>(s.iconSpacing), static_cast<double>(s.minDockLength),
                       s.enableMagnification ? L"yes" : L"no", static_cast<double>(s.maxMagnification), static_cast<double>(s.magnifyRange),
                       s.backgroundBlur ? L"yes" : L"no", static_cast<double>(s.backgroundOpacity), static_cast<double>(s.cornerRadius),
                       s.showSettingsButton ? L"yes" : L"no", s.hideTaskbar ? L"yes" : L"no", s.monitorIndex,
                       static_cast<unsigned>(m_config.Items().size())));
    }
    ND_LOGI(L"DockWindow::Create finished");
    return true;
}

void DockWindow::RegisterDropTarget() {
    m_dropTarget = new DockDropTarget(*this);
    HRESULT hr = RegisterDragDrop(m_hwnd, m_dropTarget);
    if (SUCCEEDED(hr)) {
        ND_LOGI(L"OLE drop target registered");
    } else {
        ND_LOGHR("RegisterDragDrop", hr);
        m_dropTarget->Release();
        m_dropTarget = nullptr;
        DragAcceptFiles(m_hwnd, TRUE);   // legacy WM_DROPFILES fallback
    }
}

void DockWindow::Show() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, SW_SHOWNA);
    m_visible = true;
    UpdateWindow(m_hwnd);          // synchronous WM_PAINT -> first frame
    UpdateDwmBlur();
    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    ND_LOGI(Format(L"Show(): visible=%ls rect=%ld,%ld - %ld,%ld, frames so far=%u, exStyle=0x%08lX",
                   IsWindowVisible(m_hwnd) ? L"yes" : L"NO", wr.left, wr.top, wr.right, wr.bottom,
                   m_renderer ? m_renderer->FrameCount() : 0u,
                   static_cast<unsigned long>(GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE))));
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------
LRESULT CALLBACK DockWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DockWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<DockWindow*>(cs->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<DockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        if (self->m_taskbarCreatedMsg != 0 && msg == self->m_taskbarCreatedMsg) {
            ND_LOGI(L"Explorer restarted - re-registering tray icon");
            self->m_tray.Reinitialize(hwnd, self->m_hInstance);
            self->UpdateTaskbarVisibility();
            return 0;
        }
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DockWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCDESTROY:
        m_hwnd = nullptr;
        return 0;

    case WM_SIZE:
        if (m_renderer) m_renderer->Resize(LOWORD(lParam), HIWORD(lParam));
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(m_hwnd, &ps);
        if (m_renderer) m_renderer->Render();
        EndPaint(m_hwnd, &ps);
        UpdateDwmBlur();
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;   // never steal focus from the user's application

    case WM_NCHITTEST: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(m_hwnd, &pt);
        if (!IsInteractivePoint(pt)) return HTTRANSPARENT;   // let the window behind the dock have the click
        return HTCLIENT;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, (m_hoveredEntry >= 0 || m_drag.active) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_DPICHANGED:
        m_dpi = CurrentDpi();
        m_renderer->NotifyDpiChanged();
        UpdatePositionAndSize();
        StartAnimTimer();
        return 0;

    case WM_DISPLAYCHANGE:
        UpdatePositionAndSize();
        StartAnimTimer();
        return 0;

    case WM_SETTINGCHANGE: {
        if (wParam == SPI_SETWORKAREA || (lParam && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0)) {
            m_renderer->SetDark(IsDarkTheme());
            UpdatePositionAndSize();
            StartAnimTimer();
        }
        return 0;
    }

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_ENDSESSION:
        if (wParam) RestoreTaskbarIfNeeded();   // never leave the user without a taskbar
        return 0;

    case WM_ENTERMENULOOP:
        m_menuOpen = true;
        return 0;
    case WM_EXITMENULOOP:
        m_menuOpen = false;
        ScheduleHide();
        return 0;

    case WM_MOUSEMOVE: {
        const float x = static_cast<float>(GET_X_LPARAM(lParam));
        const float y = static_cast<float>(GET_Y_LPARAM(lParam));
        TrackMouse();
        CancelHide();

        if (m_drag.possible && !m_drag.active) {
            const float dx = x - static_cast<float>(m_drag.press.x);
            const float dy = y - static_cast<float>(m_drag.press.y);
            if (std::sqrt(dx * dx + dy * dy) > kDragThresholdPx) BeginDrag(x, y);
        }
        if (m_drag.active) {
            UpdateDrag(x, y);
            return 0;
        }
        UpdateHover(x, y);
        StartAnimTimer();
        return 0;
    }

    case WM_MOUSELEAVE:
        m_trackingMouse = false;
        m_hoveredEntry = -1;
        if (m_drag.active) return 0;
        m_renderer->SetHovered(-1);
        m_renderer->SetCursor(0.0f, false);
        StartAnimTimer();
        ScheduleHide();
        return 0;

    case WM_LBUTTONDOWN: {
        CancelHide();
        const float x = static_cast<float>(GET_X_LPARAM(lParam));
        const float y = static_cast<float>(GET_Y_LPARAM(lParam));
        const int entry = m_renderer->HitTest(x, y);
        m_drag = DragState{};
        if (entry >= 0) {
            m_drag.entry = entry;                       // remembered for click-vs-drag
            m_drag.possible = IsDraggable(entry);       // only draggable entries may start a drag
            const DockEntry& e = m_model.At(entry);
            m_drag.itemIndex = e.itemIndex;
            m_drag.appIndex = e.appIndex;
            m_drag.press = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (m_drag.active) {
            EndDrag(false);
            return 0;
        }
        const DragState d = m_drag;
        m_drag = DragState{};
        if (d.entry >= 0 && !d.active) {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (m_renderer->HitTest(x, y) == d.entry) ActivateEntry(d.entry);   // a click, not a drag
        }
        return 0;
    }

    case WM_MBUTTONUP: {
        const float x = static_cast<float>(GET_X_LPARAM(lParam));
        const float y = static_cast<float>(GET_Y_LPARAM(lParam));
        const int entry = m_renderer->HitTest(x, y);
        if (entry >= 0 && m_model.At(entry).kind == DockEntryKind::Item) LaunchEntry(entry, nullptr, true);
        return 0;
    }

    case WM_RBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        const float x = static_cast<float>(pt.x), y = static_cast<float>(pt.y);
        const int entry = m_renderer->HitTest(x, y);
        ClientToScreen(m_hwnd, &pt);
        ShowEntryMenu(entry, pt);
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (m_drag.active) EndDrag(true);
        return 0;

    case WM_TIMER: {
        switch (wParam) {
        case TIMER_ANIM:
            Tick();
            return 0;
        case TIMER_CLOCK:
            StartAnimTimer();                // one frame: the clock & date entry may have changed
            return 0;
        case TIMER_PROCESS: {
            const int before = m_model.Count();
            m_procMon.Refresh();
            RebuildModel();
            if (m_model.Count() != before) UpdatePositionAndSize();
            StartAnimTimer();
            return 0;
        }
        case TIMER_HIDE_DELAY: {
            KillTimer(m_hwnd, TIMER_HIDE_DELAY);
            POINT p{};
            GetCursorPos(&p);
            ScreenToClient(m_hwnd, &p);
            if (!m_drag.active && !m_menuOpen && !m_oleDragging && !IsInteractivePoint(p)) SetHidden(true);
            return 0;
        }
        case TIMER_POLL:
            CheckRevealZone();
            return 0;
        case TIMER_LAUNCH_CHECK: {
            KillTimer(m_hwnd, TIMER_LAUNCH_CHECK);
            const int before = m_model.Count();
            m_procMon.Refresh();
            RebuildModel();
            if (m_model.Count() != before) UpdatePositionAndSize();
            StartAnimTimer();
            return 0;
        }
        case TIMER_REPOSITION:
            KillTimer(m_hwnd, TIMER_REPOSITION);
            UpdatePositionAndSize();
            StartAnimTimer();
            return 0;
        case TIMER_CURSOR:
            UpdateInputTransparency();
            return 0;
        case TIMER_DIAG: {
            KillTimer(m_hwnd, TIMER_DIAG);
            Logger::StopWatchdog();   // startup is over (one way or another)
            RECT wr{}, cr{};
            GetWindowRect(m_hwnd, &wr);
            GetClientRect(m_hwnd, &cr);
            const bool onMonitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONULL) != nullptr;
            const RECT pill = m_renderer ? m_renderer->PillClientRect() : RECT{};
            const float hide = m_anim.HideOffset();
            // Always record the window state: distinguishes "nothing presented" from
            // "presented but not visible" (off-screen, wrong z-order, hidden, no monitor, NaN layout).
            ND_LOGI(Format(L"after 3 s: frames=%u visible=%ls window=%ld,%ld-%ld,%ld client=%ldx%ld "
                           L"pill=%ld,%ld-%ld,%ld hide=%.3f hiddenTarget=%ls exStyle=0x%08lX style=0x%08lX "
                           L"onMonitor=%ls composed=%ls layered=%ls blurApplied=%ls accent=%ls",
                           m_renderer ? m_renderer->FrameCount() : 0u, IsWindowVisible(m_hwnd) ? L"yes" : L"NO",
                           wr.left, wr.top, wr.right, wr.bottom, cr.right, cr.bottom,
                           pill.left, pill.top, pill.right, pill.bottom, static_cast<double>(hide),
                           m_anim.IsHiddenTarget() ? L"yes" : L"no",
                           static_cast<unsigned long>(GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE)),
                           static_cast<unsigned long>(GetWindowLongPtrW(m_hwnd, GWL_STYLE)),
                           onMonitor ? L"yes" : L"NO", m_composed ? L"yes" : L"no", m_layered ? L"yes" : L"no",
                           m_blurApplied ? L"yes" : L"no", m_accentAvailable ? L"yes" : L"no"));
            if (m_renderer) {
                ND_LOGI(L"renderer: " + m_renderer->Diagnostics());
                if (!m_renderer->LastError().empty()) ND_LOGE(L"renderer last error: " + m_renderer->LastError());
            }
            const bool pillSane = pill.right > pill.left && pill.bottom > pill.top &&
                                  pill.left >= 0 && pill.top >= 0 && pill.right <= cr.right + 8 && pill.bottom <= cr.bottom + 8;
            if (m_renderer && m_renderer->FramePresented() && !pillSane) {
                ND_LOGE(Format(L"the pill rectangle is not inside the client area (see above) - the layout math produced "
                               L"garbage, nothing can be visible"));
            }
            if (!m_renderer || m_renderer->FramePresented()) return 0;
            const std::wstring err = m_renderer->LastError();
            std::wstring msg = L"NativeDock created its window but could not draw anything on it.\n\n";
            msg += L"Renderer: " + (err.empty() ? std::wstring(L"no Direct2D error reported") : err) + L"\n";
            if (m_renderer) msg += L"State: " + m_renderer->Diagnostics() + L"\n";
            msg += L"Window rect: " + std::to_wstring(wr.left) + L", " + std::to_wstring(wr.top) + L" - " +
                   std::to_wstring(wr.right) + L", " + std::to_wstring(wr.bottom) + L"   (DPI " + std::to_wstring(m_dpi) + L")\n";
            msg += L"DWM composition: " + std::wstring(m_composed ? L"enabled" : L"disabled") + L"\n";
            if (m_anim.IsHiddenTarget()) msg += L"The dock is currently hidden (auto-hide is enabled).\n";
            msg += L"\nLog file: " + Logger::Path().wstring();
            ND_LOGE(L"no frame presented after 3 s - " + err);
            MessageBoxW(nullptr, msg.c_str(), L"NativeDock - nothing was drawn", MB_OK | MB_ICONERROR);
            return 0;
        }
        }
        break;
    }

    case WM_TRAYICON: {
        switch (lParam) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowTrayMenu();
            return 0;
        case WM_LBUTTONDBLCLK:
            OpenSettings();
            return 0;
        case WM_LBUTTONUP:
            m_manuallyHidden = !m_manuallyHidden;
            SetHidden(m_manuallyHidden);
            return 0;
        }
        return 0;
    }

    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wParam);
        std::vector<std::wstring> paths;
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(len, L'\0');
            DragQueryFileW(drop, i, path.data(), len + 1);
            paths.push_back(std::move(path));
        }
        DragFinish(drop);
        AddFiles(paths, -1);
        return 0;
    }

    case WM_COMMAND:
        OnCommand(LOWORD(wParam));
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

bool DockWindow::PreTranslateMessage(const MSG& msg) {
    if (m_settingsWindow && m_settingsWindow->PreTranslateMessage(const_cast<MSG*>(&msg))) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Geometry / settings
// ---------------------------------------------------------------------------
UINT DockWindow::CurrentDpi() const {
    UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 0;
    return dpi ? dpi : 96;
}

void DockWindow::UpdatePositionAndSize() {
    if (!m_hwnd || !m_renderer) return;
    const auto& s = m_config.Settings();
    const MonitorInfo mon = DisplayManager::GetMonitorByIndex(s.monitorIndex);
    const UINT dpi = mon.dpi ? mon.dpi : 96;
    const int marginPx = MulDivInt(s.edgeMargin, static_cast<int>(dpi), 96);
    const int available = DisplayManager::AvailableAlong(mon, s.position, marginPx);
    const DockPlacementPx pl = m_renderer->GetDesiredSize(dpi, available);

    DockPlacement placement;
    placement.width = pl.width;
    placement.height = pl.height;
    placement.pillLeftOffset = pl.pillLeft;
    placement.pillTopOffset = pl.pillTop;
    placement.pillRightOffset = pl.pillRight;
    placement.pillBottomOffset = pl.pillBottom;

    const RECT rc = DisplayManager::CalculateDockRect(mon, placement, s.position, s.alignment, marginPx);
    const HWND insertAfter = s.alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST;
    const BOOL moved = SetWindowPos(m_hwnd, insertAfter, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                                    SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    // WM_SIZE normally does this, but make sure the swap chain knows the real client size.
    m_renderer->Resize(static_cast<UINT>(std::max(0L, rc.right - rc.left)), static_cast<UINT>(std::max(0L, rc.bottom - rc.top)));
    if (!m_hasLastRect || !EqualRect(&rc, &m_lastRect)) {
        RECT actual{};
        GetWindowRect(m_hwnd, &actual);
        ND_LOGI(Format(L"dock window -> %ld,%ld - %ld,%ld (%dx%d px, actually %ld,%ld - %ld,%ld) "
                       L"monitor #%d %ls %ldx%ld dpi %u, %d entries, position %d, z=%ls, SetWindowPos=%ls",
                       rc.left, rc.top, rc.right, rc.bottom, rc.right - rc.left, rc.bottom - rc.top,
                       actual.left, actual.top, actual.right, actual.bottom, s.monitorIndex, mon.device.c_str(),
                       mon.monitorArea.right - mon.monitorArea.left, mon.monitorArea.bottom - mon.monitorArea.top, dpi,
                       m_model.Count(), static_cast<int>(s.position),
                       s.alwaysOnTop ? L"TOPMOST" : L"NOTOPMOST", moved ? L"ok" : L"FAILED"));
    }
    m_lastRect = rc;
    m_hasLastRect = true;
}

void DockWindow::RebuildModel() {
    m_model.Rebuild(m_config.Items(), m_config.Settings(), m_procMon);
    m_renderer->SetModel(&m_model, &m_procMon);
}

bool DockWindow::IsDarkTheme() const {
    switch (m_config.Settings().theme) {
    case ThemeMode::Dark: return true;
    case ThemeMode::Light: return false;
    default: return !Platform::SystemUsesLightTheme();
    }
}

void DockWindow::ApplySettings() {
    RebuildModel();
    m_renderer->SetDark(IsDarkTheme());
    m_renderer->SetBlur(m_config.Settings().backgroundBlur && m_composed && m_accentAvailable && !m_layered);
    UpdateClockTimer();
    UpdateTaskbarVisibility();
    UpdateProcessTimer();
    UpdatePositionAndSize();
    StartAnimTimer();
    if (m_config.Settings().autoHide && !m_safeMode) {
        m_hideDelayOverrideMs = 3000;   // let the user see where the dock is before it auto-hides
        ScheduleHide();                 // then hide even without any mouse movement
    } else if (m_anim.IsHiddenTarget() && !m_manuallyHidden) {
        SetHidden(false);               // auto-hide switched off: come back (unless hidden by hand)
    }
    UpdateInputTransparency();
}

void DockWindow::UpdateTaskbarVisibility() {
    const bool hide = m_config.Settings().hideTaskbar;
    if (hide && !m_taskbarHiddenByUs) {
        Platform::SetTaskbarsVisible(false);
        m_taskbarHiddenByUs = true;
        SetTimer(m_hwnd, TIMER_REPOSITION, 700, nullptr);   // work area may change
    } else if (!hide && m_taskbarHiddenByUs) {
        Platform::SetTaskbarsVisible(true);
        m_taskbarHiddenByUs = false;
        SetTimer(m_hwnd, TIMER_REPOSITION, 700, nullptr);
    }
}

void DockWindow::RestoreTaskbarIfNeeded() {
    if (m_taskbarHiddenByUs) {
        Platform::SetTaskbarsVisible(true);
        m_taskbarHiddenByUs = false;
    }
}

// ---------------------------------------------------------------------------
// Frosted glass via DWM (no screen capture involved)
// ---------------------------------------------------------------------------
namespace {
    // Undocumented but stable since Windows 10 1803 (used by many Win32 apps for acrylic/blur).
    constexpr int kAccentDisabled = 0;
    constexpr int kAccentEnableBlurBehind = 3;
    constexpr int kWcaAccentPolicy = 19;

    struct AccentPolicy {
        int   AccentState;
        int   AccentFlags;
        DWORD GradientColor;   // 0xAARRGGBB tint; 0 = no tint
        int   AnimationId;
    };
    struct WinCompAttrData {
        int     Attrib;
        PVOID   pvData;
        SIZE_T  cbData;
    };
    using SetWindowCompositionAttributeFn = BOOL (WINAPI*)(HWND, WinCompAttrData*);

    SetWindowCompositionAttributeFn SetWindowCompositionAttribute() {
        static SetWindowCompositionAttributeFn fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
        return fn;
    }
}

void DockWindow::UpdateDwmBlur() {
    if (!m_hwnd || !m_renderer) return;
    bool want = m_config.Settings().backgroundBlur && m_composed && m_accentAvailable && !m_layered &&
               m_renderer->Transparent() &&                 // no blur behind an opaque fallback window
               !m_anim.IsHiddenTarget() && m_anim.HideOffset() < 0.01f;

    // Switch the accent policy on/off only when the state changes.
    if (want != m_blurApplied) {
        SetWindowCompositionAttributeFn setAccent = SetWindowCompositionAttribute();
        if (!setAccent) {
            m_accentAvailable = false;   // resolved once; never retried (avoids log spam)
            ND_LOGW(L"SetWindowCompositionAttribute unavailable - frosted glass disabled");
            m_renderer->SetBlur(false);
            want = false;
        } else {
            AccentPolicy pol{};
            pol.AccentState = want ? kAccentEnableBlurBehind : kAccentDisabled;
            pol.AccentFlags = 0;
            pol.GradientColor = 0;
            WinCompAttrData data{ kWcaAccentPolicy, &pol, sizeof(pol) };
            setAccent(m_hwnd, &data);
            m_blurApplied = want;
            m_hasBlurRect = false;   // force the region to be (re)sent below
        }
    }
    if (!want && !m_hasBlurRect) return;   // nothing to switch off

    // Mask the blur to the painted pill rectangle (client pixels).
    // DwmEnableBlurBehindWindow copies the region.
    DWM_BLURBEHIND bb{};
    bb.fEnable = want;
    if (want) {
        RECT r = m_renderer->PillClientRect();
        const LONG h = r.bottom - r.top, w = r.right - r.left;
        if (w <= 0 || h <= 0) return;
        if (m_hasBlurRect && EqualRect(&r, &m_blurRect)) return;
        m_blurRect = r;
        m_hasBlurRect = true;
        const LONG d = std::min(h, static_cast<LONG>(std::max(0, m_renderer->PillCornerRadiusPx()) * 2));
        HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, d, d);
        bb.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        bb.hRgnBlur = rgn;
        DwmEnableBlurBehindWindow(m_hwnd, &bb);
        if (rgn) DeleteObject(rgn);
    } else if (m_hasBlurRect) {
        bb.dwFlags = DWM_BB_ENABLE;   // fEnable = FALSE: switch the blur-behind off
        DwmEnableBlurBehindWindow(m_hwnd, &bb);
        m_hasBlurRect = false;
    }
}

void DockWindow::UpdateProcessTimer() {
    KillTimer(m_hwnd, TIMER_PROCESS);
    const auto& s = m_config.Settings();
    if (s.showRunningIndicators || s.showRunningApps) SetTimer(m_hwnd, TIMER_PROCESS, 1000, nullptr);
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------
void DockWindow::StartAnimTimer() {
    if (!m_animTimerActive && m_hwnd) {
        m_lastTick = GetTickCount();
        SetTimer(m_hwnd, TIMER_ANIM, 16, nullptr);
        m_animTimerActive = true;
    }
}

// The dock only renders while something animates, so a clock on the dock would freeze. A slow
// timer forces one frame every few seconds; the renderer reformats the time only when the
// minute changes.
void DockWindow::UpdateClockTimer() {
    bool hasClock = false;
    for (const auto& it : m_config.Items()) {
        if (_wcsicmp(it.targetPath.c_str(), L"special:clock") == 0) { hasClock = true; break; }
    }
    if (!m_hwnd) return;
    if (hasClock && !m_clockTimerActive) {
        SetTimer(m_hwnd, TIMER_CLOCK, 5000, nullptr);
        m_clockTimerActive = true;
    } else if (!hasClock && m_clockTimerActive) {
        KillTimer(m_hwnd, TIMER_CLOCK);
        m_clockTimerActive = false;
    }
}

void DockWindow::StopAnimTimer() {
    if (m_animTimerActive && m_hwnd) {
        KillTimer(m_hwnd, TIMER_ANIM);
        m_animTimerActive = false;
    }
}

void DockWindow::Tick() {
    const DWORD now = GetTickCount();
    float dt = static_cast<float>(now - m_lastTick) / 1000.0f;
    m_lastTick = now;
    dt = std::clamp(dt, 0.001f, 0.05f);
    // A model/size change sets new layout targets. Install them before testing whether
    // animation is idle; otherwise the timer can stop while the icons are still misplaced.
    m_renderer->PrepareAnimation();
    const bool active = m_anim.Step(dt);
    m_renderer->Render();
    UpdateDwmBlur();
    if (!active) StopAnimTimer();
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------
void DockWindow::TrackMouse() {
    if (m_trackingMouse) return;
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = m_hwnd;
    TrackMouseEvent(&tme);
    m_trackingMouse = true;
}

bool DockWindow::IsInteractivePoint(POINT clientPt) {
    if (!m_renderer || !m_hwnd) return true;
    if (m_drag.active || m_oleDragging) return true;            // keep every pixel while dragging
    if (m_anim.IsHiddenTarget() && m_anim.HideOffset() > 0.5f) return false;   // hidden: nothing to click
    const float x = static_cast<float>(clientPt.x), y = static_cast<float>(clientPt.y);
    if (m_renderer->HitTest(x, y) >= 0) return true;             // magnified icons overflow the pill
    RECT pill = m_renderer->PillClientRect();
    InflateRect(&pill, 3, 3);
    return PtInRect(&pill, clientPt) != FALSE;
}

void DockWindow::SetInputTransparent(bool transparent) {
    if (transparent == m_inputTransparent || !m_hwnd) return;
    const LONG_PTR ex = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, transparent ? (ex | WS_EX_TRANSPARENT) : (ex & ~WS_EX_TRANSPARENT));
    m_inputTransparent = transparent;
}

void DockWindow::UpdateInputTransparency() {
    if (!m_hwnd || !m_renderer) return;
    if (m_safeMode) { SetInputTransparent(false); return; }   // --safe: plain opaque, clickable window
    POINT p{};
    if (!GetCursorPos(&p)) return;
    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    // Poll faster while the pointer is anywhere near the dock, slowly otherwise.
    RECT nearRect = wr;
    InflateRect(&nearRect, 400, 400);
    const bool nearNow = PtInRect(&nearRect, p) != FALSE;
    if (nearNow != m_cursorNear) {
        m_cursorNear = nearNow;
        KillTimer(m_hwnd, TIMER_CURSOR);
        SetTimer(m_hwnd, TIMER_CURSOR, nearNow ? 40 : 250, nullptr);
    }
    if (m_drag.active || m_oleDragging) { SetInputTransparent(false); return; }
    ScreenToClient(m_hwnd, &p);
    SetInputTransparent(!IsInteractivePoint(p));
}

void DockWindow::UpdateHover(float xPx, float yPx) {
    const int entry = m_renderer->HoverEntry(xPx, yPx);
    m_hoveredEntry = entry;
    m_renderer->SetHovered(entry);
    const float along = m_renderer->AlongFromPoint(xPx, yPx);
    const bool inside = entry >= 0 || m_renderer->IsInsidePill(xPx, yPx);
    m_renderer->SetCursor(along, inside);
}

// ---------------------------------------------------------------------------
// Activation / launching (macOS semantics: click = activate if running, else launch)
// ---------------------------------------------------------------------------
std::wstring DockWindow::EntryDisplayName(int entry) const {
    if (!m_model.IsValid(entry)) return {};
    const DockEntry& e = m_model.At(entry);
    switch (e.kind) {
    case DockEntryKind::Item: {
        const auto& items = m_config.Items();
        return (e.itemIndex >= 0 && e.itemIndex < static_cast<int>(items.size())) ? items[static_cast<size_t>(e.itemIndex)].name : L"";
    }
    case DockEntryKind::RunningApp: {
        const auto& apps = m_procMon.Apps();
        return (e.appIndex >= 0 && e.appIndex < static_cast<int>(apps.size())) ? apps[static_cast<size_t>(e.appIndex)].displayName : L"";
    }
    case DockEntryKind::SettingsButton: return L"Settings";
    default: return {};
    }
}

void DockWindow::ActivateApp(int appIndex) {
    const auto& apps = m_procMon.Apps();
    if (appIndex < 0 || appIndex >= static_cast<int>(apps.size())) return;
    const RunningApp& app = apps[static_cast<size_t>(appIndex)];
    if (app.windows.empty()) return;
    Platform::ActivateWindow(app.windows.front().hwnd);
}

void DockWindow::ActivateEntry(int entry) {
    if (!m_model.IsValid(entry)) return;
    const DockEntry& e = m_model.At(entry);
    switch (e.kind) {
    case DockEntryKind::SettingsButton:
        OpenSettings();
        return;
    case DockEntryKind::Separator:
        return;
    case DockEntryKind::Item: {
        const int app = m_model.ItemApp(e.itemIndex);
        if (app >= 0 && app < static_cast<int>(m_procMon.Apps().size()) &&
            !m_procMon.Apps()[static_cast<size_t>(app)].windows.empty()) {
            ActivateApp(app);          // macOS: clicking a running app brings its windows forward
            return;
        }
        LaunchEntry(entry, nullptr, false);
        return;
    }
    case DockEntryKind::RunningApp:
        ActivateApp(e.appIndex);
        return;
    }
}

void DockWindow::LaunchEntry(int entry, const std::vector<std::wstring>* files, bool forceNewInstance) {
    if (!m_model.IsValid(entry)) return;
    const DockEntry& e = m_model.At(entry);
    if (e.kind != DockEntryKind::Item) return;
    const auto& items = m_config.Items();
    if (e.itemIndex < 0 || e.itemIndex >= static_cast<int>(items.size())) return;
    const DockItemConfig& item = items[static_cast<size_t>(e.itemIndex)];
    (void)forceNewInstance;

    if (!ShortcutManager::TargetExists(item)) {
        MessageBoxW(m_hwnd, (L"\"" + item.name + L"\" can no longer be opened:\n" + item.targetPath + L"\n\nThe target does not exist. You can remove or edit it from the context menu.").c_str(),
                    L"NativeDock", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
        return;
    }

    if (ShortcutManager::LaunchItem(item, files, m_hwnd)) {
        if (m_config.Settings().enableBounce && !files) m_anim.TriggerBounce(static_cast<size_t>(entry), 2);
        SetTimer(m_hwnd, TIMER_LAUNCH_CHECK, 900, nullptr);   // pick up the new process quickly
        StartAnimTimer();
    } else {
        MessageBoxW(m_hwnd, (L"Unable to open \"" + item.name + L"\".").c_str(), L"NativeDock", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    }
}

// ---------------------------------------------------------------------------
// Context menus
// ---------------------------------------------------------------------------
void DockWindow::AppendAddMenus(HMENU menu) {
    AppendMenuW(menu, MF_STRING, ID_ADD_APP, L"Add Application...");
    HMENU sys = CreatePopupMenu();
    const SystemApp* apps = SystemApps();
    for (size_t i = 0; i < SystemAppCount(); ++i) {
        AppendMenuW(sys, MF_STRING, ID_SYSAPP_FIRST + static_cast<UINT>(i), apps[i].name);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sys), L"Add Windows App");
    AppendMenuW(menu, MF_STRING, ID_TRAY_ADD_SEP, L"Add Separator");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TOGGLE_DOCK, m_manuallyHidden || m_anim.IsHiddenTarget() ? L"Show Dock" : L"Hide Dock");
    AppendMenuW(menu, MF_STRING, ID_RELOAD, L"Reload Configuration");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

void DockWindow::ShowEntryMenu(int entry, POINT screenPt) {
    m_contextEntry = entry;
    m_menuWindows.clear();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const bool vertical = (m_config.Settings().position != DockPosition::Bottom);
    const wchar_t* movePrev = vertical ? L"Move Up" : L"Move Left";
    const wchar_t* moveNext = vertical ? L"Move Down" : L"Move Right";

    if (m_model.IsValid(entry)) {
        const DockEntry& e = m_model.At(entry);
        const auto& items = m_config.Items();

        switch (e.kind) {
        case DockEntryKind::Item: {
            const DockItemConfig& item = items[static_cast<size_t>(e.itemIndex)];
            AppendMenuW(menu, MF_STRING, ID_OPEN, L"Open");
            if (ShortcutManager::IsFilePathTarget(item.targetPath)) {
                AppendMenuW(menu, MF_STRING, ID_SHOW_IN_FOLDER, L"Show in Explorer");
            }
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, ID_CHANGE_ICON, L"Change Icon...");
            AppendMenuW(menu, MF_STRING, ID_EDIT, L"Edit...");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            if (e.itemIndex > 0) AppendMenuW(menu, MF_STRING, ID_MOVE_LEFT, movePrev);
            if (e.itemIndex + 1 < static_cast<int>(items.size())) AppendMenuW(menu, MF_STRING, ID_MOVE_RIGHT, moveNext);
            AppendMenuW(menu, MF_STRING, ID_REMOVE, L"Remove from Dock");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            break;
        }
        case DockEntryKind::Separator: {
            if (!e.autoGenerated) {
                if (e.itemIndex > 0) AppendMenuW(menu, MF_STRING, ID_MOVE_LEFT, movePrev);
                if (e.itemIndex + 1 < static_cast<int>(items.size())) AppendMenuW(menu, MF_STRING, ID_MOVE_RIGHT, moveNext);
                AppendMenuW(menu, MF_STRING, ID_REMOVE, L"Remove Separator");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            break;
        }
        case DockEntryKind::RunningApp: {
            const auto& apps = m_procMon.Apps();
            if (e.appIndex >= 0 && e.appIndex < static_cast<int>(apps.size())) {
                const RunningApp& app = apps[static_cast<size_t>(e.appIndex)];
                int shown = 0;
                for (const AppWindow& w : app.windows) {
                    if (shown >= 12) break;
                    std::wstring title = w.title.empty() ? app.displayName : w.title;
                    AppendMenuW(menu, MF_STRING, ID_WINDOW_FIRST + static_cast<UINT>(m_menuWindows.size()), TrimMiddle(MenuSafe(title), 64).c_str());
                    m_menuWindows.push_back(w.hwnd);
                    ++shown;
                }
                if (shown > 0) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            AppendMenuW(menu, MF_STRING, ID_KEEP_IN_DOCK, L"Keep in Dock");
            AppendMenuW(menu, MF_STRING, ID_QUIT, L"Quit");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            break;
        }
        case DockEntryKind::SettingsButton:
            break;
        }
    }

    AppendAddMenus(menu);
    AppendMenuW(menu, MF_STRING, ID_SETTINGS, L"Settings...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"Exit NativeDock");

    Platform::BringToForeground(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN, screenPt.x, screenPt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void DockWindow::ShowTrayMenu() {
    POINT pt{};
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, ID_SETTINGS, L"Settings...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendAddMenus(menu);
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"Exit NativeDock");

    Platform::BringToForeground(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_RIGHTALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void DockWindow::OnCommand(UINT id) {
    auto& items = m_config.Items();
    const int ctxItem = (m_model.IsValid(m_contextEntry) && !m_model.At(m_contextEntry).autoGenerated) ? m_model.At(m_contextEntry).itemIndex : -1;

    if (id >= ID_WINDOW_FIRST && id < ID_WINDOW_FIRST + static_cast<UINT>(m_menuWindows.size())) {
        Platform::ActivateWindow(m_menuWindows[id - ID_WINDOW_FIRST]);
        return;
    }
    if (id >= ID_SYSAPP_FIRST && id < ID_SYSAPP_FIRST + SystemAppCount()) {
        AddSystemApp(id - ID_SYSAPP_FIRST);
        return;
    }

    switch (id) {
    case ID_TRAY_SETTINGS:
    case ID_SETTINGS:
        OpenSettings();
        return;
    case ID_TRAY_ADD_APP:
    case ID_ADD_APP:
        AddApplicationDialog();
        return;
    case ID_TRAY_ADD_SEP:
        AddSeparator();
        return;
    case ID_TRAY_RELOAD:
    case ID_RELOAD:
        m_config.Load();
        if (m_settingsWindow) m_settingsWindow->ConfigReloaded();
        ApplySettings();
        return;
    case ID_TRAY_EXIT:
    case ID_EXIT:
        RestoreTaskbarIfNeeded();
        if (m_hwnd) DestroyWindow(m_hwnd);
        return;
    case ID_TOGGLE_DOCK:
        m_manuallyHidden = !(m_manuallyHidden || m_anim.IsHiddenTarget());
        SetHidden(m_manuallyHidden);
        return;
    case ID_OPEN:
        if (m_model.IsValid(m_contextEntry)) LaunchEntry(m_contextEntry, nullptr, false);
        return;
    case ID_SHOW_IN_FOLDER:
        if (ctxItem >= 0 && ctxItem < static_cast<int>(items.size())) {
            Platform::ShowInFolder(items[static_cast<size_t>(ctxItem)].targetPath);
        }
        return;
    case ID_CHANGE_ICON:
        if (ctxItem >= 0) ChangeIconDialog(ctxItem);
        return;
    case ID_EDIT:
        OpenSettings(ctxItem);
        return;
    case ID_REMOVE:
        if (ctxItem >= 0) RemoveItem(ctxItem);
        return;
    case ID_MOVE_LEFT:
        if (ctxItem >= 0) MoveItem(ctxItem, -1);
        return;
    case ID_MOVE_RIGHT:
        if (ctxItem >= 0) MoveItem(ctxItem, +1);
        return;
    case ID_KEEP_IN_DOCK:
        if (m_model.IsValid(m_contextEntry) && m_model.At(m_contextEntry).kind == DockEntryKind::RunningApp) {
            PinRunningApp(m_model.At(m_contextEntry).appIndex, -1);
        }
        return;
    case ID_QUIT:
        if (m_model.IsValid(m_contextEntry) && m_model.At(m_contextEntry).kind == DockEntryKind::RunningApp) {
            const auto& apps = m_procMon.Apps();
            const int ai = m_model.At(m_contextEntry).appIndex;
            if (ai >= 0 && ai < static_cast<int>(apps.size())) Platform::CloseProcessWindows(apps[static_cast<size_t>(ai)].pid);
        }
        return;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Item management
// ---------------------------------------------------------------------------
void DockWindow::AddApplicationDialog() {
    std::vector<wchar_t> buf(MAX_PATH * 2, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = m_hwnd;
    ofn.lpstrFilter = L"Programs and shortcuts (*.exe;*.lnk;*.bat;*.cmd;*.msc)\0*.exe;*.lnk;*.bat;*.cmd;*.msc\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"Add Application to Dock";

    if (!GetOpenFileNameW(&ofn)) return;
    DockItemConfig item;
    if (ShortcutManager::ResolveFileToDockItem(buf.data(), item)) {
        m_config.Items().push_back(std::move(item));
        m_config.Save();
        ApplySettings();
    } else {
        MessageBoxW(m_hwnd, L"This file type cannot be added to the dock.", L"NativeDock", MB_OK | MB_ICONINFORMATION);
    }
}

void DockWindow::AddSeparator() {
    DockItemConfig sep;
    sep.isSeparator = true;
    m_config.Items().push_back(std::move(sep));
    m_config.Save();
    ApplySettings();
}

void DockWindow::RemoveItem(int itemIndex) {
    auto& items = m_config.Items();
    if (itemIndex < 0 || itemIndex >= static_cast<int>(items.size())) return;
    items.erase(items.begin() + itemIndex);
    m_config.Save();
    ApplySettings();
}

void DockWindow::MoveItem(int itemIndex, int delta) {
    auto& items = m_config.Items();
    const int target = itemIndex + delta;
    if (itemIndex < 0 || itemIndex >= static_cast<int>(items.size())) return;
    if (target < 0 || target >= static_cast<int>(items.size())) return;
    std::swap(items[static_cast<size_t>(itemIndex)], items[static_cast<size_t>(target)]);
    m_config.Save();
    ApplySettings();
}

void DockWindow::ChangeIconDialog(int itemIndex) {
    auto& items = m_config.Items();
    if (itemIndex < 0 || itemIndex >= static_cast<int>(items.size())) return;
    std::vector<wchar_t> buf(MAX_PATH * 2, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = m_hwnd;
    ofn.lpstrFilter = L"Icons (*.ico;*.exe;*.dll;*.png;*.jpg)\0*.ico;*.exe;*.dll;*.png;*.jpg;*.jpeg\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"Choose Icon";
    if (!GetOpenFileNameW(&ofn)) return;
    items[static_cast<size_t>(itemIndex)].customIconPath = buf.data();
    items[static_cast<size_t>(itemIndex)].iconIndex = 0;
    m_iconMgr.ClearCache();
    m_config.Save();
    StartAnimTimer();
}

bool DockWindow::AddFiles(const std::vector<std::wstring>& paths, int insertItemIndex) {
    auto& items = m_config.Items();
    bool added = false;
    for (const auto& path : paths) {
        DockItemConfig item;
        if (!ShortcutManager::ResolveFileToDockItem(path, item)) continue;
        if (insertItemIndex < 0 || insertItemIndex > static_cast<int>(items.size())) insertItemIndex = static_cast<int>(items.size());
        items.insert(items.begin() + insertItemIndex, std::move(item));
        ++insertItemIndex;
        added = true;
    }
    if (added) {
        m_config.Save();
        ApplySettings();
    }
    return added;
}

bool DockWindow::AddSystemApp(size_t index) {
    const SystemApp* apps = SystemApps();
    if (index >= SystemAppCount()) return false;
    DockItemConfig item;
    if (!ShortcutManager::CreateItemFromTarget(apps[index].target, apps[index].name, item)) {
        MessageBoxW(m_hwnd, (std::wstring(apps[index].name) + L" is not available on this system.").c_str(),
                    L"NativeDock", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return false;
    }
    m_config.Items().push_back(std::move(item));
    m_config.Save();
    ApplySettings();
    return true;
}

void DockWindow::PinRunningApp(int appIndex, int insertEntry) {
    const auto& apps = m_procMon.Apps();
    if (appIndex < 0 || appIndex >= static_cast<int>(apps.size())) return;
    const RunningApp& app = apps[static_cast<size_t>(appIndex)];
    if (app.exePath.empty() || app.exePath.find(L'\\') == std::wstring::npos) return;

    DockItemConfig item;
    item.name = app.displayName;
    item.targetPath = app.exePath;
    item.workingDir = GetDirectory(app.exePath);

    auto& items = m_config.Items();
    int at = (insertEntry >= 0) ? m_model.ItemInsertIndexForEntry(insertEntry) : static_cast<int>(items.size());
    at = std::clamp(at, 0, static_cast<int>(items.size()));
    items.insert(items.begin() + at, std::move(item));
    m_config.Save();
    ApplySettings();
}

void DockWindow::OpenSettings(int selectItemIndex) {
    if (m_settingsWindow) m_settingsWindow->Show(m_hwnd, selectItemIndex);
}

// ---------------------------------------------------------------------------
// Drag & drop (reorder / remove / pin)
// ---------------------------------------------------------------------------
bool DockWindow::IsDraggable(int entry) const {
    if (!m_model.IsValid(entry)) return false;
    const DockEntry& e = m_model.At(entry);
    if (e.kind == DockEntryKind::RunningApp) return true;
    if (e.autoGenerated) return false;
    return e.kind == DockEntryKind::Item || e.kind == DockEntryKind::Separator;
}

void DockWindow::BeginDrag(float xPx, float yPx) {
    if (!m_model.IsValid(m_drag.entry)) { m_drag.possible = false; return; }
    m_drag.active = true;
    m_drag.outside = false;
    SetCapture(m_hwnd);
    const float along = m_renderer->AlongFromPoint(xPx, yPx);
    const float cross = m_renderer->CrossFromPoint(xPx, yPx);
    m_renderer->SetDrag(m_drag.entry, m_drag.entry, along, cross, false);
    UpdateDrag(xPx, yPx);
    StartAnimTimer();
    CancelHide();
}

void DockWindow::UpdateDrag(float xPx, float yPx) {
    if (!m_drag.active) return;
    const float along = m_renderer->AlongFromPoint(xPx, yPx);
    const float cross = m_renderer->CrossFromPoint(xPx, yPx);
    const int insert = m_renderer->InsertIndexForAlong(along, m_drag.entry);

    POINT p{ static_cast<LONG>(xPx), static_cast<LONG>(yPx) };
    ClientToScreen(m_hwnd, &p);
    RECT wr{};
    GetWindowRect(m_hwnd, &wr);
    m_drag.outside = PtInRect(&wr, p) == FALSE;
    m_drag.insertEntry = insert;
    m_renderer->SetDrag(m_drag.entry, insert, along, cross, m_drag.outside);
}

void DockWindow::EndDrag(bool cancelled) {
    if (GetCapture() == m_hwnd) ReleaseCapture();
    const DragState d = m_drag;
    m_drag = DragState{};
    m_renderer->SetDrag(-1, -1, 0.0f, 0.0f, false);
    StartAnimTimer();

    if (cancelled || !m_model.IsValid(d.entry)) return;
    const DockEntry& e = m_model.At(d.entry);

    if (e.kind == DockEntryKind::RunningApp) {
        if (!d.outside) PinRunningApp(d.appIndex, d.insertEntry);
        return;
    }
    if (e.autoGenerated) return;

    if (d.outside) {
        RemoveItem(d.itemIndex);   // macOS: dragging an icon off the dock removes it
        return;
    }
    if (d.insertEntry == d.entry || d.insertEntry == d.entry + 1) return;

    auto& items = m_config.Items();
    const int from = d.itemIndex;
    int to = m_model.ItemInsertIndexForEntry(d.insertEntry);
    if (from < 0 || from >= static_cast<int>(items.size())) return;
    to = std::clamp(to, 0, static_cast<int>(items.size()));
    if (to > from) --to;
    if (to == from) return;
    DockItemConfig moved = items[static_cast<size_t>(from)];
    items.erase(items.begin() + from);
    items.insert(items.begin() + to, std::move(moved));
    m_config.Save();
    ApplySettings();
}

// ---------------------------------------------------------------------------
// OLE drop target (files from Explorer)
// ---------------------------------------------------------------------------
void DockWindow::OnOleDragEnter(POINT screenPt) {
    m_oleDragging = true;
    CancelHide();
    StartAnimTimer();
    OnOleDragOver(screenPt);
}

bool DockWindow::OnOleDragOver(POINT screenPt) {
    if (!m_hwnd) return false;
    ScreenToClient(m_hwnd, &screenPt);
    const float x = static_cast<float>(screenPt.x), y = static_cast<float>(screenPt.y);
    const int entry = m_renderer->HitTest(x, y);

    int overApp = -1;
    if (m_model.IsValid(entry)) {
        const DockEntry& e = m_model.At(entry);
        if (e.kind == DockEntryKind::RunningApp) {
            overApp = entry;
        } else if (e.kind == DockEntryKind::Item) {
            const auto& items = m_config.Items();
            const DockItemConfig& item = items[static_cast<size_t>(e.itemIndex)];
            const std::wstring ext = GetExtension(item.targetPath);
            if (ClassifyTarget(item.targetPath).kind == TargetKind::File &&
                (ext == L".exe" || ext == L".bat" || ext == L".cmd" || ext == L".com")) {
                overApp = entry;
            }
        }
    }
    const int insert = m_renderer->InsertIndexForAlong(m_renderer->AlongFromPoint(x, y), -1);
    m_dropOverApp = overApp;
    m_dropInsertEntry = insert;
    m_renderer->SetDrop(overApp, overApp >= 0 ? -1 : insert);
    StartAnimTimer();
    return overApp >= 0;
}

void DockWindow::OnOleDragLeave() {
    m_oleDragging = false;
    m_dropOverApp = -1;
    m_dropInsertEntry = -1;
    m_renderer->SetDrop(-1, -1);
    StartAnimTimer();
    ScheduleHide();
}

void DockWindow::OnOleDrop(POINT screenPt, const std::vector<std::wstring>& files, bool overApp) {
    (void)screenPt;
    if (files.empty()) {
        OnOleDragLeave();
        return;
    }
    if (overApp && m_model.IsValid(m_dropOverApp)) {
        LaunchEntry(m_dropOverApp, &files, false);
    } else {
        const int insertItem = (m_dropInsertEntry >= 0) ? m_model.ItemInsertIndexForEntry(m_dropInsertEntry) : -1;
        AddFiles(files, insertItem);
    }
    m_oleDragging = false;
    m_dropOverApp = -1;
    m_dropInsertEntry = -1;
    m_renderer->SetDrop(-1, -1);
    StartAnimTimer();
}

// ---------------------------------------------------------------------------
// Auto-hide
// ---------------------------------------------------------------------------
void DockWindow::SetHidden(bool hidden) {
    if (hidden && m_safeMode) return;   // --safe: always visible
    m_anim.SetHidden(hidden);
    StartAnimTimer();
    if (hidden) {
        KillTimer(m_hwnd, TIMER_HIDE_DELAY);
        SetTimer(m_hwnd, TIMER_POLL, 40, nullptr);
    } else {
        KillTimer(m_hwnd, TIMER_POLL);
        CancelHide();
    }
}

void DockWindow::ScheduleHide() {
    const auto& s = m_config.Settings();
    const DWORD overrideMs = m_hideDelayOverrideMs;
    m_hideDelayOverrideMs = 0;
    if (!s.autoHide || m_drag.active || m_menuOpen || m_oleDragging) return;
    KillTimer(m_hwnd, TIMER_HIDE_DELAY);
    const UINT delay = overrideMs ? overrideMs : static_cast<UINT>(std::max(150, s.hideDelayMs));
    SetTimer(m_hwnd, TIMER_HIDE_DELAY, delay, nullptr);
}

void DockWindow::CancelHide() {
    KillTimer(m_hwnd, TIMER_HIDE_DELAY);
}

void DockWindow::CheckRevealZone() {
    if (!m_anim.IsHiddenTarget() || !m_hwnd) return;
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    const MonitorInfo mon = DisplayManager::GetMonitorForWindow(m_hwnd);
    const RECT& area = mon.monitorArea;      // the physical screen edge (not the work area: the
                                             // taskbar may occupy the last rows of the screen)
    constexpr LONG kRevealPx = 5;
    bool reveal = false;
    switch (m_config.Settings().position) {
    case DockPosition::Bottom:
        reveal = pt.y >= area.bottom - kRevealPx && pt.x >= area.left && pt.x <= area.right;
        break;
    case DockPosition::Left:
        reveal = pt.x <= area.left + kRevealPx - 1 && pt.y >= area.top && pt.y <= area.bottom;
        break;
    case DockPosition::Right:
        reveal = pt.x >= area.right - kRevealPx && pt.y >= area.top && pt.y <= area.bottom;
        break;
    }
    if (reveal) {
        ND_LOGI(L"auto-hide: cursor at the screen edge - showing the dock");
        m_manuallyHidden = false;
        SetHidden(false);
    }
}

} // namespace NativeDock
