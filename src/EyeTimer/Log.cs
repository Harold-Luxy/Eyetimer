using System.IO;
using System.Text;

namespace EyeTimer;

/// <summary>只在设置环境变量 EYETIMER_DEBUG=1 时写 exe 同目录 debug.log。</summary>
internal static class Log
{
    private static bool _enabled;
    private static string? _path;

    public static void Init()
    {
        _enabled = Environment.GetEnvironmentVariable("EYETIMER_DEBUG") == "1";
        if (!_enabled) return;
        try
        {
            _path = Path.Combine(AppContext.BaseDirectory, "debug.log");
            File.AppendAllText(_path,
                $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}] === EyeTimer start pid={Environment.ProcessId} ===\n",
                Encoding.UTF8);
        }
        catch
        {
            _enabled = false;
        }
    }

    public static void Write(string message)
    {
        if (!_enabled || _path == null) return;
        try
        {
            File.AppendAllText(_path, $"[{DateTime.Now:HH:mm:ss.fff}] {message}\n", Encoding.UTF8);
        }
        catch
        {
            // 日志失败不影响主流程
        }
    }
}
