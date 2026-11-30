#include "SettingsWindow.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <string>

namespace NativeDock {

namespace {
    constexpr wchar_t kSettingsClass[] = L"NativeDockSettingsClass";

    enum ControlId {
        IDC_CHK_STARTUP = 1001,
        IDC_CHK_HIDETASKBAR = 1018,
        IDC_CMB_POSITION = 1002,
        IDC_CMB_ALIGNMENT = 1003,
        IDC_CHK_AUTOHIDE = 1004,
        IDC_CHK_MAGNIFY = 1005,
        IDC_CHK_BOUNCE = 1006,
        IDC_CHK_TOOLTIPS = 1007,
        IDC_CHK_INDICATORS = 1008,
        IDC_CHK_DARKMODE = 1017,
        IDC_SLD_ICONSIZE = 1009,
        IDC_SLD_OPACITY = 1010,
        IDC_SLD_RADIUS = 1011,
        IDC_SLD_SPACING = 1012,
        IDC_SLD_DOCKLEN = 1019,
        IDC_SLD_MARGIN = 1020,
        IDC_BTN_BACKUP = 1013,
        IDC_BTN_RESET = 1014,
        IDC_BTN_APPLY = 1015,
        IDC_BTN_CLOSE = 1016
    };
}

SettingsWindow::SettingsWindow(HINSTANCE hInstance, ConfigManager& config, ApplyCallback onApply)
    : m_hInstance(hInstance)
    , m_config(config)
    , m_onApply(std::move(onApply)) {
}

SettingsWindow::~SettingsWindow() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
    }
    if (m_font) {
        DeleteObject(m_font);
    }
}

void SettingsWindow::Show(HWND parent) {
    if (m_hwnd && IsWindow(m_hwnd)) {
        ShowWindow(m_hwnd, SW_SHOW);
        SetForegroundWindow(m_hwnd);
        return;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = SettingsWindow::WindowProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(30, 30, 36));
    wc.lpszClassName = kSettingsClass;

    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kSettingsClass,
        L"NativeDock Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 480, 690,
        parent,
        nullptr,
        m_hInstance,
        this
    );

    if (m_hwnd) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(m_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
    }
}

LRESULT CALLBACK SettingsWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SettingsWindow::CreateControls() {
    m_font = CreateFontW(
        -14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"
    );

    auto addCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
        HWND hw = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), m_hInstance, nullptr);
        SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
        return hw;
    };

    int y = 16;
    // General
    addCtrl(L"STATIC", L"General", SS_LEFT, 20, y, 200, 20, 0); y += 24;
    addCtrl(L"BUTTON", L"Start NativeDock with Windows", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_STARTUP); y += 26;
    addCtrl(L"BUTTON", L"Hide Windows Taskbar", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_HIDETASKBAR); y += 30;

    // Behavior
    addCtrl(L"STATIC", L"Behavior & Position", SS_LEFT, 20, y, 200, 20, 0); y += 24;
    addCtrl(L"STATIC", L"Position:", SS_LEFT, 28, y + 3, 80, 20, 0);
    HWND cmbPos = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 120, y, 140, 120, IDC_CMB_POSITION);
    SendMessageW(cmbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Bottom"));
    SendMessageW(cmbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Left"));
    SendMessageW(cmbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Right"));
    y += 30;

    addCtrl(L"STATIC", L"Alignment:", SS_LEFT, 28, y + 3, 80, 20, 0);
    HWND cmbAlign = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 120, y, 140, 120, IDC_CMB_ALIGNMENT);
    SendMessageW(cmbAlign, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Left"));
    SendMessageW(cmbAlign, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Center"));
    SendMessageW(cmbAlign, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Right"));
    y += 30;

    addCtrl(L"BUTTON", L"Auto-hide Dock when idle", BS_AUTOCHECKBOX, 28, y, 240, 22, IDC_CHK_AUTOHIDE); y += 30;

    // Effects & Icons
    addCtrl(L"STATIC", L"Effects & Icons", SS_LEFT, 20, y, 200, 20, 0); y += 24;
    addCtrl(L"BUTTON", L"Enable macOS-style Magnification", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_MAGNIFY); y += 24;
    addCtrl(L"BUTTON", L"Enable Bounce Animation on Launch", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_BOUNCE); y += 24;
    addCtrl(L"BUTTON", L"Show Hover Tooltips", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_TOOLTIPS); y += 24;
    addCtrl(L"BUTTON", L"Show Running App Indicators", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_INDICATORS); y += 30;

    // Appearance
    addCtrl(L"STATIC", L"Appearance", SS_LEFT, 20, y, 200, 20, 0); y += 24;
    addCtrl(L"BUTTON", L"Dark Mode (macOS Frosted Dark)", BS_AUTOCHECKBOX, 28, y, 260, 22, IDC_CHK_DARKMODE); y += 26;

    auto addSlider = [&](const wchar_t* label, int id, int minVal, int maxVal) {
        addCtrl(L"STATIC", label, SS_LEFT, 28, y + 4, 130, 20, 0);
        HWND sld = addCtrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS, 165, y, 220, 26, id);
        SendMessageW(sld, TBM_SETRANGE, TRUE, MAKELPARAM(minVal, maxVal));
        y += 30;
    };

    addSlider(L"Icon Size (24-96):", IDC_SLD_ICONSIZE, 24, 96);
    addSlider(L"Opacity (10-100%):", IDC_SLD_OPACITY, 10, 100);
    addSlider(L"Corner Radius (0-32):", IDC_SLD_RADIUS, 0, 32);
    addSlider(L"Icon Spacing (4-32):", IDC_SLD_SPACING, 4, 32);
    addSlider(L"Dock Length (120-1200):", IDC_SLD_DOCKLEN, 120, 1200);
    addSlider(L"Edge Margin (0-100):", IDC_SLD_MARGIN, 0, 100);
    y += 8;

    // Advanced & Actions
    addCtrl(L"BUTTON", L"Backup Config", 0, 20, y, 105, 28, IDC_BTN_BACKUP);
    addCtrl(L"BUTTON", L"Reset Defaults", 0, 132, y, 105, 28, IDC_BTN_RESET);
    addCtrl(L"BUTTON", L"Apply", BS_DEFPUSHBUTTON, 260, y, 80, 28, IDC_BTN_APPLY);
    addCtrl(L"BUTTON", L"Close", 0, 348, y, 80, 28, IDC_BTN_CLOSE);
}

void SettingsWindow::LoadFromConfig() {
    const auto& s = m_config.GetSettings();
    CheckDlgButton(m_hwnd, IDC_CHK_STARTUP, s.startWithWindows ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_HIDETASKBAR, s.hideTaskbar ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(m_hwnd, IDC_CMB_POSITION, CB_SETCURSEL, static_cast<WPARAM>(s.position), 0);
    SendDlgItemMessageW(m_hwnd, IDC_CMB_ALIGNMENT, CB_SETCURSEL, static_cast<WPARAM>(s.alignment), 0);
    CheckDlgButton(m_hwnd, IDC_CHK_AUTOHIDE, s.autoHide ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_MAGNIFY, s.enableMagnification ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_BOUNCE, s.enableBounce ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_TOOLTIPS, s.enableTooltips ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_INDICATORS, s.showRunningIndicators ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(m_hwnd, IDC_CHK_DARKMODE, s.darkMode ? BST_CHECKED : BST_UNCHECKED);

    SendDlgItemMessageW(m_hwnd, IDC_SLD_ICONSIZE, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.iconSize));
    SendDlgItemMessageW(m_hwnd, IDC_SLD_OPACITY, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.backgroundOpacity * 100.0f));
    SendDlgItemMessageW(m_hwnd, IDC_SLD_RADIUS, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.cornerRadius));
    SendDlgItemMessageW(m_hwnd, IDC_SLD_SPACING, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.iconSpacing));
    SendDlgItemMessageW(m_hwnd, IDC_SLD_DOCKLEN, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.minDockLength));
    SendDlgItemMessageW(m_hwnd, IDC_SLD_MARGIN, TBM_SETPOS, TRUE, static_cast<LPARAM>(s.edgeMargin));
}

void SettingsWindow::SaveToConfig() {
    auto& s = m_config.GetSettings();
    s.startWithWindows = (IsDlgButtonChecked(m_hwnd, IDC_CHK_STARTUP) == BST_CHECKED);
    s.hideTaskbar = (IsDlgButtonChecked(m_hwnd, IDC_CHK_HIDETASKBAR) == BST_CHECKED);
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (taskbar) {
        ShowWindow(taskbar, s.hideTaskbar ? SW_HIDE : SW_SHOW);
    }
    s.position = static_cast<DockPosition>(SendDlgItemMessageW(m_hwnd, IDC_CMB_POSITION, CB_GETCURSEL, 0, 0));
    s.alignment = static_cast<DockAlignment>(SendDlgItemMessageW(m_hwnd, IDC_CMB_ALIGNMENT, CB_GETCURSEL, 0, 0));
    s.autoHide = (IsDlgButtonChecked(m_hwnd, IDC_CHK_AUTOHIDE) == BST_CHECKED);
    s.enableMagnification = (IsDlgButtonChecked(m_hwnd, IDC_CHK_MAGNIFY) == BST_CHECKED);
    s.enableBounce = (IsDlgButtonChecked(m_hwnd, IDC_CHK_BOUNCE) == BST_CHECKED);
    s.enableTooltips = (IsDlgButtonChecked(m_hwnd, IDC_CHK_TOOLTIPS) == BST_CHECKED);
    s.showRunningIndicators = (IsDlgButtonChecked(m_hwnd, IDC_CHK_INDICATORS) == BST_CHECKED);
    s.darkMode = (IsDlgButtonChecked(m_hwnd, IDC_CHK_DARKMODE) == BST_CHECKED);

    s.iconSize = static_cast<float>(SendDlgItemMessageW(m_hwnd, IDC_SLD_ICONSIZE, TBM_GETPOS, 0, 0));
    s.backgroundOpacity = static_cast<float>(SendDlgItemMessageW(m_hwnd, IDC_SLD_OPACITY, TBM_GETPOS, 0, 0)) / 100.0f;
    s.cornerRadius = static_cast<float>(SendDlgItemMessageW(m_hwnd, IDC_SLD_RADIUS, TBM_GETPOS, 0, 0));
    s.iconSpacing = static_cast<float>(SendDlgItemMessageW(m_hwnd, IDC_SLD_SPACING, TBM_GETPOS, 0, 0));
    s.minDockLength = static_cast<float>(SendDlgItemMessageW(m_hwnd, IDC_SLD_DOCKLEN, TBM_GETPOS, 0, 0));
    s.edgeMargin = static_cast<int>(SendDlgItemMessageW(m_hwnd, IDC_SLD_MARGIN, TBM_GETPOS, 0, 0));

    SetStartupWithWindows(s.startWithWindows);
    m_config.Save();

    if (m_onApply) {
        m_onApply();
    }
}

void SettingsWindow::SetStartupWithWindows(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        if (enable) {
            wchar_t exePath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            RegSetValueExW(hKey, L"NativeDock", 0, REG_SZ, reinterpret_cast<const BYTE*>(exePath), static_cast<DWORD>((wcslen(exePath) + 1) * sizeof(wchar_t)));
        } else {
            RegDeleteValueW(hKey, L"NativeDock");
        }
        RegCloseKey(hKey);
    }
}

LRESULT SettingsWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateControls();
        LoadFromConfig();
        return 0;

    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(235, 235, 240));
        SetBkColor(hdc, RGB(30, 30, 36));
        static HBRUSH darkBrush = CreateSolidBrush(RGB(30, 30, 36));
        return reinterpret_cast<LRESULT>(darkBrush);
    }

    case WM_HSCROLL:
        SaveToConfig();
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        switch (id) {
        case IDC_BTN_APPLY:
            SaveToConfig();
            return 0;
        case IDC_BTN_CLOSE:
            DestroyWindow(m_hwnd);
            return 0;
        case IDC_BTN_BACKUP:
            m_config.Backup();
            MessageBoxW(m_hwnd, L"Configuration backup created.", L"NativeDock", MB_OK | MB_ICONINFORMATION);
            return 0;
        case IDC_BTN_RESET:
            m_config.ResetToDefaults();
            m_config.Save();
            LoadFromConfig();
            if (m_onApply) m_onApply();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(m_hwnd);
        return 0;

    case WM_DESTROY:
        m_hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

} // namespace NativeDock
