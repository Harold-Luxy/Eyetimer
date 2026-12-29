using System.Text.Json;
using System.Text.Json.Serialization;
using System.IO;

namespace EyeTimer;

/// <summary>config.json（exe 同目录）的配置模型。</summary>
public sealed class AppConfig
{
    public const string FileName = "config.json";

    public const int FocusMinutesMin = 1;
    public const int FocusMinutesMax = 600;
    public const int IdleResetMinutesMin = 1;
    public const int IdleResetMinutesMax = 120;
    public const int RestSecondsMin = 1;
    public const int RestSecondsMax = 600;

    public int FocusMinutes { get; set; } = 20;
    public int IdleResetMinutes { get; set; } = 5;
    public int RestSeconds { get; set; } = 60;
    public bool Autostart { get; set; } = true;
    public bool OverlayEnabled { get; set; } = true;

    public float OverlayX { get; set; } = -1;
    public float OverlayY { get; set; } = -1;
    public int Width { get; set; }
    public int Height { get; set; }
    public float PaddingX { get; set; } = 12;
    public float PaddingY { get; set; } = 6;
    public float CornerRadius { get; set; } = 8;
    public float FontSize { get; set; } = 16;
    public string FontFace { get; set; } = "Microsoft YaHei UI";
    public string BackgroundColor { get; set; } = "#50000000";
    public string FocusColor { get; set; } = "#FFFFFFFF";
    public string RestColor { get; set; } = "#FFFFE066";
    public string IdleColor { get; set; } = "#FF9E9E9E";

    /// <summary>保留用户手写的未知键，保存时原样写回。</summary>
    [JsonExtensionData]
    public Dictionary<string, JsonElement>? Extra { get; set; }

    public void Normalize()
    {
        FocusMinutes = Math.Clamp(FocusMinutes, FocusMinutesMin, FocusMinutesMax);
        IdleResetMinutes = Math.Clamp(IdleResetMinutes, IdleResetMinutesMin, IdleResetMinutesMax);
        RestSeconds = Math.Clamp(RestSeconds, RestSecondsMin, RestSecondsMax);
        Width = Math.Clamp(Width, 0, 2000);
        Height = Math.Clamp(Height, 0, 2000);
        PaddingX = ClampFloat(PaddingX, 0, 200, 12);
        PaddingY = ClampFloat(PaddingY, 0, 200, 6);
        CornerRadius = ClampFloat(CornerRadius, 0, 1000, 8);
        FontSize = ClampFloat(FontSize, 1, 200, 16);
        if (float.IsNaN(OverlayX)) OverlayX = -1;
        if (float.IsNaN(OverlayY)) OverlayY = -1;
        // -1 是「自动停靠」的哨兵值；其余负值合法（位于主屏左侧的显示器）。
        OverlayX = Math.Clamp(OverlayX, -100000, 100000);
        OverlayY = Math.Clamp(OverlayY, -100000, 100000);
        if (string.IsNullOrWhiteSpace(FontFace)) FontFace = "Microsoft YaHei UI";
        FontFace = FontFace.Trim();
        // 拖动已固定为 Ctrl + 左键，旧配置里的 dragModifier 不再使用，保存时清理掉。
        Extra?.Remove("dragModifier");
    }

    private static float ClampFloat(float value, float min, float max, float fallback)
    {
        if (float.IsNaN(value) || float.IsInfinity(value)) return fallback;
        return Math.Clamp(value, min, max);
    }
}

/// <summary>config.json 读写。永不因解析失败覆盖原文件。</summary>
public sealed class ConfigStore
{
    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = true,
        ReadCommentHandling = JsonCommentHandling.Skip,
        AllowTrailingCommas = true,
    };

    public ConfigStore(string filePath)
    {
        FilePath = filePath;
    }

    public string FilePath { get; }
    public AppConfig Config { get; private set; } = new();
    public bool CreatedDefault { get; private set; }
    /// <summary>config.json 读取/解析失败时为 true；成功重新读取前禁止写回。</summary>
    public bool LoadFailed { get; private set; }

    /// <summary>读取；不存在则写出默认配置。返回错误信息或 null。</summary>
    public string? LoadOrCreate()
    {
        if (!File.Exists(FilePath))
        {
            Config = new AppConfig();
            Config.Normalize();
            CreatedDefault = true;
            LoadFailed = false;
            return Save();
        }
        return TryReload();
    }

    /// <summary>重新读取；失败时保留当前内存配置。</summary>
    public string? TryReload()
    {
        try
        {
            var json = File.ReadAllText(FilePath, System.Text.Encoding.UTF8);
            var config = JsonSerializer.Deserialize<AppConfig>(json, Options) ?? new AppConfig();
            config.Normalize();
            Config = config;
            LoadFailed = false;
            return null;
        }
        catch (Exception ex)
        {
            LoadFailed = true;
            return ex.Message;
        }
    }

    public string? Save()
    {
        if (LoadFailed)
            return "配置文件读取/解析失败，修正文件并「重新加载配置」前不会保存。";
        try
        {
            var json = JsonSerializer.Serialize(Config, Options);
            File.WriteAllText(FilePath, json + Environment.NewLine, new System.Text.UTF8Encoding(false));
            return null;
        }
        catch (Exception ex)
        {
            return ex.Message;
        }
    }

    public static ConfigStore CreateForDirectory(string directory)
    {
        return new ConfigStore(Path.Combine(directory, AppConfig.FileName));
    }
}
