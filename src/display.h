#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace eyetimer {

struct MonitorInfo {
    HMONITOR handle = nullptr;
    std::wstring deviceName;
    RECT rect{};
    RECT work{};
    float scale = 1.0f;
    bool primary = false;
};

std::vector<MonitorInfo> enumerateMonitors();
bool isPhysicalDisplay(const std::wstring& deviceName);
std::vector<MonitorInfo> getPopupMonitors(bool* usedFallback = nullptr);

const MonitorInfo* primaryMonitor(const std::vector<MonitorInfo>& monitors);
const MonitorInfo* monitorByDevice(const std::vector<MonitorInfo>& monitors, const std::wstring& deviceName);
RECT virtualDesktopBounds(const std::vector<MonitorInfo>& monitors);

} // namespace eyetimer
