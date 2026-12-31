#include "log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

HANDLE g_logFile = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_logCs;
bool g_logInitialized = false;
bool g_logEnabled = false;

std::wstring executableDirectory() {
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, &buffer[0], (DWORD)buffer.size());
    buffer.resize(n);
    size_t slash = buffer.find_last_of(L"\\/");
    if (slash != std::wstring::npos) buffer.resize(slash + 1);
    return buffer;
}

bool environmentDebugEnabled() {
    wchar_t value[32] = {};
    DWORD n = GetEnvironmentVariableW(L"EYETIMER_DEBUG", value, _countof(value));
    if (n == 0 || n >= _countof(value)) return false;
    return wcscmp(value, L"1") == 0 || _wcsicmp(value, L"true") == 0;
}

void writeLine(const wchar_t* line) {
    if (!g_logEnabled || g_logFile == INVALID_HANDLE_VALUE) return;
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return;
    std::string utf8((size_t)bytes - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line, -1, &utf8[0], bytes - 1, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(g_logFile, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
}

} // namespace

bool LogInit() {
    if (g_logInitialized) return g_logEnabled;
    InitializeCriticalSection(&g_logCs);
    g_logInitialized = true;
    if (!environmentDebugEnabled()) return false;

    std::wstring path = executableDirectory() + L"debug.log";
    g_logFile = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_logFile == INVALID_HANDLE_VALUE) return false;
    g_logEnabled = true;

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[256];
    _snwprintf_s(line, _countof(line), _TRUNCATE,
                 L"[%04d-%02d-%02d %02d:%02d:%02d.%03d] === EyeTimer start pid=%lu ===\r\n",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                 (unsigned long)GetCurrentProcessId());
    EnterCriticalSection(&g_logCs);
    writeLine(line);
    LeaveCriticalSection(&g_logCs);
    return true;
}

void LogClose() {
    if (!g_logInitialized) return;
    EnterCriticalSection(&g_logCs);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
    g_logEnabled = false;
    LeaveCriticalSection(&g_logCs);
    DeleteCriticalSection(&g_logCs);
    g_logInitialized = false;
}

void LogLine(const wchar_t* format, ...) {
    if (!g_logEnabled || !g_logInitialized) return;
    wchar_t body[2048];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(body, _countof(body), _TRUNCATE, format, args);
    va_end(args);

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[2300];
    _snwprintf_s(line, _countof(line), _TRUNCATE, L"[%02d:%02d:%02d.%03d] %ls\r\n",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, body);
    EnterCriticalSection(&g_logCs);
    writeLine(line);
    LeaveCriticalSection(&g_logCs);
}

bool LogEnabled() { return g_logEnabled; }
