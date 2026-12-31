#pragma once

#include <string>
#include <utility>
#include <vector>

namespace eyetimer {

struct AppConfig {
    int focusMinutes = 20;
    int idleResetMinutes = 5;
    int restSeconds = 60;
    bool autostart = true;
    bool overlayEnabled = true;
    float overlayX = -1.0f;
    float overlayY = -1.0f;
    int width = 0;
    int height = 0;
    float paddingX = 12.0f;
    float paddingY = 6.0f;
    float cornerRadius = 8.0f;
    float fontSize = 16.0f;
    std::wstring fontFace = L"Microsoft YaHei UI";
    std::wstring backgroundColor = L"#50000000";
    std::wstring focusColor = L"#FFFFFFFF";
    std::wstring restColor = L"#FFFFE066";
    std::wstring idleColor = L"#FF9E9E9E";

    void normalize();
};

/// JSON 中无法解析为已知键的顶层键值，保存时原样写回。
struct ConfigExtra {
    std::wstring key;
    std::wstring raw;
};

class ConfigStore {
public:
    explicit ConfigStore(std::wstring filePath);

    static ConfigStore forExecutableDirectory();

    bool loadOrCreate(std::wstring& error);
    bool tryReload(std::wstring& error);
    bool save(std::wstring& error);

    const AppConfig& config() const { return config_; }
    AppConfig& config() { return config_; }
    bool loadFailed() const { return loadFailed_; }
    bool createdDefault() const { return createdDefault_; }
    const std::wstring& filePath() const { return filePath_; }

private:
    bool parseFile(const std::wstring& text, AppConfig& config,
                   std::vector<ConfigExtra>& extras, std::wstring& error);
    std::wstring serialize() const;

    std::wstring filePath_;
    AppConfig config_;
    std::vector<ConfigExtra> extras_;
    bool loadFailed_ = false;
    bool createdDefault_ = false;
};

std::wstring getExecutableDirectory();

/// 解析 #AARRGGBB / #RRGGBB；失败返回 false。
bool parseColorString(const std::wstring& text, unsigned int& argb);

} // namespace eyetimer
