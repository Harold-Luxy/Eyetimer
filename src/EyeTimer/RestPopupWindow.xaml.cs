using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;

namespace EyeTimer;

/// <summary>
/// 到期提醒弹窗：置顶、按 App 缓存的屏幕锚点居中，可直接关闭（✕ / Esc / Alt+F4）。
/// 每个实例绑定一块物理屏（DeviceName）。软件启动时预创建并完成 DPI 适配，
/// 平时以透明 + 点击穿透状态隐藏；到达望远时直接显示，不再依赖显示前的定时等待。
/// </summary>
public partial class RestPopupWindow : Window
{
    public const double WidthDip = 520;
    public const double HeightDip = 226;

    private const int GwlExStyle = -20;
    private const int WsExTransparent = 0x20;
    private const int WsExToolWindow = 0x80;
    private const uint SwpNoActivate = 0x0010;
    private static readonly IntPtr HwndTopmost = new(-1);

    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(
        IntPtr hWnd, IntPtr hWndInsertAfter, int x, int y, int cx, int cy, uint flags);

    [DllImport("user32.dll")]
    private static extern int GetWindowLong(IntPtr hWnd, int nIndex);

    [DllImport("user32.dll")]
    private static extern int SetWindowLong(IntPtr hWnd, int nIndex, int dwNewLong);

    private bool _allowClose;
    private bool _hasAnchor;
    private int _anchorX;
    private int _anchorY;
    private int _anchorWidth;
    private int _anchorHeight;

    /// <summary>该弹窗负责的物理屏幕设备名（读取屏幕参数时记录）。</summary>
    public string DeviceName { get; private set; } = string.Empty;

    public event Action? DismissedByUser;

    public RestPopupWindow()
    {
        InitializeComponent();
        PreviewKeyDown += OnPreviewKeyDown;
        DpiChanged += (_, _) => Dispatcher.BeginInvoke(new Action(Anchor));
        Closing += OnClosing;
    }

    private string Id => GetHashCode().ToString("X");

    public void SetAnchor(string deviceName, int x, int y, int width, int height)
    {
        DeviceName = deviceName;
        _anchorX = x;
        _anchorY = y;
        _anchorWidth = width;
        _anchorHeight = height;
        _hasAnchor = true;
        if (new WindowInteropHelper(this).Handle != IntPtr.Zero) Anchor();
    }

    /// <summary>
    /// 锚点未变化时返回 false；无论是否变化都重新套用位置和物理尺寸，
    /// 避免显示旋转或 DPI 切换后窗口被缩成错误的像素尺寸。
    /// </summary>
    public bool UpdateAnchorIfChanged(int x, int y, int width, int height)
    {
        bool changed = !_hasAnchor ||
                       _anchorX != x || _anchorY != y ||
                       _anchorWidth != width || _anchorHeight != height;
        _anchorX = x;
        _anchorY = y;
        _anchorWidth = width;
        _anchorHeight = height;
        _hasAnchor = true;
        Anchor();
        return changed;
    }

    /// <summary>
    /// 启动时预创建：窗口以透明 + 点击穿透状态显示，先让 WPF 完成 DPI 切换和布局；
    /// 平时不显示内容、不拦截鼠标，到达望远时直接切换为可见可交互即可。
    /// </summary>
    public void PrepareHidden()
    {
        var hwnd = new WindowInteropHelper(this).EnsureHandle();
        if (hwnd != IntPtr.Zero)
        {
            int exStyle = GetWindowLong(hwnd, GwlExStyle);
            exStyle |= WsExToolWindow | WsExTransparent;
            SetWindowLong(hwnd, GwlExStyle, exStyle);
            Anchor();
        }
        Opacity = 0;
        ShowActivated = false;
        if (!IsVisible) Show();
    }

    /// <summary>进入望远倒计时显示：恢复倒计时界面并显示可交互。</summary>
    public void ShowForRest(long remainingMs, long totalMs)
    {
        RestPanel.Visibility = Visibility.Visible;
        AwaitingText.Visibility = Visibility.Collapsed;
        UpdateCountdown(remainingMs, totalMs);
        SetTransparent(false);
        Opacity = 1;
        if (!IsVisible) Show();
        Anchor();
    }

    public void UpdateCountdown(long remainingMs, long totalMs)
    {
        int seconds = (int)Math.Ceiling(Math.Max(0, remainingMs) / 1000.0);
        string text = $"倒计时：{seconds}S";
        if (CountdownText.Text != text) CountdownText.Text = text;
        Bar.Value = totalMs > 0 ? Math.Clamp(remainingMs * 100.0 / totalMs, 0, 100) : 0;
    }

    /// <summary>
    /// 倒计时结束但弹窗不关闭：隐藏倒计时/进度条/说明，只保留主提示
    /// 「望远倒计时已结束」「操作电脑以开始下一轮专注计时」；右上角关闭按钮（及 Esc / Alt+F4）仍可用。
    /// </summary>
    public void ShowAwaitingMessage()
    {
        RestPanel.Visibility = Visibility.Collapsed;
        AwaitingText.Visibility = Visibility.Visible;
        SetTransparent(false);
        Opacity = 1;
        if (!IsVisible) Show();
        Anchor();
    }

    /// <summary>本轮弹窗结束：退回透明 + 点击穿透的隐藏状态，窗口保留供下一轮复用。</summary>
    public void HideFromRest()
    {
        Opacity = 0;
        SetTransparent(true);
    }

    /// <summary>仅程序退出或重建弹窗池时真正关闭窗口。</summary>
    public void CloseForExit()
    {
        _allowClose = true;
        if (IsLoaded) Close();
    }

    private void OnCloseClick(object sender, RoutedEventArgs e) => RequestDismiss();

    private void OnPreviewKeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            RequestDismiss();
        }
    }

    private void RequestDismiss()
    {
        if (_allowClose)
        {
            Close();
            return;
        }
        DismissedByUser?.Invoke();
    }

    private void OnClosing(object? sender, CancelEventArgs e)
    {
        if (_allowClose) return;
        // 用户通过 Alt+F4 / WM_CLOSE 关闭：不销毁窗口（它会被复用），只通知 App 隐藏整组弹窗。
        e.Cancel = true;
        DismissedByUser?.Invoke();
    }

    private void SetTransparent(bool transparent)
    {
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero) return;
        int exStyle = GetWindowLong(hwnd, GwlExStyle);
        if (transparent) exStyle |= WsExTransparent;
        else exStyle &= ~WsExTransparent;
        SetWindowLong(hwnd, GwlExStyle, exStyle);
    }

    private void Anchor()
    {
        if (!_hasAnchor) return;
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero) return;
        // 只移动不缩放时，显示器旋转或 DPI 切换后 WPF 可能把窗口保持在错误的像素尺寸，
        // 导致内容被裁切；这里按目标屏幕的物理像素尺寸显式校准。
        SetWindowPos(hwnd, HwndTopmost, _anchorX, _anchorY, _anchorWidth, _anchorHeight, SwpNoActivate);
        Log.Write($"popup {Id} anchor {DeviceName} {_anchorX},{_anchorY} size={_anchorWidth}x{_anchorHeight}");
    }
}
