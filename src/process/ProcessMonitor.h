#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace NativeDock {

struct AppWindow {
    HWND hwnd = nullptr;
    std::wstring title;
};

struct RunningApp {
    DWORD pid = 0;
    std::wstring exePath;        // full path (may be empty when inaccessible)
    std::wstring exeName;        // lower-case file name, e.g. "chrome.exe"
    std::wstring displayName;    // FileDescription or exe name without extension
    bool isStoreApp = false;
    std::wstring packageFamily;  // for store apps, e.g. Microsoft.WindowsCalculator_8wekyb3d8bbwe
    std::vector<AppWindow> windows;
};

// Tracks processes (for the running indicator) and applications that own visible
// top-level windows (for the macOS-style "running apps" section of the dock).
class ProcessMonitor {
public:
    void Refresh();

    const std::vector<RunningApp>& Apps() const { return m_apps; }

    // Index into Apps() of the running app matching the item, or -1.
    int FindAppForItem(const DockItemConfig& item) const;
    // True when any process matching the item exists (even without windows).
    bool IsItemRunning(const DockItemConfig& item) const;
    bool IsExeRunning(const std::wstring& exePath) const;

    // Extracts "<Name>_<PublisherId>" from a WindowsApps package full name.
    static std::wstring PackageFamilyFromPath(const std::wstring& exePath);

private:
    struct ProcInfo {
        std::wstring name;   // lower-case
    };

    std::unordered_map<DWORD, ProcInfo> m_procs;
    std::vector<RunningApp> m_apps;

    void BuildApps();
    static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam);
    static BOOL CALLBACK EnumChildProc(HWND hwnd, LPARAM lParam);
};

} // namespace NativeDock
