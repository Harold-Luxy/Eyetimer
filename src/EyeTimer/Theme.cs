using System.Windows.Media;
using MediaColor = System.Windows.Media.Color;
using MediaColors = System.Windows.Media.Colors;
using MediaColorConverter = System.Windows.Media.ColorConverter;

namespace EyeTimer;

internal static class Theme
{
    public static SolidColorBrush Brush(string? text, string fallback)
    {
        if (!TryParse(text, out var color) && !TryParse(fallback, out color))
            color = MediaColors.White;
        var brush = new SolidColorBrush(color);
        brush.Freeze();
        return brush;
    }

    private static bool TryParse(string? text, out MediaColor color)
    {
        color = MediaColors.White;
        if (string.IsNullOrWhiteSpace(text)) return false;
        try
        {
            if (MediaColorConverter.ConvertFromString(text.Trim()) is MediaColor parsed)
            {
                color = parsed;
                return true;
            }
        }
        catch
        {
            // 非法颜色退回 fallback
        }
        return false;
    }
}
