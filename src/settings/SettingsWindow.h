#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"

#include <functional>
#include <vector>

namespace NativeDock {

// Tabbed, DPI-aware settings dialog (General / Appearance / Effects / Dock Items).
// Every edit is applied to the dock *live*: toggles, sliders, selections and item changes
// are written to ConfigManager and handed to the apply callback at once, while the JSON
// file follows a moment later (debounced) so dragging a slider does not hammer the disk.
// Cancel restores the configuration as it was when the window was opened.
class SettingsWindow {
public:
    using ApplyCallback = std::function<void()>;

    SettingsWindow(HINSTANCE hInstance, ConfigManager& config, ApplyCallback onApply);
    ~SettingsWindow();

    void Show(HWND parent, int selectItemIndex = -1);   // opens or re-activates the window
    void Close();
    void ConfigReloaded();                               // configuration changed elsewhere (tray "Reload")
    bool PreTranslateMessage(LPMSG msg);                 // Tab/Enter/Escape navigation while the window is open
    bool IsVisible() const { return m_hwnd && IsWindow(m_hwnd) && IsWindowVisible(m_hwnd); }
    HWND GetHwnd() const { return m_hwnd; }

private:
    enum class Tab { General = 0, Appearance = 1, Effects = 2, Items = 3 };
    enum { TabCount = 4 };

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK TabStripProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                         UINT_PTR subclass, DWORD_PTR self);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    int  S(int dip) const { return MulDiv(dip, static_cast<int>(m_dpi), 96); }
    HWND Create(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle,
                int x, int y, int w, int h, int id, Tab tab = Tab::General);
    void CreateControls();
    void DestroyControls();
    void CreateFont();
    void ShowTab(Tab tab);

    void LoadFromConfig();
    bool SaveToConfig();                               // UI -> config + file + dock
    void ReadUiIntoConfig();                           // UI -> config only
    void ApplyLive();                                  // UI -> config + dock now, file a moment later
    void ScheduleLiveSave();
    void FlushLiveSave();                              // writes the file if a live change is pending
    void TakeSnapshot();                               // remember the config for Cancel
    void RevertToSnapshot();

    void RefreshMonitorList();
    void RefreshItemsList();
    int  Selected_itemIndex() const;
    void UpdateItemsButtons();

    void OnItemsCommand(int id);
    void EditItemDialog(size_t index);
    void AddApplicationDialog();
    void AddWindowsAppMenu();
    void AddSeparator();
    void ChangeIconDialog(int index);
    void DoBackup();
    void DoReset();

    HINSTANCE m_hInstance = nullptr;
    ConfigManager& m_config;
    ApplyCallback m_onApply;
    HWND m_hwnd = nullptr;
    HFONT m_font = nullptr;
    HFONT m_fontBold = nullptr;   // selected tab label
    UINT m_dpi = 96;
    Tab m_tab = Tab::General;

    std::vector<HWND> m_controls[TabCount];
    std::vector<HWND> m_commonControls;   // tab strip + bottom buttons: visible on every tab
    std::vector<DockItemConfig> m_items;

    // named controls (General)
    HWND m_chkStartup = nullptr, m_chkHideTaskbar = nullptr, m_chkTopmost = nullptr;
    HWND m_cmbMonitor = nullptr, m_cmbPosition = nullptr, m_cmbAlignment = nullptr;
    HWND m_trMargin = nullptr, m_lblMargin = nullptr;
    HWND m_chkAutoHide = nullptr, m_trHideDelay = nullptr, m_lblHideDelay = nullptr;
    // Appearance
    HWND m_cmbTheme = nullptr;
    HWND m_trIconSize = nullptr, m_lblIconSize = nullptr;
    HWND m_trSpacing = nullptr, m_lblSpacing = nullptr;
    HWND m_trRadius = nullptr, m_lblRadius = nullptr;
    HWND m_trOpacity = nullptr, m_lblOpacity = nullptr;
    HWND m_chkBlur = nullptr, m_chkIconShadows = nullptr;
    HWND m_cmbDockLengthMode = nullptr, m_trDockLength = nullptr, m_lblDockLength = nullptr;
    // Effects
    HWND m_chkMagnify = nullptr, m_trMaxMag = nullptr, m_lblMaxMag = nullptr;
    HWND m_trRange = nullptr, m_lblRange = nullptr;
    HWND m_chkBounce = nullptr, m_chkTooltips = nullptr;
    // Items
    HWND m_listItems = nullptr;
    HWND m_btnAddApp = nullptr, m_btnAddSys = nullptr, m_btnAddSep = nullptr;
    HWND m_btnEdit = nullptr, m_btnChangeIcon = nullptr, m_btnRemove = nullptr;
    HWND m_btnUp = nullptr, m_btnDown = nullptr;
    HWND m_chkRunningInd = nullptr, m_chkRunningApps = nullptr, m_chkGear = nullptr;
    // common
    HWND m_tabCtrl = nullptr, m_lblPath = nullptr;
    HWND m_btnBackup = nullptr, m_btnReset = nullptr, m_btnOk = nullptr, m_btnCancel = nullptr;
    HWND m_lblHint = nullptr;

    static constexpr UINT_PTR kTimerLiveSave = 1;      // debounce for the file write
    bool m_liveDirty = false;                          // a live change was applied since the snapshot
    bool m_savePending = false;                        // a debounced file write is scheduled
    DockSettings m_snapshotSettings;
    std::vector<DockItemConfig> m_snapshotItems;
    bool m_snapshotStartWithWindows = false;          // lives in the registry, not only in the JSON
};

} // namespace NativeDock
