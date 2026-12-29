using System.Runtime.InteropServices;

namespace EyeTimer;

/// <summary>
/// 最近一次键盘/鼠标输入距离现在的毫秒数。GetLastInputInfo 只给时间戳，
/// 不读取按键内容，不需要管理员权限。
/// </summary>
internal static class IdleProbe
{
    [StructLayout(LayoutKind.Sequential)]
    private struct LASTINPUTINFO
    {
        public uint cbSize;
        public uint dwTime;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool GetLastInputInfo(ref LASTINPUTINFO plii);

    public static long GetIdleMilliseconds()
    {
        var info = new LASTINPUTINFO { cbSize = (uint)Marshal.SizeOf<LASTINPUTINFO>() };
        if (!GetLastInputInfo(ref info)) return 0;
        // GetLastInputInfo 与 GetTickCount 同为 32 位滴答，按无符号减法处理 49.7 天回绕。
        return unchecked((uint)Environment.TickCount - info.dwTime);
    }
}
