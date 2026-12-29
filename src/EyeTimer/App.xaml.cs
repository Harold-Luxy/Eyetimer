using System.Windows;
using System.Windows.Threading;
using EyeTimer.Core;
using Microsoft.Win32;

namespace EyeTimer;

public partial class App : System.Windows.Application
{
    private Mutex? _mutex;
    private bool _ownsMutex;
    private ConfigStore _store = null!;
    private FocusEngine _engine = null!;
    private DispatcherTimer? _timer;
    private TrayIconService? _tray;
    private OverlayWindow? _overlay;
    private readonly List<RestPopupWindow> _popups = new();
    private bool _popupsVisible;
    private SettingsWindow? _settings;
    private bool _running;
    private long _lastTickMs;
    private readonly List<ScreenAnchor> _popupAnchors = new();
    private DisplayChangeWatcher? _displayWatcher;
    private DispatcherTimer? _displayRefreshTimer;

    private sealed record ScreenAnchor(
        string DeviceName,
        System.Drawing.Rectangle WorkArea,
        double Scale,
        int X,
        int Y,
        int Width,
        int Height);

    private AppConfig Config => _store.Config;

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);

        _mutex = new Mutex(true, @"Local\EyeTimer.SingleInstance", out _ownsMutex);
        if (!_ownsMutex)
        {
            System.Windows.MessageBox.Show("护眼定时器已在运行（系统托盘）。", "护眼定时器",
                System.Windows.MessageBoxButton.OK, System.Windows.MessageBoxImage.Information);
            Shutdown();
            return;
        }

        Log.Init();
        DispatcherUnhandledException += OnDispatcherUnhandledException;

        _store = ConfigStore.CreateForDirectory(AppContext.BaseDirectory);
        string? configError = _store.LoadOrCreate();
        if (configError != null) Log.Write("config load/create: " + configError);

        bool autoOk = AutostartService.TrySet(Config.Autostart, out var autoError);
        if (!autoOk) Log.Write("autostart sync failed: " + autoError);

        long now = Environment.TickCount64;
        long idle = IdleProbe.GetIdleMilliseconds();
        long lastInput = now - idle;
        _engine = new FocusEngine(CreateTimerConfig(), now, lastInput);
        ReloadScreenParameters();

        CreateOverlayWindow();
        if (Config.OverlayEnabled) _overlay!.Show();
        CreatePopupPool();

        _tray = new TrayIconService(
            OnOverlayToggle,
            OnAutostartToggle,
            OpenSettings,
            ReloadConfig,
            OnTrayDoubleClick,
            ExitApplication);
        _tray.SetOverlayChecked(Config.OverlayEnabled);
        _tray.SetAutostartChecked(autoOk ? Config.Autostart : AutostartService.IsEnabled());
        _tray.SetTooltip("护眼定时器");

        SystemEvents.SessionSwitch += OnSessionSwitch;
        SystemEvents.PowerModeChanged += OnPowerModeChanged;
        SystemEvents.DisplaySettingsChanged += OnSystemDisplaySettingsChanged;
        SessionEnding += OnSessionEnding;
        _displayRefreshTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(400) };
        _displayRefreshTimer.Tick += OnDisplayRefreshTick;
        _displayWatcher = new DisplayChangeWatcher();
        _displayWatcher.Changed += OnDisplayWatcherChanged;

        _timer = new DispatcherTimer(DispatcherPriority.Normal)
        {
            Interval = TimeSpan.FromMilliseconds(250),
        };
        _timer.Tick += OnTick;
        _running = true;
        _timer.Start();
        UpdateUi(now);

        Log.Write($"started idle={idle}ms state={_engine.State} overlay={Config.OverlayEnabled} " +
                  $"autostart={Config.Autostart} config={_store.FilePath} createdDefault={_store.CreatedDefault}");

        if (configError != null)
            _tray.ShowBalloon("护眼定时器", "配置读取失败，已使用默认值：" + configError);
        if (!autoOk)
            _tray.ShowBalloon("护眼定时器", "开机自启设置失败：" + (autoError ?? "未知错误"));
    }

    protected override void OnExit(ExitEventArgs e)
    {
        _running = false;
        _timer?.Stop();
        SystemEvents.SessionSwitch -= OnSessionSwitch;
        SystemEvents.PowerModeChanged -= OnPowerModeChanged;
        SystemEvents.DisplaySettingsChanged -= OnSystemDisplaySettingsChanged;
        SessionEnding -= OnSessionEnding;
        _displayRefreshTimer?.Stop();
        if (_displayWatcher != null)
        {
            _displayWatcher.Changed -= OnDisplayWatcherChanged;
            _displayWatcher.Dispose();
            _displayWatcher = null;
        }
        ClosePopupPoolForExit();
        var overlay = _overlay;
        _overlay = null;
        overlay?.CloseForExit();
        _tray?.Dispose();
        _tray = null;
        if (_ownsMutex)
        {
            try
            {
                _mutex?.ReleaseMutex();
            }
            catch
            {
                // 已释放则忽略
            }
        }
        _mutex?.Dispose();
        _mutex = null;
        base.OnExit(e);
    }

    private void ExitApplication()
    {
        _running = false;
        ClosePopupPoolForExit();
        Shutdown();
    }

    private void OnSessionEnding(object sender, SessionEndingCancelEventArgs e)
    {
        _running = false;
        ClosePopupPoolForExit();
    }

    private TimerConfig CreateTimerConfig() =>
        TimerConfig.FromMinutesSeconds(Config.FocusMinutes, Config.IdleResetMinutes, Config.RestSeconds);

    private void OnTick(object? sender, EventArgs e)
    {
        if (!_running) return;
        long now = Environment.TickCount64;
        // 计时器长时间停摆（典型是睡眠/休眠）时，即使没收到电源事件也按离开处理。
        if (_lastTickMs != 0 && now - _lastTickMs > 10_000)
            HandleAway($"tick gap {now - _lastTickMs}ms");
        _lastTickMs = now;
        long idle = IdleProbe.GetIdleMilliseconds();
        long lastInput = now - idle;
        var result = _engine.Tick(now, lastInput);

        if (result.ResetToWaiting)
        {
            Log.Write("idle reset -> Waiting");
        }
        if (result.RestEnded)
        {
            if (_popupsVisible)
            {
                foreach (var popup in _popups) popup.ShowAwaitingMessage();
            }
            Log.Write($"rest ended -> Waiting; popups awaiting input={(_popupsVisible ? _popups.Count : 0)}");
        }
        if (result.RestStarted)
        {
            ShowRestPopups(now);
            Log.Write($"rest started; popups shown={_popups.Count}");
        }
        if (result.FocusStarted)
        {
            if (_popupsVisible)
            {
                HidePopupsInternal();
                Log.Write("focus started; awaiting popups auto-closed");
            }
            Log.Write("focus started; remaining=" + _engine.FocusRemainingMs(now));
        }

        UpdateUi(now);
    }

    private void UpdateUi(long now)
    {
        string text;
        var state = _engine.State;
        if (state == TimerState.Focus)
        {
            text = "专注 " + FormatClock(_engine.FocusRemainingMs(now));
        }
        else if (state == TimerState.Rest)
        {
            int seconds = (int)Math.Ceiling(Math.Max(0, _engine.RestRemainingMs(now)) / 1000.0);
            text = $"望远 {seconds}S";
        }
        else
        {
            text = "待机";
        }

        _overlay?.SetState(state, text);
        _tray?.SetTooltip("护眼定时器 · " + text);
        if (_popupsVisible && state == TimerState.Rest)
        {
            long remainingMs = _engine.RestRemainingMs(now);
            long totalMs = _engine.RestTotalMs;
            foreach (var popup in _popups) popup.UpdateCountdown(remainingMs, totalMs);
        }
    }

    private static string FormatClock(long ms)
    {
        long totalSeconds = (long)Math.Ceiling(Math.Max(0, ms) / 1000.0);
        long hours = totalSeconds / 3600;
        long minutes = totalSeconds % 3600 / 60;
        long seconds = totalSeconds % 60;
        return hours > 0 ? $"{hours}:{minutes:00}:{seconds:00}" : $"{minutes:00}:{seconds:00}";
    }

    private void ShowRestPopups(long now)
    {
        EnsurePopupPool();
        if (_popups.Count == 0) return;

        long remainingMs = _engine.RestRemainingMs(now);
        long totalMs = _engine.RestTotalMs;
        foreach (var popup in _popups) popup.ShowForRest(remainingMs, totalMs);
        _popupsVisible = true;

        var cursorArea = System.Windows.Forms.Screen.FromPoint(
            System.Windows.Forms.Cursor.Position).WorkingArea;
        var cursorAnchor = _popupAnchors.FirstOrDefault(a => a.WorkArea == cursorArea);
        RestPopupWindow? activatePopup = cursorAnchor == null
            ? null
            : _popups.FirstOrDefault(p =>
                string.Equals(p.DeviceName, cursorAnchor.DeviceName, StringComparison.OrdinalIgnoreCase));
        (activatePopup ?? _popups[0]).Activate();
        Log.Write("popup anchors: " + string.Join(" | ",
            _popupAnchors.Select(a => $"{a.DeviceName} {a.X},{a.Y} {a.Width}x{a.Height}")));
    }

    /// <summary>
    /// 按当前锚点预创建弹窗池。窗口先以透明 + 点击穿透状态显示，让 WPF 在启动阶段
    /// 完成跨 DPI 屏幕的切换和布局；之后到达望远时只需切为可见可交互，不再靠定时等待。
    /// </summary>
    private void CreatePopupPool()
    {
        foreach (var popup in _popups) popup.CloseForExit();
        _popups.Clear();
        _popupsVisible = false;

        if (_popupAnchors.Count == 0) ReloadScreenParameters();
        foreach (var anchor in _popupAnchors)
        {
            var popup = new RestPopupWindow { ShowActivated = false };
            popup.SetAnchor(anchor.DeviceName, anchor.X, anchor.Y, anchor.Width, anchor.Height);
            popup.DismissedByUser += OnPopupDismissedByUser;
            popup.PrepareHidden();
            _popups.Add(popup);
        }
        Log.Write($"popup pool prepared: {_popups.Count} (" + string.Join(" | ",
            _popupAnchors.Select(a => $"{a.DeviceName} {a.X},{a.Y} {a.Width}x{a.Height}")) + ")");
    }

    private void EnsurePopupPool()
    {
        if (_popupAnchors.Count == 0) ReloadScreenParameters();
        var devices = new HashSet<string>(
            _popupAnchors.Select(a => a.DeviceName), StringComparer.OrdinalIgnoreCase);
        if (_popups.Count == devices.Count && _popups.All(p => devices.Contains(p.DeviceName))) return;
        CreatePopupPool();
    }

    /// <summary>
    /// 软件启动时（或用户点「读取当前屏幕参数」时）读取一次屏幕工作区与 DPI，
    /// 算好各物理屏的弹窗锚点；之后的弹窗只套用这些锚点，不再做连续复核。
    /// </summary>
    private string ReloadScreenParameters()
    {
        var screens = GetPopupScreens();
        var anchors = new List<ScreenAnchor>(screens.Length);
        foreach (var screen in screens)
        {
            var work = screen.WorkingArea;
            double scale = DisplayFilter.GetEffectiveDpiScale(work);
            int width = (int)Math.Round(RestPopupWindow.WidthDip * scale);
            int height = (int)Math.Round(RestPopupWindow.HeightDip * scale);
            int x = work.Left + (work.Width - width) / 2;
            int y = work.Top + (work.Height - height) / 2;
            anchors.Add(new ScreenAnchor(screen.DeviceName, work, scale, x, y, width, height));
        }

        _popupAnchors.Clear();
        _popupAnchors.AddRange(anchors);
        Log.Write("screen parameters read: " + string.Join(" | ",
            anchors.Select(a => $"{a.DeviceName} work={a.WorkArea} scale={a.Scale} " +
                                $"anchor={a.X},{a.Y} size={a.Width}x{a.Height}")));
        _overlay?.RefreshScreenPlacement();
        return string.Join("；", anchors.Select(a =>
            $"{a.DeviceName} 工作区 {a.WorkArea.Width}×{a.WorkArea.Height} @{a.Scale * 100:0}% → 弹窗 {a.X},{a.Y}"));
    }

    /// <summary>设置窗口「读取当前屏幕参数」按钮：重新读取锚点，并同步当前已打开的弹窗。</summary>
    private string ReadScreenParametersForSettings()
    {
        string summary = ReloadScreenParameters();
        ApplyAnchorsToOpenPopups("settings screen reload");
        return $"已读取 {DateTime.Now:HH:mm:ss}：{summary}";
    }

    /// <summary>
    /// 把最新锚点同步到弹窗池：按 DeviceName 匹配，只重定位锚点有变化的弹窗；
    /// 设备集合变化时按新锚点重建整个池（当前正在显示时保持倒计时/等待状态）。
    /// </summary>
    private void ApplyAnchorsToOpenPopups(string reason)
    {
        var anchorsByDevice = _popupAnchors
            .GroupBy(a => a.DeviceName, StringComparer.OrdinalIgnoreCase)
            .ToDictionary(g => g.Key, g => g.First(), StringComparer.OrdinalIgnoreCase);
        bool sameDevices = _popups.Count == anchorsByDevice.Count &&
                           _popups.All(p => anchorsByDevice.ContainsKey(p.DeviceName));
        if (sameDevices && _popups.Count > 0)
        {
            int moved = 0;
            foreach (var popup in _popups)
            {
                var anchor = anchorsByDevice[popup.DeviceName];
                if (popup.UpdateAnchorIfChanged(anchor.X, anchor.Y, anchor.Width, anchor.Height))
                    moved++;
            }
            Log.Write($"{reason}: matched {_popups.Count} popups by device; repositioned={moved}");
            return;
        }

        bool wasVisible = _popupsVisible;
        bool awaiting = wasVisible && _engine.State == TimerState.Waiting;
        bool rest = wasVisible && _engine.State == TimerState.Rest;
        CreatePopupPool();
        if (wasVisible && _popups.Count > 0)
        {
            if (rest)
            {
                ShowRestPopups(Environment.TickCount64);
            }
            else if (awaiting)
            {
                foreach (var popup in _popups) popup.ShowAwaitingMessage();
                _popupsVisible = true;
            }
        }
        Log.Write($"{reason}: popup pool rebuilt={_popups.Count}; wasVisible={wasVisible}; awaiting={awaiting}");
    }

    private void OnDisplayWatcherChanged()
    {
        ScheduleDisplayRefresh();
    }

    private void OnSystemDisplaySettingsChanged(object? sender, EventArgs e)
    {
        Dispatcher.BeginInvoke(new Action(ScheduleDisplayRefresh));
    }

    private void ScheduleDisplayRefresh()
    {
        if (!_running || _displayRefreshTimer == null) return;
        // 合并显示器插拔 / Win+P / 分辨率变化在短时间内触发的一串事件，稳定后只刷新一次。
        _displayRefreshTimer.Stop();
        _displayRefreshTimer.Start();
    }

    private void OnDisplayRefreshTick(object? sender, EventArgs e)
    {
        _displayRefreshTimer?.Stop();
        if (!_running) return;
        string summary = ReloadScreenParameters();
        ApplyAnchorsToOpenPopups("display change");
        Log.Write("display change: screen parameters refreshed; " + summary);
    }

    /// <summary>
    /// 每个真实物理屏幕各一个弹窗；虚拟显示适配器（Parsec VDA 等）不弹。
    /// 若识别不到任何物理屏幕，则回退到全部屏幕，避免完全无弹窗。
    /// </summary>
    private static System.Windows.Forms.Screen[] GetPopupScreens()
    {
        var all = System.Windows.Forms.Screen.AllScreens;
        var physical = new List<System.Windows.Forms.Screen>(all.Length);
        foreach (var screen in all)
        {
            if (DisplayFilter.IsPhysicalDisplay(screen.DeviceName)) physical.Add(screen);
        }
        if (physical.Count > 0) return physical.ToArray();
        Log.Write("no physical display detected; fallback to all screens");
        return all;
    }

    private void OnPopupDismissedByUser()
    {
        if (!_popupsVisible) return;
        long now = Environment.TickCount64;
        if (_engine.State == TimerState.Rest)
        {
            _engine.DismissRest(now);
            Log.Write("rest dismissed by user -> Waiting");
        }
        else
        {
            Log.Write("popup dismissed by user");
        }

        HidePopupsInternal();
        UpdateUi(now);
    }

    private void HidePopupsInternal()
    {
        foreach (var popup in _popups) popup.HideFromRest();
        _popupsVisible = false;
    }

    private void ClosePopupPoolForExit()
    {
        foreach (var popup in _popups) popup.CloseForExit();
        _popups.Clear();
        _popupsVisible = false;
    }

    private void OnOverlayMoved(double x, double y)
    {
        Config.OverlayX = (float)Math.Round(x, 1);
        Config.OverlayY = (float)Math.Round(y, 1);
        var error = _store.Save();
        Log.Write($"overlay moved to {Config.OverlayX},{Config.OverlayY} saveErr={error ?? "none"}");
    }

    private void OnOverlayToggle(bool enabled)
    {
        bool previous = Config.OverlayEnabled;
        Config.OverlayEnabled = enabled;
        var error = _store.Save();
        if (error != null)
        {
            Config.OverlayEnabled = previous;
            _tray?.SetOverlayChecked(previous);
            _tray?.ShowBalloon("保存配置失败", error);
            return;
        }
        ApplyOverlayVisibility();
        UpdateUi(Environment.TickCount64);
        Log.Write("overlayEnabled=" + enabled);
    }

    private void ApplyOverlayVisibility()
    {
        if (Config.OverlayEnabled)
        {
            ShowOrRefocusOverlay();
        }
        else if (_overlay != null && _overlay.IsVisible)
        {
            _overlay.Hide();
        }
    }

    private void CreateOverlayWindow()
    {
        var overlay = new OverlayWindow();
        overlay.Initialize(Config, OnOverlayMoved);
        _overlay = overlay;
    }

    /// <summary>托盘双击：浮窗开启时重新显示并置顶浮窗；浮窗关闭时打开设置窗口。</summary>
    private void OnTrayDoubleClick()
    {
        if (Config.OverlayEnabled)
        {
            ShowOrRefocusOverlay();
            Log.Write("tray double-click -> reopen overlay");
        }
        else
        {
            Log.Write("tray double-click -> settings");
            OpenSettings();
        }
    }

    private void ShowOrRefocusOverlay()
    {
        if (_overlay == null || _overlay.IsClosed)
            CreateOverlayWindow();
        if (_overlay == null) return;
        if (!_overlay.IsVisible) _overlay.Show();
        _overlay.BringToFront();
        UpdateUi(Environment.TickCount64);
    }

    private void OnAutostartToggle(bool enabled)
    {
        if (!AutostartService.TrySet(enabled, out var error))
        {
            Config.Autostart = !enabled;
            _tray?.SetAutostartChecked(!enabled);
            _tray?.ShowBalloon("开机自启设置失败", error ?? "未知错误");
            return;
        }
        Config.Autostart = enabled;
        var saveError = _store.Save();
        if (saveError != null)
        {
            AutostartService.TrySet(!enabled, out _);
            Config.Autostart = !enabled;
            _tray?.SetAutostartChecked(!enabled);
            _tray?.ShowBalloon("保存配置失败", saveError);
            return;
        }
        Log.Write("autostart=" + enabled);
    }

    private void OpenSettings()
    {
        if (_settings != null)
        {
            _settings.Activate();
            return;
        }
        var window = new SettingsWindow(
            Config.FocusMinutes, Config.IdleResetMinutes, Config.RestSeconds, ReadScreenParametersForSettings);
        window.SaveRequested += (focus, idle, rest) =>
        {
            Config.FocusMinutes = focus;
            Config.IdleResetMinutes = idle;
            Config.RestSeconds = rest;
            var error = _store.Save();
            long now = Environment.TickCount64;
            _engine.UpdateConfig(CreateTimerConfig(), now);
            UpdateUi(now);
            Log.Write($"settings saved focus={focus} idle={idle} rest={rest} saveErr={error ?? "none"}");
            if (error != null) _tray?.ShowBalloon("保存配置失败", error);
            window.Close();
        };
        _settings = window;
        try
        {
            window.ShowDialog();
        }
        finally
        {
            if (ReferenceEquals(_settings, window)) _settings = null;
        }
    }

    private void ReloadConfig()
    {
        var error = _store.TryReload();
        if (error != null)
        {
            Log.Write("reload failed: " + error);
            _tray?.ShowBalloon("重新加载配置失败", error);
            return;
        }

        long now = Environment.TickCount64;
        _engine.UpdateConfig(CreateTimerConfig(), now);
        if (_overlay != null && !_overlay.IsClosed) _overlay.ApplyConfig(Config);
        ApplyOverlayVisibility();
        _tray?.SetOverlayChecked(Config.OverlayEnabled);
        _tray?.SetAutostartChecked(Config.Autostart);
        if (!AutostartService.TrySet(Config.Autostart, out var autoError))
            _tray?.ShowBalloon("开机自启设置失败", autoError ?? "未知错误");
        UpdateUi(now);
        _tray?.ShowBalloon("护眼定时器", "配置已重新加载。");
        Log.Write("config reloaded");
    }

    private void OnSessionSwitch(object? sender, SessionSwitchEventArgs e)
    {
        Log.Write("SessionSwitch: " + e.Reason);
        switch (e.Reason)
        {
            case SessionSwitchReason.SessionLock:
            case SessionSwitchReason.SessionUnlock:
            case SessionSwitchReason.SessionLogoff:
            case SessionSwitchReason.ConsoleDisconnect:
            case SessionSwitchReason.ConsoleConnect:
            case SessionSwitchReason.RemoteDisconnect:
            case SessionSwitchReason.RemoteConnect:
                Dispatcher.BeginInvoke(new Action(() => HandleAway("SessionSwitch " + e.Reason)));
                break;
        }
    }

    private void OnPowerModeChanged(object? sender, PowerModeChangedEventArgs e)
    {
        if (e.Mode is not (PowerModes.Suspend or PowerModes.Resume)) return;
        Log.Write("PowerMode: " + e.Mode);
        Dispatcher.BeginInvoke(new Action(() => HandleAway("PowerMode " + e.Mode)));
    }

    private void HandleAway(string reason)
    {
        long now = Environment.TickCount64;
        bool wasActive = _engine.ResetForAway(now);
        HidePopupsInternal();
        UpdateUi(now);
        Log.Write($"away ({reason}) wasActive={wasActive} -> {_engine.State}");
    }

    private void OnDispatcherUnhandledException(object sender, DispatcherUnhandledExceptionEventArgs e)
    {
        Log.Write("unhandled: " + e.Exception);
        try
        {
            _tray?.ShowBalloon("护眼定时器出错", e.Exception.Message);
        }
        catch
        {
            // 忽略
        }
        e.Handled = true;
    }
}
