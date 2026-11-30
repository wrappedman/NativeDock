// Windows integration test: exercise real settings controls and live application callbacks.
// Uses a private temporary config directory, not the user's NativeDock config.
#include "common/WinCompat.h"
#include "settings/SettingsWindow.h"
#include <commctrl.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <filesystem>

using namespace NativeDock;

int main() {
    const auto temp = std::filesystem::temp_directory_path() /
                      (L"NativeDock-settings-test-" + std::to_wstring(GetCurrentProcessId()));
    ConfigManager::SetBaseDirectoryOverride(temp);
    ConfigManager config;
    config.Settings().alignment = DockAlignment::Center;
    config.Settings().alwaysOnTop = true;
    assert(config.Items().size() >= 2);
    const auto first = config.Items()[0].targetPath;
    const auto second = config.Items()[1].targetPath;
    int applies = 0;
    {
        SettingsWindow settings(GetModuleHandleW(nullptr), config, [&] { ++applies; });
        settings.Show(nullptr);
        HWND window = settings.GetHwnd();
        assert(window);
        HWND check = GetDlgItem(window, 1003); // always on top
        assert(check);
        SendMessageW(check, BM_CLICK, 0, 0);
        assert(!config.Settings().alwaysOnTop && applies == 1);
        SendMessageW(check, BM_CLICK, 0, 0);
        assert(config.Settings().alwaysOnTop && applies == 2);
        assert(config.Settings().alignment == DockAlignment::Center);

        HWND tab = GetDlgItem(window, 1034);
        NMHDR changed{ tab, 1034, TCN_SELCHANGE };
        TabCtrl_SetCurSel(tab, 1);
        SendMessageW(window, WM_NOTIFY, 1034, reinterpret_cast<LPARAM>(&changed));
        HWND mode = GetDlgItem(window, 1041);
        HWND length = GetDlgItem(window, 1042);
        assert(mode && length && !IsWindowEnabled(length));
        SendMessageW(mode, CB_SETCURSEL, 1, 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(1041, CBN_SELCHANGE), reinterpret_cast<LPARAM>(mode));
        assert(!config.Settings().dockLengthAuto && IsWindowEnabled(length));
        SendMessageW(length, TBM_SETPOS, TRUE, 120);
        SendMessageW(window, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(length));
        assert(config.Settings().dockLength == 1200);
        SendMessageW(mode, CB_SETCURSEL, 0, 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(1041, CBN_SELCHANGE), reinterpret_cast<LPARAM>(mode));
        assert(config.Settings().dockLengthAuto && !IsWindowEnabled(length));
        assert(config.Settings().dockLength == 1200); // switching back must preserve the manual size
        SendMessageW(mode, CB_SETCURSEL, 1, 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(1041, CBN_SELCHANGE), reinterpret_cast<LPARAM>(mode));

        HWND list = GetDlgItem(window, 1022);
        TabCtrl_SetCurSel(tab, 3);
        SendMessageW(window, WM_NOTIFY, 1034, reinterpret_cast<LPARAM>(&changed));
        assert(IsWindowVisible(list));
        NMCUSTOMDRAW draw{};
        draw.hdr.hwndFrom = list;
        draw.hdr.idFrom = 1022;
        draw.hdr.code = NM_CUSTOMDRAW;
        draw.dwDrawStage = CDDS_PREPAINT;
        assert(SendMessageW(window, WM_NOTIFY, 1022, reinterpret_cast<LPARAM>(&draw)) == CDRF_DODEFAULT);
        ListView_SetItemState(list, 1, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        HWND up = GetDlgItem(window, 1029);
        assert(IsWindowEnabled(up));
        SendMessageW(up, BM_CLICK, 0, 0);
        assert(config.Items()[0].targetPath == second && config.Items()[1].targetPath == first);
        assert(config.Settings().alignment == DockAlignment::Center);
        HWND down = GetDlgItem(window, 1030);
        assert(IsWindowEnabled(down));
        SendMessageW(down, BM_CLICK, 0, 0);
        assert(config.Items()[0].targetPath == first && config.Items()[1].targetPath == second);
        HWND indicator = GetDlgItem(window, 1031);
        const bool previous = config.Settings().showRunningIndicators;
        SendMessageW(indicator, BM_CLICK, 0, 0);
        assert(config.Settings().showRunningIndicators != previous);
        // Even a transiently empty combo must not silently change centered alignment.
        SendMessageW(GetDlgItem(window, 1006), CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
        SendMessageW(GetDlgItem(window, 1025), BM_CLICK, 0, 0);
        assert(config.Settings().alignment == DockAlignment::Center);
        settings.Close();
    }
    ConfigManager reloaded;
    assert(reloaded.Load());
    assert(!reloaded.Settings().dockLengthAuto && reloaded.Settings().dockLength == 1200);
    std::error_code ec;
    std::filesystem::remove_all(temp, ec);
    std::puts("test_settings_win: all checks passed");
}
