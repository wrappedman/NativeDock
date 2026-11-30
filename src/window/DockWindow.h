#pragma once

#include <windows.h>
#include <memory>

namespace NativeDock {

class DockRenderer;

class DockWindow {
public:
    explicit DockWindow(HINSTANCE hInstance);
    ~DockWindow();

    DockWindow(const DockWindow&) = delete;
    DockWindow& operator=(const DockWindow&) = delete;

    bool Create();
    void Show();
    HWND GetHwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void UpdatePositionAndSize();
    void EnableDwmTransparency();

    HINSTANCE m_hInstance = nullptr;
    HWND m_hwnd = nullptr;
    bool m_trackingMouse = false;
    std::unique_ptr<DockRenderer> m_renderer;
};

} // namespace NativeDock
