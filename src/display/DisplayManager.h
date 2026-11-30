#pragma once

#include "../config/ConfigManager.h"
#include <windows.h>
#include <vector>

namespace NativeDock {

struct MonitorInfoEx {
    HMONITOR handle = nullptr;
    RECT workArea{};
    RECT monitorArea{};
    UINT dpi = 96;
};

class DisplayManager {
public:
    static std::vector<MonitorInfoEx> EnumerateMonitors();
    static MonitorInfoEx GetMonitorByIndex(int index);
    static RECT CalculateDockRect(
        const MonitorInfoEx& mon,
        int dockWidth,
        int dockHeight,
        DockPosition position,
        DockAlignment alignment,
        int marginPx
    );
};

} // namespace NativeDock
