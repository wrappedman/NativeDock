#pragma once

#include "common/WinCompat.h"

#include <string>
#include <vector>

namespace NativeDock::Platform {

// --- Taskbar ----------------------------------------------------------------
// Hides/shows every Shell_TrayWnd / Shell_SecondaryTrayWnd window (Windows 11 creates
// one per monitor). Safe to call repeatedly.
void SetTaskbarsVisible(bool visible);

// --- Window helpers -----------------------------------------------------------
// Restores (if minimized), brings to top and activates a window owned by another
// process, working around the foreground lock via AttachThreadInput.
bool ActivateWindow(HWND hwnd);
// Makes `hwnd` the foreground window even if the calling thread does not own the
// foreground (needed so popup menus of a WS_EX_NOACTIVATE window dismiss correctly).
void BringToForeground(HWND hwnd);

// Posts WM_CLOSE to every top-level window of a process (graceful "Quit").
void CloseProcessWindows(DWORD pid);

std::vector<HWND> TopLevelWindowsOfProcess(DWORD pid);

std::wstring ClassNameOf(HWND hwnd);
bool IsCloaked(HWND hwnd);          // DWMWA_CLOAKED (virtual desktop / UWP suspended)

// --- Process info ----------------------------------------------------------------
std::wstring ExePathFromPid(DWORD pid);          // full path or empty
std::wstring FileDescription(const std::wstring& exePath);  // version resource "FileDescription" (cached)

// --- Shell helpers ---------------------------------------------------------------
void OpenStartMenu();                 // synthesizes the Win key (no public API exists)
void ToggleShowDesktop();             // synthesizes Win+D
void ShowInFolder(const std::wstring& path);   // Explorer with the item selected
void OpenFolder(const std::wstring& dir);
void OpenWithDefault(const std::wstring& path);
bool SetStartWithWindows(bool enable);          // HKCU\...\Run, properly quoted path
bool GetStartWithWindows();

// --- System state ----------------------------------------------------------------
bool SystemUsesLightTheme();          // HKCU\...\Personalize\AppsUseLightTheme
bool IsWindows11OrLater();
std::wstring WindowsVersion();        // "major.minor.build" via ntdll!RtlGetVersion (no manifest lie)
bool IsRemoteSession();               // GetSystemMetrics(SM_REMOTESESSION): RDP / shadow session

} // namespace NativeDock::Platform
