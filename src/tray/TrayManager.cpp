#include "common/WinCompat.h"
#include "tray/TrayManager.h"
#include "util/Logger.h"

namespace NativeDock {

TrayManager::~TrayManager() {
    Shutdown();
}

bool TrayManager::Initialize(HWND hwnd, HINSTANCE hInstance) {
    m_nid = NOTIFYICONDATAW{};
    m_nid.cbSize = sizeof(NOTIFYICONDATAW);
    m_nid.hWnd = hwnd;
    m_nid.uID = 1;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    m_nid.uCallbackMessage = WM_TRAYICON;
    m_nid.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    if (!m_nid.hIcon) m_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(m_nid.szTip, L"NativeDock");

    m_added = Shell_NotifyIconW(NIM_ADD, &m_nid) != FALSE;
    if (!m_added) {
        ND_LOGW(L"Shell_NotifyIcon(NIM_ADD) failed");
    }
    return m_added;
}

bool TrayManager::Reinitialize(HWND hwnd, HINSTANCE hInstance) {
    Shutdown();
    return Initialize(hwnd, hInstance);
}

void TrayManager::Shutdown() {
    if (m_added) {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        m_added = false;
    }
}

} // namespace NativeDock
