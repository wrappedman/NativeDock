#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"
#include "../icons/IconManager.h"
#include "../animation/AnimationEngine.h"
#include "../process/ProcessMonitor.h"
#include "../renderer/DockModel.h"
#include "../renderer/DockRenderer.h"
#include "../tray/TrayManager.h"

#include <memory>
#include <string>
#include <vector>

namespace NativeDock {

class SettingsWindow;
class DockDropTarget;

// The dock window: owns the renderer/model/animation state and implements the
// macOS-like interaction model (magnification, drag to reorder, drag away to remove,
// running apps, auto-hide, context menus, OLE drop target).
class DockWindow {
public:
    DockWindow(HINSTANCE hInstance, ConfigManager& config);
    ~DockWindow();

    bool Create();
    void Show();
    HWND GetHwnd() const { return m_hwnd; }
    // --safe: opaque window, no blur, no click-through, no auto-hide (isolates compositing issues).
    void SetSafeMode(bool on) { m_safeMode = on; }
    // --render=<mode>: force a swap chain path (auto|hwnd|discard|dcomp|opaque).
    void SetPreferredSwapChain(DockRenderer::SwapChainMode mode) { m_renderMode = mode; }
    // Why Create() failed (shown by ApplicationCore next to the log path).
    const std::wstring& StartupError() const { return m_startupError; }
    bool PreTranslateMessage(const MSG& msg);
    void Shutdown();

    // OLE drop target hooks (invoked by DockDropTarget)
    void OnOleDragEnter(POINT screenPt);
    bool OnOleDragOver(POINT screenPt);
    void OnOleDragLeave();
    void OnOleDrop(POINT screenPt, const std::vector<std::wstring>& files, bool overApp);

private:
    struct DragState {
        bool possible = false;
        bool active = false;
        bool outside = false;
        int entry = -1;
        int itemIndex = -1;
        int appIndex = -1;
        int insertEntry = -1;
        POINT press{};
    };

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void RegisterDropTarget();
    void UpdatePositionAndSize();
    UINT CurrentDpi() const;
    void RebuildModel();
    void ApplySettings();
    bool IsDarkTheme() const;
    void UpdateTaskbarVisibility();
    void UpdateProcessTimer();
    void RestoreTaskbarIfNeeded();
    // Frosted glass: lets DWM blur what is behind the pill (accent blur-behind masked to the
    // pill region). Re-applied whenever the pill geometry or the hidden state changes.
    void UpdateDwmBlur();

    void StartAnimTimer();
    void StopAnimTimer();
    void Tick();

    void TrackMouse();
    void UpdateHover(float xPx, float yPx);
    // Click-through: everything outside the pill is transparent to the mouse so the
    // windows behind the dock stay usable (HTTRANSPARENT + WS_EX_TRANSPARENT toggling).
    bool IsInteractivePoint(POINT clientPt);
    void SetInputTransparent(bool transparent);
    void UpdateInputTransparency();
    void ActivateEntry(int entry);
    void ActivateApp(int appIndex);
    void LaunchEntry(int entry, const std::vector<std::wstring>* files, bool forceNewInstance);
    std::wstring EntryDisplayName(int entry) const;

    void ShowEntryMenu(int entry, POINT screenPt);
    void ShowTrayMenu();
    void AppendAddMenus(HMENU menu);
    void OnCommand(UINT id);
    void AddApplicationDialog();
    void AddSeparator();
    void RemoveItem(int itemIndex);
    void MoveItem(int itemIndex, int delta);
    void ChangeIconDialog(int itemIndex);
    bool AddFiles(const std::vector<std::wstring>& paths, int insertItemIndex);
    bool AddSystemApp(size_t index);
    void PinRunningApp(int appIndex, int insertEntry);
    void OpenSettings(int selectItemIndex = -1);

    bool IsDraggable(int entry) const;
    void BeginDrag(float xPx, float yPx);
    void UpdateDrag(float xPx, float yPx);
    void EndDrag(bool cancelled);

    void SetHidden(bool hidden);
    void ScheduleHide();
    void CancelHide();
    void CheckRevealZone();

    HINSTANCE m_hInstance = nullptr;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    bool m_visible = false;
    bool m_trackingMouse = false;
    bool m_animTimerActive = false;
    bool m_clockTimerActive = false;   // keeps the clock & date entry fresh while the dock idles
    void UpdateClockTimer();
    bool m_menuOpen = false;
    bool m_oleDragging = false;
    bool m_manuallyHidden = false;
    DWORD m_hideDelayOverrideMs = 0;   // one-shot delay for ScheduleHide (grace period after start)
    bool m_taskbarHiddenByUs = false;
    bool m_safeMode = false;         // --safe (see SetSafeMode)
    DockRenderer::SwapChainMode m_renderMode = DockRenderer::SwapChainMode::Auto;   // --render
    std::wstring m_startupError;     // failure text of the last Create() attempt
    bool m_layered = false;          // WS_EX_LAYERED + UpdateLayeredWindow (driver cannot do alpha swap chains)
    bool m_composed = true;          // DWM composition enabled (per-pixel alpha available)
    bool m_blurApplied = false;      // accent blur currently switched on for the window
    bool m_accentAvailable = true;   // user32!SetWindowCompositionAttribute found
    RECT m_blurRect{};               // pill region (client px) last handed to DwmEnableBlurBehindWindow
    bool m_hasBlurRect = false;
    bool m_inputTransparent = false;
    bool m_cursorNear = true;
    int m_hoveredEntry = -1;
    int m_contextEntry = -1;
    int m_dropInsertEntry = -1;
    int m_dropOverApp = -1;
    DWORD m_lastTick = 0;
    UINT m_taskbarCreatedMsg = 0;
    RECT m_lastRect{};
    bool m_hasLastRect = false;
    DragState m_drag;
    std::vector<HWND> m_menuWindows;
    IDropTarget* m_dropTarget = nullptr;

    ConfigManager& m_config;
    IconManager m_iconMgr;
    AnimationEngine m_anim;
    ProcessMonitor m_procMon;
    DockModel m_model;
    TrayManager m_tray;
    std::unique_ptr<DockRenderer> m_renderer;
    std::unique_ptr<SettingsWindow> m_settingsWindow;
};

} // namespace NativeDock
