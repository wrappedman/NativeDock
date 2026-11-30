#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"

#include <string>
#include <vector>

namespace NativeDock {

struct MonitorInfo {
    HMONITOR handle = nullptr;
    RECT workArea{};       // excludes taskbar
    RECT monitorArea{};    // full screen
    UINT dpi = 96;
    bool primary = false;
    std::wstring device;   // e.g. "\\.\DISPLAY1" (diagnostics)
};

// Where the dock *pill* sits inside the dock *window* (which also hosts the tooltip
// strip, the magnification overflow and the drop shadow — all transparent).
struct DockPlacement {
    int width = 0;            // window size (pixels)
    int height = 0;
    int pillLeftOffset = 0;   // pill.left  - window.left
    int pillTopOffset = 0;    // pill.top   - window.top
    int pillRightOffset = 0;  // window.right - pill.right
    int pillBottomOffset = 0; // window.bottom - pill.bottom
};

class DisplayManager {
public:
    static std::vector<MonitorInfo> EnumerateMonitors();
    static MonitorInfo GetMonitorByIndex(int index);
    static MonitorInfo GetMonitorForWindow(HWND hwnd);
    static UINT DpiForMonitor(HMONITOR monitor);

    // Computes the window rectangle such that the *pill* sits on the requested edge of the
    // monitor's work area. Window margins (shadow / tooltip strip) may extend past the screen.
    static RECT CalculateDockRect(const MonitorInfo& mon, const DockPlacement& placement,
                                  DockPosition position, DockAlignment alignment, int marginPx);

    // Length (px) available along the dock axis for the pill on the given monitor.
    static int AvailableAlong(const MonitorInfo& mon, DockPosition position, int marginPx);
};

} // namespace NativeDock
