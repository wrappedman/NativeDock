#include "common/WinCompat.h"
#include "settings/SettingsWindow.h"
#include "settings/SystemApps.h"
#include "display/DisplayManager.h"
#include "shortcut/ShortcutManager.h"
#include "util/Logger.h"
#include "util/Platform.h"
#include "util/StringUtils.h"

#include <commctrl.h>
#include <dwmapi.h>
#include "common/SdkFallbacks.h"
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <utility>

namespace NativeDock {

namespace {
    constexpr wchar_t kSettingsClass[] = L"NativeDockSettingsClass";
    constexpr wchar_t kEditItemClass[] = L"NativeDockEditItemClass";

    // Client size of the settings window, in DIPs.
    constexpr int kClientW = 620;
    constexpr int kClientH = 516;
    constexpr int kTabX = 10, kTabY = 10, kTabW = 600, kTabH = 415;
    constexpr int kTabStripH = 28;                        // height of the tab headers themselves
    constexpr int kPageX = kTabX + 8, kPageY = kTabY + 30;    // origin of controls inside the tab

    enum ControlId {
        IDC_CHK_STARTUP = 1001, IDC_CHK_HIDETASKBAR, IDC_CHK_TOPMOST, IDC_CMB_MONITOR,
        IDC_CMB_POSITION, IDC_CMB_ALIGNMENT, IDC_TR_MARGIN, IDC_CHK_AUTOHIDE, IDC_TR_HIDEDELAY,
        IDC_CMB_THEME, IDC_TR_ICONSIZE, IDC_TR_SPACING, IDC_TR_RADIUS, IDC_TR_OPACITY,
        IDC_CHK_BLUR, IDC_CHK_ICONSHADOWS, IDC_CHK_MAGNIFY, IDC_TR_MAXMAG, IDC_TR_RANGE,
        IDC_CHK_BOUNCE, IDC_CHK_TOOLTIPS, IDC_LIST_ITEMS, IDC_BTN_ADDAPP, IDC_BTN_ADDSYS,
        IDC_BTN_ADDSEP, IDC_BTN_EDIT, IDC_BTN_CHANGEICON, IDC_BTN_REMOVE, IDC_BTN_UP, IDC_BTN_DOWN,
        IDC_CHK_RUNNINGIND, IDC_CHK_RUNNINGAPPS, IDC_CHK_GEAR, IDC_TAB, IDC_BTN_BACKUP,
        IDC_BTN_RESET, IDC_BTN_OK, IDC_BTN_CANCEL, IDC_BTN_APPLY, IDC_LBL_PATH,
        IDC_CMB_DOCK_LENGTH_MODE, IDC_TR_DOCK_LENGTH,
        IDC_SYSAPP_FIRST = 5000
    };

    constexpr int IDC_E_NAME = 2001, IDC_E_TARGET = 2002, IDC_E_ARGS = 2003, IDC_E_DIR = 2004,
                  IDC_E_ICON = 2005, IDC_E_ICONIDX = 2006, IDC_E_BROWSE_TARGET = 2007,
                  IDC_E_BROWSE_ICON = 2008, IDC_E_OK = 2009, IDC_E_CANCEL = 2010, IDC_E_TYPE = 2011,
                  IDC_E_HINT = 2012;

    void SetWndText(HWND h, const std::wstring& s) { SetWindowTextW(h, s.c_str()); }
    // -----------------------------------------------------------------------
    // Dark theme
    // -----------------------------------------------------------------------
    constexpr COLORREF kBgWindow   = RGB(32, 32, 36);      // window background
    constexpr COLORREF kBgPanel    = RGB(40, 40, 46);      // page area / cards
    constexpr COLORREF kBgHover    = RGB(58, 58, 66);      // control hover
    constexpr COLORREF kBgActive   = RGB(72, 72, 82);      // control pressed
    constexpr COLORREF kBgDropdown = RGB(44, 44, 52);      // combo dropdowns
    constexpr COLORREF kBgInput    = RGB(36, 36, 42);      // text fields
    constexpr COLORREF kBgAccent   = RGB(0, 120, 215);     // accent (tab underline)
    constexpr COLORREF kBgAccentHi = RGB(20, 140, 235);
    constexpr COLORREF kTextMain   = RGB(240, 240, 243);
    constexpr COLORREF kTextDim    = RGB(160, 160, 168);
    constexpr COLORREF kBorder     = RGB(64, 64, 72);
    constexpr COLORREF kBorderHi   = RGB(96, 96, 108);
    constexpr COLORREF kTrack      = RGB(74, 74, 84);      // slider trough (visible on the page card)
    constexpr COLORREF kTrackFill  = RGB(0, 120, 215);     // slider fill, left of the thumb

    HBRUSH g_brWindow = nullptr, g_brPanel = nullptr, g_brHover = nullptr, g_brActive = nullptr,
           g_brDropdown = nullptr, g_brInput = nullptr, g_brAccent = nullptr, g_brBorder = nullptr;
    HFONT  g_fontBold = nullptr;

    void Theme_Create() {
        if (g_brWindow) return;                     // already created
        g_brWindow   = CreateSolidBrush(kBgWindow);
        g_brPanel    = CreateSolidBrush(kBgPanel);
        g_brHover    = CreateSolidBrush(kBgHover);
        g_brActive   = CreateSolidBrush(kBgActive);
        g_brDropdown = CreateSolidBrush(kBgDropdown);
        g_brInput    = CreateSolidBrush(kBgInput);
        g_brAccent   = CreateSolidBrush(kBgAccent);
        g_brBorder   = CreateSolidBrush(kBorder);
    }

    // uxtheme exports the dark-mode helpers only by ordinal, so resolve them dynamically and
    // treat every one of them as optional (Windows 10 1809+ / Windows 11).
    using FnSetWindowTheme = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
    using FnAllowDarkModeForWindow = bool(WINAPI*)(HWND, bool);
    using FnSetPreferredAppMode = int(WINAPI*)(int);

    struct DarkModeApi {
        FnSetWindowTheme          SetWindowTheme = nullptr;
        FnAllowDarkModeForWindow  AllowDarkModeForWindow = nullptr;
        FnSetPreferredAppMode     SetPreferredAppMode = nullptr;
        bool probed = false;
    };
    DarkModeApi g_dark;

    void DarkMode_Probe() {
        if (g_dark.probed) return;
        g_dark.probed = true;
        HMODULE ux = LoadLibraryW(L"uxtheme.dll");
        if (!ux) return;
        g_dark.SetWindowTheme = reinterpret_cast<FnSetWindowTheme>(
            reinterpret_cast<void*>(GetProcAddress(ux, "SetWindowTheme")));
        g_dark.AllowDarkModeForWindow = reinterpret_cast<FnAllowDarkModeForWindow>(
            reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(133))));
        g_dark.SetPreferredAppMode = reinterpret_cast<FnSetPreferredAppMode>(
            reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
        // Keep the module loaded for the lifetime of the process: the controls keep using it.
    }

    // Applies the Windows 11 dark visual style to one control. `theme` selects the class part.
    void DarkMode_Apply(HWND control, const wchar_t* theme = L"DarkMode_Explorer") {
        if (!control) return;
        DarkMode_Probe();
        if (g_dark.AllowDarkModeForWindow) g_dark.AllowDarkModeForWindow(control, true);
        if (g_dark.SetWindowTheme && theme) g_dark.SetWindowTheme(control, theme, nullptr);
    }

    // Title bar + menu dark mode for the top-level window.
    void DarkMode_Window(HWND window) {
        if (!window) return;
        if (g_dark.AllowDarkModeForWindow) g_dark.AllowDarkModeForWindow(window, true);
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        const int corner = 2;                                    // DWMWCP_ROUND (Windows 11)
        DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    }

    // -----------------------------------------------------------------------
    // Owner-drawn dark controls (buttons, checkboxes, sliders)
    // -----------------------------------------------------------------------
    std::vector<HWND>& CheckControls() { static std::vector<HWND> v; return v; }   // owner-drawn checkboxes
    std::vector<HWND>& HotControls()  { static std::vector<HWND> v; return v; }    // pointer is over them
    bool IsHotControl(HWND h) {
        auto& v = HotControls();
        return std::find(v.begin(), v.end(), h) != v.end();
    }
    void SetHotControl(HWND h, bool hot) {
        auto& v = HotControls();
        const bool now = IsHotControl(h);
        if (hot == now) return;
        if (hot) v.push_back(h);
        else v.erase(std::remove(v.begin(), v.end(), h), v.end());
    }
    bool IsCheckControl(HWND h) {
        auto& v = CheckControls();
        return std::find(v.begin(), v.end(), h) != v.end();
    }

    void FillRounded(HDC dc, const RECT& r, int radius, COLORREF color) {
        HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
        HBRUSH br = CreateSolidBrush(color);
        const int saved = SaveDC(dc);
        if (rgn) SelectClipRgn(dc, rgn);
        FillRect(dc, &r, br);
        RestoreDC(dc, saved);
        if (br) DeleteObject(br);
        if (rgn) DeleteObject(rgn);
    }
    void FrameRounded(HDC dc, const RECT& r, int radius, COLORREF color) {
        HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
        HBRUSH br = CreateSolidBrush(color);
        if (rgn) FrameRgn(dc, rgn, br, 1, 1);
        if (br) DeleteObject(br);
        if (rgn) DeleteObject(rgn);
    }

    // Hover tracking for owner-drawn controls: the system does not report ODS_HOTLIGHT for
    // them, so a subclass flags the window while the pointer is over it and repaints.
    LRESULT CALLBACK HoverProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR sub, DWORD_PTR) {
        switch (msg) {
        case WM_MOUSEMOVE:
            if (!IsHotControl(hwnd)) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                SetHotControl(hwnd, true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            if (IsHotControl(hwnd)) {
                SetHotControl(hwnd, false);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        case WM_NCDESTROY:
            SetHotControl(hwnd, false);
            RemovePropW(hwnd, L"NativeDock.Checked");
            CheckControls().erase(std::remove(CheckControls().begin(), CheckControls().end(), hwnd), CheckControls().end());
            RemoveWindowSubclass(hwnd, HoverProc, sub);
            break;
        default:
            break;
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    // Combo boxes: after the control has drawn itself, the whole field is painted over - dark
    // background, the current value, the drop-down button with a chevron and a thin border.
    // Clicking anywhere still opens the list: only the pixels change.
    LRESULT CALLBACK ComboProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR sub, DWORD_PTR) {
        if (msg == WM_PAINT) {
            const LRESULT res = DefSubclassProc(hwnd, msg, wParam, lParam);
            HDC dc = GetDC(hwnd);
            if (dc) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const UINT dpi = GetDpiForWindow(hwnd) ? GetDpiForWindow(hwnd) : 96;
                auto px = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
                const int btnW = std::max(px(20), GetSystemMetrics(SM_CXVSCROLL));
                // the field
                FillRounded(dc, rc, px(5), kBgPanel);
                const int sel = static_cast<int>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0));
                std::wstring text;
                if (sel >= 0) {
                    const int len = static_cast<int>(SendMessageW(hwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0));
                    if (len > 0) {
                        text.resize(static_cast<size_t>(len) + 1, L'\0');
                        SendMessageW(hwnd, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(text.data()));
                        text.resize(static_cast<size_t>(len));
                    }
                }
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, kTextMain);
                const HFONT font = reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
                const HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT)));
                RECT tr{ rc.left + px(10), rc.top, rc.right - btnW - px(4), rc.bottom };
                DrawTextW(dc, text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                SelectObject(dc, oldFont);
                // the drop-down button
                RECT btn{ rc.right - btnW, rc.top + px(1), rc.right - px(1), rc.bottom - px(1) };
                FillRounded(dc, btn, px(5), kBgHover);
                HBRUSH line = CreateSolidBrush(kBorder);
                RECT sep{ btn.left, btn.top + px(5), btn.left + 1, btn.bottom - px(5) };
                FillRect(dc, &sep, line);
                DeleteObject(line);
                const int cx = (btn.left + btn.right) / 2;
                const int cy = (btn.top + btn.bottom) / 2;
                const int a = px(3), b = px(2);
                HPEN pen = CreatePen(PS_SOLID, std::max(1, px(1)), kTextDim);
                const HGDIOBJ oldPen = SelectObject(dc, pen);
                MoveToEx(dc, cx - a, cy - b, nullptr);
                LineTo(dc, cx, cy + b);
                LineTo(dc, cx + a, cy - b);
                SelectObject(dc, oldPen);
                DeleteObject(pen);
                FrameRounded(dc, rc, px(5), kBorder);
                ReleaseDC(hwnd, dc);
            }
            return res;
        }
        if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, ComboProc, sub);
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    // Turns a standard BUTTON into an owner-drawn one and starts hover tracking.
    void MakeOwnerDrawn(HWND control, bool checkbox) {
        if (!control) return;
        // BM_SETSTYLE is the documented way to change a button's type; the WS_* bits of the
        // window style (tab stop, visibility) are not part of it and stay untouched.
        const LONG_PTR bs = GetWindowLongPtrW(control, GWL_STYLE) & 0xFFFFL;
        if ((bs & 0x0F) != BS_OWNERDRAW)
            SendMessageW(control, BM_SETSTYLE, static_cast<WPARAM>((bs & ~0x0FL) | BS_OWNERDRAW), TRUE);
        if (checkbox) CheckControls().push_back(control);
        SetWindowSubclass(control, HoverProc, 2, 0);
    }

    // The modern look: rounded, flat, accent for the primary action.
    void DrawModernControl(const DRAWITEMSTRUCT& dis, bool accent) {
        const HWND h = dis.hwndItem;
        const UINT dpi = GetDpiForWindow(h) ? GetDpiForWindow(h) : 96;
        auto px = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
        HDC dc = dis.hDC;
        RECT r = dis.rcItem;
        const bool disabled = (dis.itemState & ODS_DISABLED) != 0;
        const bool pressed  = (dis.itemState & ODS_SELECTED) != 0;
        const bool checked  = GetPropW(h, L"NativeDock.Checked") != nullptr;
        const bool hot      = IsHotControl(h);
        wchar_t text[128] = { 0 };
        GetWindowTextW(h, text, static_cast<int>(std::size(text)));

        SetBkMode(dc, TRANSPARENT);
        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
        const HFONT oldFont = static_cast<HFONT>(SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT)));

        if (IsCheckControl(h)) {
            // The row is always painted here: an owner-drawn button is erased with the brush
            // from WM_CTLCOLORBTN, and the default there is the light dialog face colour.
            FillRect(dc, &r, (hot && !disabled) ? g_brHover : g_brPanel);
            const int box = px(18);
            RECT b{ r.left + px(4), r.top + (r.bottom - r.top - box) / 2, 0, 0 };
            b.right = b.left + box;
            b.bottom = b.top + box;
            if (checked) {
                FillRounded(dc, b, px(5), disabled ? kBgActive : kBgAccent);
            } else {
                FillRounded(dc, b, px(5), kBgInput);
                FrameRounded(dc, b, px(5), hot ? kBorderHi : kBorder);
            }
            if (checked) {                                   // white tick
                HPEN pen = CreatePen(PS_SOLID, std::max(1, px(2)), RGB(255, 255, 255));
                const HGDIOBJ oldPen = SelectObject(dc, pen);
                MoveToEx(dc, b.left + box * 26 / 100, b.top + box * 53 / 100, nullptr);
                LineTo(dc, b.left + box * 44 / 100, b.top + box * 71 / 100);
                LineTo(dc, b.left + box * 76 / 100, b.top + box * 31 / 100);
                SelectObject(dc, oldPen);
                DeleteObject(pen);
            }
            RECT tr{ b.right + px(9), r.top, r.right - px(4), r.bottom };
            SetTextColor(dc, disabled ? kTextDim : kTextMain);
            DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        } else {
            COLORREF bg = accent ? (pressed || hot ? kBgAccentHi : kBgAccent)
                                 : (pressed ? kBgActive : (hot ? kBgHover : kBgPanel));
            if (disabled) bg = kBgPanel;
            FillRounded(dc, r, px(6), bg);
            if (!accent) FrameRounded(dc, r, px(6), hot ? kBorderHi : kBorder);
            SetTextColor(dc, disabled ? kTextDim : (accent ? RGB(255, 255, 255) : kTextMain));
            RECT tr = r;
            tr.left += px(8);
            tr.right -= px(8);
            DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (dis.itemState & ODS_FOCUS) FrameRounded(dc, r, px(6), kBorderHi);   // keyboard focus
        }
        SelectObject(dc, oldFont);
    }

    // Sliders: dark rounded trough, accent fill up to the thumb, light round thumb.
    // (TBCD_CHANNEL = 1, TBCD_THUMB = 2; the numbers are used because some MinGW headers
    // do not name them.)
    void PaintTrackbarPart(HWND tr, NMCUSTOMDRAW* cd) {
        const UINT dpi = GetDpiForWindow(tr) ? GetDpiForWindow(tr) : 96;
        auto px = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
        HDC dc = cd->hdc;
        const bool disabled = (IsWindowEnabled(tr) == FALSE);
        RECT thumb{};
        SendMessageW(tr, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        if (cd->dwItemSpec == 1) {
            RECT r = cd->rc;
            const int h = px(6);
            const int mid = r.top + (r.bottom - r.top) / 2;
            RECT track{ r.left, mid - h / 2, r.right, mid + h / 2 };
            FillRounded(dc, track, h, kTrack);
            RECT fill{ track.left, track.top, (thumb.left + thumb.right) / 2, track.bottom };
            if (fill.right > fill.left) FillRounded(dc, fill, h, disabled ? kBgActive : kTrackFill);
        } else if (cd->dwItemSpec == 2) {
            HBRUSH br = CreateSolidBrush(disabled ? kBorderHi : RGB(246, 246, 249));
            HPEN pen = CreatePen(PS_SOLID, 1, kBorder);
            const HGDIOBJ oldBrush = SelectObject(dc, br);
            const HGDIOBJ oldPen = SelectObject(dc, pen);
            Ellipse(dc, thumb.left, thumb.top, thumb.right, thumb.bottom);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(br);
            DeleteObject(pen);
        }
    }

    void DarkMode_EnableApp() {
        DarkMode_Probe();
        if (g_dark.SetPreferredAppMode) g_dark.SetPreferredAppMode(2);   // ForceDark
    }

    // Flat, modern tab strip, painted completely by us (the classic control draws nothing):
    // dark background, the selected tab in the page colour with an accent underline, hover
    // highlight on the others. The page "card" below is painted by the settings window.
    void PaintTabStrip(HWND tabCtrl, HDC dc, HFONT normal, HFONT bold) {
        RECT rc{};
        GetClientRect(tabCtrl, &rc);
        FillRect(dc, &rc, g_brWindow);
        const UINT dpi = GetDpiForWindow(tabCtrl) ? GetDpiForWindow(tabCtrl) : 96;
        auto px = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(tabCtrl, &cursor);
        const int selected = TabCtrl_GetCurSel(tabCtrl);
        const int count = TabCtrl_GetItemCount(tabCtrl);
        SetBkMode(dc, TRANSPARENT);
        for (int i = 0; i < count; ++i) {
            wchar_t text[64] = { 0 };
            TCITEMW ti{};
            ti.mask = TCIF_TEXT;
            ti.pszText = text;
            ti.cchTextMax = static_cast<int>(std::size(text));
            RECT r{};
            if (!TabCtrl_GetItemRect(tabCtrl, i, &r) || !TabCtrl_GetItem(tabCtrl, i, &ti)) continue;
            const bool sel = (i == selected);
            const bool hot = !sel && PtInRect(&r, cursor);
            if (sel) {
                RECT b = r;
                b.bottom = rc.bottom;                        // merges into the page card below
                FillRect(dc, &b, g_brPanel);
            } else if (hot) {
                FillRect(dc, &r, g_brHover);
            }
            if (sel) {                                       // accent underline
                RECT u = r;
                u.top = r.bottom - px(3);
                FillRect(dc, &u, g_brAccent);
            }
            const HFONT old = static_cast<HFONT>(SelectObject(dc, sel ? bold : normal));
            SetTextColor(dc, sel ? kTextMain : kTextDim);
            RECT tr = r;
            tr.left += px(10);
            tr.right -= px(10);
            DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(dc, old);
        }
    }

    std::wstring GetWndText(HWND h) {
        const int n = GetWindowTextLengthW(h);
        std::wstring s(static_cast<size_t>(n) + 1, L'\0');
        const int got = GetWindowTextW(h, s.data(), n + 1);
        s.resize(static_cast<size_t>(std::max(0, got)));
        return s;
    }
    bool IsChecked(HWND h) {
        return IsCheckControl(h) ? GetPropW(h, L"NativeDock.Checked") != nullptr
                                 : SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    // Fingerprint of the dock item list, used to notice whether an operation on the
    // "Dock Items" tab really changed something (its dialogs can simply be cancelled).
    std::wstring ItemsSignature(const std::vector<DockItemConfig>& items) {
        std::wstring sig;
        for (const DockItemConfig& it : items) {
            sig += it.name;           sig += L'\x1';
            sig += it.targetPath;     sig += L'\x1';
            sig += it.arguments;      sig += L'\x1';
            sig += it.workingDir;     sig += L'\x1';
            sig += it.customIconPath; sig += L'\x1';
            sig += std::to_wstring(it.iconIndex); sig += L'\x1';
            sig += it.isSeparator ? L'S' : L'I';
            sig += L'\x2';
        }
        return sig;
    }

    // Checkboxes are the BUTTON class with an auto-check box type (BS_TYPEMASK = 0x0F).
    bool IsAutoCheckbox(HWND h) {
        if (!h) return false;
        if (IsCheckControl(h)) return true;
        wchar_t cls[16] = { 0 };
        if (!GetClassNameW(h, cls, 16) || wcscmp(cls, L"Button") != 0) return false;
        const LONG_PTR type = GetWindowLongPtrW(h, GWL_STYLE) & 0x0FL;
        return type == BS_AUTOCHECKBOX || type == BS_CHECKBOX || type == BS_AUTO3STATE;
    }
    void Check(HWND h, bool on) {
        if (IsCheckControl(h)) {
            // BS_OWNERDRAW is not a checkbox type; keep its state ourselves.
            if (on) SetPropW(h, L"NativeDock.Checked", reinterpret_cast<HANDLE>(1));
            else RemovePropW(h, L"NativeDock.Checked");
            InvalidateRect(h, nullptr, FALSE);
        } else {
            SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    }
    int  ComboSel(HWND h) { return static_cast<int>(SendMessageW(h, CB_GETCURSEL, 0, 0)); }
    void ComboSel(HWND h, int i) { SendMessageW(h, CB_SETCURSEL, static_cast<WPARAM>(i), 0); }
    void ComboAdd(HWND h, const wchar_t* s) { SendMessageW(h, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s)); }
    int  TrackPos(HWND h) { return static_cast<int>(SendMessageW(h, TBM_GETPOS, 0, 0)); }
    void TrackRange(HWND h, int lo, int hi) { SendMessageW(h, TBM_SETRANGE, TRUE, MAKELONG(lo, hi)); }
    void TrackPos(HWND h, int v) { SendMessageW(h, TBM_SETPOS, TRUE, v); }

    std::wstring LabelInt(int v, const wchar_t* unit = L"") {
        return std::to_wstring(v) + unit;
    }

    const wchar_t* TypeName(const DockItemConfig& item) {
        if (item.isSeparator) return L"Separator";
        switch (ClassifyTarget(item.targetPath).kind) {
        case TargetKind::File:        return L"File / App";
        case TargetKind::ShellFolder: return L"System folder";
        case TargetKind::Uri:         return L"Link (URI)";
        case TargetKind::StoreApp:    return L"Store app";
        case TargetKind::Special:     return L"Windows";
        default:                      return L"Unknown";
        }
    }

    // -----------------------------------------------------------------------
    // Modal "Edit item" dialog
    // -----------------------------------------------------------------------
    struct EditItemState {
        DockItemConfig* item = nullptr;
        bool ok = false;
        HWND hwnd = nullptr;
        HWND edits[6]{};     // name, target, args, dir, icon, iconIndex
        HWND lblType = nullptr;
        HFONT font = nullptr;
    };

    void EditItem_RefreshType(EditItemState* st) {
        DockItemConfig tmp;
        tmp.targetPath = GetWndText(st->edits[1]);
        tmp.isSeparator = false;
        SetWndText(st->lblType, std::wstring(L"Type: ") + TypeName(tmp));
    }

    void EditItem_Layout(HWND h, UINT dpi, HFONT font) {
        auto S = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
        struct Row { const wchar_t* label; int id; int w; } rows[] = {
            { L"Name:",            IDC_E_NAME,    0 },
            { L"Target:",          IDC_E_TARGET,  90 },   // extra button width
            { L"Arguments:",       IDC_E_ARGS,    0 },
            { L"Working folder:",  IDC_E_DIR,     0 },
            { L"Icon file:",       IDC_E_ICON,    90 },
            { L"Icon index:",      IDC_E_ICONIDX, 60 },
        };
        const int labelW = S(120), editX = S(130), editW = S(300);
        int y = S(12);
        for (const Row& r : rows) {
            HWND lbl = GetDlgItem(h, r.id + 100);
            HWND ed = GetDlgItem(h, r.id);
            if (lbl) MoveWindow(lbl, S(12), y + S(2), labelW - S(8), S(20), TRUE);
            if (ed) {
                const int w = (r.id == IDC_E_ICONIDX) ? S(60) : editW;
                MoveWindow(ed, editX, y, w, S(23), TRUE);
                SendMessageW(ed, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            }
            y += S(30);
        }
        if (HWND b = GetDlgItem(h, IDC_E_BROWSE_TARGET)) MoveWindow(b, editX + editW + S(8), S(42), S(80), S(24), TRUE);
        if (HWND b = GetDlgItem(h, IDC_E_BROWSE_ICON))   MoveWindow(b, editX + editW + S(8), S(132), S(80), S(24), TRUE);
        if (HWND t = GetDlgItem(h, IDC_E_TYPE)) MoveWindow(t, S(12), y, S(520), S(20), TRUE);
        y += S(26);
        if (HWND t = GetDlgItem(h, IDC_E_HINT)) MoveWindow(t, S(12), y, S(520), S(36), TRUE);
        y += S(44);
        if (HWND b = GetDlgItem(h, IDC_E_OK))     MoveWindow(b, S(340), y, S(88), S(28), TRUE);
        if (HWND b = GetDlgItem(h, IDC_E_CANCEL)) MoveWindow(b, S(436), y, S(88), S(28), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_BROWSE_TARGET), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_BROWSE_ICON), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_OK), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_CANCEL), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_TYPE), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(GetDlgItem(h, IDC_E_HINT), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        for (int id : { IDC_E_NAME + 100, IDC_E_TARGET + 100, IDC_E_ARGS + 100, IDC_E_DIR + 100, IDC_E_ICON + 100, IDC_E_ICONIDX + 100 })
            SendMessageW(GetDlgItem(h, id), WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }

    void EditItem_BrowseFile(HWND owner, HWND edit, const wchar_t* filter) {
        std::wstring cur = GetWndText(edit);
        std::vector<wchar_t> buf(std::max<size_t>(cur.size() + 1, MAX_PATH * 2), L'\0');
        wcsncpy(buf.data(), cur.c_str(), buf.size() - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter = filter;
        ofn.lpstrFile = buf.data();
        ofn.nMaxFile = static_cast<DWORD>(buf.size());
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) SetWndText(edit, buf.data());
    }

    LRESULT CALLBACK EditItemProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        EditItemState* st = reinterpret_cast<EditItemState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<EditItemState*>(cs->lpCreateParams);
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            return TRUE;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            FillRect(dc, &ps.rcPaint, g_brWindow);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, kTextMain);
            return reinterpret_cast<LRESULT>(g_brWindow);
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, kTextMain);
            SetBkColor(dc, kBgInput);
            return reinterpret_cast<LRESULT>(g_brInput);
        }
        case WM_DRAWITEM: {
            const auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlType == ODT_BUTTON) {
                DrawModernControl(*dis, dis->CtlID == IDC_E_OK);
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLORBTN:            // owner-drawn buttons are erased with this brush
            return reinterpret_cast<LRESULT>(g_brWindow);
        case WM_DPICHANGED:
            EditItem_Layout(hwnd, HIWORD(wParam), st->font);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
            case IDC_E_TARGET:
                if (HIWORD(wParam) == EN_CHANGE) EditItem_RefreshType(st);
                return 0;
            case IDC_E_BROWSE_TARGET:
                EditItem_BrowseFile(hwnd, st->edits[1],
                    L"Programs, shortcuts and files\0*.exe;*.lnk;*.bat;*.cmd;*.msc;*.url;*.ico;*.png\0All files (*.*)\0*.*\0");
                return 0;
            case IDC_E_BROWSE_ICON:
                EditItem_BrowseFile(hwnd, st->edits[4],
                    L"Icons (*.ico;*.exe;*.dll;*.png)\0*.ico;*.exe;*.dll;*.png\0All files (*.*)\0*.*\0");
                return 0;
            case IDC_E_OK: {
                st->item->name = Trim(GetWndText(st->edits[0]));
                st->item->targetPath = Trim(GetWndText(st->edits[1]));
                st->item->arguments = Trim(GetWndText(st->edits[2]));
                st->item->workingDir = Trim(GetWndText(st->edits[3]));
                st->item->customIconPath = Trim(GetWndText(st->edits[4]));
                st->item->iconIndex = _wtoi(GetWndText(st->edits[5]).c_str());
                if (st->item->name.empty()) st->item->name = ShortcutManager::DisplayNameForFile(st->item->targetPath);
                if (st->item->name.empty()) st->item->name = st->item->targetPath;
                st->ok = true;
                DestroyWindow(hwnd);
                return 0;
            }
            case IDC_E_CANCEL:
            case IDCANCEL:
                DestroyWindow(hwnd);
                return 0;
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    // Runs the modal edit dialog. Returns true when the user pressed OK (item modified in place).
    bool RunEditItemDialog(HWND parent, HINSTANCE inst, HFONT font, UINT dpi, DockItemConfig& item) {
        EditItemState st;
        st.item = &item;
        st.font = font;
        Theme_Create();
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = EditItemProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.hbrBackground = g_brWindow;
        wc.lpszClassName = kEditItemClass;
        RegisterClassExW(&wc);   // ERROR_CLASS_ALREADY_EXISTS is fine

        auto S = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi), 96); };
        const wchar_t* title = item.isSeparator ? L"Edit Separator" : L"Edit Dock Item";
        HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kEditItemClass, title,
                                 WS_POPUP | WS_CAPTION | WS_SYSMENU,
                                 CW_USEDEFAULT, CW_USEDEFAULT, S(540), S(300), parent, nullptr, inst, &st);
        if (!h) return false;
        DarkMode_Window(h);

        struct { int id; const wchar_t* label; DWORD style; } defs[] = {
            { IDC_E_NAME,    L"", ES_AUTOHSCROLL },
            { IDC_E_TARGET,  L"", ES_AUTOHSCROLL },
            { IDC_E_ARGS,    L"", ES_AUTOHSCROLL },
            { IDC_E_DIR,     L"", ES_AUTOHSCROLL },
            { IDC_E_ICON,    L"", ES_AUTOHSCROLL },
            { IDC_E_ICONIDX, L"0", ES_NUMBER | ES_AUTOHSCROLL },
        };
        const wchar_t* labels[] = { L"Name:", L"Target:", L"Arguments:", L"Working folder:", L"Icon file:", L"Icon index:" };
        for (int i = 0; i < 6; ++i) {
            CreateWindowExW(0, L"STATIC", labels[i], WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(static_cast<INT_PTR>(defs[i].id + 100)), inst, nullptr);
            st.edits[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", defs[i].label,
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | defs[i].style, 0, 0, 10, 10, h,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(defs[i].id)), inst, nullptr);
        }
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_BROWSE_TARGET), inst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_BROWSE_ICON), inst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Type:", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_TYPE), inst, nullptr);
        st.lblType = GetDlgItem(h, IDC_E_TYPE);
        CreateWindowExW(0, L"STATIC",
            L"Targets: a file path, \"shell:RecycleBinFolder\", \"shell:MyComputerFolder\", \"ms-settings:\",\n"
            L"\"app:<AppUserModelId>\" (Store apps), \"special:start\" / \"special:showdesktop\" / \"special:taskmgr\".",
            WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_HINT), inst, nullptr);
        CreateWindowExW(WS_EX_DLGMODALFRAME, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_OK), inst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, h, reinterpret_cast<HMENU>(IDC_E_CANCEL), inst, nullptr);
        for (int id : { IDC_E_BROWSE_TARGET, IDC_E_BROWSE_ICON, IDC_E_OK, IDC_E_CANCEL }) {
            MakeOwnerDrawn(GetDlgItem(h, id), false);          // same dark look as the main window
        }
        for (HWND e : st.edits) {
            if (e) SetWindowLongPtrW(e, GWL_EXSTYLE, GetWindowLongPtrW(e, GWL_EXSTYLE) & ~WS_EX_CLIENTEDGE);
        }

        SetWndText(st.edits[0], item.name);
        SetWndText(st.edits[1], item.isSeparator ? L"" : item.targetPath);
        SetWndText(st.edits[2], item.arguments);
        SetWndText(st.edits[3], item.workingDir);
        SetWndText(st.edits[4], item.customIconPath);
        SetWndText(st.edits[5], std::to_wstring(item.iconIndex));
        for (HWND e : st.edits) SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(S(2), S(2)));
        EditItem_Layout(h, dpi, font);
        EditItem_RefreshType(&st);

        // centre on the parent
        RECT pr{}, wr{};
        GetWindowRect(parent ? parent : GetDesktopWindow(), &pr);
        GetWindowRect(h, &wr);
        const int x = pr.left + ((pr.right - pr.left) - (wr.right - wr.left)) / 2;
        const int y = pr.top + ((pr.bottom - pr.top) - (wr.bottom - wr.top)) / 2;
        SetWindowPos(h, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
        SetFocus(st.edits[0]);

        EnableWindow(parent, FALSE);
        MSG msg;
        while (IsWindow(h) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_QUIT) { PostQuitMessage(static_cast<int>(msg.wParam)); break; }
            // The OK button is owner-drawn, so it is no longer the dialog's default button.
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
                msg.hwnd != GetDlgItem(h, IDC_E_CANCEL)) {
                PostMessageW(h, WM_COMMAND, MAKEWPARAM(IDC_E_OK, BN_CLICKED),
                             reinterpret_cast<LPARAM>(GetDlgItem(h, IDC_E_OK)));
                continue;
            }
            if (!IsDialogMessageW(h, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (parent && IsWindow(parent)) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
        return st.ok;
    }
} // namespace

// ---------------------------------------------------------------------------
// SettingsWindow
// ---------------------------------------------------------------------------
SettingsWindow::SettingsWindow(HINSTANCE hInstance, ConfigManager& config, ApplyCallback onApply)
    : m_hInstance(hInstance), m_config(config), m_onApply(std::move(onApply)) {
}

SettingsWindow::~SettingsWindow() {
    Close();
}

void SettingsWindow::Close() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        KillTimer(m_hwnd, static_cast<UINT_PTR>(kTimerLiveSave));
        if (m_savePending) { m_savePending = false; m_config.Save(); }
        DestroyWindow(m_hwnd);                             // destroys every child control
    }
    m_hwnd = nullptr;
    for (auto& v : m_controls) v.clear();
    m_commonControls.clear();
    m_tabCtrl = nullptr;
    m_listItems = nullptr;
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_fontBold && m_fontBold != m_font) { DeleteObject(m_fontBold); }
    m_fontBold = nullptr;
}

void SettingsWindow::CreateFont() {
    if (m_font) DeleteObject(m_font);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    ncm.lfMessageFont.lfHeight = -MulDiv(9, static_cast<int>(m_dpi), 72);   // 9pt ≈ Segoe UI 9 at 96 dpi
    m_font = CreateFontIndirectW(&ncm.lfMessageFont);
    if (!m_font) m_font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    if (m_fontBold) { DeleteObject(m_fontBold); m_fontBold = nullptr; }
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_SEMIBOLD;                                              // selected tab label
    m_fontBold = CreateFontIndirectW(&bold);
    if (!m_fontBold) m_fontBold = m_font;
}

HWND SettingsWindow::Create(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle,
                            int x, int y, int w, int h, int id, Tab tab) {
    const bool isButton = wcscmp(cls, L"BUTTON") == 0;
    const DWORD type = style & 0x0F;
    const bool checkbox = isButton && type == BS_AUTOCHECKBOX;
    const bool ownerDraw = isButton && (checkbox || type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON);
    // Create as owner-draw from the outset, rather than changing a live button's type.
    if (ownerDraw) style = (style & ~0x0Fu) | BS_OWNERDRAW;
    HWND hwnd = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                S(x), S(y), S(w), S(h), m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                m_hInstance, nullptr);
    if (hwnd) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
        m_controls[static_cast<int>(tab)].push_back(hwnd);
        if (wcscmp(cls, L"BUTTON") == 0) {
            // Buttons and checkboxes are drawn by us (WM_DRAWITEM): the dark visual-style
            // parts of Explorer are undocumented and are not present on every build.
            if (ownerDraw) MakeOwnerDrawn(hwnd, checkbox);
        } else if (wcscmp(cls, L"COMBOBOX") == 0) {
            DarkMode_Apply(hwnd);          // list part: dark where the OS has it
            SetWindowSubclass(hwnd, ComboProc, 3, 0);   // field + drop-down button: painted by us
        } else if (wcscmp(cls, TRACKBAR_CLASSW) == 0) {
            DarkMode_Apply(hwnd);
        }
    }
    return hwnd;
}

void SettingsWindow::Show(HWND parent, int selectItemIndex) {
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (selectItemIndex >= 0 && static_cast<size_t>(selectItemIndex) < m_items.size()) {
            m_tab = Tab::Items;
            TabCtrl_SetCurSel(m_tabCtrl, static_cast<int>(m_tab));
            ShowTab(Tab::Items);
            ListView_SetItemState(m_listItems, selectItemIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(m_listItems, selectItemIndex, FALSE);
        }
        ShowWindow(m_hwnd, SW_SHOW);
        Platform::BringToForeground(m_hwnd);
        return;
    }

    DarkMode_EnableApp();     // uxtheme "ForceDark" so the controls pick the dark visual style
    Theme_Create();

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = SettingsWindow::WindowProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = g_brWindow;
    wc.lpszClassName = kSettingsClass;
    RegisterClassExW(&wc);

    const UINT dpi = parent ? GetDpiForWindow(parent) : GetDpiForSystem();
    m_dpi = dpi ? dpi : 96;
    CreateFont();

    const int pxW = S(kClientW), pxH = S(kClientH);
    RECT pr{};
    if (parent) GetWindowRect(parent, &pr);
    else pr = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    const int x = pr.left + ((pr.right - pr.left) - pxW) / 2;
    const int y = std::max(0L, pr.top + ((pr.bottom - pr.top) - pxH) / 2 - S(60));

    // Adjust for the non-client area so the *client* size is exactly pxW x pxH.
    RECT rc{ 0, 0, pxW, pxH };
    AdjustWindowRectEx(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);
    m_hwnd = CreateWindowExW(0, kSettingsClass, L"NativeDock Settings",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             x, y, rc.right - rc.left, rc.bottom - rc.top, parent, nullptr, m_hInstance, this);
    if (!m_hwnd) return;

    DarkMode_Window(m_hwnd);   // dark title bar + dark non-client area

    m_items = m_config.Items();
    TakeSnapshot();                     // Cancel restores this state
    CreateControls();
    LoadFromConfig();
    ShowTab(m_tab);
    if (selectItemIndex >= 0 && static_cast<size_t>(selectItemIndex) < m_items.size()) {
        m_tab = Tab::Items;
        TabCtrl_SetCurSel(m_tabCtrl, static_cast<int>(m_tab));
        ShowTab(Tab::Items);
        ListView_SetItemState(m_listItems, selectItemIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(m_listItems, selectItemIndex, FALSE);
    }
    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    Platform::BringToForeground(m_hwnd);
}

void SettingsWindow::CreateControls() {
    const int X = kPageX, Y = kPageY;
    auto L = [&](const wchar_t* text, int x, int y, int w, int h, Tab t) {
        return Create(L"STATIC", text, SS_LEFT | SS_CENTERIMAGE, 0, x, y, w, h, 0, t);
    };
    auto Chk = [&](const wchar_t* text, int x, int y, int id, Tab t) {
        return Create(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y, 560, 20, id, t);
    };
    auto Track = [&](int x, int y, int id, Tab t) {
        return Create(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | TBS_NOTICKS | WS_TABSTOP, 0, x, y, 240, 28, id, t);
    };
    auto Cmb = [&](int x, int y, int id, Tab t) {
        return Create(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 260, 240, id, t);
    };
    auto Btn = [&](const wchar_t* text, int x, int y, int w, int id, Tab t) {
        return Create(L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, w, 26, id, t);
    };

    // ---- common -----------------------------------------------------------
    m_tabCtrl = Create(WC_TABCONTROLW, L"", WS_TABSTOP | WS_CLIPSIBLINGS, 0, kTabX, kTabY, kTabW, kTabStripH, IDC_TAB, Tab::General);
    if (m_tabCtrl) {
        m_controls[static_cast<int>(Tab::General)].pop_back();   // the tab control is not page-specific
        m_commonControls.push_back(m_tabCtrl);
        SetWindowSubclass(m_tabCtrl, TabStripProc, 1, reinterpret_cast<DWORD_PTR>(this));
    }
    {
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        const wchar_t* names[TabCount] = { L"General", L"Appearance", L"Effects", L"Dock Items" };
        for (int i = 0; i < TabCount; ++i) {
            ti.pszText = const_cast<wchar_t*>(names[i]);
            TabCtrl_InsertItem(m_tabCtrl, i, &ti);
        }
    }
    m_btnBackup = Btn(L"Backup Config...", 10, kClientH - 58, 120, IDC_BTN_BACKUP, Tab::General);
    m_btnReset  = Btn(L"Reset to Defaults", 138, kClientH - 58, 130, IDC_BTN_RESET, Tab::General);
    m_btnCancel = Btn(L"Cancel", kClientW - 10 - 2 * 88 - 8, kClientH - 58, 88, IDC_BTN_CANCEL, Tab::General);
    m_btnOk     = Btn(L"Done", kClientW - 10 - 88, kClientH - 58, 88, IDC_BTN_OK, Tab::General);
    m_lblPath   = L(L"", 10, kClientH - 28, 600, 20, Tab::General);
    m_lblHint   = L(L"Changes are applied to the dock immediately - Cancel undoes all of them.",
                    10, kClientH - 84, 600, 20, Tab::General);
    // the common controls must stay visible on every tab → move them out of the General list
    HWND common[] = { m_btnBackup, m_btnReset, m_btnOk, m_btnCancel, m_lblPath, m_lblHint };
    for (HWND c : common) {
        if (!c) continue;
        auto& v = m_controls[static_cast<int>(Tab::General)];
        v.erase(std::remove(v.begin(), v.end(), c), v.end());
        m_commonControls.push_back(c);
    }
    SetWndText(m_lblPath, L"Configuration: " + m_config.FilePath().wstring());

    // ---- General ------------------------------------------------------------
    m_chkStartup     = Chk(L"Start NativeDock when I sign in", X + 5, Y + 8, IDC_CHK_STARTUP, Tab::General);
    m_chkHideTaskbar = Chk(L"Hide the Windows taskbar (the dock replaces it)", X + 5, Y + 32, IDC_CHK_HIDETASKBAR, Tab::General);
    m_chkTopmost     = Chk(L"Keep the dock on top of other windows", X + 5, Y + 56, IDC_CHK_TOPMOST, Tab::General);
    L(L"Monitor:", X + 5, Y + 86, 110, 22, Tab::General);
    m_cmbMonitor = Cmb(X + 120, Y + 84, IDC_CMB_MONITOR, Tab::General);
    L(L"Position:", X + 5, Y + 118, 110, 22, Tab::General);
    m_cmbPosition = Cmb(X + 120, Y + 116, IDC_CMB_POSITION, Tab::General);
    ComboAdd(m_cmbPosition, L"Bottom of screen");
    ComboAdd(m_cmbPosition, L"Left edge");
    ComboAdd(m_cmbPosition, L"Right edge");
    L(L"Alignment:", X + 5, Y + 150, 110, 22, Tab::General);
    m_cmbAlignment = Cmb(X + 120, Y + 148, IDC_CMB_ALIGNMENT, Tab::General);
    L(L"Edge margin:", X + 5, Y + 184, 110, 22, Tab::General);
    m_trMargin = Track(X + 120, Y + 180, IDC_TR_MARGIN, Tab::General);
    TrackRange(m_trMargin, 0, 64);
    m_lblMargin = L(L"", X + 370, Y + 180, 80, 28, Tab::General);
    m_chkAutoHide = Chk(L"Automatically hide the dock when the mouse leaves", X + 5, Y + 216, IDC_CHK_AUTOHIDE, Tab::General);
    L(L"Hide delay:", X + 5, Y + 246, 110, 22, Tab::General);
    m_trHideDelay = Track(X + 120, Y + 242, IDC_TR_HIDEDELAY, Tab::General);
    TrackRange(m_trHideDelay, 2, 100);   // ×50 ms: 100 - 5000, the range ClampSettings allows
    m_lblHideDelay = L(L"", X + 370, Y + 242, 90, 28, Tab::General);

    // ---- Appearance ---------------------------------------------------------
    L(L"Theme:", X + 5, Y + 10, 130, 22, Tab::Appearance);
    m_cmbTheme = Cmb(X + 140, Y + 8, IDC_CMB_THEME, Tab::Appearance);
    ComboAdd(m_cmbTheme, L"Follow Windows");
    ComboAdd(m_cmbTheme, L"Dark");
    ComboAdd(m_cmbTheme, L"Light");
    L(L"Icon size:", X + 5, Y + 44, 130, 22, Tab::Appearance);
    m_trIconSize = Track(X + 140, Y + 40, IDC_TR_ICONSIZE, Tab::Appearance);
    TrackRange(m_trIconSize, 24, 128);
    m_lblIconSize = L(L"", X + 390, Y + 40, 90, 28, Tab::Appearance);
    L(L"Icon spacing:", X + 5, Y + 78, 130, 22, Tab::Appearance);
    m_trSpacing = Track(X + 140, Y + 74, IDC_TR_SPACING, Tab::Appearance);
    TrackRange(m_trSpacing, 0, 40);
    m_lblSpacing = L(L"", X + 390, Y + 74, 90, 28, Tab::Appearance);
    L(L"Corner radius:", X + 5, Y + 112, 130, 22, Tab::Appearance);
    m_trRadius = Track(X + 140, Y + 108, IDC_TR_RADIUS, Tab::Appearance);
    TrackRange(m_trRadius, 0, 40);
    m_lblRadius = L(L"", X + 390, Y + 108, 90, 28, Tab::Appearance);
    L(L"Background opacity:", X + 5, Y + 146, 130, 22, Tab::Appearance);
    m_trOpacity = Track(X + 140, Y + 142, IDC_TR_OPACITY, Tab::Appearance);
    TrackRange(m_trOpacity, 20, 100);
    m_lblOpacity = L(L"", X + 390, Y + 142, 90, 28, Tab::Appearance);
    m_chkBlur = Chk(L"Frosted glass background (blurs what is behind the dock - DWM)", X + 5, Y + 182, IDC_CHK_BLUR, Tab::Appearance);
    m_chkIconShadows = Chk(L"Draw a soft shadow under each icon", X + 5, Y + 206, IDC_CHK_ICONSHADOWS, Tab::Appearance);
    L(L"Dock length:", X + 5, Y + 244, 130, 22, Tab::Appearance);
    m_cmbDockLengthMode = Cmb(X + 140, Y + 242, IDC_CMB_DOCK_LENGTH_MODE, Tab::Appearance);
    ComboAdd(m_cmbDockLengthMode, L"Automatic (fit items)");
    ComboAdd(m_cmbDockLengthMode, L"Manual");
    L(L"Manual length:", X + 5, Y + 278, 130, 22, Tab::Appearance);
    m_trDockLength = Track(X + 140, Y + 274, IDC_TR_DOCK_LENGTH, Tab::Appearance);
    TrackRange(m_trDockLength, 10, 400); // 100 to 4000 DIPs, in steps of 10
    m_lblDockLength = L(L"", X + 390, Y + 274, 130, 28, Tab::Appearance);
    L(L"Limited to the screen; icons shrink if they do not fit.", X + 5, Y + 310, 570, 22, Tab::Appearance);

    // ---- Effects ------------------------------------------------------------
    m_chkMagnify = Chk(L"Magnify icons near the pointer (macOS style)", X + 5, Y + 8, IDC_CHK_MAGNIFY, Tab::Effects);
    L(L"Maximum magnification:", X + 5, Y + 40, 150, 22, Tab::Effects);
    m_trMaxMag = Track(X + 160, Y + 36, IDC_TR_MAXMAG, Tab::Effects);
    TrackRange(m_trMaxMag, 100, 300);   // percent
    m_lblMaxMag = L(L"", X + 410, Y + 36, 90, 28, Tab::Effects);
    L(L"Magnification range:", X + 5, Y + 74, 150, 22, Tab::Effects);
    m_trRange = Track(X + 160, Y + 70, IDC_TR_RANGE, Tab::Effects);
    TrackRange(m_trRange, 5, 60);       // ×0.1 icons
    m_lblRange = L(L"", X + 410, Y + 70, 90, 28, Tab::Effects);
    m_chkBounce = Chk(L"Bounce the icon when an app is launched", X + 5, Y + 110, IDC_CHK_BOUNCE, Tab::Effects);
    m_chkTooltips = Chk(L"Show the name of the icon under the pointer", X + 5, Y + 134, IDC_CHK_TOOLTIPS, Tab::Effects);

    // ---- Items --------------------------------------------------------------
    m_listItems = Create(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                         0, X + 5, Y + 5, 577, 236, IDC_LIST_ITEMS, Tab::Items);
    ListView_SetExtendedListViewStyle(m_listItems, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    ListView_SetBkColor(m_listItems, kBgPanel);
    ListView_SetTextBkColor(m_listItems, kBgPanel);
    ListView_SetTextColor(m_listItems, kTextMain);
    DarkMode_Apply(m_listItems, L"DarkMode_ItemsView");
    DarkMode_Apply(ListView_GetHeader(m_listItems), L"DarkMode_ItemsView");
    {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.cx = S(190); col.pszText = const_cast<wchar_t*>(L"Name");      ListView_InsertColumn(m_listItems, 0, &col);
        col.cx = S(290); col.pszText = const_cast<wchar_t*>(L"Target");    ListView_InsertColumn(m_listItems, 1, &col);
        col.cx = S(100); col.pszText = const_cast<wchar_t*>(L"Type");      ListView_InsertColumn(m_listItems, 2, &col);
    }
    // Two button rows directly under the list, then one checkbox per row: nothing overlaps
    // and everything fits inside the page card (kPageY .. kTabY + kTabH).
    m_btnAddApp = Btn(L"Add Application...", X + 5, Y + 248, 150, IDC_BTN_ADDAPP, Tab::Items);
    m_btnAddSys = Btn(L"Add Windows App...", X + 160, Y + 248, 150, IDC_BTN_ADDSYS, Tab::Items);
    m_btnAddSep = Btn(L"Add Separator", X + 315, Y + 248, 130, IDC_BTN_ADDSEP, Tab::Items);
    m_btnEdit = Btn(L"Edit...", X + 5, Y + 278, 90, IDC_BTN_EDIT, Tab::Items);
    m_btnChangeIcon = Btn(L"Change Icon...", X + 100, Y + 278, 130, IDC_BTN_CHANGEICON, Tab::Items);
    m_btnRemove = Btn(L"Remove", X + 235, Y + 278, 90, IDC_BTN_REMOVE, Tab::Items);
    m_btnUp = Btn(L"Move Up", X + 330, Y + 278, 90, IDC_BTN_UP, Tab::Items);
    m_btnDown = Btn(L"Move Down", X + 425, Y + 278, 100, IDC_BTN_DOWN, Tab::Items);
    m_chkRunningInd = Chk(L"Show a dot under running apps", X + 5, Y + 312, IDC_CHK_RUNNINGIND, Tab::Items);
    m_chkRunningApps = Chk(L"Show running apps that are not pinned (right of the pinned items)", X + 5, Y + 336, IDC_CHK_RUNNINGAPPS, Tab::Items);
    m_chkGear = Chk(L"Show the settings (gear) button at the end of the dock", X + 5, Y + 360, IDC_CHK_GEAR, Tab::Items);
}

void SettingsWindow::DestroyControls() {
    for (auto& v : m_controls) {
        for (HWND h : v) if (h && IsWindow(h)) DestroyWindow(h);
        v.clear();
    }
    for (HWND h : m_commonControls) if (h && IsWindow(h)) DestroyWindow(h);
    m_commonControls.clear();
    m_tabCtrl = nullptr;
    m_listItems = nullptr;
}

void SettingsWindow::ShowTab(Tab tab) {
    m_tab = tab;
    if (m_tabCtrl) InvalidateRect(m_tabCtrl, nullptr, FALSE);
    for (int t = 0; t < TabCount; ++t) {
        for (HWND h : m_controls[t]) ShowWindow(h, (t == static_cast<int>(tab)) ? SW_SHOW : SW_HIDE);
    }
    if (tab == Tab::Items) {
        RefreshItemsList();
        UpdateItemsButtons();
    }
}

void SettingsWindow::RefreshMonitorList() {
    SendMessageW(m_cmbMonitor, CB_RESETCONTENT, 0, 0);
    const auto monitors = DisplayManager::EnumerateMonitors();
    for (size_t i = 0; i < monitors.size(); ++i) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        std::wstring device;
        if (GetMonitorInfoW(monitors[i].handle, &mi)) device = mi.szDevice;
        const size_t slash = device.find_last_of(L'\\');
        if (slash != std::wstring::npos) device = device.substr(slash + 1);
        const RECT& a = monitors[i].monitorArea;
        wchar_t buf[128];
        swprintf(buf, 128, L"%u: %s  (%ld x %ld)%ls", static_cast<unsigned>(i + 1), device.c_str(), a.right - a.left, a.bottom - a.top,
                 monitors[i].primary ? L"  [primary]" : L"");
        ComboAdd(m_cmbMonitor, buf);
    }
    if (monitors.empty()) ComboAdd(m_cmbMonitor, L"1: Primary display");
}

void SettingsWindow::RefreshItemsList() {
    if (!m_listItems) return;
    const int keep = Selected_itemIndex();
    ListView_DeleteAllItems(m_listItems);
    for (size_t i = 0; i < m_items.size(); ++i) {
        const DockItemConfig& it = m_items[i];
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = static_cast<int>(i);
        lvi.iSubItem = 0;
        std::wstring name = it.isSeparator ? L"— Separator —" : it.name;
        lvi.pszText = const_cast<wchar_t*>(name.c_str());
        ListView_InsertItem(m_listItems, &lvi);
        std::wstring target = it.isSeparator ? L"" : it.targetPath;
        ListView_SetItemText(m_listItems, static_cast<int>(i), 1, const_cast<wchar_t*>(target.c_str()));
        ListView_SetItemText(m_listItems, static_cast<int>(i), 2, const_cast<wchar_t*>(TypeName(it)));
    }
    if (keep >= 0 && keep < static_cast<int>(m_items.size())) {
        ListView_SetItemState(m_listItems, keep, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(m_listItems, keep, FALSE);
    }
    UpdateItemsButtons();
}

int SettingsWindow::Selected_itemIndex() const {
    return m_listItems ? ListView_GetNextItem(m_listItems, -1, LVNI_SELECTED) : -1;
}

void SettingsWindow::UpdateItemsButtons() {
    const int sel = Selected_itemIndex();
    const bool has = sel >= 0 && static_cast<size_t>(sel) < m_items.size();
    EnableWindow(m_btnEdit, has);
    EnableWindow(m_btnChangeIcon, has && !m_items[static_cast<size_t>(sel)].isSeparator);
    EnableWindow(m_btnRemove, has);
    EnableWindow(m_btnUp, has && sel > 0);
    EnableWindow(m_btnDown, has && sel + 1 < static_cast<int>(m_items.size()));
}

void SettingsWindow::ConfigReloaded() {
    m_items = m_config.Items();
    if (m_hwnd) LoadFromConfig();
    TakeSnapshot();                     // whatever is on disk now is the new baseline
}

bool SettingsWindow::PreTranslateMessage(LPMSG msg) {
    if (!IsVisible() || !m_hwnd) return false;
    if (msg->hwnd != m_hwnd && !IsChild(m_hwnd, msg->hwnd)) return false;
    if (msg->message != WM_KEYDOWN) return false;
    // Tab / Shift+Tab / Enter / Escape navigation, like a dialog.
    switch (msg->wParam) {
    case VK_TAB:
        return IsDialogMessageW(m_hwnd, msg) != FALSE;
    case VK_ESCAPE:
        PostMessageW(m_hwnd, WM_COMMAND, IDC_BTN_CANCEL, 0);
        return true;
    case VK_RETURN:
        if (GetFocus() != m_listItems && GetFocus() != GetDlgItem(m_hwnd, IDC_BTN_CANCEL)) {
            PostMessageW(m_hwnd, WM_COMMAND, IDC_BTN_OK, 0);
            return true;
        }
        return false;
    default:
        return false;
    }
}

void SettingsWindow::LoadFromConfig() {
    const DockSettings& s = m_config.Settings();
    Check(m_chkStartup, Platform::GetStartWithWindows());
    Check(m_chkHideTaskbar, s.hideTaskbar);
    Check(m_chkTopmost, s.alwaysOnTop);
    RefreshMonitorList();
    ComboSel(m_cmbMonitor, std::clamp(s.monitorIndex, 0, std::max(0, static_cast<int>(SendMessageW(m_cmbMonitor, CB_GETCOUNT, 0, 0)) - 1)));
    ComboSel(m_cmbPosition, static_cast<int>(s.position));
    // Populate this list before selecting: programmatic CB_SETCURSEL does not send CBN_SELCHANGE.
    const bool vertical = s.position != DockPosition::Bottom;
    SendMessageW(m_cmbAlignment, CB_RESETCONTENT, 0, 0);
    ComboAdd(m_cmbAlignment, vertical ? L"Top" : L"Left");
    ComboAdd(m_cmbAlignment, L"Center");
    ComboAdd(m_cmbAlignment, vertical ? L"Bottom" : L"Right");
    ComboSel(m_cmbAlignment, static_cast<int>(s.alignment));
    TrackPos(m_trMargin, s.edgeMargin);
    SetWndText(m_lblMargin, LabelInt(s.edgeMargin, L" px"));
    Check(m_chkAutoHide, s.autoHide);
    TrackPos(m_trHideDelay, std::clamp(s.hideDelayMs, 100, 5000) / 50);
    SetWndText(m_lblHideDelay, LabelInt(s.hideDelayMs, L" ms"));
    EnableWindow(m_trHideDelay, s.autoHide);
    EnableWindow(m_lblHideDelay, s.autoHide);

    ComboSel(m_cmbTheme, static_cast<int>(s.theme));
    TrackPos(m_trIconSize, static_cast<int>(std::lround(s.iconSize)));
    SetWndText(m_lblIconSize, LabelInt(static_cast<int>(std::lround(s.iconSize)), L" px"));
    TrackPos(m_trSpacing, static_cast<int>(std::lround(s.iconSpacing)));
    SetWndText(m_lblSpacing, LabelInt(static_cast<int>(std::lround(s.iconSpacing)), L" px"));
    TrackPos(m_trRadius, static_cast<int>(std::lround(s.cornerRadius)));
    SetWndText(m_lblRadius, LabelInt(static_cast<int>(std::lround(s.cornerRadius)), L" px"));
    TrackPos(m_trOpacity, static_cast<int>(std::lround(s.backgroundOpacity * 100.0f)));
    SetWndText(m_lblOpacity, LabelInt(static_cast<int>(std::lround(s.backgroundOpacity * 100.0f)), L" %"));
    Check(m_chkBlur, s.backgroundBlur);
    Check(m_chkIconShadows, s.iconShadows);
    ComboSel(m_cmbDockLengthMode, s.dockLengthAuto ? 0 : 1);
    TrackPos(m_trDockLength, static_cast<int>(std::lround(s.dockLength / 10.0f)));
    SetWndText(m_lblDockLength, LabelInt(TrackPos(m_trDockLength) * 10, L" DIP"));
    EnableWindow(m_trDockLength, !s.dockLengthAuto);
    EnableWindow(m_lblDockLength, !s.dockLengthAuto);

    Check(m_chkMagnify, s.enableMagnification);
    TrackPos(m_trMaxMag, static_cast<int>(std::lround(s.maxMagnification * 100.0f)));
    SetWndText(m_lblMaxMag, LabelInt(static_cast<int>(std::lround(s.maxMagnification * 100.0f)), L" %"));
    TrackPos(m_trRange, static_cast<int>(std::lround(s.magnifyRange * 10.0f)));
    {
        wchar_t buf[32];
        swprintf(buf, 32, L"%.1f icons", s.magnifyRange);
        SetWndText(m_lblRange, buf);
    }
    Check(m_chkBounce, s.enableBounce);
    Check(m_chkTooltips, s.enableTooltips);

    Check(m_chkRunningInd, s.showRunningIndicators);
    Check(m_chkRunningApps, s.showRunningApps);
    Check(m_chkGear, s.showSettingsButton);
    RefreshItemsList();
}

void SettingsWindow::ReadUiIntoConfig() {
    DockSettings& s = m_config.Settings();
    const bool startup = IsChecked(m_chkStartup);
    if (startup != Platform::GetStartWithWindows()) Platform::SetStartWithWindows(startup);
    s.hideTaskbar = IsChecked(m_chkHideTaskbar);
    s.alwaysOnTop = IsChecked(m_chkTopmost);
    const int monitor = ComboSel(m_cmbMonitor), position = ComboSel(m_cmbPosition);
    const int alignment = ComboSel(m_cmbAlignment);
    if (monitor >= 0) s.monitorIndex = monitor;
    if (position >= 0 && position <= 2) s.position = static_cast<DockPosition>(position);
    if (alignment >= 0 && alignment <= 2) s.alignment = static_cast<DockAlignment>(alignment);
    s.edgeMargin = TrackPos(m_trMargin);
    s.autoHide = IsChecked(m_chkAutoHide);
    s.hideDelayMs = std::clamp(TrackPos(m_trHideDelay) * 50, 100, 5000);

    s.theme = static_cast<ThemeMode>(std::clamp(ComboSel(m_cmbTheme), 0, 2));
    s.iconSize = static_cast<float>(TrackPos(m_trIconSize));
    s.iconSpacing = static_cast<float>(TrackPos(m_trSpacing));
    s.cornerRadius = static_cast<float>(TrackPos(m_trRadius));
    s.backgroundOpacity = TrackPos(m_trOpacity) / 100.0f;
    s.backgroundBlur = IsChecked(m_chkBlur);
    s.iconShadows = IsChecked(m_chkIconShadows);
    const int lengthMode = ComboSel(m_cmbDockLengthMode);
    if (lengthMode >= 0 && lengthMode <= 1) s.dockLengthAuto = lengthMode == 0;
    s.dockLength = static_cast<float>(TrackPos(m_trDockLength) * 10);

    s.enableMagnification = IsChecked(m_chkMagnify);
    s.maxMagnification = TrackPos(m_trMaxMag) / 100.0f;
    s.magnifyRange = TrackPos(m_trRange) / 10.0f;
    s.enableBounce = IsChecked(m_chkBounce);
    s.enableTooltips = IsChecked(m_chkTooltips);

    s.showRunningIndicators = IsChecked(m_chkRunningInd);
    s.showRunningApps = IsChecked(m_chkRunningApps);
    s.showSettingsButton = IsChecked(m_chkGear);

    m_config.Items() = m_items;
}

bool SettingsWindow::SaveToConfig() {
    ReadUiIntoConfig();
    m_savePending = false;
    if (m_hwnd) KillTimer(m_hwnd, kTimerLiveSave);
    const bool ok = m_config.Save();
    if (m_onApply) m_onApply();
    return ok;
}

// Live preview: the dock re-reads the configuration immediately, the file is written a
// moment later, so that dragging a slider does not rewrite config.json on every pixel.
void SettingsWindow::ApplyLive() {
    ReadUiIntoConfig();
    m_liveDirty = true;
    if (m_onApply) m_onApply();
    ScheduleLiveSave();
}

void SettingsWindow::ScheduleLiveSave() {
    if (!m_hwnd) return;
    m_savePending = true;
    SetTimer(m_hwnd, static_cast<UINT_PTR>(kTimerLiveSave), 600, nullptr);   // restarts the delay
}

void SettingsWindow::FlushLiveSave() {
    if (!m_hwnd) { m_savePending = false; return; }
    KillTimer(m_hwnd, static_cast<UINT_PTR>(kTimerLiveSave));
    if (!m_savePending) return;
    m_savePending = false;
    if (!m_config.Save()) ND_LOGW(L"live save of the configuration failed");
}

void SettingsWindow::TakeSnapshot() {
    m_snapshotSettings = m_config.Settings();
    m_snapshotItems = m_config.Items();
    m_snapshotStartWithWindows = Platform::GetStartWithWindows();
    m_liveDirty = false;
}

void SettingsWindow::RevertToSnapshot() {
    KillTimer(m_hwnd, static_cast<UINT_PTR>(kTimerLiveSave));
    m_savePending = false;
    m_config.Settings() = m_snapshotSettings;
    m_config.Items() = m_snapshotItems;
    if (Platform::GetStartWithWindows() != m_snapshotStartWithWindows) {
        Platform::SetStartWithWindows(m_snapshotStartWithWindows);
    }
    m_config.Save();
    if (m_onApply) m_onApply();
    m_liveDirty = false;
}

// ---------------------------------------------------------------------------
// Items tab actions
// ---------------------------------------------------------------------------
void SettingsWindow::OnItemsCommand(int id) {
    const int sel = Selected_itemIndex();
    const std::wstring before = ItemsSignature(m_items);
    const auto select = [&](int index) {
        ListView_SetItemState(m_listItems, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(m_listItems, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(m_listItems, index, FALSE);
    };
    switch (id) {
    case IDC_BTN_ADDAPP:   AddApplicationDialog(); break;
    case IDC_BTN_ADDSYS:   AddWindowsAppMenu(); break;
    case IDC_BTN_ADDSEP:   AddSeparator(); break;
    case IDC_BTN_EDIT:     if (sel >= 0) EditItemDialog(static_cast<size_t>(sel)); break;
    case IDC_BTN_CHANGEICON: if (sel >= 0) ChangeIconDialog(sel); break;
    case IDC_BTN_REMOVE:
        if (sel >= 0) { m_items.erase(m_items.begin() + sel); RefreshItemsList(); }
        break;
    case IDC_BTN_UP:
        if (sel > 0 && sel < static_cast<int>(m_items.size())) {
            std::swap(m_items[static_cast<size_t>(sel)], m_items[static_cast<size_t>(sel - 1)]);
            RefreshItemsList();
            select(sel - 1);
        }
        break;
    case IDC_BTN_DOWN:
        if (sel >= 0 && sel + 1 < static_cast<int>(m_items.size())) {
            std::swap(m_items[static_cast<size_t>(sel)], m_items[static_cast<size_t>(sel + 1)]);
            RefreshItemsList();
            select(sel + 1);
        }
        break;
    default: break;
    }
    UpdateItemsButtons();
    if (ItemsSignature(m_items) != before) ApplyLive();   // the dock follows the list at once
}

void SettingsWindow::EditItemDialog(size_t index) {
    DockItemConfig copy = m_items[index];
    if (RunEditItemDialog(m_hwnd, m_hInstance, m_font, m_dpi, copy)) {
        m_items[index] = copy;
        RefreshItemsList();
        ListView_SetItemState(m_listItems, static_cast<int>(index), LVIS_SELECTED, LVIS_SELECTED);
        ApplyLive();
    }
}

void SettingsWindow::AddApplicationDialog() {
    std::vector<wchar_t> buf(MAX_PATH * 2, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = m_hwnd;
    ofn.lpstrFilter = L"Programs and shortcuts (*.exe;*.lnk;*.bat;*.cmd;*.msc)\0*.exe;*.lnk;*.bat;*.cmd;*.msc\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT;
    ofn.lpstrTitle = L"Add Application to Dock";
    if (!GetOpenFileNameW(&ofn)) return;

    // OFN_ALLOWMULTISELECT: "dir\0file1\0file2\0\0"
    const wchar_t* p = buf.data();
    const std::wstring first(p);
    p += first.size() + 1;
    if (*p == L'\0') {
        DockItemConfig item;
        if (ShortcutManager::ResolveFileToDockItem(first, item)) m_items.push_back(std::move(item));
    } else {
        std::wstring dir = first;
        if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
        while (*p) {
            const std::wstring f(p);
            p += f.size() + 1;
            DockItemConfig item;
            if (ShortcutManager::ResolveFileToDockItem(dir + f, item)) m_items.push_back(std::move(item));
        }
    }
    RefreshItemsList();
    ListView_SetItemState(m_listItems, static_cast<int>(m_items.size()) - 1, LVIS_SELECTED, LVIS_SELECTED);
    ListView_EnsureVisible(m_listItems, static_cast<int>(m_items.size()) - 1, FALSE);
}

void SettingsWindow::AddWindowsAppMenu() {
    HMENU menu = CreatePopupMenu();
    const SystemApp* apps = SystemApps();
    for (size_t i = 0; i < SystemAppCount(); ++i) {
        DockItemConfig probe;
        const bool available = ShortcutManager::CreateItemFromTarget(apps[i].target, apps[i].name, probe);
        AppendMenuW(menu, MF_STRING | (available ? 0 : MF_GRAYED), IDC_SYSAPP_FIRST + static_cast<UINT>(i), apps[i].name);
    }
    RECT r{};
    GetWindowRect(m_btnAddSys, &r);
    const POINT pt{ r.left, r.bottom };
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    DestroyMenu(menu);
}

void SettingsWindow::AddSeparator() {
    DockItemConfig sep;
    sep.isSeparator = true;
    const int sel = Selected_itemIndex();
    const int at = (sel >= 0) ? sel + 1 : static_cast<int>(m_items.size());
    m_items.insert(m_items.begin() + at, std::move(sep));
    RefreshItemsList();
    ListView_SetItemState(m_listItems, at, LVIS_SELECTED, LVIS_SELECTED);
}

void SettingsWindow::ChangeIconDialog(int index) {
    if (index < 0 || index >= static_cast<int>(m_items.size())) return;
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
    m_items[static_cast<size_t>(index)].customIconPath = buf.data();
    m_items[static_cast<size_t>(index)].iconIndex = 0;
}

void SettingsWindow::DoBackup() {
    if (m_config.Backup()) {
        MessageBoxW(m_hwnd, L"Configuration backed up next to config.json.", L"NativeDock", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxW(m_hwnd, L"Backup failed (see the log for details).", L"NativeDock", MB_OK | MB_ICONERROR);
    }
}

void SettingsWindow::DoReset() {
    const int r = MessageBoxW(m_hwnd, L"Restore all default settings?\n\n\"Yes\" keeps your dock items, \"No\" also restores the default items.",
                              L"NativeDock", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    if (r == IDCANCEL) return;
    m_config.ResetToDefaults(r == IDYES);
    m_items = m_config.Items();
    LoadFromConfig();
    ApplyLive();
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------
LRESULT CALLBACK SettingsWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SettingsWindow*>(cs->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// The tab control only tells us about clicks, so the hover highlight is driven by its own
// mouse messages (subclass): repaint the strip when the pointer moves over it or leaves it.
LRESULT CALLBACK SettingsWindow::TabStripProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                              UINT_PTR subclass, DWORD_PTR self) {
    auto* window = reinterpret_cast<SettingsWindow*>(self);
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        if (window) PaintTabStrip(hwnd, dc, window->m_font, window->m_fontBold);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, TabStripProc, subclass);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT SettingsWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(m_hwnd, &ps);
        FillRect(dc, &ps.rcPaint, g_brWindow);
        // The page card: the area below the tab strip that every page's controls sit on.
        RECT card{ S(kTabX), S(kTabY + kTabStripH), S(kTabX + kTabW), S(kTabY + kTabH) };
        FillRect(dc, &card, g_brPanel);
        FrameRect(dc, &card, g_brBorder);
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kTextMain);
        // labels inside the tab page sit on the card, the path label under it on the window
        const HWND ctrl = reinterpret_cast<HWND>(lParam);
        const bool dim = (ctrl == m_lblPath || ctrl == m_lblHint);
        SetTextColor(dc, dim ? kTextDim : kTextMain);
        return reinterpret_cast<LRESULT>(dim ? g_brWindow : g_brPanel);
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kTextMain);
        SetBkColor(dc, kBgInput);
        return reinterpret_cast<LRESULT>(g_brInput);
    }
    case WM_DPICHANGED: {
        // Rebuild every control for the new DPI. Unsaved control edits are discarded
        // (the dock items list is kept - it lives in m_items).
        const RECT* const r = reinterpret_cast<const RECT*>(lParam);
        m_dpi = HIWORD(wParam) ? HIWORD(wParam) : 96;
        SetWindowPos(m_hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        DestroyControls();
        CreateFont();
        CreateControls();
        LoadFromConfig();
        ShowTab(m_tab);
        return 0;
    }
    case WM_NOTIFY: {
        auto* nmhdr = reinterpret_cast<NMHDR*>(lParam);
        if (nmhdr->code == NM_CUSTOMDRAW &&
            (nmhdr->hwndFrom == m_trMargin || nmhdr->hwndFrom == m_trHideDelay ||
             nmhdr->hwndFrom == m_trIconSize || nmhdr->hwndFrom == m_trSpacing ||
             nmhdr->hwndFrom == m_trRadius || nmhdr->hwndFrom == m_trOpacity ||
             nmhdr->hwndFrom == m_trMaxMag || nmhdr->hwndFrom == m_trRange ||
             nmhdr->hwndFrom == m_trDockLength)) {
            auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                PaintTrackbarPart(nmhdr->hwndFrom, cd);
                return CDRF_SKIPDEFAULT;
            }
            return CDRF_DODEFAULT;
        }
        if (nmhdr->idFrom == IDC_TAB && nmhdr->code == TCN_SELCHANGE) {
            ShowTab(static_cast<Tab>(std::clamp(TabCtrl_GetCurSel(m_tabCtrl), 0, TabCount - 1)));
            return 0;
        }
        if (nmhdr->idFrom == IDC_LIST_ITEMS) {
            if (nmhdr->code == LVN_ITEMCHANGED) UpdateItemsButtons();
            if (nmhdr->code == NM_DBLCLK) {
                auto* nmia = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                if (nmia->iItem >= 0) EditItemDialog(static_cast<size_t>(nmia->iItem));
            }
            return 0;
        }
        break;
    }
    case WM_HSCROLL: {
        const HWND tr = reinterpret_cast<HWND>(lParam);
        auto upd = [&](HWND t, HWND lbl, const wchar_t* unit, int scale = 1, int div = 1) {
            if (tr == t) SetWndText(lbl, LabelInt(TrackPos(t) * scale / div, unit));
        };
        upd(m_trMargin, m_lblMargin, L" px");
        upd(m_trHideDelay, m_lblHideDelay, L" ms", 50);
        upd(m_trIconSize, m_lblIconSize, L" px");
        upd(m_trSpacing, m_lblSpacing, L" px");
        upd(m_trRadius, m_lblRadius, L" px");
        upd(m_trOpacity, m_lblOpacity, L" %");
        upd(m_trMaxMag, m_lblMaxMag, L" %");
        upd(m_trDockLength, m_lblDockLength, L" DIP", 10);
        if (tr == m_trRange) {
            wchar_t buf[32];
            swprintf(buf, 32, L"%.1f icons", TrackPos(m_trRange) / 10.0);
            SetWndText(m_lblRange, buf);
        }
        ApplyLive();                     // the slider moves the dock with it
        return 0;
    }
    case WM_TIMER:
        if (wParam == kTimerLiveSave) { FlushLiveSave(); return 0; }
        break;
    case WM_DRAWITEM: {
        const auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (dis && dis->CtlType == ODT_BUTTON) {
            DrawModernControl(*dis, dis->CtlID == IDC_BTN_OK);   // "Done" is the primary action
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORBTN: {              // background of the owner-drawn buttons (see WM_DRAWITEM)
        return reinterpret_cast<LRESULT>(g_brPanel);
    }
    case WM_CTLCOLORLISTBOX: {          // the drop-down list of every combo box
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kTextMain);
        SetBkColor(dc, kBgDropdown);
        return reinterpret_cast<LRESULT>(g_brDropdown);
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        // Live preview: a toggle or a selection is pushed to the dock as soon as the
        // control-specific handling below has run (so the alignment list is already
        // relabelled, the auto-hide slider already enabled, ...), on every return path.
        struct LiveGuard {
            SettingsWindow* w;
            bool on;
            ~LiveGuard() { if (on && w) w->ApplyLive(); }
        } live{ this, (code == CBN_SELCHANGE &&
                       (reinterpret_cast<HWND>(lParam) == m_cmbMonitor ||
                        reinterpret_cast<HWND>(lParam) == m_cmbPosition ||
                        reinterpret_cast<HWND>(lParam) == m_cmbAlignment ||
                        reinterpret_cast<HWND>(lParam) == m_cmbTheme ||
                        reinterpret_cast<HWND>(lParam) == m_cmbDockLengthMode)) ||
                       (code == BN_CLICKED && IsAutoCheckbox(reinterpret_cast<HWND>(lParam))) };
        // Owner-drawn checkboxes store and toggle their own state.
        const HWND ctrl = reinterpret_cast<HWND>(lParam);
        if (code == BN_CLICKED && IsCheckControl(ctrl)) {
            Check(ctrl, !IsChecked(ctrl));
        }
        if (id == IDC_BTN_OK || id == IDOK) {              // Done: keep what was applied live
            if (SaveToConfig()) Close();
            return 0;
        }
        if (id == IDC_BTN_CANCEL || id == IDCANCEL) {      // undo every live change, then close
            if (m_liveDirty) RevertToSnapshot();
            Close();
            return 0;
        }
        if (id == IDC_BTN_BACKUP) { DoBackup(); return 0; }
        if (id == IDC_BTN_RESET) { DoReset(); return 0; }
        if (id >= IDC_SYSAPP_FIRST && id < IDC_SYSAPP_FIRST + static_cast<int>(SystemAppCount())) {
            const size_t idx = static_cast<size_t>(id - IDC_SYSAPP_FIRST);
            DockItemConfig item;
            const SystemApp* apps = SystemApps();
            if (ShortcutManager::CreateItemFromTarget(apps[idx].target, apps[idx].name, item)) {
                const int sel = Selected_itemIndex();
                const int at = (sel >= 0) ? sel + 1 : static_cast<int>(m_items.size());
                m_items.insert(m_items.begin() + at, std::move(item));
                RefreshItemsList();
                ListView_SetItemState(m_listItems, at, LVIS_SELECTED, LVIS_SELECTED);
                ApplyLive();
            } else {
                MessageBoxW(m_hwnd, (std::wstring(apps[idx].name) + L" is not available on this system.").c_str(),
                            L"NativeDock", MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        }
        if (id == IDC_CHK_AUTOHIDE && code == BN_CLICKED) {
            const bool on = IsChecked(m_chkAutoHide);
            EnableWindow(m_trHideDelay, on);
            EnableWindow(m_lblHideDelay, on);
            return 0;
        }
        if (id == IDC_CMB_DOCK_LENGTH_MODE && code == CBN_SELCHANGE) {
            const bool manual = ComboSel(m_cmbDockLengthMode) == 1;
            EnableWindow(m_trDockLength, manual);
            EnableWindow(m_lblDockLength, manual);
            return 0;
        }
        if (id == IDC_CMB_POSITION && code == CBN_SELCHANGE) {
            // Relabel the alignment choices for vertical docks.
            const bool vertical = ComboSel(m_cmbPosition) != 0;
            SendMessageW(m_cmbAlignment, CB_RESETCONTENT, 0, 0);
            ComboAdd(m_cmbAlignment, vertical ? L"Top" : L"Left");
            ComboAdd(m_cmbAlignment, L"Center");
            ComboAdd(m_cmbAlignment, vertical ? L"Bottom" : L"Right");
            ComboSel(m_cmbAlignment, static_cast<int>(m_config.Settings().alignment));
            InvalidateRect(m_cmbAlignment, nullptr, FALSE);
            return 0;
        }
        switch (id) {
        case IDC_BTN_ADDAPP: case IDC_BTN_ADDSYS: case IDC_BTN_ADDSEP: case IDC_BTN_EDIT:
        case IDC_BTN_CHANGEICON: case IDC_BTN_REMOVE: case IDC_BTN_UP: case IDC_BTN_DOWN:
            if (code == BN_CLICKED) OnItemsCommand(id);
            return 0;
        default:
            break;
        }
        return 0;
    }
    case WM_CLOSE:
        Close();
        return 0;
    case WM_NCDESTROY:
        m_hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

} // namespace NativeDock
