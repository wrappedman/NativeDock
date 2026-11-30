#include "common/WinCompat.h"
#include "display/DisplayManager.h"
#include "util/Logger.h"

#include <shellscalingapi.h>
#include <algorithm>

namespace NativeDock {

namespace {

BOOL CALLBACK MonitorEnumProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMonitor, &mi)) {
        MonitorInfo info;
        info.handle = hMonitor;
        info.workArea = mi.rcWork;
        info.monitorArea = mi.rcMonitor;
        info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        info.device = mi.szDevice;
        info.dpi = DisplayManager::DpiForMonitor(hMonitor);
        list->push_back(info);
    }
    return TRUE;
}

} // namespace

UINT DisplayManager::DpiForMonitor(HMONITOR monitor) {
    UINT dpiX = 96, dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0) {
        return dpiX;
    }
    HDC dc = GetDC(nullptr);
    int dpi = 96;
    if (dc) {
        dpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
    }
    return static_cast<UINT>(dpi > 0 ? dpi : 96);
}

std::vector<MonitorInfo> DisplayManager::EnumerateMonitors() {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, reinterpret_cast<LPARAM>(&monitors));
    // Primary monitor first — gives a stable, user-meaningful "monitor 1".
    std::stable_sort(monitors.begin(), monitors.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        return a.primary && !b.primary;
    });
    return monitors;
}

MonitorInfo DisplayManager::GetMonitorByIndex(int index) {
    auto monitors = EnumerateMonitors();
    if (monitors.empty()) {
        MonitorInfo fallback;
        fallback.workArea = { 0, 0, 1920, 1040 };
        fallback.monitorArea = { 0, 0, 1920, 1080 };
        fallback.dpi = 96;
        fallback.primary = true;
        return fallback;
    }
    if (index < 0 || index >= static_cast<int>(monitors.size())) {
        return monitors[0];
    }
    return monitors[index];
}

MonitorInfo DisplayManager::GetMonitorForWindow(HWND hwnd) {
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    std::vector<MonitorInfo> monitors = EnumerateMonitors();
    for (const auto& m : monitors) {
        if (m.handle == mon) return m;
    }
    return GetMonitorByIndex(0);
}

int DisplayManager::AvailableAlong(const MonitorInfo& mon, DockPosition position, int marginPx) {
    const RECT& w = mon.workArea;
    if (position == DockPosition::Bottom) {
        return (w.right - w.left) - 2 * marginPx;
    }
    return (w.bottom - w.top) - 2 * marginPx;
}

RECT DisplayManager::CalculateDockRect(const MonitorInfo& mon, const DockPlacement& p,
                                       DockPosition position, DockAlignment alignment, int marginPx) {
    const RECT& w = mon.workArea;
    const int workW = w.right - w.left;
    const int workH = w.bottom - w.top;

    // Positions the window along the dock's axis so that the pill honours the alignment.
    // startOff/endOff are the distances from the window edges to the pill along that axis.
    auto placeAlong = [&](int workStart, int workLen, int startOff, int endOff, int windowLen) -> int {
        switch (alignment) {
        case DockAlignment::Left:
            return workStart + marginPx - startOff;
        case DockAlignment::Right:
            return workStart + workLen - marginPx + endOff - windowLen;
        case DockAlignment::Center:
        default:
            return workStart + (workLen - windowLen) / 2;
        }
    };

    int x = w.left;
    int y = w.top;

    if (position == DockPosition::Bottom) {
        // Pill bottom edge sits `marginPx` above the work-area bottom.
        y = w.bottom - marginPx + p.pillBottomOffset - p.height;
        x = placeAlong(w.left, workW, p.pillLeftOffset, p.pillRightOffset, p.width);
    } else if (position == DockPosition::Left) {
        x = w.left + marginPx - p.pillLeftOffset;
        y = placeAlong(w.top, workH, p.pillTopOffset, p.pillBottomOffset, p.height);
    } else { // Right
        x = w.right - marginPx + p.pillRightOffset - p.width;
        y = placeAlong(w.top, workH, p.pillTopOffset, p.pillBottomOffset, p.height);
    }

    return { x, y, x + p.width, y + p.height };
}

} // namespace NativeDock
