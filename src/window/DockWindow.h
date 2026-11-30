#pragma once

#include "../config/ConfigManager.h"
#include "../icons/IconManager.h"
#include "../animation/AnimationEngine.h"
#include "../process/ProcessMonitor.h"
#include "../tray/TrayManager.h"
#include "../settings/SettingsWindow.h"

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
    void StartAnimationTimer();
    void StopAnimationTimer();
    void ApplySettings();
    void AddApplicationDialog();
    void ShowItemContextMenu(int index, POINT screenPt);

    HINSTANCE m_hInstance = nullptr;
    HWND m_hwnd = nullptr;
    bool m_trackingMouse = false;
    bool m_animTimerActive = false;
    bool m_isHidden = false;
    DWORD m_lastTick = 0;
    int m_contextIndex = -1;

    ConfigManager m_config;
    IconManager m_iconMgr;
    AnimationEngine m_anim;
    ProcessMonitor m_procMon;
    TrayManager m_tray;
    std::unique_ptr<DockRenderer> m_renderer;
    std::unique_ptr<SettingsWindow> m_settingsWindow;
};

} // namespace NativeDock
