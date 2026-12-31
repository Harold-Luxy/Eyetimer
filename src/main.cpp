#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dbt.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

#include "config.h"
#include "display.h"
#include "eye_timer_core.h"
#include "log.h"
#include "render.h"

namespace {

using namespace eyetimer;

const wchar_t* kHostClass = L"EyeTimerHost";
const wchar_t* kOverlayClass = L"EyeTimerOverlay";
const wchar_t* kPopupClass = L"EyeTimerPopup";
const wchar_t* kSettingsClass = L"EyeTimerSettings";
const wchar_t* kMutexName = L"Local\\EyeTimer.SingleInstance";
const UINT kAppIconId = 101;
constexpr UINT WM_APP_TRAY = WM_APP + 20;
constexpr UINT_PTR kTrayId = 1;
constexpr UINT_PTR kTickTimerId = 1;
constexpr UINT_PTR kDisplayRefreshTimerId = 2;
constexpr UINT_PTR kOverlayTopmostTimerId = 3;
constexpr UINT_PTR kOverlayDragTimerId = 4;
constexpr UINT kCmdToggleOverlay = 4001;
constexpr UINT kCmdToggleAutostart = 4002;
constexpr UINT kCmdSettings = 4003;
constexpr UINT kCmdReloadConfig = 4004;
constexpr UINT kCmdExit = 4005;
constexpr int kSetReadButtonId = 4101;
constexpr int kSetFocusLabelId = 4111;
constexpr int kSetFocusEditId = 4112;
constexpr int kSetIdleLabelId = 4113;
constexpr int kSetIdleEditId = 4114;
constexpr int kSetRestLabelId = 4115;
constexpr int kSetRestEditId = 4116;
constexpr int kSetStatusId = 4117;
constexpr int kSetErrorId = 4118;
constexpr float kSetClientWidthDip = 367.0f;
constexpr float kSetClientHeightDip = 324.0f;
const DWORD kSettingsStyle = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
const DWORD kSettingsExStyle = WS_EX_CONTROLPARENT;
const wchar_t* kRunKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kRunValueName = L"EyeTimer";
const GUID kMonitorInterfaceGuid = {
    0xe6f07b5f, 0xee97, 0x4a90, {0xb0, 0x76, 0x33, 0xf5, 0x7b, 0xf4, 0xea, 0xa7}};

struct PopupWindow {
    HWND hwnd = nullptr;
    std::wstring deviceName;
    RECT workArea{};
    float scale = 1.0f;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    RenderSurface surface;
    bool closeHover = false;
    bool trackingMouse = false;
};

struct SettingsWindowState {
    HWND window = nullptr;
    HWND focusLabel = nullptr;
    HWND focusEdit = nullptr;
    HWND idleLabel = nullptr;
    HWND idleEdit = nullptr;
    HWND restLabel = nullptr;
    HWND restEdit = nullptr;
    HWND readButton = nullptr;
    HWND statusText = nullptr;
    HWND errorText = nullptr;
    HWND cancelButton = nullptr;
    HWND saveButton = nullptr;
    HFONT labelFont = nullptr;
    HFONT editFont = nullptr;
    HFONT buttonFont = nullptr;
    float scale = 1.0f;
};

HINSTANCE g_hInstance = nullptr;
HWND g_host = nullptr;
HWND g_overlay = nullptr;
SettingsWindowState g_settings;
std::unique_ptr<ConfigStore> g_store;
std::unique_ptr<FocusEngine> g_engine;
std::vector<MonitorInfo> g_monitors;
std::vector<std::unique_ptr<PopupWindow>> g_popups;
bool g_popupsVisible = false;
bool g_running = false;
ULONGLONG g_lastTickMs = 0;
RenderSurface g_overlaySurface;
std::wstring g_overlayRenderedText;
unsigned int g_overlayRenderedColor = 0;
float g_overlayRenderedScale = 0.0f;
bool g_overlayContentValid = false;
bool g_overlayWindowVisible = false;
bool g_overlayDragging = false;
bool g_overlayRefreshPending = false;
int g_overlayDragOffsetX = 0;
int g_overlayDragOffsetY = 0;
bool g_overlayDragTimerActive = false;
bool g_trayAdded = false;
std::wstring g_trayTooltip;
HICON g_iconBig = nullptr;
HICON g_iconSmall = nullptr;
HICON g_trayIcon = nullptr;
bool g_iconBigOwned = false;
bool g_iconSmallOwned = false;
UINT g_msgTaskbarCreated = 0;
HDEVNOTIFY g_deviceNotification = nullptr;
bool g_sessionNotificationRegistered = false;
HBRUSH g_settingsWhiteBrush = nullptr;
std::wstring g_startupConfigError;
std::wstring g_startupAutostartError;

static void UpdateUi(long long now, bool forceOverlay);
static void UpdateOverlay(bool force);
static void HideOverlayWindow();
static void ApplyOverlayVisibility();
static void ScheduleDisplayRefresh();
static void RefreshDisplayConfiguration(const wchar_t* reason, std::wstring* summary);
static void HandleAway(const wchar_t* reason);
static void OnTick();
static void OnPopupDismissedByUser();
static void OnTrayDoubleClick();
static void ShowOrRefocusOverlay();
static void OpenSettings();
static void RelayoutSettingsForContent();
static void ReloadConfig();
static void ToggleOverlay();
static void ToggleAutostart();
static void AddTrayIcon();
static void RemoveTrayIcon();
static void ShowTrayMenu();
static void ShowBalloon(const std::wstring& title, const std::wstring& text);
static LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK OverlayProc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK PopupProc(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK SettingsProc(HWND, UINT, WPARAM, LPARAM);

int DipToPx(float dip, float scale) {
    return (int)std::lround((double)dip * (double)scale);
}

long long CurrentIdleMs() {
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    if (!GetLastInputInfo(&info)) return 0;
    return (long long)(DWORD)(GetTickCount() - info.dwTime);
}

std::wstring FormatClock(long long remainingMs) {
    long long totalSeconds = (long long)std::ceil((double)std::max(0LL, remainingMs) / 1000.0);
    long long hours = totalSeconds / 3600;
    long long minutes = totalSeconds % 3600 / 60;
    long long seconds = totalSeconds % 60;
    wchar_t buffer[64] = {};
    if (hours > 0)
        _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%lld:%02lld:%02lld", hours, minutes, seconds);
    else
        _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%02lld:%02lld", minutes, seconds);
    return buffer;
}

unsigned int ColorFromConfig(const std::wstring& text, unsigned int fallback) {
    unsigned int value = 0;
    return parseColorString(text, value) ? value : fallback;
}

TimerConfig MakeTimerConfig() {
    const AppConfig& cfg = g_store->config();
    return TimerConfig::fromMinutesSeconds(cfg.focusMinutes, cfg.idleResetMinutes, cfg.restSeconds);
}

std::wstring NowTimeText() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buffer[32] = {};
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%02d:%02d:%02d",
                 st.wHour, st.wMinute, st.wSecond);
    return buffer;
}

std::wstring AutostartCommand() {
    wchar_t path[32768] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, _countof(path));
    if (n == 0 || n >= _countof(path)) return {};
    return L"\"" + std::wstring(path, n) + L"\"";
}

bool ReadAutostartValue(std::wstring& value) {
    value.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD bytes = 0;
    LONG result = RegQueryValueExW(key, kRunValueName, nullptr, &type, nullptr, &bytes);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) ||
        bytes <= sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
    result = RegQueryValueExW(key, kRunValueName, nullptr, &type, (BYTE*)&buffer[0], &bytes);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) return false;
    size_t end = buffer.find(L'\0');
    if (end != std::wstring::npos) buffer.resize(end);
    if (buffer.empty()) return false;
    value = buffer;
    return true;
}

bool IsAutostartEnabled() {
    std::wstring value;
    return ReadAutostartValue(value);
}

bool SetAutostart(bool enable, std::wstring& error) {
    error.clear();
    if (enable) {
        std::wstring command = AutostartCommand();
        if (command.empty()) {
            error = L"无法获取当前 exe 路径。";
            return false;
        }
        HKEY key = nullptr;
        LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0,
                                      KEY_SET_VALUE, nullptr, &key, nullptr);
        if (result != ERROR_SUCCESS) {
            error = L"无法打开开机自启注册表键（错误 " + std::to_wstring(result) + L"）。";
            return false;
        }
        result = RegSetValueExW(key, kRunValueName, 0, REG_SZ, (const BYTE*)command.c_str(),
                                (DWORD)((command.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        if (result != ERROR_SUCCESS) {
            error = L"写入开机自启注册表失败（错误 " + std::to_wstring(result) + L"）。";
            return false;
        }
        LogLine(L"autostart enabled: %ls", command.c_str());
        return true;
    }

    HKEY key = nullptr;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &key);
    if (result == ERROR_FILE_NOT_FOUND) {
        LogLine(L"autostart disabled (Run key absent)");
        return true;
    }
    if (result != ERROR_SUCCESS) {
        error = L"无法打开开机自启注册表键（错误 " + std::to_wstring(result) + L"）。";
        return false;
    }
    result = RegDeleteValueW(key, kRunValueName);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
        error = L"删除开机自启注册表项失败（错误 " + std::to_wstring(result) + L"）。";
        return false;
    }
    LogLine(L"autostart disabled");
    return true;
}

void ComputeOverlayState(long long now, std::wstring& text, unsigned int& color) {
    color = 0xFFFFFFFFu;
    if (!g_store || !g_engine) {
        text = L"待机";
        return;
    }
    const AppConfig& cfg = g_store->config();
    switch (g_engine->state()) {
        case TimerState::Focus:
            text = L"专注 " + FormatClock(g_engine->focusRemainingMs(now));
            color = ColorFromConfig(cfg.focusColor, 0xFFFFFFFFu);
            break;
        case TimerState::Rest: {
            long long remaining = g_engine->restRemainingMs(now);
            long long seconds = (long long)std::ceil((double)std::max(0LL, remaining) / 1000.0);
            text = L"望远 " + std::to_wstring(seconds) + L"S";
            color = ColorFromConfig(cfg.restColor, 0xFFFFE066u);
            break;
        }
        default:
            text = L"待机";
            color = ColorFromConfig(cfg.idleColor, 0xFF9E9E9Eu);
            break;
    }
}

void UpdateTrayTooltip(const std::wstring& text) {
    std::wstring tooltip = L"护眼定时器 · " + text;
    if (tooltip.size() > 63) tooltip.resize(63);
    if (tooltip == g_trayTooltip) return;
    g_trayTooltip = tooltip;
    if (!g_trayAdded || !g_host) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_host;
    nid.uID = (UINT)kTrayId;
    nid.uFlags = NIF_TIP;
    wcsncpy_s(nid.szTip, g_trayTooltip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void ShowBalloon(const std::wstring& title, const std::wstring& text) {
    if (!g_trayAdded || !g_host) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_host;
    nid.uID = (UINT)kTrayId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void AddTrayIcon() {
    if (!g_host) return;
    if (!g_trayIcon) g_trayIcon = g_iconSmall ? g_iconSmall : LoadIconW(nullptr, IDI_APPLICATION);
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_host;
    nid.uID = (UINT)kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_trayIcon;
    std::wstring tip = g_trayTooltip.empty() ? L"护眼定时器" : g_trayTooltip;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        if (!Shell_NotifyIconW(NIM_MODIFY, &nid)) {
            LogLine(L"tray icon add failed err=%lu", GetLastError());
            return;
        }
    }
    g_trayAdded = true;
    LogLine(L"tray icon added");
}

void RemoveTrayIcon() {
    if (!g_trayAdded || !g_host) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_host;
    nid.uID = (UINT)kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayAdded = false;
}

void ShowTrayMenu() {
    if (!g_store) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    bool overlayChecked = g_store->config().overlayEnabled;
    bool autostartChecked = IsAutostartEnabled();
    AppendMenuW(menu, MF_STRING | (overlayChecked ? MF_CHECKED : 0), kCmdToggleOverlay, L"显示小浮窗");
    AppendMenuW(menu, MF_STRING | (autostartChecked ? MF_CHECKED : 0), kCmdToggleAutostart, L"开机自启");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSettings, L"设置...");
    AppendMenuW(menu, MF_STRING, kCmdReloadConfig, L"重新加载配置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"退出");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_host);
    int command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                 pt.x, pt.y, 0, g_host, nullptr);
    PostMessageW(g_host, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (command) {
        case kCmdToggleOverlay: ToggleOverlay(); break;
        case kCmdToggleAutostart: ToggleAutostart(); break;
        case kCmdSettings: OpenSettings(); break;
        case kCmdReloadConfig: ReloadConfig(); break;
        case kCmdExit: PostMessageW(g_host, WM_CLOSE, 0, 0); break;
        default: break;
    }
}

void OnTrayDoubleClick() {
    if (!g_store) return;
    if (g_store->config().overlayEnabled) {
        ShowOrRefocusOverlay();
        LogLine(L"tray double-click -> reopen overlay");
    } else {
        OpenSettings();
        LogLine(L"tray double-click -> settings");
    }
}

void ToggleOverlay() {
    if (!g_store) return;
    bool previous = g_store->config().overlayEnabled;
    g_store->config().overlayEnabled = !previous;
    std::wstring error;
    if (!g_store->save(error)) {
        g_store->config().overlayEnabled = previous;
        ShowBalloon(L"保存配置失败", error);
        return;
    }
    ApplyOverlayVisibility();
    UpdateUi((long long)GetTickCount64(), false);
    LogLine(L"overlayEnabled=%d", g_store->config().overlayEnabled ? 1 : 0);
}

void ToggleAutostart() {
    if (!g_store) return;
    bool enable = !IsAutostartEnabled();
    std::wstring error;
    if (!SetAutostart(enable, error)) {
        ShowBalloon(L"开机自启设置失败", error);
        return;
    }
    bool previous = g_store->config().autostart;
    g_store->config().autostart = enable;
    if (!g_store->save(error)) {
        g_store->config().autostart = previous;
        std::wstring ignored;
        SetAutostart(previous, ignored);
        ShowBalloon(L"保存配置失败", error);
        return;
    }
    LogLine(L"autostart=%d", enable ? 1 : 0);
}

void ReloadConfig() {
    if (!g_store || !g_engine) return;
    std::wstring error;
    if (!g_store->tryReload(error)) {
        LogLine(L"reload failed: %ls", error.c_str());
        ShowBalloon(L"重新加载配置失败", error);
        return;
    }
    long long now = (long long)GetTickCount64();
    g_engine->updateConfig(MakeTimerConfig(), now);
    std::wstring autostartError;
    bool autostartOk = SetAutostart(g_store->config().autostart, autostartError);
    if (!autostartOk) {
        LogLine(L"autostart sync failed: %ls", autostartError.c_str());
        ShowBalloon(L"护眼定时器", L"开机自启设置失败：" + autostartError);
    }
    ApplyOverlayVisibility();
    UpdateUi(now, true);
    if (autostartOk) ShowBalloon(L"护眼定时器", L"配置已重新加载。");
    LogLine(L"config reloaded");
}

bool GetMonitorDeviceName(HMONITOR monitor, std::wstring& name) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return false;
    name = info.szDevice;
    return true;
}

const MonitorInfo* MonitorByHandle(HMONITOR monitor) {
    for (const MonitorInfo& item : g_monitors) {
        if (item.handle == monitor) return &item;
    }
    return nullptr;
}

const MonitorInfo* MonitorAtPoint(POINT pt) {
    HMONITOR handle = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    return MonitorByHandle(handle);
}

const MonitorInfo* FindOverlayMonitorForDips(float dipX, float dipY) {
    for (const MonitorInfo& monitor : g_monitors) {
        int x = (int)std::lround((double)dipX * monitor.scale);
        int y = (int)std::lround((double)dipY * monitor.scale);
        if (x >= monitor.rect.left && x < monitor.rect.right &&
            y >= monitor.rect.top && y < monitor.rect.bottom)
            return &monitor;
    }
    return nullptr;
}

void UpdatePopupGeometry(PopupWindow& popup, const MonitorInfo& monitor) {
    popup.deviceName = monitor.deviceName;
    popup.workArea = monitor.work;
    popup.scale = monitor.scale;
    popup.width = std::max(1, (int)std::nearbyint(kPopupWidthDip * monitor.scale));
    popup.height = std::max(1, (int)std::nearbyint(kPopupHeightDip * monitor.scale));
    popup.x = monitor.work.left + (monitor.work.right - monitor.work.left - popup.width) / 2;
    popup.y = monitor.work.top + (monitor.work.bottom - monitor.work.top - popup.height) / 2;
}

void RebuildPopupWindows(const std::vector<MonitorInfo>& monitors) {
    for (auto& popup : g_popups) {
        destroySurface(popup->surface);
        if (popup->hwnd && IsWindow(popup->hwnd)) DestroyWindow(popup->hwnd);
    }
    g_popups.clear();
    g_popupsVisible = false;

    for (const MonitorInfo& monitor : monitors) {
        auto popup = std::make_unique<PopupWindow>();
        UpdatePopupGeometry(*popup, monitor);
        popup->hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
            kPopupClass, L"护眼提醒", WS_POPUP,
            popup->x, popup->y, popup->width, popup->height,
            nullptr, nullptr, g_hInstance, nullptr);
        if (!popup->hwnd) {
            LogLine(L"popup create failed for %ls err=%lu", monitor.deviceName.c_str(), GetLastError());
            continue;
        }
        SetWindowLongPtrW(popup->hwnd, GWLP_USERDATA, (LONG_PTR)popup.get());
        g_popups.push_back(std::move(popup));
    }
    LogLine(L"popup pool prepared: %zu", g_popups.size());
}

bool SameDeviceSet(const std::vector<MonitorInfo>& monitors) {
    if (g_popups.size() != monitors.size()) return false;
    for (const MonitorInfo& monitor : monitors) {
        bool found = false;
        for (const auto& popup : g_popups) {
            if (_wcsicmp(popup->deviceName.c_str(), monitor.deviceName.c_str()) == 0) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

void EnsurePopupPool() {
    bool fallback = false;
    std::vector<MonitorInfo> monitors = getPopupMonitors(&fallback);
    if (fallback) LogLine(L"no physical display detected; fallback to all screens");
    if (!SameDeviceSet(monitors)) {
        RebuildPopupWindows(monitors);
        return;
    }
    for (const MonitorInfo& monitor : monitors) {
        for (auto& popup : g_popups) {
            if (_wcsicmp(popup->deviceName.c_str(), monitor.deviceName.c_str()) == 0) {
                UpdatePopupGeometry(*popup, monitor);
                break;
            }
        }
    }
}

bool RenderPopupContent(PopupWindow& popup) {
    if (!g_engine) return false;
    if (g_engine->state() == TimerState::Rest) {
        long long now = (long long)GetTickCount64();
        long long remaining = g_engine->restRemainingMs(now);
        long long total = g_engine->restTotalMs();
        int seconds = (int)std::ceil((double)std::max(0LL, remaining) / 1000.0);
        float percent = total > 0
            ? (float)std::clamp((double)remaining * 100.0 / (double)total, 0.0, 100.0)
            : 0.0f;
        return renderRestPopup(popup.surface, popup.scale, false, seconds, percent, popup.closeHover);
    }
    return renderRestPopup(popup.surface, popup.scale, true, 0, 0.0f, popup.closeHover);
}

void PresentPopup(PopupWindow& popup) {
    if (!popup.hwnd) return;
    presentLayeredWindow(popup.hwnd, popup.surface, popup.x, popup.y, true);
}

void RefreshPopupAppearance(PopupWindow& popup) {
    if (!popup.hwnd) return;
    if (!RenderPopupContent(popup)) return;
    PresentPopup(popup);
}

bool ShowRestPopups(long long now) {
    (void)now;
    EnsurePopupPool();
    if (g_popups.empty()) {
        g_popupsVisible = false;
        return false;
    }
    g_popupsVisible = true;
    for (auto& popup : g_popups) {
        popup->closeHover = false;
        popup->trackingMouse = false;
        RefreshPopupAppearance(*popup);
    }
    std::wstring anchors;
    for (const auto& popup : g_popups) {
        if (!anchors.empty()) anchors += L" | ";
        anchors += popup->deviceName + L" " + std::to_wstring(popup->x) + L"," +
                   std::to_wstring(popup->y) + L" " + std::to_wstring(popup->width) +
                   L"x" + std::to_wstring(popup->height);
    }
    LogLine(L"popup anchors: %ls", anchors.c_str());
    return true;
}

void SetPopupsAwaiting() {
    if (g_popups.empty()) {
        g_popupsVisible = false;
        return;
    }
    g_popupsVisible = true;
    for (auto& popup : g_popups) {
        RefreshPopupAppearance(*popup);
    }
}

void HidePopupsInternal() {
    for (auto& popup : g_popups) {
        if (popup->hwnd && IsWindow(popup->hwnd)) ShowWindow(popup->hwnd, SW_HIDE);
        destroySurface(popup->surface);
        popup->closeHover = false;
        popup->trackingMouse = false;
    }
    g_popupsVisible = false;
}

void OnPopupDismissedByUser() {
    if (!g_popupsVisible || !g_engine) return;
    long long now = (long long)GetTickCount64();
    if (g_engine->state() == TimerState::Rest) {
        g_engine->dismissRest(now);
        LogLine(L"rest dismissed by user -> Waiting");
    } else {
        LogLine(L"popup dismissed by user");
    }
    HidePopupsInternal();
    UpdateUi(now, false);
}

bool IsOverlayAutoX(const AppConfig& cfg) { return std::fabs(cfg.overlayX + 1.0f) < 0.0001f; }
bool IsOverlayAutoY(const AppConfig& cfg) { return std::fabs(cfg.overlayY + 1.0f) < 0.0001f; }

void SetOverlayDragTimer(bool enabled) {
    if (enabled && !g_overlayDragTimerActive) {
        SetTimer(g_host, kOverlayDragTimerId, 50, nullptr);
        g_overlayDragTimerActive = true;
    } else if (!enabled && g_overlayDragTimerActive) {
        KillTimer(g_host, kOverlayDragTimerId);
        g_overlayDragTimerActive = false;
    }
}

void HideOverlayWindow() {
    if (g_overlayWindowVisible && g_overlay) ShowWindow(g_overlay, SW_HIDE);
    g_overlayWindowVisible = false;
    g_overlayContentValid = false;
    g_overlayDragging = false;
    g_overlayRefreshPending = false;
    destroySurface(g_overlaySurface);
    SetOverlayDragTimer(false);
}

bool FindPopupForPoint(const POINT& pt, PopupWindow*& out) {
    HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    std::wstring deviceName;
    if (GetMonitorDeviceName(monitor, deviceName)) {
        for (auto& popup : g_popups) {
            if (_wcsicmp(popup->deviceName.c_str(), deviceName.c_str()) == 0) {
                out = popup.get();
                return true;
            }
        }
    }
    return false;
}

void PollOverlayDrag() {
    if (!g_overlay || !g_overlayWindowVisible || !g_store) return;
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

    if (!g_overlayDragging) {
        if (!ctrl || !leftDown) return;
        POINT pt{};
        GetCursorPos(&pt);
        RECT rect{};
        if (!GetWindowRect(g_overlay, &rect)) return;
        if (pt.x < rect.left || pt.x >= rect.right || pt.y < rect.top || pt.y >= rect.bottom)
            return;
        g_overlayDragging = true;
        g_overlayDragOffsetX = pt.x - rect.left;
        g_overlayDragOffsetY = pt.y - rect.top;
        return;
    }

    if (leftDown) {
        POINT pt{};
        GetCursorPos(&pt);
        SetWindowPos(g_overlay, HWND_TOPMOST, pt.x - g_overlayDragOffsetX,
                     pt.y - g_overlayDragOffsetY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }

    RECT rect{};
    if (GetWindowRect(g_overlay, &rect)) {
        UINT dpi = GetDpiForWindow(g_overlay);
        float scale = dpi > 0 ? (float)dpi / 96.0f : g_overlayRenderedScale;
        if (!(scale > 0.0f)) scale = 1.0f;
        auto roundOne = [](float value) { return std::round(value * 10.0f) / 10.0f; };
        g_store->config().overlayX = roundOne((float)rect.left / scale);
        g_store->config().overlayY = roundOne((float)rect.top / scale);
        std::wstring error;
        if (!g_store->save(error))
            LogLine(L"overlay position save failed: %ls", error.c_str());
        LogLine(L"overlay moved to %.1f,%.1f", g_store->config().overlayX, g_store->config().overlayY);
    }
    g_overlayDragging = false;
    g_overlayRefreshPending = false;
    UpdateUi((long long)GetTickCount64(), true);
}

void UpdateOverlay(bool force) {
    if (!g_overlay || !g_store || !g_engine) return;
    if (!g_store->config().overlayEnabled) {
        HideOverlayWindow();
        return;
    }
    if (g_overlayDragging) {
        if (force) g_overlayRefreshPending = true;
        return;
    }
    long long now = (long long)GetTickCount64();
    std::wstring text;
    unsigned int color = 0;
    ComputeOverlayState(now, text, color);
    if (!force && g_overlayContentValid && g_overlayWindowVisible &&
        text == g_overlayRenderedText && color == g_overlayRenderedColor)
        return;

    const AppConfig& cfg = g_store->config();
    bool autoX = IsOverlayAutoX(cfg);
    bool autoY = IsOverlayAutoY(cfg);
    const MonitorInfo* primary = primaryMonitor(g_monitors);
    const MonitorInfo* target = nullptr;
    if (!autoX && !autoY) {
        target = FindOverlayMonitorForDips(cfg.overlayX, cfg.overlayY);
    }
    if (!target) target = primary;
    if (!target && !g_monitors.empty()) target = &g_monitors.front();
    float scale = target ? target->scale : 1.0f;
    if (scale <= 0.0f) scale = 1.0f;
    if (!renderOverlay(g_overlaySurface, cfg, text, color, scale)) {
        LogLine(L"overlay render failed");
        return;
    }

    int x = 0, y = 0;
    if (autoX) {
        int w = primary ? primary->work.right : GetSystemMetrics(SM_CXSCREEN);
        float s = primary ? primary->scale : scale;
        x = w - g_overlaySurface.width - (int)std::lround(16.0f * s);
    } else {
        x = (int)std::lround((double)cfg.overlayX * scale);
    }
    if (autoY) {
        int t = primary ? primary->work.top : 0;
        float s = primary ? primary->scale : scale;
        y = t + (int)std::lround(40.0f * s);
    } else {
        y = (int)std::lround((double)cfg.overlayY * scale);
    }
    RECT bounds = virtualDesktopBounds(g_monitors);
    int maxX = std::max((int)bounds.left, (int)bounds.right - g_overlaySurface.width);
    int maxY = std::max((int)bounds.top, (int)bounds.bottom - g_overlaySurface.height);
    x = std::clamp(x, (int)bounds.left, maxX);
    y = std::clamp(y, (int)bounds.top, maxY);

    if (!presentLayeredWindow(g_overlay, g_overlaySurface, x, y, true)) {
        LogLine(L"overlay present failed err=%lu", GetLastError());
        return;
    }
    g_overlayRenderedText = text;
    g_overlayRenderedColor = color;
    g_overlayRenderedScale = scale;
    g_overlayContentValid = true;
    g_overlayWindowVisible = true;
    SetOverlayDragTimer(true);
    LogLine(L"overlay shown pos=%d,%d size=%dx%d scale=%.3f", x, y,
            g_overlaySurface.width, g_overlaySurface.height, scale);
}

void ApplyOverlayVisibility() {
    if (!g_store) return;
    if (!g_store->config().overlayEnabled) {
        HideOverlayWindow();
        return;
    }
    UpdateOverlay(true);
}

void ShowOrRefocusOverlay() {
    if (!g_store || !g_store->config().overlayEnabled) return;
    UpdateOverlay(true);
    if (g_overlay && g_overlayWindowVisible) {
        SetWindowPos(g_overlay, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    UpdateUi((long long)GetTickCount64(), false);
}

void ScheduleDisplayRefresh() {
    if (!g_running || !g_host) return;
    KillTimer(g_host, kDisplayRefreshTimerId);
    SetTimer(g_host, kDisplayRefreshTimerId, 400, nullptr);
}

void RefreshDisplayConfiguration(const wchar_t* reason, std::wstring* summary) {
    g_monitors = enumerateMonitors();
    bool fallback = false;
    std::vector<MonitorInfo> popupMonitors = getPopupMonitors(&fallback);
    if (fallback) LogLine(L"no physical display detected; fallback to all screens");

    bool wasVisible = g_popupsVisible;
    TimerState state = g_engine ? g_engine->state() : TimerState::Waiting;
    RebuildPopupWindows(popupMonitors);

    for (const MonitorInfo& monitor : popupMonitors) {
        LogLine(L"screen parameters read (%ls): %ls work=%ld,%ld %ldx%ld scale=%.2f",
                reason, monitor.deviceName.c_str(),
                monitor.work.left, monitor.work.top,
                monitor.work.right - monitor.work.left,
                monitor.work.bottom - monitor.work.top, monitor.scale);
    }
    if (popupMonitors.empty())
        LogLine(L"screen parameters read (%ls): no displays", reason);

    if (state == TimerState::Rest) {
        g_popupsVisible = false;
        ShowRestPopups((long long)GetTickCount64());
    } else if (wasVisible && state == TimerState::Waiting) {
        g_popupsVisible = false;
        SetPopupsAwaiting();
    } else {
        HidePopupsInternal();
    }

    UpdateOverlay(true);
    if (summary) {
        std::wstring details;
        for (size_t i = 0; i < g_popups.size(); ++i) {
            if (i > 0) details += L"；";
            const PopupWindow& popup = *g_popups[i];
            wchar_t item[512] = {};
            _snwprintf_s(item, _countof(item), _TRUNCATE,
                         L"%ls 工作区 %ld×%ld @%d%% → 弹窗 %d,%d",
                         popup.deviceName.c_str(),
                         popup.workArea.right - popup.workArea.left,
                         popup.workArea.bottom - popup.workArea.top,
                         (int)std::lround(popup.scale * 100.0f),
                         popup.x, popup.y);
            details += item;
        }
        *summary = L"已读取 " + NowTimeText() + L"：" + details;
    }
}

void HandleAway(const wchar_t* reason) {
    if (!g_engine) return;
    long long now = (long long)GetTickCount64();
    bool wasActive = g_engine->resetForAway(now);
    HidePopupsInternal();
    UpdateUi(now, false);
    LogLine(L"away (%ls) wasActive=%d -> state=%d", reason, wasActive ? 1 : 0,
            (int)g_engine->state());
}

void OnTick() {
    if (!g_running || !g_engine || !g_store) return;
    long long now = (long long)GetTickCount64();
    if (g_lastTickMs != 0 && now - (long long)g_lastTickMs > 10000)
        HandleAway(L"tick gap");
    g_lastTickMs = (ULONGLONG)now;
    long long idle = CurrentIdleMs();
    long long lastInput = now - idle;
    EngineTickResult result = g_engine->tick(now, lastInput);

    if (result.resetToWaiting) LogLine(L"idle reset -> Waiting");
    if (result.restEnded) {
        if (g_popupsVisible) SetPopupsAwaiting();
        LogLine(L"rest ended -> Waiting; popups awaiting input=%d",
                g_popupsVisible ? (int)g_popups.size() : 0);
    }
    if (result.restStarted) {
        ShowRestPopups(now);
        LogLine(L"rest started; popups shown=%zu", g_popups.size());
    }
    if (result.focusStarted) {
        if (g_popupsVisible) {
            HidePopupsInternal();
            LogLine(L"focus started; awaiting popups auto-closed");
        }
        LogLine(L"focus started; remaining=%lld", g_engine->focusRemainingMs(now));
    }
    UpdateUi(now, false);
}

void UpdateUi(long long now, bool forceOverlay) {
    if (!g_store || !g_engine) return;
    std::wstring stateText;
    unsigned int color = 0;
    ComputeOverlayState(now, stateText, color);
    UpdateTrayTooltip(stateText);
    UpdateOverlay(forceOverlay);
    if (g_popupsVisible && g_engine->state() == TimerState::Rest) {
        for (auto& popup : g_popups) RefreshPopupAppearance(*popup);
    }
}

void SettingsSetError(const std::wstring& text) {
    if (!g_settings.window) return;
    SetWindowTextW(g_settings.errorText, text.c_str());
    ShowWindow(g_settings.errorText, text.empty() ? SW_HIDE : SW_SHOW);
    InvalidateRect(g_settings.errorText, nullptr, TRUE);
    RelayoutSettingsForContent();
}

bool ReadSettingsInt(HWND edit, int minimum, int maximum, int& value) {
    wchar_t buffer[64] = {};
    GetWindowTextW(edit, buffer, _countof(buffer));
    std::wstring text = buffer;
    size_t first = text.find_first_not_of(L" \t\r\n");
    size_t last = text.find_last_not_of(L" \t\r\n");
    if (first == std::wstring::npos) {
        return false;
    }
    text = text.substr(first, last - first + 1);
    wchar_t* end = nullptr;
    long parsed = wcstol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != L'\0' || parsed < minimum || parsed > maximum) {
        return false;
    }
    value = (int)parsed;
    return true;
}

void SettingsSave() {
    if (!g_settings.window || !g_store || !g_engine) return;
    int focus = 0, idle = 0, rest = 0;
    if (!ReadSettingsInt(g_settings.focusEdit, 1, 600, focus)) {
        SettingsSetError(L"专注倒计时需为 1–600 的整数（分钟）。");
        SetFocus(g_settings.focusEdit);
        return;
    }
    if (!ReadSettingsInt(g_settings.idleEdit, 1, 120, idle)) {
        SettingsSetError(L"空闲重置阈值需为 1–120 的整数（分钟）。");
        SetFocus(g_settings.idleEdit);
        return;
    }
    if (!ReadSettingsInt(g_settings.restEdit, 1, 600, rest)) {
        SettingsSetError(L"望远倒计时需为 1–600 的整数（秒）。");
        SetFocus(g_settings.restEdit);
        return;
    }

    SettingsSetError(L"");
    AppConfig previous = g_store->config();
    g_store->config().focusMinutes = focus;
    g_store->config().idleResetMinutes = idle;
    g_store->config().restSeconds = rest;
    g_store->config().normalize();
    std::wstring error;
    if (!g_store->save(error)) {
        g_store->config() = previous;
        SettingsSetError(L"保存配置失败。");
        MessageBoxW(g_settings.window, error.c_str(), L"保存配置失败", MB_OK | MB_ICONWARNING);
        return;
    }
    long long now = (long long)GetTickCount64();
    g_engine->updateConfig(MakeTimerConfig(), now);
    UpdateUi(now, false);
    LogLine(L"settings saved focus=%d idle=%d rest=%d", focus, idle, rest);
    DestroyWindow(g_settings.window);
}

void SettingsReadScreens() {
    if (!g_settings.window) return;
    std::wstring summary;
    RefreshDisplayConfiguration(L"settings", &summary);
    SetWindowTextW(g_settings.statusText, summary.c_str());
    InvalidateRect(g_settings.statusText, nullptr, TRUE);
    RelayoutSettingsForContent();
}

void DeleteSettingsFonts() {
    if (g_settings.labelFont) {
        DeleteObject(g_settings.labelFont);
        g_settings.labelFont = nullptr;
    }
    if (g_settings.editFont) {
        DeleteObject(g_settings.editFont);
        g_settings.editFont = nullptr;
    }
    if (g_settings.buttonFont) {
        DeleteObject(g_settings.buttonFont);
        g_settings.buttonFont = nullptr;
    }
}

HFONT CreateUiFont(float dipHeight, float scale, int weight) {
    LOGFONTW lf{};
    lf.lfHeight = -(LONG)std::lround((double)dipHeight * (double)scale);
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    return CreateFontIndirectW(&lf);
}

void CreateSettingsFonts(float scale) {
    DeleteSettingsFonts();
    g_settings.labelFont = CreateUiFont(12.0f, scale, FW_NORMAL);
    g_settings.editFont = CreateUiFont(14.0f, scale, FW_NORMAL);
    g_settings.buttonFont = CreateUiFont(12.0f, scale, FW_NORMAL);
    SendMessageW(g_settings.focusLabel, WM_SETFONT, (WPARAM)g_settings.labelFont, TRUE);
    SendMessageW(g_settings.idleLabel, WM_SETFONT, (WPARAM)g_settings.labelFont, TRUE);
    SendMessageW(g_settings.restLabel, WM_SETFONT, (WPARAM)g_settings.labelFont, TRUE);
    SendMessageW(g_settings.statusText, WM_SETFONT, (WPARAM)g_settings.labelFont, TRUE);
    SendMessageW(g_settings.errorText, WM_SETFONT, (WPARAM)g_settings.labelFont, TRUE);
    SendMessageW(g_settings.focusEdit, WM_SETFONT, (WPARAM)g_settings.editFont, TRUE);
    SendMessageW(g_settings.idleEdit, WM_SETFONT, (WPARAM)g_settings.editFont, TRUE);
    SendMessageW(g_settings.restEdit, WM_SETFONT, (WPARAM)g_settings.editFont, TRUE);
    SendMessageW(g_settings.readButton, WM_SETFONT, (WPARAM)g_settings.buttonFont, TRUE);
    SendMessageW(g_settings.cancelButton, WM_SETFONT, (WPARAM)g_settings.buttonFont, TRUE);
    SendMessageW(g_settings.saveButton, WM_SETFONT, (WPARAM)g_settings.buttonFont, TRUE);
}

std::wstring ReadControlText(HWND control) {
    if (!control) return {};
    int length = GetWindowTextLengthW(control);
    if (length <= 0) return {};
    std::wstring text((size_t)length + 1, L'\0');
    int copied = GetWindowTextW(control, &text[0], length + 1);
    if (copied <= 0) return {};
    text.resize((size_t)copied);
    return text;
}

int MeasureWrappedControlHeight(HWND control, int widthPx) {
    if (!control || widthPx <= 0) return 0;
    std::wstring text = ReadControlText(control);
    if (text.empty()) return 0;
    HDC dc = GetDC(control);
    if (!dc) return 0;
    HGDIOBJ oldFont = nullptr;
    HFONT font = (HFONT)SendMessageW(control, WM_GETFONT, 0, 0);
    if (font) oldFont = SelectObject(dc, font);
    RECT rect{0, 0, widthPx, 0};
    DrawTextW(dc, text.c_str(), (int)text.size(), &rect,
              DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(control, dc);
    return rect.bottom - rect.top;
}

void SettingsInnerSize(float scale, int& width, int& height) {
    width = DipToPx(kSetClientWidthDip, scale);
    height = DipToPx(kSetClientHeightDip, scale);
}

void LayoutSettings(float scale, bool resizeWindow, int outerX, int outerY) {
    if (!g_settings.window) return;
    if (g_settings.scale != scale || !g_settings.labelFont) {
        g_settings.scale = scale;
        CreateSettingsFonts(scale);
    }

    auto move = [&](HWND control, float x, float y, float w, float h) {
        if (!control) return;
        MoveWindow(control, DipToPx(x, scale), DipToPx(y, scale),
                   DipToPx(w, scale), DipToPx(h, scale), TRUE);
    };

    move(g_settings.focusLabel, 22, 16, 323, 18);
    move(g_settings.focusEdit, 22, 36, 323, 26);
    move(g_settings.idleLabel, 22, 70, 323, 18);
    move(g_settings.idleEdit, 22, 90, 323, 26);
    move(g_settings.restLabel, 22, 124, 323, 18);
    move(g_settings.restEdit, 22, 144, 323, 26);
    move(g_settings.readButton, 22, 178, 152, 28);
    int textWidthPx = DipToPx(323.0f, scale);
    auto contentHeightDip = [&](HWND control, float minimumDip) {
        int neededPx = MeasureWrappedControlHeight(control, textWidthPx);
        float neededDip = scale > 0.0f ? (float)std::ceil((double)neededPx / (double)scale) + 1.0f
                                       : minimumDip;
        return std::max(minimumDip, neededDip);
    };
    float statusHeight = contentHeightDip(g_settings.statusText, 38.0f);
    float errorHeight = contentHeightDip(g_settings.errorText, 20.0f);
    const float statusY = 212.0f;
    const float errorY = statusY + statusHeight + 2.0f;
    const float buttonsY = errorY + errorHeight + 8.0f;
    move(g_settings.statusText, 22, statusY, 323, statusHeight);
    move(g_settings.errorText, 22, errorY, 323, errorHeight);
    move(g_settings.cancelButton, 185, buttonsY, 76, 28);
    move(g_settings.saveButton, 269, buttonsY, 76, 28);

    if (resizeWindow) {
        int clientWidth = DipToPx(kSetClientWidthDip, scale);
        int clientHeight = DipToPx(buttonsY + 28.0f + 16.0f, scale);
        RECT rect{0, 0, clientWidth, clientHeight};
        AdjustWindowRectEx(&rect, kSettingsStyle, FALSE, kSettingsExStyle);
        SetWindowPos(g_settings.window, nullptr, outerX, outerY,
                     rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void RelayoutSettingsForContent() {
    if (!g_settings.window) return;
    RECT rect{};
    if (!GetWindowRect(g_settings.window, &rect)) return;
    float scale = g_settings.scale > 0.0f ? g_settings.scale : 1.0f;
    LayoutSettings(scale, true, rect.left, rect.top);
}

HWND CreateSettingControlEx(HWND parent, const wchar_t* className, const wchar_t* text,
                            DWORD style, DWORD exStyle, int id) {
    HWND hwnd = CreateWindowExW(exStyle, className, text, style | WS_CHILD,
                                0, 0, 10, 10, parent, (HMENU)(INT_PTR)id,
                                g_hInstance, nullptr);
    return hwnd;
}

bool CreateSettingsWindow() {
    if (g_settings.window) {
        ShowWindow(g_settings.window, SW_SHOW);
        SetForegroundWindow(g_settings.window);
        return true;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    const MonitorInfo* monitor = MonitorAtPoint(cursor);
    if (!monitor) monitor = primaryMonitor(g_monitors);
    if (!monitor && !g_monitors.empty()) monitor = &g_monitors.front();
    float scale = monitor ? monitor->scale : 1.0f;
    if (scale <= 0.0f) scale = 1.0f;
    RECT work = monitor ? monitor->work : RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};

    int clientWidth = 0, clientHeight = 0;
    SettingsInnerSize(scale, clientWidth, clientHeight);
    RECT outer{0, 0, clientWidth, clientHeight};
    AdjustWindowRectEx(&outer, kSettingsStyle, FALSE, kSettingsExStyle);
    int outerWidth = outer.right - outer.left;
    int outerHeight = outer.bottom - outer.top;
    int x = work.left + ((work.right - work.left) - outerWidth) / 2;
    int y = work.top + ((work.bottom - work.top) - outerHeight) / 2;

    g_settings.window = CreateWindowExW(
        kSettingsExStyle, kSettingsClass, L"护眼定时器 - 设置",
        kSettingsStyle, x, y, outerWidth, outerHeight,
        nullptr, nullptr, g_hInstance, nullptr);
    if (!g_settings.window) {
        LogLine(L"settings window create failed err=%lu", GetLastError());
        return false;
    }

    g_settings.focusLabel = CreateSettingControlEx(g_settings.window, L"STATIC",
        L"专注倒计时（分钟，1–600）", WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, kSetFocusLabelId);
    g_settings.focusEdit = CreateSettingControlEx(g_settings.window, L"EDIT", L"",
        WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, WS_EX_CLIENTEDGE, kSetFocusEditId);
    g_settings.idleLabel = CreateSettingControlEx(g_settings.window, L"STATIC",
        L"空闲重置阈值（分钟，1–120）", WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, kSetIdleLabelId);
    g_settings.idleEdit = CreateSettingControlEx(g_settings.window, L"EDIT", L"",
        WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, WS_EX_CLIENTEDGE, kSetIdleEditId);
    g_settings.restLabel = CreateSettingControlEx(g_settings.window, L"STATIC",
        L"望远倒计时（秒，1–600）", WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, kSetRestLabelId);
    g_settings.restEdit = CreateSettingControlEx(g_settings.window, L"EDIT", L"",
        WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, WS_EX_CLIENTEDGE, kSetRestEditId);
    g_settings.readButton = CreateSettingControlEx(g_settings.window, L"BUTTON",
        L"读取当前屏幕参数", WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, kSetReadButtonId);
    g_settings.statusText = CreateSettingControlEx(g_settings.window, L"STATIC", L"",
        WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, kSetStatusId);
    g_settings.errorText = CreateSettingControlEx(g_settings.window, L"STATIC", L"",
        SS_LEFT | SS_NOPREFIX, 0, kSetErrorId);
    g_settings.cancelButton = CreateSettingControlEx(g_settings.window, L"BUTTON",
        L"取消", WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, IDCANCEL);
    g_settings.saveButton = CreateSettingControlEx(g_settings.window, L"BUTTON",
        L"保存", WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDOK);

    if (!g_settings.focusEdit || !g_settings.saveButton) {
        LogLine(L"settings controls create failed");
        DestroyWindow(g_settings.window);
        return false;
    }

    const AppConfig& cfg = g_store->config();
    SetWindowTextW(g_settings.focusEdit, std::to_wstring(cfg.focusMinutes).c_str());
    SetWindowTextW(g_settings.idleEdit, std::to_wstring(cfg.idleResetMinutes).c_str());
    SetWindowTextW(g_settings.restEdit, std::to_wstring(cfg.restSeconds).c_str());
    SendMessageW(g_settings.focusEdit, EM_SETLIMITTEXT, 4, 0);
    SendMessageW(g_settings.idleEdit, EM_SETLIMITTEXT, 4, 0);
    SendMessageW(g_settings.restEdit, EM_SETLIMITTEXT, 4, 0);

    g_settings.scale = scale;
    CreateSettingsFonts(scale);
    LayoutSettings(scale, false, 0, 0);
    ShowWindow(g_settings.window, SW_SHOWNORMAL);
    SetForegroundWindow(g_settings.window);
    SetFocus(g_settings.focusEdit);
    SendMessageW(g_settings.focusEdit, EM_SETSEL, 0, -1);
    return true;
}

void OpenSettings() {
    if (g_settings.window) {
        ShowWindow(g_settings.window, SW_SHOW);
        SetForegroundWindow(g_settings.window);
        return;
    }
    if (!g_store) return;
    if (!CreateSettingsWindow())
        ShowBalloon(L"护眼定时器", L"无法打开设置窗口。");
}

LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDOK) SettingsSave();
            else if (id == IDCANCEL) DestroyWindow(hwnd);
            else if (id == kSetReadButtonId && HIWORD(wParam) == BN_CLICKED) SettingsReadScreens();
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)wParam;
            HWND control = (HWND)lParam;
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, RGB(255, 255, 255));
            if (control == g_settings.statusText) SetTextColor(dc, RGB(85, 85, 85));
            else if (control == g_settings.errorText) SetTextColor(dc, RGB(204, 51, 51));
            else SetTextColor(dc, RGB(0, 0, 0));
            return (LRESULT)g_settingsWhiteBrush;
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wParam;
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, RGB(255, 255, 255));
            SetTextColor(dc, RGB(0, 0, 0));
            return (LRESULT)g_settingsWhiteBrush;
        }
        case WM_DPICHANGED: {
            float scale = (float)HIWORD(wParam) / 96.0f;
            RECT* suggested = reinterpret_cast<RECT*>(lParam);
            if (g_settings.labelFont && g_settings.focusEdit) {
                LayoutSettings(scale, true, suggested ? suggested->left : 0,
                               suggested ? suggested->top : 0);
            }
            return 0;
        }
        case WM_DESTROY:
            DeleteSettingsFonts();
            g_settings.window = nullptr;
            g_settings.focusLabel = nullptr;
            g_settings.focusEdit = nullptr;
            g_settings.idleLabel = nullptr;
            g_settings.idleEdit = nullptr;
            g_settings.restLabel = nullptr;
            g_settings.restEdit = nullptr;
            g_settings.readButton = nullptr;
            g_settings.statusText = nullptr;
            g_settings.errorText = nullptr;
            g_settings.cancelButton = nullptr;
            g_settings.saveButton = nullptr;
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PopupWindow* popup = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CLOSE:
            if (g_popupsVisible) OnPopupDismissedByUser();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!popup) return 0;
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            bool hover = false;
            if (popup->scale > 0.0f) {
                float cx = 482.0f * popup->scale;
                float cy = 32.0f * popup->scale;
                float radius = 15.0f * popup->scale;
                hover = (float)x >= cx - radius && (float)x <= cx + radius &&
                        (float)y >= cy - radius && (float)y <= cy + radius;
            }
            if (!popup->trackingMouse) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                popup->trackingMouse = true;
            }
            if (hover != popup->closeHover) {
                popup->closeHover = hover;
                if (g_popupsVisible) RefreshPopupAppearance(*popup);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (popup) {
                popup->trackingMouse = false;
                if (popup->closeHover) {
                    popup->closeHover = false;
                    if (g_popupsVisible) RefreshPopupAppearance(*popup);
                }
            }
            return 0;
        case WM_LBUTTONUP: {
            if (popup && popup->scale > 0.0f) {
                int x = GET_X_LPARAM(lParam);
                int y = GET_Y_LPARAM(lParam);
                float cx = 482.0f * popup->scale;
                float cy = 32.0f * popup->scale;
                float radius = 15.0f * popup->scale;
                if ((float)x >= cx - radius && (float)x <= cx + radius &&
                    (float)y >= cy - radius && (float)y <= cy + radius) {
                    if (g_popupsVisible) OnPopupDismissedByUser();
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (g_popupsVisible) OnPopupDismissedByUser();
                return 0;
            }
            break;
        case WM_SETCURSOR: {
            if (popup && popup->scale > 0.0f) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                float cx = 482.0f * popup->scale;
                float cy = 32.0f * popup->scale;
                float radius = 15.0f * popup->scale;
                if ((float)pt.x >= cx - radius && (float)pt.x <= cx + radius &&
                    (float)pt.y >= cy - radius && (float)pt.y <= cy + radius) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        }
        case WM_DPICHANGED:
            ScheduleDisplayRefresh();
            return 0;
        case WM_DESTROY:
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DPICHANGED:
            ScheduleDisplayRefresh();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void UpdateDisplayFromTimer() {
    KillTimer(g_host, kDisplayRefreshTimerId);
    RefreshDisplayConfiguration(L"display change", nullptr);
}

LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        LogLine(L"TaskbarCreated broadcast");
        AddTrayIcon();
        return 0;
    }
    switch (msg) {
        case WM_APP_TRAY:
            if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                ShowTrayMenu();
            } else if (lParam == WM_LBUTTONDBLCLK) {
                OnTrayDoubleClick();
            }
            return 0;
        case WM_TIMER:
            if (wParam == kTickTimerId) {
                OnTick();
                return 0;
            }
            if (wParam == kDisplayRefreshTimerId) {
                UpdateDisplayFromTimer();
                return 0;
            }
            if (wParam == kOverlayTopmostTimerId) {
                if (g_overlay && g_overlayWindowVisible) {
                    SetWindowPos(g_overlay, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
                if (g_popupsVisible) {
                    for (auto& popup : g_popups) {
                        if (popup->hwnd)
                            SetWindowPos(popup->hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                }
                return 0;
            }
            if (wParam == kOverlayDragTimerId) {
                PollOverlayDrag();
                return 0;
            }
            break;
        case WM_DISPLAYCHANGE:
            ScheduleDisplayRefresh();
            return 0;
        case WM_DEVICECHANGE: {
            bool monitorEvent = false;
            if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE ||
                wParam == DBT_DEVICEREMOVEPENDING) {
                auto* header = reinterpret_cast<DEV_BROADCAST_HDR*>(lParam);
                if (header && header->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE) {
                    auto* iface = reinterpret_cast<DEV_BROADCAST_DEVICEINTERFACE*>(lParam);
                    monitorEvent = IsEqualGUID(iface->dbcc_classguid, kMonitorInterfaceGuid);
                }
            }
            if (monitorEvent) ScheduleDisplayRefresh();
            return TRUE;
        }
        case WM_SETTINGCHANGE:
            if (wParam == SPI_SETWORKAREA) ScheduleDisplayRefresh();
            return 0;
        case WM_WTSSESSION_CHANGE:
            switch (wParam) {
                case WTS_SESSION_LOCK:
                case WTS_SESSION_UNLOCK:
                case WTS_SESSION_LOGOFF:
                case WTS_CONSOLE_DISCONNECT:
                case WTS_CONSOLE_CONNECT:
                case WTS_REMOTE_DISCONNECT:
                case WTS_REMOTE_CONNECT: {
                    wchar_t reason[64] = {};
                    _snwprintf_s(reason, _countof(reason), _TRUNCATE,
                                 L"SessionSwitch %lu", (unsigned long)wParam);
                    LogLine(L"%ls", reason);
                    HandleAway(reason);
                    break;
                }
                default:
                    break;
            }
            return 0;
        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND || wParam == PBT_APMRESUMEAUTOMATIC ||
                wParam == PBT_APMRESUMESUSPEND) {
                LogLine(L"PowerMode %lu", (unsigned long)wParam);
                HandleAway(L"PowerMode");
            }
            return TRUE;
        case WM_DPICHANGED:
            ScheduleDisplayRefresh();
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wParam) {
                g_running = false;
                HidePopupsInternal();
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_running = false;
            KillTimer(hwnd, kTickTimerId);
            KillTimer(hwnd, kDisplayRefreshTimerId);
            KillTimer(hwnd, kOverlayTopmostTimerId);
            KillTimer(hwnd, kOverlayDragTimerId);
            g_overlayDragTimerActive = false;
            RemoveTrayIcon();
            if (g_deviceNotification) {
                UnregisterDeviceNotification(g_deviceNotification);
                g_deviceNotification = nullptr;
            }
            if (g_sessionNotificationRegistered) {
                WTSUnRegisterSessionNotification(hwnd);
                g_sessionNotificationRegistered = false;
            }
            if (g_settings.window) DestroyWindow(g_settings.window);
            HidePopupsInternal();
            RebuildPopupWindows({});
            if (g_overlay) {
                DestroyWindow(g_overlay);
                g_overlay = nullptr;
            }
            destroySurface(g_overlaySurface);
            LogLine(L"=== EyeTimer exit ===");
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool RegisterWindowClasses() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = g_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = g_iconBig;
    wc.hIconSm = g_iconSmall;

    wc.lpfnWndProc = HostProc;
    wc.lpszClassName = kHostClass;
    if (!RegisterClassExW(&wc)) return false;

    wc.hIcon = nullptr;
    wc.hIconSm = nullptr;
    wc.lpfnWndProc = OverlayProc;
    wc.lpszClassName = kOverlayClass;
    wc.hbrBackground = nullptr;
    if (!RegisterClassExW(&wc)) return false;

    wc.lpfnWndProc = PopupProc;
    wc.lpszClassName = kPopupClass;
    if (!RegisterClassExW(&wc)) return false;

    wc.lpfnWndProc = SettingsProc;
    wc.lpszClassName = kSettingsClass;
    wc.hbrBackground = g_settingsWhiteBrush;
    wc.hIcon = g_iconBig;
    wc.hIconSm = g_iconSmall;
    if (!RegisterClassExW(&wc)) return false;
    return true;
}

bool CreateOverlayWindow() {
    if (g_overlay) return true;
    g_overlay = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
        kOverlayClass, L"EyeTimerOverlay", WS_POPUP,
        0, 0, 1, 1, nullptr, nullptr, g_hInstance, nullptr);
    if (!g_overlay) LogLine(L"overlay create failed err=%lu", GetLastError());
    return g_overlay != nullptr;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto setDpi = reinterpret_cast<SetDpiCtxFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (setDpi) setDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    else SetProcessDPIAware();

    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        MessageBoxW(nullptr, L"护眼定时器已在运行（系统托盘）。", L"护眼定时器",
                    MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    g_hInstance = hInst;
    LogInit();
    if (!renderInit()) {
        LogLine(L"GDI+ init failed");
        LogClose();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    g_settingsWhiteBrush = CreateSolidBrush(RGB(255, 255, 255));

    g_iconBig = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(kAppIconId), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                  LR_DEFAULTCOLOR);
    if (g_iconBig) g_iconBigOwned = true;
    else g_iconBig = LoadIconW(nullptr, IDI_APPLICATION);
    g_iconSmall = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(kAppIconId), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                    LR_DEFAULTCOLOR);
    if (g_iconSmall) g_iconSmallOwned = true;
    else g_iconSmall = g_iconBig;
    g_trayIcon = g_iconSmall;

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (!RegisterWindowClasses()) {
        LogLine(L"RegisterClassExW failed err=%lu", GetLastError());
        renderShutdown();
        LogClose();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    g_store = std::make_unique<ConfigStore>(ConfigStore::forExecutableDirectory());
    std::wstring configError;
    if (!g_store->loadOrCreate(configError)) {
        g_startupConfigError = configError;
        LogLine(L"config load/create: %ls", configError.c_str());
    }

    std::wstring autostartError;
    bool autostartOk = SetAutostart(g_store->config().autostart, autostartError);
    if (!autostartOk) {
        g_startupAutostartError = autostartError;
        LogLine(L"autostart sync failed: %ls", autostartError.c_str());
    }

    long long now = (long long)GetTickCount64();
    long long idle = CurrentIdleMs();
    g_engine = std::make_unique<FocusEngine>(MakeTimerConfig(), now, now - idle);
    LogLine(L"started idle=%lldms state=%d overlay=%d autostart=%d config=%ls createdDefault=%d",
            idle, (int)g_engine->state(), g_store->config().overlayEnabled ? 1 : 0,
            g_store->config().autostart ? 1 : 0, g_store->filePath().c_str(),
            g_store->createdDefault() ? 1 : 0);

    g_host = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"EyeTimer", WS_OVERLAPPED,
                             0, 0, 0, 0, nullptr, nullptr, g_hInstance, nullptr);
    if (!g_host) {
        LogLine(L"host window create failed err=%lu", GetLastError());
        renderShutdown();
        LogClose();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    if (WTSRegisterSessionNotification(g_host, NOTIFY_FOR_THIS_SESSION))
        g_sessionNotificationRegistered = true;
    else
        LogLine(L"WTSRegisterSessionNotification failed err=%lu", GetLastError());

    DEV_BROADCAST_DEVICEINTERFACE filter{};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = kMonitorInterfaceGuid;
    g_deviceNotification = RegisterDeviceNotificationW(g_host, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!g_deviceNotification)
        LogLine(L"RegisterDeviceNotification failed err=%lu", GetLastError());

    if (!CreateOverlayWindow()) {
        LogLine(L"overlay window unavailable");
    }

    RefreshDisplayConfiguration(L"startup", nullptr);
    AddTrayIcon();

    if (!g_startupConfigError.empty())
        ShowBalloon(L"护眼定时器", L"配置读取失败，已使用默认值：" + g_startupConfigError);
    if (!g_startupAutostartError.empty())
        ShowBalloon(L"护眼定时器", L"开机自启设置失败：" + g_startupAutostartError);

    g_running = true;
    SetTimer(g_host, kTickTimerId, 250, nullptr);
    SetTimer(g_host, kOverlayTopmostTimerId, 500, nullptr);
    UpdateUi(now, false);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_settings.window && IsWindow(g_settings.window) &&
            IsDialogMessageW(g_settings.window, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_host && IsWindow(g_host)) DestroyWindow(g_host);

    if (g_overlay) DestroyWindow(g_overlay);
    destroySurface(g_overlaySurface);

    if (g_iconSmallOwned && g_iconSmall) DestroyIcon(g_iconSmall);
    if (g_iconBigOwned && g_iconBig) DestroyIcon(g_iconBig);
    if (g_settingsWhiteBrush) DeleteObject(g_settingsWhiteBrush);

    LogClose();
    renderShutdown();
    if (mutex) CloseHandle(mutex);
    return 0;
}
