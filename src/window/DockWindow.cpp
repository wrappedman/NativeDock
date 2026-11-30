#include "DockWindow.h"
#include "../renderer/DockRenderer.h"

#include <dwmapi.h>
#include <windowsx.h>

namespace NativeDock {

namespace {
    constexpr wchar_t kWindowClassName[] = L"NativeDockWindowClass";
    constexpr wchar_t kWindowTitle[] = L"NativeDock";
    constexpr int kBottomMargin = 12;
}

DockWindow::DockWindow(HINSTANCE hInstance)
    : m_hInstance(hInstance)
    , m_renderer(std::make_unique<DockRenderer>()) {
}

DockWindow::~DockWindow() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

bool DockWindow::Create() {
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
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kWindowClassName,
        kWindowTitle,
        WS_POPUP,
        0, 0, 320, 72,
        nullptr,
        nullptr,
        m_hInstance,
        this
    );

    if (!m_hwnd) {
        return false;
    }

    EnableDwmTransparency();

    if (!m_renderer->Initialize(m_hwnd)) {
        return false;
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
    // Extend frame into client area for per-pixel alpha compositing with Direct2D
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(m_hwnd, &margins);

    // Enable Windows 11 rounded corners on the DWM frame if supported
    DWM_WINDOW_CORNER_PREFERENCE cornerPref = DWMWCP_ROUND;
    DwmSetWindowAttribute(
        m_hwnd,
        DWMWA_WINDOW_CORNER_PREFERENCE,
        &cornerPref,
        sizeof(cornerPref)
    );
}

void DockWindow::UpdatePositionAndSize() {
    if (!m_hwnd || !m_renderer) {
        return;
    }

    UINT dpi = GetDpiForWindow(m_hwnd);
    float dpiScale = static_cast<float>(dpi) / 96.0f;

    int width = static_cast<int>(m_renderer->GetDesiredWidth(dpiScale));
    int height = static_cast<int>(m_renderer->GetDesiredHeight(dpiScale));

    HMONITOR monitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(MONITORINFO);
    GetMonitorInfoW(monitor, &mi);

    int workWidth = mi.rcWork.right - mi.rcWork.left;
    int x = mi.rcWork.left + (workWidth - width) / 2;
    int y = mi.rcWork.bottom - height - static_cast<int>(kBottomMargin * dpiScale);

    SetWindowPos(
        m_hwnd,
        HWND_TOPMOST,
        x, y, width, height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW
    );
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
        UINT width = LOWORD(lParam);
        UINT height = HIWORD(lParam);
        if (m_renderer) {
            m_renderer->Resize(width, height);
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

    case WM_MOUSEMOVE: {
        if (!m_trackingMouse) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(TRACKMOUSEEVENT);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = m_hwnd;
            TrackMouseEvent(&tme);
            m_trackingMouse = true;
        }

        if (m_renderer) {
            float x = static_cast<float>(GET_X_LPARAM(lParam));
            float y = static_cast<float>(GET_Y_LPARAM(lParam));
            int idx = m_renderer->HitTest(x, y);
            m_renderer->SetHoveredIndex(idx);
        }
        return 0;
    }

    case WM_MOUSELEAVE: {
        m_trackingMouse = false;
        if (m_renderer) {
            m_renderer->SetHoveredIndex(-1);
        }
        return 0;
    }

    case WM_KEYDOWN: {
        if (wParam == VK_ESCAPE) {
            PostQuitMessage(0);
            return 0;
        }
        break;
    }

    case WM_DESTROY: {
        PostQuitMessage(0);
        return 0;
    }
    }

    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

} // namespace NativeDock
