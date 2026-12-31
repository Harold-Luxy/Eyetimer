#include "render.h"

#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace eyetimer {
namespace {

using Gdiplus::Color;
using Gdiplus::Font;
using Gdiplus::FontFamily;
using Gdiplus::FontStyle;
using Gdiplus::FontStyleBold;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::GraphicsPath;
using Gdiplus::PointF;
using Gdiplus::RectF;
using Gdiplus::StringFormat;
using Gdiplus::StringFormatFlagsNoClip;
using Gdiplus::StringFormatFlagsNoWrap;
using Gdiplus::UnitPixel;

ULONG_PTR g_gdiplusToken = 0;
bool g_gdiplusInitialized = false;

Color toColor(unsigned int argb) {
    return Color((BYTE)(argb >> 24), (BYTE)(argb >> 16), (BYTE)(argb >> 8), (BYTE)argb);
}

std::unique_ptr<FontFamily> createFamily(const std::wstring& face) {
    const wchar_t* name = face.empty() ? L"Microsoft YaHei UI" : face.c_str();
    auto family = std::make_unique<FontFamily>(name);
    if (family->GetLastStatus() != Gdiplus::Ok) {
        family = std::make_unique<FontFamily>(L"Microsoft YaHei UI");
    }
    if (family->GetLastStatus() != Gdiplus::Ok) {
        family = std::make_unique<FontFamily>(L"Segoe UI");
    }
    if (family->GetLastStatus() != Gdiplus::Ok) return nullptr;
    return family;
}

bool measureText(Graphics& graphics, const Font& font, const std::wstring& text,
                 StringFormat& format, float& width, float& height) {
    if (text.empty()) {
        width = 0.0f;
        height = 0.0f;
        return true;
    }
    RectF bounds;
    if (graphics.MeasureString(text.c_str(), (int)text.size(), &font, PointF(0.0f, 0.0f),
                               &format, &bounds) != Gdiplus::Ok)
        return false;
    width = bounds.Width;
    height = bounds.Height;
    return true;
}

void drawTextAt(Graphics& graphics, const Font& font, const std::wstring& text,
                unsigned int argb, float x, float y, StringFormat& format) {
    if (text.empty()) return;
    Gdiplus::SolidBrush brush(toColor(argb));
    graphics.DrawString(text.c_str(), (int)text.size(), &font, PointF(x, y), &format, &brush);
}

void drawTextCentered(Graphics& graphics, const Font& font, const std::wstring& text,
                      unsigned int argb, float centerX, float centerY, StringFormat& format) {
    float width = 0.0f, height = 0.0f;
    if (!measureText(graphics, font, text, format, width, height)) return;
    drawTextAt(graphics, font, text, argb, centerX - width / 2.0f, centerY - height / 2.0f, format);
}

void addRoundRectPath(GraphicsPath& path, const RectF& rect, float radius) {
    float r = std::max(0.0f, std::min(radius, std::min(rect.Width, rect.Height) / 2.0f));
    if (r <= 0.01f) {
        path.AddRectangle(rect);
        return;
    }
    const float d = r * 2.0f;
    path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y + rect.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.Y + rect.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fillRoundRect(Graphics& graphics, const RectF& rect, float radius, unsigned int argb) {
    GraphicsPath path;
    addRoundRectPath(path, rect, radius);
    Gdiplus::SolidBrush brush(toColor(argb));
    graphics.FillPath(&brush, &path);
}

bool ensureSurface(RenderSurface& surface, int width, int height) {
    if (surface.bitmap && surface.width == width && surface.height == height)
        return true;
    destroySurface(surface);
    if (width <= 0 || height <= 0) return false;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        if (bitmap) DeleteObject(bitmap);
        return false;
    }
    surface.bitmap = bitmap;
    surface.bits = bits;
    surface.width = width;
    surface.height = height;
    return true;
}

bool beginSurface(Graphics& graphics, RenderSurface& surface, int width, int height) {
    (void)graphics;
    return ensureSurface(surface, width, height);
}

} // namespace

bool renderInit() {
    if (g_gdiplusInitialized) return true;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr) != Gdiplus::Ok) return false;
    g_gdiplusInitialized = true;
    return true;
}

void renderShutdown() {
    if (!g_gdiplusInitialized) return;
    Gdiplus::GdiplusShutdown(g_gdiplusToken);
    g_gdiplusToken = 0;
    g_gdiplusInitialized = false;
}

void destroySurface(RenderSurface& surface) {
    if (surface.bitmap) DeleteObject(surface.bitmap);
    surface = RenderSurface{};
}

bool renderOverlay(RenderSurface& surface, const AppConfig& config,
                   const std::wstring& text, unsigned int textColor, float scale) {
    if (!g_gdiplusInitialized) return false;
    scale = std::max(0.01f, scale);

    auto family = createFamily(config.fontFace);
    if (!family) return false;
    const float fontPx = std::max(1.0f, config.fontSize * scale);
    const float padX = std::max(0.0f, config.paddingX * scale);
    const float padY = std::max(0.0f, config.paddingY * scale);

    int provisionalW = 1;
    int provisionalH = 1;
    const bool fixedSize = config.width > 0 && config.height > 0;
    if (fixedSize) {
        provisionalW = std::max(1, (int)std::floor(config.width * scale + 0.5f));
        provisionalH = std::max(1, (int)std::floor(config.height * scale + 0.5f));
    } else {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = 1;
        info.bmiHeader.biHeight = -1;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP tmp = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!tmp || !bits) {
            if (tmp) DeleteObject(tmp);
            return false;
        }
        {
            Gdiplus::Bitmap bmp(1, 1, 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&bmp);
            Font font(family.get(), fontPx, FontStyleRegular, UnitPixel);
            StringFormat format(StringFormat::GenericTypographic());
            format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
            float textW = 0.0f, textH = 0.0f;
            if (!measureText(g, font, text, format, textW, textH)) {
                DeleteObject(tmp);
                return false;
            }
            provisionalW = std::max(1, (int)std::ceil(textW + padX * 2.0f - 0.001f));
            provisionalH = std::max(1, (int)std::ceil(textH + padY * 2.0f - 0.001f));
        }
        DeleteObject(tmp);
    }

    if (!ensureSurface(surface, provisionalW, provisionalH)) return false;

    Gdiplus::Bitmap bitmap(surface.width, surface.height, surface.width * 4,
                           PixelFormat32bppPARGB, (BYTE*)surface.bits);
    if (bitmap.GetLastStatus() != Gdiplus::Ok) return false;
    Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.Clear(Color(0, 0, 0, 0));

    unsigned int backgroundArgb = 0x50000000u;
    parseColorString(config.backgroundColor, backgroundArgb);
    float radius = std::max(0.0f, config.cornerRadius * scale);
    fillRoundRect(graphics, RectF(0.0f, 0.0f, (float)surface.width, (float)surface.height),
                  radius, backgroundArgb);

    Font font(family.get(), fontPx, FontStyleRegular, UnitPixel);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    float textW = 0.0f, textH = 0.0f;
    if (!measureText(graphics, font, text, format, textW, textH)) return false;

    float x, y;
    if (fixedSize) {
        x = ((float)surface.width - textW) / 2.0f;
        y = ((float)surface.height - textH) / 2.0f;
    } else {
        x = padX;
        y = ((float)surface.height - textH) / 2.0f;
    }
    drawTextAt(graphics, font, text, textColor, x, y, format);
    return true;
}

bool renderRestPopup(RenderSurface& surface, float scale, bool awaiting,
                     int seconds, float progressPercent, bool closeHover) {
    if (!g_gdiplusInitialized) return false;
    scale = std::max(0.01f, scale);
    const int width = std::max(1, (int)std::nearbyint(kPopupWidthDip * scale));
    const int height = std::max(1, (int)std::nearbyint(kPopupHeightDip * scale));
    if (!ensureSurface(surface, width, height)) return false;

    Gdiplus::Bitmap bitmap(surface.width, surface.height, surface.width * 4,
                           PixelFormat32bppPARGB, (BYTE*)surface.bits);
    if (bitmap.GetLastStatus() != Gdiplus::Ok) return false;
    Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.Clear(Color(0, 0, 0, 0));

    const RectF card(0.0f, 0.0f, (float)surface.width, (float)surface.height);
    const float radius = 16.0f * scale;
    GraphicsPath cardPath;
    addRoundRectPath(cardPath, card, radius);
    Gdiplus::SolidBrush cardBrush(toColor(0xFF1B1D21u));
    graphics.FillPath(&cardBrush, &cardPath);
    Gdiplus::Pen borderPen(toColor(0x33FFFFFFu), std::max(1.0f, 1.0f * scale));
    graphics.DrawPath(&borderPen, &cardPath);

    auto family = createFamily(L"Microsoft YaHei UI");
    if (!family) return false;

    if (!awaiting) {
        Font headingFont(family.get(), 34.0f * scale, FontStyleBold, UnitPixel);
        Font countdownFont(family.get(), 26.0f * scale, FontStyleBold, UnitPixel);
        Font footerFont(family.get(), 14.0f * scale, FontStyleRegular, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);

        drawTextCentered(graphics, headingFont, L"您需要望远", 0xFFFFFFFFu,
                         260.0f * scale, 60.5f * scale, format);
        std::wstring countdown = L"倒计时：" + std::to_wstring(seconds) + L"S";
        drawTextCentered(graphics, countdownFont, countdown, 0xFFFFE066u,
                         259.25f * scale, 111.25f * scale, format);
        drawTextCentered(graphics, footerFont, L"休息一下，看看远处。", 0x88FFFFFFu,
                         255.0f * scale, 180.75f * scale, format);

        const float barLeft = 37.0f * scale;
        const float barTop = 149.0f * scale;
        const float barWidth = 446.0f * scale;
        const float barHeight = 6.0f * scale;
        const float barRadius = 3.0f * scale;
        fillRoundRect(graphics, RectF(barLeft, barTop, barWidth, barHeight),
                      barRadius, 0x22FFFFFFu);
        float percent = std::clamp(progressPercent, 0.0f, 100.0f);
        float fillWidth = barWidth * percent / 100.0f;
        if (fillWidth > 0.0f) {
            fillRoundRect(graphics, RectF(barLeft, barTop, fillWidth, barHeight),
                          barRadius, 0xFFFFE066u);
        }
    } else {
        Font awaitingFont(family.get(), 28.0f * scale, FontStyleBold, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
        drawTextCentered(graphics, awaitingFont, L"望远倒计时已结束", 0xFFFFFFFFu,
                         260.0f * scale, 95.5f * scale, format);
        drawTextCentered(graphics, awaitingFont, L"操作电脑以开始下一轮专注计时", 0xFFFFFFFFu,
                         260.0f * scale, 133.0f * scale, format);
    }

    const float closeX = 482.0f * scale;
    const float closeY = 32.0f * scale;
    if (closeHover) {
        Gdiplus::SolidBrush hoverBrush(toColor(0x22FFFFFFu));
        const float r = 15.0f * scale;
        graphics.FillEllipse(&hoverBrush, closeX - r, closeY - r, r * 2.0f, r * 2.0f);
    }
    Gdiplus::Pen closePen(toColor(0x99FFFFFFu), std::max(1.0f, 1.4f * scale));
    closePen.SetStartCap(Gdiplus::LineCapRound);
    closePen.SetEndCap(Gdiplus::LineCapRound);
    const float arm = 5.2f * scale;
    graphics.DrawLine(&closePen, closeX - arm, closeY - arm, closeX + arm, closeY + arm);
    graphics.DrawLine(&closePen, closeX + arm, closeY - arm, closeX - arm, closeY + arm);
    return true;
}

bool presentLayeredWindow(HWND hwnd, const RenderSurface& surface, int x, int y, bool show) {
    if (!hwnd || !surface.bitmap) return false;
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    HDC memory = CreateCompatibleDC(screen);
    if (!memory) {
        ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = SelectObject(memory, surface.bitmap);
    POINT source{ 0, 0 };
    POINT destination{ x, y };
    SIZE size{ surface.width, surface.height };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, surface.width, surface.height, SWP_NOACTIVATE);
    BOOL ok = UpdateLayeredWindow(hwnd, screen, &destination, &size, memory, &source, 0,
                                  &blend, ULW_ALPHA);
    SelectObject(memory, old);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (ok && show) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    return ok == TRUE;
}

} // namespace eyetimer
