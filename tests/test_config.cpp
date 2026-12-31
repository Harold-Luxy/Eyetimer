#include "config.h"

#include <windows.h>

#include <iostream>
#include <string>

using namespace eyetimer;

static int g_passed = 0;
static int g_failed = 0;

static void check(bool condition, const char* name) {
    if (condition) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "FAIL: " << name << "\n";
    }
}

static bool writeBytes(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
    CloseHandle(h);
    return ok && written == data.size();
}

static std::string readBytes(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0) { CloseHandle(h); return {}; }
    std::string out((size_t)size.QuadPart, '\0');
    DWORD read = 0;
    BOOL ok = ReadFile(h, out.empty() ? nullptr : &out[0], (DWORD)out.size(), &read, nullptr);
    CloseHandle(h);
    if (!ok || read != out.size()) return {};
    return out;
}

static std::wstring g_dir;

static std::wstring tempFile(const wchar_t* name) {
    return g_dir + L"\\" + name;
}

int main() {
    wchar_t tempPath[MAX_PATH] = {};
    DWORD n = GetTempPathW(_countof(tempPath), tempPath);
    if (n == 0 || n >= _countof(tempPath)) {
        std::cout << "FAIL: temp path\n";
        return 1;
    }
    const std::wstring suffix = std::to_wstring(GetCurrentProcessId()) + L"-" +
                                std::to_wstring(GetTickCount64());
    g_dir = std::wstring(tempPath, n) + L"eyetimer-config-test-" + suffix;
    bool tempDirReady = CreateDirectoryW(g_dir.c_str(), nullptr) != FALSE;
    if (!tempDirReady && GetLastError() == ERROR_ALREADY_EXISTS) tempDirReady = true;
    if (!tempDirReady) {
        // 低完整性环境下可能无法写系统 TEMP；退回到测试 exe 所在目录。
        wchar_t exePath[MAX_PATH] = {};
        DWORD exeLength = GetModuleFileNameW(nullptr, exePath, _countof(exePath));
        if (exeLength > 0 && exeLength < _countof(exePath)) {
            std::wstring exeDir(exePath, exeLength);
            size_t slash = exeDir.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                g_dir = exeDir.substr(0, slash + 1) + L"eyetimer-config-test-" + suffix;
                tempDirReady = CreateDirectoryW(g_dir.c_str(), nullptr) != FALSE;
                if (!tempDirReady && GetLastError() == ERROR_ALREADY_EXISTS) tempDirReady = true;
            }
        }
    }
    if (!tempDirReady) {
        std::cout << "FAIL: temp directory\n";
        return 1;
    }

    {
        std::wstring err;
        const std::wstring path = tempFile(L"missing.json");
        DeleteFileW(path.c_str());
        ConfigStore store(path);
        check(store.loadOrCreate(err), "config: missing file creates default");
        check(store.createdDefault(), "config: createdDefault flag");
        check(store.config().focusMinutes == 20 && store.config().restSeconds == 60,
              "config: default values");
        std::string saved = readBytes(path);
        check(saved.find("\"focusMinutes\": 20") != std::string::npos,
              "config: default file written");
    }

    {
        const std::string text =
            "{\n"
            "  \"focusMinutes\": 30,\n"
            "  \"idleResetMinutes\": 7,\n"
            "  \"restSeconds\": 45,\n"
            "  \"autostart\": false,\n"
            "  \"overlayEnabled\": false,\n"
            "  \"overlayX\": 12.5,\n"
            "  \"overlayY\": -20,\n"
            "  \"paddingX\": 10.5,\n"
            "  \"fontFace\": \"Segoe UI\",\n"
            "  \"dragModifier\": \"shift\",\n"
            "  \"extra\": { \"nested\": [1, true, null] }\n"
            "}\n";
        const std::wstring path = tempFile(L"valid.json");
        writeBytes(path, text);
        ConfigStore store(path);
        std::wstring err;
        check(store.loadOrCreate(err), "config: valid JSON loads");
        const AppConfig& cfg = store.config();
        check(cfg.focusMinutes == 30 && cfg.idleResetMinutes == 7 && cfg.restSeconds == 45,
              "config: known values");
        check(!cfg.autostart && !cfg.overlayEnabled, "config: booleans");
        check(cfg.overlayX == 12.5f && cfg.overlayY == -20.0f, "config: overlay coordinates");
        check(cfg.width == 0 && cfg.height == 0, "config: missing sizes use defaults");
        store.config().focusMinutes = 31;
        check(store.save(err), "config: save succeeds");
        std::string out = readBytes(path);
        check(out.find("\"extra\": { \"nested\": [1, true, null] }") != std::string::npos,
              "config: unknown key preserved");
        check(out.find("dragModifier") == std::string::npos,
              "config: legacy dragModifier dropped");
        check(out.find("\"focusMinutes\": 31") != std::string::npos,
              "config: known value updated");
    }

    {
        const std::wstring path = tempFile(L"invalid.json");
        const std::string text = "{ \"focusMinutes\": 20, \"broken\": }";
        writeBytes(path, text);
        ConfigStore store(path);
        std::wstring err;
        check(!store.loadOrCreate(err), "config: invalid JSON fails");
        check(store.loadFailed(), "config: invalid JSON sets loadFailed");
        check(!store.save(err), "config: save blocked after failure");
        check(readBytes(path) == text, "config: failed load does not overwrite file");
    }

    {
        const std::wstring path = tempFile(L"bad-type.json");
        writeBytes(path, "{ \"focusMinutes\": \"20\" }");
        ConfigStore store(path);
        std::wstring err;
        check(!store.loadOrCreate(err), "config: wrong type fails");
        check(store.loadFailed(), "config: wrong type sets loadFailed");
    }

    {
        const std::wstring path = tempFile(L"clamp.json");
        writeBytes(path,
            "{ \"focusMinutes\": 0, \"idleResetMinutes\": 999, \"restSeconds\": -5,"
            "  \"width\": -1, \"height\": 5000, \"paddingX\": 9999, \"fontSize\": 0 }");
        ConfigStore store(path);
        std::wstring err;
        check(store.loadOrCreate(err), "config: clamp values load");
        const AppConfig& cfg = store.config();
        check(cfg.focusMinutes == 1, "config: focus minutes clamped low");
        check(cfg.idleResetMinutes == 120, "config: idle minutes clamped high");
        check(cfg.restSeconds == 1, "config: rest seconds clamped low");
        check(cfg.width == 0 && cfg.height == 2000, "config: sizes clamped");
        check(cfg.paddingX == 200.0f, "config: padding clamped");
        check(cfg.fontSize == 1.0f, "config: font size clamped");
    }

    {
        unsigned int color = 0;
        check(parseColorString(L"#112233", color) && color == 0xFF112233u,
              "config: RGB color");
        check(parseColorString(L"#80112233", color) && color == 0x80112233u,
              "config: ARGB color");
        check(!parseColorString(L"#12345", color), "config: invalid color rejected");
    }

    {
        const std::wstring path = tempFile(L"valid.json");
        DeleteFileW(path.c_str());
    }
    {
        const std::wstring path = tempFile(L"missing.json");
        DeleteFileW(path.c_str());
    }
    DeleteFileW(tempFile(L"invalid.json").c_str());
    DeleteFileW(tempFile(L"bad-type.json").c_str());
    DeleteFileW(tempFile(L"clamp.json").c_str());
    RemoveDirectoryW(g_dir.c_str());

    std::cout << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
