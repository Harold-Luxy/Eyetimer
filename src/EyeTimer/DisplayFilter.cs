using System.Runtime.InteropServices;

namespace EyeTimer;

/// <summary>
/// 识别显示设备是否由真实物理显示适配器驱动。
/// 排除软件/虚拟显示适配器（Parsec VDA、间接显示驱动等由 ROOT/SWD 总线枚举的设备）、
/// 镜像驱动与远程显示。无法确认时按非物理处理。
/// </summary>
internal static class DisplayFilter
{
    private const int DisplayDeviceAttachedToDesktop = 0x00000001;
    private const int DisplayDeviceMirroringDriver = 0x00000008;
    private const int DisplayDeviceRemote = 0x04000000;

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DisplayDevice
    {
        public int Cb;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string? DeviceName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string? DeviceString;
        public int StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string? DeviceId;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string? DeviceKey;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool EnumDisplayDevices(
        string? lpDevice, uint iDevNum, ref DisplayDevice lpDisplayDevice, uint dwFlags);

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    private const uint MonitorDefaultToNearest = 2;
    private const int MdtEffectiveDpi = 0;

    [DllImport("user32.dll")]
    private static extern IntPtr MonitorFromRect(ref NativeRect lprc, uint dwFlags);

    [DllImport("shcore.dll")]
    private static extern int GetDpiForMonitor(IntPtr hmonitor, int dpiType, out uint dpiX, out uint dpiY);

    /// <summary>该工作区所在显示器的有效 DPI 缩放（1.0 = 96 DPI）。</summary>
    public static double GetEffectiveDpiScale(System.Drawing.Rectangle workingArea)
    {
        try
        {
            var rect = new NativeRect
            {
                Left = workingArea.Left,
                Top = workingArea.Top,
                Right = workingArea.Right,
                Bottom = workingArea.Bottom,
            };
            var monitor = MonitorFromRect(ref rect, MonitorDefaultToNearest);
            if (monitor != IntPtr.Zero &&
                GetDpiForMonitor(monitor, MdtEffectiveDpi, out uint dpiX, out _) == 0 &&
                dpiX > 0)
                return dpiX / 96.0;
        }
        catch
        {
            // 取不到时退回 100%
        }
        return 1.0;
    }

    /// <param name="deviceName">GDI 显示设备名，如 <c>\\.\DISPLAY1</c>。</param>
    public static bool IsPhysicalDisplay(string deviceName)
    {
        if (string.IsNullOrEmpty(deviceName)) return false;

        for (uint i = 0; ; i++)
        {
            var device = new DisplayDevice { Cb = Marshal.SizeOf<DisplayDevice>() };
            if (!EnumDisplayDevices(null, i, ref device, 0)) break;
            if (!string.Equals(device.DeviceName, deviceName, StringComparison.OrdinalIgnoreCase)) continue;

            int flags = device.StateFlags;
            if ((flags & DisplayDeviceAttachedToDesktop) == 0) return false;
            if ((flags & DisplayDeviceMirroringDriver) != 0) return false;
            if ((flags & DisplayDeviceRemote) != 0) return false;

            string id = device.DeviceId ?? string.Empty;
            if (id.StartsWith("ROOT\\", StringComparison.OrdinalIgnoreCase) ||
                id.StartsWith("SWD\\", StringComparison.OrdinalIgnoreCase))
                return false;

            return true;
        }
        return false;
    }
}
