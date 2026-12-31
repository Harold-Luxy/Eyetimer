#include "display.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <cstdint>

namespace eyetimer {
namespace {

constexpr DWORD kDisplayDeviceAttachedToDesktop = 0x00000001;
constexpr DWORD kDisplayDeviceMirroringDriver = 0x00000008;
constexpr DWORD kDisplayDeviceRemote = 0x04000000;

float effectiveScaleForMonitor(HMONITOR monitor) {
    UINT dpiX = 96;
    UINT dpiY = 96;
    if (monitor && SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0)
        return (float)dpiX / 96.0f;
    UINT dpi = GetDpiForSystem();
    if (dpi == 0) dpi = 96;
    return (float)dpi / 96.0f;
}

BOOL CALLBACK enumerateMonitorProc(HMONITOR monitor, HDC, LPRECT, LPARAM lParam) {
    auto* monitors = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;

    MonitorInfo item;
    item.handle = monitor;
    item.deviceName = info.szDevice;
    item.rect = info.rcMonitor;
    item.work = info.rcWork;
    item.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    item.scale = effectiveScaleForMonitor(monitor);
    monitors->push_back(std::move(item));
    return TRUE;
}

} // namespace

std::vector<MonitorInfo> enumerateMonitors() {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, enumerateMonitorProc, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

bool isPhysicalDisplay(const std::wstring& deviceName) {
    if (deviceName.empty()) return false;

    for (DWORD index = 0;; ++index) {
        DISPLAY_DEVICEW device{};
        device.cb = sizeof(device);
        if (!EnumDisplayDevicesW(nullptr, index, &device, 0)) break;
        if (_wcsicmp(device.DeviceName, deviceName.c_str()) != 0) continue;

        DWORD flags = device.StateFlags;
        if ((flags & kDisplayDeviceAttachedToDesktop) == 0) return false;
        if ((flags & kDisplayDeviceMirroringDriver) != 0) return false;
        if ((flags & kDisplayDeviceRemote) != 0) return false;

        std::wstring id = device.DeviceID;
        if (_wcsnicmp(id.c_str(), L"ROOT\\", 5) == 0 ||
            _wcsnicmp(id.c_str(), L"SWD\\", 4) == 0)
            return false;
        return true;
    }
    return false;
}

std::vector<MonitorInfo> getPopupMonitors(bool* usedFallback) {
    std::vector<MonitorInfo> all = enumerateMonitors();
    std::vector<MonitorInfo> physical;
    physical.reserve(all.size());
    for (const MonitorInfo& monitor : all) {
        if (isPhysicalDisplay(monitor.deviceName)) physical.push_back(monitor);
    }
    if (!physical.empty()) {
        if (usedFallback) *usedFallback = false;
        return physical;
    }
    if (usedFallback) *usedFallback = true;
    return all;
}

const MonitorInfo* primaryMonitor(const std::vector<MonitorInfo>& monitors) {
    for (const MonitorInfo& monitor : monitors) {
        if (monitor.primary) return &monitor;
    }
    return monitors.empty() ? nullptr : &monitors[0];
}

const MonitorInfo* monitorByDevice(const std::vector<MonitorInfo>& monitors, const std::wstring& deviceName) {
    for (const MonitorInfo& monitor : monitors) {
        if (_wcsicmp(monitor.deviceName.c_str(), deviceName.c_str()) == 0) return &monitor;
    }
    return nullptr;
}

RECT virtualDesktopBounds(const std::vector<MonitorInfo>& monitors) {
    if (monitors.empty()) {
        RECT fallback{};
        fallback.right = GetSystemMetrics(SM_CXSCREEN);
        fallback.bottom = GetSystemMetrics(SM_CYSCREEN);
        return fallback;
    }
    RECT bounds = monitors[0].rect;
    for (size_t i = 1; i < monitors.size(); ++i) {
        bounds.left = std::min(bounds.left, monitors[i].rect.left);
        bounds.top = std::min(bounds.top, monitors[i].rect.top);
        bounds.right = std::max(bounds.right, monitors[i].rect.right);
        bounds.bottom = std::max(bounds.bottom, monitors[i].rect.bottom);
    }
    return bounds;
}

} // namespace eyetimer
