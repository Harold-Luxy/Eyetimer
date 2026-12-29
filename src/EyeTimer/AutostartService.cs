using Microsoft.Win32;
using System.IO;

namespace EyeTimer;

/// <summary>开机自启：当前用户 Run 键，不需要管理员权限。</summary>
internal static class AutostartService
{
    private const string RunKeyPath = @"Software\Microsoft\Windows\CurrentVersion\Run";
    private const string ValueName = "EyeTimer";

    public static bool TrySet(bool enabled, out string? error)
    {
        error = null;
        try
        {
            using var key = Registry.CurrentUser.CreateSubKey(RunKeyPath, writable: true);
            if (key == null)
            {
                error = "无法打开开机自启注册表键";
                return false;
            }
            if (enabled)
                key.SetValue(ValueName, BuildCommand(), RegistryValueKind.String);
            else
                key.DeleteValue(ValueName, throwOnMissingValue: false);
            return true;
        }
        catch (Exception ex)
        {
            error = ex.Message;
            return false;
        }
    }

    public static bool IsEnabled()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(RunKeyPath);
            return key?.GetValue(ValueName) is string value && value.Length > 0;
        }
        catch
        {
            return false;
        }
    }

    private static string BuildCommand()
    {
        var exe = Environment.ProcessPath ?? throw new InvalidOperationException("无法获取程序路径");
        if (string.Equals(Path.GetFileNameWithoutExtension(exe), "dotnet", StringComparison.OrdinalIgnoreCase))
        {
            var dll = typeof(AutostartService).Assembly.Location;
            return $"\"{exe}\" \"{dll}\"";
        }
        return $"\"{exe}\"";
    }
}
