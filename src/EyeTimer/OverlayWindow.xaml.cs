using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using EyeTimer.Core;
using MediaBrushes = System.Windows.Media.Brushes;
using MediaFontFamily = System.Windows.Media.FontFamily;

namespace EyeTimer;

/// <summary>
/// 可选的小浮窗：点击穿透、置顶；样式来自 config.json，配置方法沿用 InputStatus 的
/// 那套（#AARRGGBB、width/height=0 自动、paddingX/Y、cornerRadius、fontSize、fontFace）。
/// 长按 Ctrl 后左键拖动可移动位置，位置写回 config.json。
/// 显示期间每 0.5 秒重新把窗口提到 TOPMOST 顶层，避免被后来的置顶窗口压住。
/// </summary>
public partial class OverlayWindow : Window
{
    private const int GWL_EXSTYLE = -20;
    private const int WS_EX_TRANSPARENT = 0x20;
    private const int WS_EX_TOOLWINDOW = 0x80;
    private const int WS_EX_LAYERED = 0x80000;
    private const int WS_EX_NOACTIVATE = 0x08000000;

    private const uint SWP_NOSIZE = 0x0001;
    private const uint SWP_NOMOVE = 0x0002;
    private const uint SWP_NOACTIVATE = 0x0010;
    private const int SW_SHOWNOACTIVATE = 4;
    private static readonly IntPtr HwndTopmost = new(-1);

    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint
    {
        public int X;
        public int Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [DllImport("user32.dll")]
    private static extern int GetWindowLong(IntPtr hWnd, int nIndex);

    [DllImport("user32.dll")]
    private static extern int SetWindowLong(IntPtr hWnd, int nIndex, int dwNewLong);

    [DllImport("user32.dll")]
    private static extern bool GetWindowRect(IntPtr hWnd, out NativeRect rect);

    [DllImport("user32.dll")]
    private static extern bool GetCursorPos(out NativePoint point);

    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int x, int y, int cx, int cy, uint flags);

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

    private readonly DispatcherTimer _dragTimer;
    private readonly DispatcherTimer _topmostTimer;
    private AppConfig _config = new();
    private SolidColorBrush _focusBrush = MediaBrushes.White;
    private SolidColorBrush _restBrush = MediaBrushes.Yellow;
    private SolidColorBrush _idleBrush = MediaBrushes.Gray;
    private Action<double, double>? _onMoved;
    private bool _dragging;
    private int _dragOffsetX;
    private int _dragOffsetY;
    private bool _allowClose;

    /// <summary>窗口是否已经真正关闭（用于告诉 App 需要重建）。</summary>
    public bool IsClosed { get; private set; }

    public OverlayWindow()
    {
        InitializeComponent();
        _dragTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(50) };
        _dragTimer.Tick += (_, _) => DragTick();
        _topmostTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
        _topmostTimer.Tick += (_, _) => ReassertTopmost();
        SourceInitialized += OnSourceInitialized;
        Loaded += (_, _) =>
        {
            PositionIfAuto();
            UpdateDragTimerState();
            UpdateTopmostTimerState();
        };
        SizeChanged += (_, _) => PositionIfAuto();
        IsVisibleChanged += (_, _) =>
        {
            Log.Write($"overlay visible={IsVisible}");
            if (IsVisible)
            {
                PositionIfAuto();
                UpdateDragTimerState();
                UpdateTopmostTimerState();
            }
            else
            {
                _dragging = false;
                _dragTimer.Stop();
                _topmostTimer.Stop();
            }
        };
        Closing += OnClosing;
        Closed += (_, _) =>
        {
            IsClosed = true;
            _dragTimer.Stop();
            _topmostTimer.Stop();
            Log.Write("overlay closed");
        };
    }

    public void Initialize(AppConfig config, Action<double, double> onMoved)
    {
        _onMoved = onMoved;
        ApplyConfig(config);
    }

    public void ApplyConfig(AppConfig config)
    {
        _config = config;
        Root.CornerRadius = new CornerRadius(Math.Max(0, config.CornerRadius));
        Root.Background = Theme.Brush(config.BackgroundColor, "#50000000");
        Root.Padding = new Thickness(
            Math.Max(0, config.PaddingX),
            Math.Max(0, config.PaddingY),
            Math.Max(0, config.PaddingX),
            Math.Max(0, config.PaddingY));

        var familyName = string.IsNullOrWhiteSpace(config.FontFace) ? "Microsoft YaHei UI" : config.FontFace;
        try
        {
            Label.FontFamily = new MediaFontFamily(familyName);
        }
        catch
        {
            Label.FontFamily = new MediaFontFamily("Microsoft YaHei UI");
        }
        Label.FontSize = Math.Clamp(config.FontSize, 1, 200);

        _focusBrush = Theme.Brush(config.FocusColor, "#FFFFFFFF");
        _restBrush = Theme.Brush(config.RestColor, "#FFFFE066");
        _idleBrush = Theme.Brush(config.IdleColor, "#FF9E9E9E");

        var fixedBox = config.Width > 0 && config.Height > 0;
        if (fixedBox)
        {
            SizeToContent = SizeToContent.Manual;
            Width = config.Width;
            Height = config.Height;
            Label.HorizontalAlignment = System.Windows.HorizontalAlignment.Center;
            Label.VerticalAlignment = System.Windows.VerticalAlignment.Center;
            Label.TextAlignment = TextAlignment.Center;
        }
        else
        {
            Width = double.NaN;
            Height = double.NaN;
            SizeToContent = SizeToContent.WidthAndHeight;
            Label.HorizontalAlignment = System.Windows.HorizontalAlignment.Left;
            Label.VerticalAlignment = System.Windows.VerticalAlignment.Center;
            Label.TextAlignment = TextAlignment.Left;
        }

        if (IsLoaded) PositionIfAuto();
        UpdateDragTimerState();
    }

    public void SetState(TimerState state, string text)
    {
        if (Label.Text != text) Label.Text = text;
        var brush = state switch
        {
            TimerState.Focus => _focusBrush,
            TimerState.Rest => _restBrush,
            _ => _idleBrush,
        };
        if (!ReferenceEquals(Label.Foreground, brush)) Label.Foreground = brush;
    }

    public void CloseForExit()
    {
        _allowClose = true;
        _dragTimer.Stop();
        _topmostTimer.Stop();
        if (IsLoaded) Close();
    }

    /// <summary>重新显示/提到最前：用于托盘双击与重新开启浮窗。</summary>
    public void BringToFront()
    {
        if (_allowClose || IsClosed) return;
        if (WindowState == System.Windows.WindowState.Minimized)
            WindowState = System.Windows.WindowState.Normal;
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero) return;
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd, HwndTopmost, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        UpdateTopmostTimerState();
    }

    private void OnSourceInitialized(object? sender, EventArgs e)
    {
        var hwnd = new WindowInteropHelper(this).Handle;
        int exStyle = GetWindowLong(hwnd, GWL_EXSTYLE);
        exStyle |= WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;
        SetWindowLong(hwnd, GWL_EXSTYLE, exStyle);
        SetWindowPos(hwnd, HwndTopmost, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    private void OnClosing(object? sender, CancelEventArgs e)
    {
        if (!_allowClose) e.Cancel = true;
    }

    private void PositionIfAuto()
    {
        if (!IsLoaded || ActualWidth <= 0 || ActualHeight <= 0) return;

        var workArea = SystemParameters.WorkArea;
        double left = _config.OverlayX == -1 ? workArea.Right - ActualWidth - 16 : _config.OverlayX;
        double top = _config.OverlayY == -1 ? workArea.Top + 40 : _config.OverlayY;

        double virtualLeft = SystemParameters.VirtualScreenLeft;
        double virtualTop = SystemParameters.VirtualScreenTop;
        double virtualRight = virtualLeft + SystemParameters.VirtualScreenWidth;
        double virtualBottom = virtualTop + SystemParameters.VirtualScreenHeight;
        left = Math.Min(Math.Max(left, virtualLeft), Math.Max(virtualLeft, virtualRight - ActualWidth));
        top = Math.Min(Math.Max(top, virtualTop), Math.Max(virtualTop, virtualBottom - ActualHeight));

        if (!double.IsNaN(left) && !double.IsNaN(top))
        {
            Left = left;
            Top = top;
        }
    }

    /// <summary>屏幕布局变化后重新套用自动位置（config 中 overlayX/Y 为 -1 时）。</summary>
    public void RefreshScreenPlacement()
    {
        PositionIfAuto();
    }

    private void UpdateDragTimerState()
    {
        if (IsVisible && !_dragTimer.IsEnabled) _dragTimer.Start();
        else if (!IsVisible && _dragTimer.IsEnabled) _dragTimer.Stop();
    }

    private void UpdateTopmostTimerState()
    {
        bool wantsTimer = IsVisible && !_allowClose && !IsClosed;
        if (wantsTimer && !_topmostTimer.IsEnabled) _topmostTimer.Start();
        else if (!wantsTimer && _topmostTimer.IsEnabled) _topmostTimer.Stop();
    }

    private void ReassertTopmost()
    {
        if (!IsVisible || _allowClose || IsClosed) return;
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero) return;
        // 不激活、不移动、不改尺寸，只把窗口重新提到 TOPMOST 带的最上层。
        SetWindowPos(hwnd, HwndTopmost, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    private static bool IsCtrlDown() =>
        Keyboard.IsKeyDown(Key.LeftCtrl) || Keyboard.IsKeyDown(Key.RightCtrl);

    private void DragTick()
    {
        if (!IsVisible) return;
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero || !GetWindowRect(hwnd, out var rect)) return;
        if (!GetCursorPos(out var cursor)) return;

        bool leftDown = (System.Windows.Forms.Control.MouseButtons & System.Windows.Forms.MouseButtons.Left) != 0;

        if (_dragging)
        {
            if (leftDown)
            {
                SetWindowPos(
                    hwnd,
                    HwndTopmost,
                    cursor.X - _dragOffsetX,
                    cursor.Y - _dragOffsetY,
                    0,
                    0,
                    SWP_NOSIZE | SWP_NOACTIVATE);
            }
            else
            {
                _dragging = false;
                var dpi = VisualTreeHelper.GetDpi(this);
                double x = rect.Left / dpi.DpiScaleX;
                double y = rect.Top / dpi.DpiScaleY;
                Left = x;
                Top = y;
                _onMoved?.Invoke(x, y);
            }
            return;
        }

        if (!IsCtrlDown() || !leftDown) return;
        if (cursor.X < rect.Left || cursor.X >= rect.Right || cursor.Y < rect.Top || cursor.Y >= rect.Bottom) return;

        _dragging = true;
        _dragOffsetX = cursor.X - rect.Left;
        _dragOffsetY = cursor.Y - rect.Top;
    }
}
