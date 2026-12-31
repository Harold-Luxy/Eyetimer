#pragma once

#include <windows.h>

#include <string>

#include "config.h"

namespace eyetimer {

constexpr float kPopupWidthDip = 520.0f;
constexpr float kPopupHeightDip = 226.0f;

struct RenderSurface {
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
    int width = 0;
    int height = 0;
};

bool renderInit();
void renderShutdown();
void destroySurface(RenderSurface& surface);

/// 按目标屏幕缩放绘制浮窗；尺寸在 surface 中返回。
bool renderOverlay(RenderSurface& surface, const AppConfig& config,
                   const std::wstring& text, unsigned int textColor, float scale);

/// 绘制休息弹窗；awaiting 为 true 时显示等待下一轮提示。
bool renderRestPopup(RenderSurface& surface, float scale, bool awaiting,
                     int seconds, float progressPercent, bool closeHover);

/// 将 surface 更新到分层窗口。show 为 true 时同时显示窗口。
bool presentLayeredWindow(HWND hwnd, const RenderSurface& surface, int x, int y, bool show);

} // namespace eyetimer
