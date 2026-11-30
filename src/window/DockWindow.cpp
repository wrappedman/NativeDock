#include "DockWindow.h"
#include "../renderer/DockRenderer.h"
#include "../shortcut/ShortcutManager.h"
#include "../display/DisplayManager.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <algorithm>

namespace NativeDock {

namespace {
    constexpr wchar_t kWindowClassName[] = L"NativeDockWindowClass";
    constexpr wchar_t kWindowTitle[] = L"NativeDock";
    constexpr int kBottomMargin = 10;

    constexpr UINT_PTR TIMER_ANIM = 1;
    constexpr UINT_PTR TIMER_PROCESS = 2;
    constexpr UINT_PTR TIMER_AUTOHIDE = 3;

    constexpr UINT ID_CTX_LAUNCH = 41001;
    constexpr UINT ID_CTX_REMOVE = 41002;
    constexpr UINT ID_CTX_MOVE_LEFT = 41003;
    constexpr UINT ID_CTX_MOVE_RIGHT = 41004;
    constexpr UINT ID_CTX_ADD_SEP = 41005;
    constexpr UINT ID_CTX_SETTINGS = 41006;
    constexpr UINT ID_CTX_CHANGE_ICON = 41007;
}

DockWindow::DockWindow(HINSTANCE hInstance)
    : m_hInstance(hInstance) {
    m_config.Load();
    m_renderer = std::make_unique<DockRenderer>(m_config, m_iconMgr, m_anim, m_procMon);
    m_settingsWindow = std::make_unique<SettingsWindow>(m_hInstance, m_config, [this]() {
        ApplySettings();
    });
}

DockWindow::~DockWindow() {
    if (m_config.GetSettings().hideTaskbar) {
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (taskbar) ShowWindow(taskbar, SW_SHOW);
    }
    m_tray.Shutdown();
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

bool DockWindow::Create() {
    if (!m_iconMgr.Initialize()) {
        return false;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DockWindow::WindowProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_ACCEPTFILES,
        kWindowClassName,
        kWindowTitle,
        WS_POPUP,
        0, 0, 320, 96,
        nullptr,
        nullptr,
        m_hInstance,
        this
    );

    if (!m_hwnd) return false;

    DragAcceptFiles(m_hwnd, TRUE);
    EnableDwmTransparency();

    if (!m_renderer->Initialize(m_hwnd)) {
        return false;
    }

    m_tray.Initialize(m_hwnd, m_hInstance);
    m_anim.Resize(m_config.GetItems().size());
    m_procMon.Refresh();

    if (m_config.GetSettings().showRunningIndicators) {
        SetTimer(m_hwnd, TIMER_PROCESS, 2000, nullptr);
    }

    UpdatePositionAndSize();
    return true;
}

void DockWindow::Show() {
    if (m_hwnd) {
        ShowWindow(m_hwnd, SW_SHOWNA);
        UpdateWindow(m_hwnd);
    }
}

void DockWindow::EnableDwmTransparency() {
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(m_hwnd, &margins);

    // Disable DWM's own window border/rounding so only our Direct2D pill is visible
    DWM_WINDOW_CORNER_PREFERENCE cornerPref = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(
        m_hwnd,
        DWMWA_WINDOW_CORNER_PREFERENCE,
        &cornerPref,
        sizeof(cornerPref)
    );
}

void DockWindow::UpdatePositionAndSize() {
    if (!m_hwnd || !m_renderer) return;

    const auto& s = m_config.GetSettings();
    MonitorInfoEx mon = DisplayManager::GetMonitorByIndex(s.monitorIndex);
    float dpiScale = static_cast<float>(mon.dpi) / 96.0f;

    int width = static_cast<int>(m_renderer->GetDesiredWidth(dpiScale));
    int height = static_cast<int>(m_renderer->GetDesiredHeight(dpiScale));
    int margin = static_cast<int>(kBottomMargin * dpiScale);

    RECT rc = DisplayManager::CalculateDockRect(
        mon, width, height, s.position, s.alignment, margin
    );

    SetWindowPos(
        m_hwnd,
        HWND_BOTTOM,
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        SWP_NOACTIVATE | SWP_SHOWWINDOW
    );
}

void DockWindow::StartAnimationTimer() {
    if (!m_animTimerActive && m_hwnd) {
        m_lastTick = GetTickCount();
        SetTimer(m_hwnd, TIMER_ANIM, 16, nullptr);
        m_animTimerActive = true;
    }
}

void DockWindow::StopAnimationTimer() {
    if (m_animTimerActive && m_hwnd) {
        KillTimer(m_hwnd, TIMER_ANIM);
        m_animTimerActive = false;
    }
}

void DockWindow::ApplySettings() {
    m_anim.Resize(m_config.GetItems().size());
    KillTimer(m_hwnd, TIMER_PROCESS);
    if (m_config.GetSettings().showRunningIndicators) {
        m_procMon.Refresh();
        SetTimer(m_hwnd, TIMER_PROCESS, 2000, nullptr);
    }
    UpdatePositionAndSize();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void DockWindow::AddApplicationDialog() {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(OPENFILENAMEW);
    ofn.hwndOwner = m_hwnd;
    ofn.lpstrFilter = L"Applications & Shortcuts (*.exe;*.lnk)\0*.exe;*.lnk\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (GetOpenFileNameW(&ofn)) {
        DockItemConfig item;
        if (ShortcutManager::ResolveFileToDockItem(fileBuf, item)) {
            m_config.GetItems().push_back(std::move(item));
            m_config.Save();
            ApplySettings();
        }
    }
}

void DockWindow::ShowItemContextMenu(int index, POINT screenPt) {
    m_contextIndex = index;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const auto& items = m_config.GetItems();
    if (index >= 0 && index < static_cast<int>(items.size())) {
        if (!items[index].isSeparator) {
            AppendMenuW(menu, MF_STRING, ID_CTX_LAUNCH, L"Launch");
            AppendMenuW(menu, MF_STRING, ID_CTX_CHANGE_ICON, L"Change Icon...");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        if (index > 0) {
            AppendMenuW(menu, MF_STRING, ID_CTX_MOVE_LEFT, L"Move Left / Up");
        }
        if (index + 1 < static_cast<int>(items.size())) {
            AppendMenuW(menu, MF_STRING, ID_CTX_MOVE_RIGHT, L"Move Right / Down");
        }
        AppendMenuW(menu, MF_STRING, ID_CTX_REMOVE, L"Remove from Dock");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }

    AppendMenuW(menu, MF_STRING, ID_TRAY_ADD_APP, L"Add Application...");
    AppendMenuW(menu, MF_STRING, ID_CTX_ADD_SEP, L"Add Separator");
    AppendMenuW(menu, MF_STRING, ID_CTX_SETTINGS, L"Settings...");

    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, screenPt.x, screenPt.y, 0, m_hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK DockWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DockWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<DockWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<DockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DockWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE: {
        if (m_renderer) {
            m_renderer->Resize(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(m_hwnd, &ps);
        if (m_renderer) {
            m_renderer->Render();
        }
        EndPaint(m_hwnd, &ps);
        return 0;
    }

    case WM_DPICHANGED: {
        UpdatePositionAndSize();
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_DROPFILES: {
        HDROP hDrop = reinterpret_cast<HDROP>(wParam);
        UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
        bool added = false;
        for (UINT i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH]{};
            if (DragQueryFileW(hDrop, i, path, MAX_PATH)) {
                DockItemConfig item;
                if (ShortcutManager::ResolveFileToDockItem(path, item)) {
                    m_config.GetItems().push_back(std::move(item));
                    added = true;
                }
            }
        }
        DragFinish(hDrop);
        if (added) {
            m_config.Save();
            ApplySettings();
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!m_trackingMouse) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(TRACKMOUSEEVENT);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = m_hwnd;
            TrackMouseEvent(&tme);
            m_trackingMouse = true;
            KillTimer(m_hwnd, TIMER_AUTOHIDE);
        }

        if (m_renderer) {
            float x = static_cast<float>(GET_X_LPARAM(lParam));
            float y = static_cast<float>(GET_Y_LPARAM(lParam));
            int idx = m_renderer->HitTest(x, y);
            m_renderer->SetHoveredIndex(idx);

            const auto& s = m_config.GetSettings();
            float cursorPos = (s.position == DockPosition::Bottom) ? x : y;
            m_anim.UpdateTargets(
                m_renderer->GetIconCenters(),
                cursorPos,
                true,
                s.enableMagnification,
                s.maxMagnification,
                s.iconSize * 2.4f
            );
            StartAnimationTimer();
        }
        return 0;
    }

    case WM_MOUSELEAVE: {
        m_trackingMouse = false;
        if (m_renderer) {
            m_renderer->SetHoveredIndex(-1);
            const auto& s = m_config.GetSettings();
            m_anim.UpdateTargets(
                m_renderer->GetIconCenters(),
                0.0f,
                false,
                s.enableMagnification,
                s.maxMagnification,
                s.iconSize * 2.4f
            );
            StartAnimationTimer();
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (m_renderer) {
            float x = static_cast<float>(GET_X_LPARAM(lParam));
            float y = static_cast<float>(GET_Y_LPARAM(lParam));
            int idx = m_renderer->HitTest(x, y);
            const auto& items = m_config.GetItems();
            if (idx >= 0 && idx < static_cast<int>(items.size()) && !items[idx].isSeparator) {
                if (m_config.GetSettings().enableBounce) {
                    m_anim.TriggerBounce(static_cast<size_t>(idx));
                    StartAnimationTimer();
                }
                ShortcutManager::LaunchItem(items[idx]);
            }
        }
        return 0;
    }

    case WM_RBUTTONUP: {
        if (m_renderer) {
            float x = static_cast<float>(GET_X_LPARAM(lParam));
            float y = static_cast<float>(GET_Y_LPARAM(lParam));
            int idx = m_renderer->HitTest(x, y);
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ClientToScreen(m_hwnd, &pt);
            ShowItemContextMenu(idx, pt);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wParam == TIMER_ANIM) {
            DWORD now = GetTickCount();
            float dt = std::clamp((now - m_lastTick) / 1000.0f, 0.001f, 0.05f);
            m_lastTick = now;

            bool active = m_anim.Step(dt);
            InvalidateRect(m_hwnd, nullptr, FALSE);
            if (!active) {
                StopAnimationTimer();
            }
            return 0;
        }
        if (wParam == TIMER_PROCESS) {
            m_procMon.Refresh();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }

    case WM_TRAYICON: {
        if (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
            if (lParam == WM_LBUTTONDBLCLK) {
                m_settingsWindow->Show(m_hwnd);
            } else {
                m_tray.ShowContextMenu(m_hwnd);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        UINT id = LOWORD(wParam);
        auto& items = m_config.GetItems();
        switch (id) {
        case ID_TRAY_SETTINGS:
        case ID_CTX_SETTINGS:
            m_settingsWindow->Show(m_hwnd);
            return 0;
        case ID_TRAY_ADD_APP:
            AddApplicationDialog();
            return 0;
        case ID_TRAY_ADD_SEP:
        case ID_CTX_ADD_SEP:
            items.push_back({ L"Separator", L"", L"", L"", L"", true });
            m_config.Save();
            ApplySettings();
            return 0;
        case ID_TRAY_RELOAD:
            m_config.Load();
            ApplySettings();
            return 0;
        case ID_TRAY_EXIT:
            PostQuitMessage(0);
            return 0;
        case ID_CTX_LAUNCH:
            if (m_contextIndex >= 0 && m_contextIndex < static_cast<int>(items.size())) {
                ShortcutManager::LaunchItem(items[m_contextIndex]);
            }
            return 0;
        case ID_CTX_CHANGE_ICON:
            if (m_contextIndex >= 0 && m_contextIndex < static_cast<int>(items.size())) {
                wchar_t iconBuf[MAX_PATH]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(OPENFILENAMEW);
                ofn.hwndOwner = m_hwnd;
                ofn.lpstrFilter = L"Images, Icons & Executables (*.png;*.jpg;*.jpeg;*.ico;*.exe)\0*.png;*.jpg;*.jpeg;*.ico;*.exe\0All Files (*.*)\0*.*\0";
                ofn.lpstrFile = iconBuf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    items[m_contextIndex].customIconPath = iconBuf;
                    m_iconMgr.ClearCache();
                    m_config.Save();
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case ID_CTX_REMOVE:
            if (m_contextIndex >= 0 && m_contextIndex < static_cast<int>(items.size())) {
                items.erase(items.begin() + m_contextIndex);
                m_config.Save();
                ApplySettings();
            }
            return 0;
        case ID_CTX_MOVE_LEFT:
            if (m_contextIndex > 0 && m_contextIndex < static_cast<int>(items.size())) {
                std::swap(items[m_contextIndex], items[m_contextIndex - 1]);
                m_config.Save();
                ApplySettings();
            }
            return 0;
        case ID_CTX_MOVE_RIGHT:
            if (m_contextIndex >= 0 && m_contextIndex + 1 < static_cast<int>(items.size())) {
                std::swap(items[m_contextIndex], items[m_contextIndex + 1]);
                m_config.Save();
                ApplySettings();
            }
            return 0;
        }
        break;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

} // namespace NativeDock
