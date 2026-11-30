#include "DisplayManager.h"

#include <shellscalingapi.h>

namespace NativeDock {

namespace {

BOOL CALLBACK MonitorEnumProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorInfoEx>*>(lParam);
    MONITORINFO mi{};
    mi.cbSize = sizeof(MONITORINFO);
    if (GetMonitorInfoW(hMonitor, &mi)) {
        MonitorInfoEx info;
        info.handle = hMonitor;
        info.workArea = mi.rcWork;
        info.monitorArea = mi.rcMonitor;

        UINT dpiX = 96, dpiY = 96;
        if (SUCCEEDED(GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
            info.dpi = dpiX;
        }
        list->push_back(info);
    }
    return TRUE;
}

} // namespace

std::vector<MonitorInfoEx> DisplayManager::EnumerateMonitors() {
    std::vector<MonitorInfoEx> monitors;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

MonitorInfoEx DisplayManager::GetMonitorByIndex(int index) {
    auto monitors = EnumerateMonitors();
    if (monitors.empty()) {
        MonitorInfoEx fallback;
        fallback.workArea = { 0, 0, 1920, 1040 };
        fallback.monitorArea = { 0, 0, 1920, 1080 };
        fallback.dpi = 96;
        return fallback;
    }
    if (index < 0 || index >= static_cast<int>(monitors.size())) {
        return monitors[0];
    }
    return monitors[index];
}

RECT DisplayManager::CalculateDockRect(
    const MonitorInfoEx& mon,
    int dockWidth,
    int dockHeight,
    DockPosition position,
    DockAlignment alignment,
    int marginPx
) {
    const RECT& w = mon.workArea;
    const int workW = w.right - w.left;
    const int workH = w.bottom - w.top;

    int x = w.left;
    int y = w.top;

    if (position == DockPosition::Bottom) {
        y = w.bottom - dockHeight - marginPx;
        switch (alignment) {
        case DockAlignment::Left:
            x = w.left + marginPx;
            break;
        case DockAlignment::Right:
            x = w.right - dockWidth - marginPx;
            break;
        case DockAlignment::Center:
        default:
            x = w.left + (workW - dockWidth) / 2;
            break;
        }
    } else if (position == DockPosition::Left) {
        x = w.left + marginPx;
        switch (alignment) {
        case DockAlignment::Left:
            y = w.top + marginPx;
            break;
        case DockAlignment::Right:
            y = w.bottom - dockHeight - marginPx;
            break;
        case DockAlignment::Center:
        default:
            y = w.top + (workH - dockHeight) / 2;
            break;
        }
    } else { // Right
        x = w.right - dockWidth - marginPx;
        switch (alignment) {
        case DockAlignment::Left:
            y = w.top + marginPx;
            break;
        case DockAlignment::Right:
            y = w.bottom - dockHeight - marginPx;
            break;
        case DockAlignment::Center:
        default:
            y = w.top + (workH - dockHeight) / 2;
            break;
        }
    }

    return { x, y, x + dockWidth, y + dockHeight };
}

} // namespace NativeDock
