using System.Windows.Forms;
using System.Runtime.InteropServices;

namespace EyeTimer;

/// <summary>
/// 隐藏的顶层窗口：接收 WM_DISPLAYCHANGE / WM_DEVICECHANGE 广播，
/// 用于发现 Win+P 切换显示模式、分辨率/DPI 变化、外接显示器连接或断开。
/// </summary>
internal sealed class DisplayChangeWatcher : NativeWindow, IDisposable
{
    private const int WmDisplayChange = 0x007E;
    private const int WmDeviceChange = 0x0219;
    private const int DbtDeviceArrival = 0x8000;
    private const int DbtDeviceRemoveComplete = 0x8004;
    private const int DbtDeviceRemovePending = 0x8003;
    private const int DbtDevTypDeviceInterface = 0x00000005;
    private static readonly Guid GuidDevInterfaceMonitor = new("e6f07b5f-ee97-4a90-b076-33f57bf4eaa7");

    public event Action? Changed;

    public DisplayChangeWatcher()
    {
        var createParams = new CreateParams
        {
            Caption = "EyeTimerDisplayChangeWatcher",
            X = 0,
            Y = 0,
            Width = 0,
            Height = 0,
        };
        CreateHandle(createParams);
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == WmDisplayChange)
        {
            Changed?.Invoke();
        }
        else if (m.Msg == WmDeviceChange)
        {
            int eventType = unchecked((int)m.WParam.ToInt64());
            if (eventType == DbtDeviceArrival ||
                eventType == DbtDeviceRemoveComplete ||
                eventType == DbtDeviceRemovePending)
            {
                if (IsMonitorInterface(m.LParam)) Changed?.Invoke();
            }
        }

        base.WndProc(ref m);
    }

    private static bool IsMonitorInterface(IntPtr lParam)
    {
        if (lParam == IntPtr.Zero) return false;
        try
        {
            // DEV_BROADCAST_DEVICEINTERFACE: size(4), devicetype(4), reserved(4), classguid(16), name...
            int deviceType = Marshal.ReadInt32(lParam, 4);
            if (deviceType != DbtDevTypDeviceInterface) return false;
            var classGuid = Marshal.PtrToStructure<Guid>(IntPtr.Add(lParam, 12));
            return classGuid == GuidDevInterfaceMonitor;
        }
        catch
        {
            return false;
        }
    }

    public void Dispose()
    {
        if (Handle != IntPtr.Zero) DestroyHandle();
        GC.SuppressFinalize(this);
    }
}
