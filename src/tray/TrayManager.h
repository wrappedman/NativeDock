#pragma once

#include "common/WinCompat.h"
#include <shellapi.h>

namespace NativeDock {

constexpr UINT WM_TRAYICON = WM_APP + 101;
constexpr UINT ID_TRAY_SETTINGS = 40001;
constexpr UINT ID_TRAY_ADD_APP = 40002;
constexpr UINT ID_TRAY_ADD_SEP = 40003;
constexpr UINT ID_TRAY_RELOAD = 40004;
constexpr UINT ID_TRAY_EXIT = 40005;
constexpr UINT ID_TRAY_TOGGLE_DOCK = 40006;

class TrayManager {
public:
    TrayManager() = default;
    ~TrayManager();

    bool Initialize(HWND hwnd, HINSTANCE hInstance);
    void Shutdown();
    // Explorer restarted (TaskbarCreated): the icon must be registered again.
    bool Reinitialize(HWND hwnd, HINSTANCE hInstance);

private:
    NOTIFYICONDATAW m_nid{};
    bool m_added = false;
};

} // namespace NativeDock
