#include "config.h"
#include "log.h"

#include <windows.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace eyetimer {
namespace {

constexpr size_t kMaxConfigBytes = 4 * 1024 * 1024;
constexpr int kMaxJsonDepth = 64;

struct RawEntry {
    std::wstring key;
    std::wstring raw;
};

bool isWhitespace(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

void skipWhitespace(const std::wstring& s, size_t& i) {
    while (i < s.size() && isWhitespace(s[i])) ++i;
}

bool isHex(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') ||
           (c >= L'A' && c <= L'F');
}

int hexValue(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    return c - L'A' + 10;
}

bool parseJsonString(const std::wstring& s, size_t& i, std::wstring& out) {
    if (i >= s.size() || s[i] != L'"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        wchar_t c = s[i++];
        if (c == L'"') return true;
        if (c != L'\\') {
            if ((unsigned)c < 0x20) return false;
            out.push_back(c);
            continue;
        }
        if (i >= s.size()) return false;
        wchar_t e = s[i++];
        switch (e) {
            case L'"': out.push_back(L'"'); break;
            case L'\\': out.push_back(L'\\'); break;
            case L'/': out.push_back(L'/'); break;
            case L'b': out.push_back(L'\b'); break;
            case L'f': out.push_back(L'\f'); break;
            case L'n': out.push_back(L'\n'); break;
            case L'r': out.push_back(L'\r'); break;
            case L't': out.push_back(L'\t'); break;
            case L'u': {
                if (i + 4 > s.size()) return false;
                unsigned v = 0;
                for (int k = 0; k < 4; ++k) {
                    wchar_t h = s[i++];
                    if (!isHex(h)) return false;
                    v = (v << 4) | (unsigned)hexValue(h);
                }
                out.push_back((wchar_t)v);
                break;
            }
            default: return false;
        }
    }
    return false;
}

bool parseJsonNumber(const std::wstring& s, size_t& i) {
    const size_t start = i;
    if (i < s.size() && s[i] == L'-') ++i;
    if (i >= s.size()) return false;
    if (s[i] == L'0') {
        ++i;
    } else if (s[i] >= L'1' && s[i] <= L'9') {
        do { ++i; } while (i < s.size() && s[i] >= L'0' && s[i] <= L'9');
    } else {
        return false;
    }
    if (i < s.size() && s[i] == L'.') {
        ++i;
        if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
        do { ++i; } while (i < s.size() && s[i] >= L'0' && s[i] <= L'9');
    }
    if (i < s.size() && (s[i] == L'e' || s[i] == L'E')) {
        ++i;
        if (i < s.size() && (s[i] == L'+' || s[i] == L'-')) ++i;
        if (i >= s.size() || s[i] < L'0' || s[i] > L'9') return false;
        do { ++i; } while (i < s.size() && s[i] >= L'0' && s[i] <= L'9');
    }
    return i > start;
}

bool parseJsonValue(const std::wstring& s, size_t& i, int depth);

bool parseJsonObject(const std::wstring& s, size_t& i, int depth) {
    if (i >= s.size() || s[i] != L'{') return false;
    ++i;
    skipWhitespace(s, i);
    if (i < s.size() && s[i] == L'}') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        skipWhitespace(s, i);
        std::wstring key;
        if (!parseJsonString(s, i, key)) return false;
        skipWhitespace(s, i);
        if (i >= s.size() || s[i] != L':') return false;
        ++i;
        if (!parseJsonValue(s, i, depth + 1)) return false;
        skipWhitespace(s, i);
        if (i >= s.size()) return false;
        if (s[i] == L',') {
            ++i;
            continue;
        }
        if (s[i] == L'}') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool parseJsonArray(const std::wstring& s, size_t& i, int depth) {
    if (i >= s.size() || s[i] != L'[') return false;
    ++i;
    skipWhitespace(s, i);
    if (i < s.size() && s[i] == L']') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        if (!parseJsonValue(s, i, depth + 1)) return false;
        skipWhitespace(s, i);
        if (i >= s.size()) return false;
        if (s[i] == L',') {
            ++i;
            continue;
        }
        if (s[i] == L']') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool parseJsonValue(const std::wstring& s, size_t& i, int depth) {
    if (depth > kMaxJsonDepth) return false;
    skipWhitespace(s, i);
    if (i >= s.size()) return false;
    wchar_t c = s[i];
    if (c == L'"') {
        std::wstring ignored;
        return parseJsonString(s, i, ignored);
    }
    if (c == L'{') return parseJsonObject(s, i, depth);
    if (c == L'[') return parseJsonArray(s, i, depth);
    if (c == L'-' || (c >= L'0' && c <= L'9')) return parseJsonNumber(s, i);
    if (c == L't' && s.compare(i, 4, L"true") == 0) { i += 4; return true; }
    if (c == L'f' && s.compare(i, 5, L"false") == 0) { i += 5; return true; }
    if (c == L'n' && s.compare(i, 4, L"null") == 0) { i += 4; return true; }
    return false;
}

bool parseTopLevelEntries(const std::wstring& input, std::vector<RawEntry>& entries) {
    entries.clear();
    std::wstring s = input;
    size_t i = 0;
    if (!s.empty() && s[0] == 0xFEFF) i = 1;
    skipWhitespace(s, i);
    if (i >= s.size() || s[i] != L'{') return false;
    ++i;
    skipWhitespace(s, i);
    if (i < s.size() && s[i] == L'}') {
        ++i;
        skipWhitespace(s, i);
        return i == s.size();
    }
    while (i < s.size()) {
        skipWhitespace(s, i);
        std::wstring key;
        if (!parseJsonString(s, i, key)) return false;
        skipWhitespace(s, i);
        if (i >= s.size() || s[i] != L':') return false;
        ++i;
        skipWhitespace(s, i);
        size_t start = i;
        if (!parseJsonValue(s, i, 0)) return false;
        size_t end = i;
        while (end > start && isWhitespace(s[end - 1])) --end;
        entries.push_back({ key, s.substr(start, end - start) });
        skipWhitespace(s, i);
        if (i >= s.size()) return false;
        if (s[i] == L',') {
            ++i;
            continue;
        }
        if (s[i] == L'}') {
            ++i;
            skipWhitespace(s, i);
            return i == s.size();
        }
        return false;
    }
    return false;
}

bool parseIntRaw(const std::wstring& raw, int& out) {
    if (raw.empty()) return false;
    size_t i = 0;
    if (raw[0] == L'-') i = 1;
    if (i >= raw.size()) return false;
    for (size_t k = i; k < raw.size(); ++k) {
        if (raw[k] < L'0' || raw[k] > L'9') return false;
    }
    errno = 0;
    wchar_t* end = nullptr;
    long long v = wcstoll(raw.c_str(), &end, 10);
    if (errno != 0 || end == raw.c_str() || *end != L'\0') return false;
    if (v < INT_MIN || v > INT_MAX) return false;
    out = (int)v;
    return true;
}

bool parseFloatRaw(const std::wstring& raw, float& out) {
    if (raw.empty()) return false;
    errno = 0;
    wchar_t* end = nullptr;
    double v = wcstod(raw.c_str(), &end);
    if (errno != 0 || end == raw.c_str() || *end != L'\0' || !std::isfinite(v)) return false;
    out = (float)v;
    return true;
}

bool parseBoolRaw(const std::wstring& raw, bool& out) {
    if (raw == L"true") { out = true; return true; }
    if (raw == L"false") { out = false; return true; }
    return false;
}

bool parseStringRaw(const std::wstring& raw, std::wstring& out) {
    size_t i = 0;
    return parseJsonString(raw, i, out) && i == raw.size();
}

std::wstring trimWhitespace(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && isWhitespace(s[a])) ++a;
    while (b > a && isWhitespace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

float clampFloat(float value, float lo, float hi, float fallback) {
    if (std::isnan(value) || std::isinf(value)) return fallback;
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

std::string wideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

bool utf8ToWide(const std::string& s, std::wstring& out) {
    out.clear();
    if (s.empty()) return true;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return false;
    out.resize((size_t)n);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(),
                               &out[0], n) == n;
}

std::wstring formatJsonNumber(float value) {
    char buf[64] = {};
    for (int precision = 1; precision <= 9; ++precision) {
        std::snprintf(buf, sizeof(buf), "%.*g", precision, value);
        char* end = nullptr;
        float parsed = std::strtof(buf, &end);
        if (end && *end == '\0' && parsed == value) {
            std::string converted(buf);
            return std::wstring(converted.begin(), converted.end());
        }
    }
    std::wstring fallback;
    for (char* p = buf; *p; ++p) fallback.push_back((wchar_t)(unsigned char)*p);
    return fallback;
}

std::wstring jsonEscape(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 2);
    out.push_back(L'"');
    for (wchar_t c : s) {
        switch (c) {
            case L'"': out += L"\\\""; break;
            case L'\\': out += L"\\\\"; break;
            case L'\b': out += L"\\b"; break;
            case L'\f': out += L"\\f"; break;
            case L'\n': out += L"\\n"; break;
            case L'\r': out += L"\\r"; break;
            case L'\t': out += L"\\t"; break;
            default:
                if ((unsigned)c < 0x20) {
                    wchar_t buf[8] = {};
                    swprintf(buf, 8, L"\\u%04X", (unsigned)c);
                    out += buf;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    out.push_back(L'"');
    return out;
}

bool readTextFile(const std::wstring& path, std::wstring& text, DWORD& lastError) {
    lastError = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        lastError = GetLastError();
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > (LONGLONG)kMaxConfigBytes) {
        lastError = ERROR_FILE_TOO_LARGE;
        CloseHandle(h);
        return false;
    }
    std::string bytes((size_t)size.QuadPart, '\0');
    DWORD read = 0;
    BOOL ok = ReadFile(h, bytes.empty() ? nullptr : &bytes[0], (DWORD)bytes.size(), &read, nullptr);
    CloseHandle(h);
    if (!ok || read != bytes.size()) {
        lastError = ok ? ERROR_HANDLE_EOF : GetLastError();
        return false;
    }
    if (!utf8ToWide(bytes, text)) {
        lastError = ERROR_NO_UNICODE_TRANSLATION;
        return false;
    }
    return true;
}

bool writeTextFile(const std::wstring& path, const std::wstring& text, DWORD& lastError) {
    lastError = 0;
    std::string bytes = wideToUtf8(text);
    if (!text.empty() && bytes.empty()) {
        lastError = ERROR_NO_UNICODE_TRANSLATION;
        return false;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        lastError = GetLastError();
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
    DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok || written != bytes.size()) {
        lastError = ok ? ERROR_WRITE_FAULT : err;
        return false;
    }
    return true;
}

bool isKnownKey(const std::wstring& key) {
    return key == L"focusMinutes" || key == L"idleResetMinutes" || key == L"restSeconds" ||
           key == L"autostart" || key == L"overlayEnabled" ||
           key == L"overlayX" || key == L"overlayY" ||
           key == L"width" || key == L"height" ||
           key == L"paddingX" || key == L"paddingY" ||
           key == L"cornerRadius" || key == L"fontSize" || key == L"fontFace" ||
           key == L"backgroundColor" || key == L"focusColor" ||
           key == L"restColor" || key == L"idleColor";
}

} // namespace

void AppConfig::normalize() {
    focusMinutes = std::clamp(focusMinutes, 1, 600);
    idleResetMinutes = std::clamp(idleResetMinutes, 1, 120);
    restSeconds = std::clamp(restSeconds, 1, 600);
    width = std::clamp(width, 0, 2000);
    height = std::clamp(height, 0, 2000);
    paddingX = clampFloat(paddingX, 0.0f, 200.0f, 12.0f);
    paddingY = clampFloat(paddingY, 0.0f, 200.0f, 6.0f);
    cornerRadius = clampFloat(cornerRadius, 0.0f, 1000.0f, 8.0f);
    fontSize = clampFloat(fontSize, 1.0f, 200.0f, 16.0f);

    if (std::isnan(overlayX)) overlayX = -1.0f;
    else if (overlayX < -100000.0f) overlayX = -100000.0f;
    else if (overlayX > 100000.0f) overlayX = 100000.0f;
    if (std::isnan(overlayY)) overlayY = -1.0f;
    else if (overlayY < -100000.0f) overlayY = -100000.0f;
    else if (overlayY > 100000.0f) overlayY = 100000.0f;

    if (fontFace.find_first_not_of(L" \t\r\n") == std::wstring::npos)
        fontFace = L"Microsoft YaHei UI";
    else
        fontFace = trimWhitespace(fontFace);
}

std::wstring getExecutableDirectory() {
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, &buffer[0], (DWORD)buffer.size());
    buffer.resize(n);
    size_t slash = buffer.find_last_of(L"\\/");
    if (slash != std::wstring::npos) buffer.resize(slash + 1);
    return buffer;
}

ConfigStore::ConfigStore(std::wstring filePath) : filePath_(std::move(filePath)) {}

ConfigStore ConfigStore::forExecutableDirectory() {
    return ConfigStore(getExecutableDirectory() + L"config.json");
}

bool ConfigStore::parseFile(const std::wstring& text, AppConfig& config,
                            std::vector<ConfigExtra>& extras, std::wstring& error) {
    std::vector<RawEntry> entries;
    if (!parseTopLevelEntries(text, entries)) {
        error = L"配置文件不是有效的 JSON 对象。";
        return false;
    }

    AppConfig cfg;
    std::vector<ConfigExtra> unknown;
    for (const RawEntry& entry : entries) {
        const std::wstring& key = entry.key;
        if (key == L"dragModifier") continue;
        if (!isKnownKey(key)) {
            unknown.push_back({ key, entry.raw });
            continue;
        }

        bool ok = true;
        if (key == L"focusMinutes") ok = parseIntRaw(entry.raw, cfg.focusMinutes);
        else if (key == L"idleResetMinutes") ok = parseIntRaw(entry.raw, cfg.idleResetMinutes);
        else if (key == L"restSeconds") ok = parseIntRaw(entry.raw, cfg.restSeconds);
        else if (key == L"autostart") ok = parseBoolRaw(entry.raw, cfg.autostart);
        else if (key == L"overlayEnabled") ok = parseBoolRaw(entry.raw, cfg.overlayEnabled);
        else if (key == L"overlayX") ok = parseFloatRaw(entry.raw, cfg.overlayX);
        else if (key == L"overlayY") ok = parseFloatRaw(entry.raw, cfg.overlayY);
        else if (key == L"width") ok = parseIntRaw(entry.raw, cfg.width);
        else if (key == L"height") ok = parseIntRaw(entry.raw, cfg.height);
        else if (key == L"paddingX") ok = parseFloatRaw(entry.raw, cfg.paddingX);
        else if (key == L"paddingY") ok = parseFloatRaw(entry.raw, cfg.paddingY);
        else if (key == L"cornerRadius") ok = parseFloatRaw(entry.raw, cfg.cornerRadius);
        else if (key == L"fontSize") ok = parseFloatRaw(entry.raw, cfg.fontSize);
        else if (key == L"fontFace") ok = parseStringRaw(entry.raw, cfg.fontFace);
        else if (key == L"backgroundColor") ok = parseStringRaw(entry.raw, cfg.backgroundColor);
        else if (key == L"focusColor") ok = parseStringRaw(entry.raw, cfg.focusColor);
        else if (key == L"restColor") ok = parseStringRaw(entry.raw, cfg.restColor);
        else if (key == L"idleColor") ok = parseStringRaw(entry.raw, cfg.idleColor);
        if (!ok) {
            error = L"配置项 " + key + L" 的值类型无效。";
            return false;
        }
    }

    cfg.normalize();
    config = std::move(cfg);
    extras = std::move(unknown);
    return true;
}

bool ConfigStore::loadOrCreate(std::wstring& error) {
    error.clear();
    DWORD attrs = GetFileAttributesW(filePath_.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
        config_ = AppConfig{};
        config_.normalize();
        extras_.clear();
        loadFailed_ = false;
        createdDefault_ = true;
        return save(error);
    }
    createdDefault_ = false;
    return tryReload(error);
}

bool ConfigStore::tryReload(std::wstring& error) {
    error.clear();
    std::wstring text;
    DWORD lastError = 0;
    if (!readTextFile(filePath_, text, lastError)) {
        loadFailed_ = true;
        error = L"无法读取配置文件（错误 " + std::to_wstring(lastError) + L"）。";
        return false;
    }
    AppConfig loaded;
    std::vector<ConfigExtra> loadedExtras;
    if (!parseFile(text, loaded, loadedExtras, error)) {
        loadFailed_ = true;
        return false;
    }
    config_ = std::move(loaded);
    extras_ = std::move(loadedExtras);
    loadFailed_ = false;
    return true;
}

std::wstring ConfigStore::serialize() const {
    std::wstring out;
    out += L"{\n";
    auto line = [&](const std::wstring& key, const std::wstring& value, bool comma) {
        out += L"  " + jsonEscape(key) + L": " + value + (comma ? L",\n" : L"\n");
    };
    line(L"focusMinutes", std::to_wstring(config_.focusMinutes), true);
    line(L"idleResetMinutes", std::to_wstring(config_.idleResetMinutes), true);
    line(L"restSeconds", std::to_wstring(config_.restSeconds), true);
    line(L"autostart", config_.autostart ? L"true" : L"false", true);
    line(L"overlayEnabled", config_.overlayEnabled ? L"true" : L"false", true);
    line(L"overlayX", formatJsonNumber(config_.overlayX), true);
    line(L"overlayY", formatJsonNumber(config_.overlayY), true);
    line(L"width", std::to_wstring(config_.width), true);
    line(L"height", std::to_wstring(config_.height), true);
    line(L"paddingX", formatJsonNumber(config_.paddingX), true);
    line(L"paddingY", formatJsonNumber(config_.paddingY), true);
    line(L"cornerRadius", formatJsonNumber(config_.cornerRadius), true);
    line(L"fontSize", formatJsonNumber(config_.fontSize), true);
    line(L"fontFace", jsonEscape(config_.fontFace), true);
    line(L"backgroundColor", jsonEscape(config_.backgroundColor), true);
    line(L"focusColor", jsonEscape(config_.focusColor), true);
    line(L"restColor", jsonEscape(config_.restColor), true);
    bool hasExtras = !extras_.empty();
    line(L"idleColor", jsonEscape(config_.idleColor), hasExtras);
    for (size_t i = 0; i < extras_.size(); ++i) {
        const bool comma = i + 1 < extras_.size();
        out += L"  " + jsonEscape(extras_[i].key) + L": " + extras_[i].raw +
               (comma ? L",\n" : L"\n");
    }
    out += L"}\n";
    return out;
}

bool ConfigStore::save(std::wstring& error) {
    error.clear();
    if (loadFailed_) {
        error = L"配置文件读取/解析失败，修正文件并「重新加载配置」前不会保存。";
        return false;
    }
    DWORD lastError = 0;
    if (!writeTextFile(filePath_, serialize(), lastError)) {
        error = L"写入配置文件失败（错误 " + std::to_wstring(lastError) + L"）。";
        return false;
    }
    return true;
}

bool parseColorString(const std::wstring& text, unsigned int& argb) {
    size_t a = 0, b = text.size();
    while (a < b && isWhitespace(text[a])) ++a;
    while (b > a && isWhitespace(text[b - 1])) --b;
    if (b - a < 7 || text[a] != L'#') return false;
    size_t len = b - a - 1;
    if (len != 6 && len != 8) return false;
    unsigned int v = 0;
    for (size_t i = a + 1; i < b; ++i) {
        if (!isHex(text[i])) return false;
        v = (v << 4) | (unsigned)hexValue(text[i]);
    }
    argb = (len == 6) ? (0xFF000000u | v) : v;
    return true;
}

} // namespace eyetimer
