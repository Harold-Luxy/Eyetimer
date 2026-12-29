using System.Windows;

namespace EyeTimer;

public partial class SettingsWindow : Window
{
    private readonly Func<string>? _readScreenParameters;

    public event Action<int, int, int>? SaveRequested;

    public SettingsWindow(
        int focusMinutes, int idleResetMinutes, int restSeconds, Func<string>? readScreenParameters = null)
    {
        InitializeComponent();
        _readScreenParameters = readScreenParameters;
        FocusLabel.Text = $"专注倒计时（分钟，{AppConfig.FocusMinutesMin}–{AppConfig.FocusMinutesMax}）";
        IdleLabel.Text = $"空闲重置阈值（分钟，{AppConfig.IdleResetMinutesMin}–{AppConfig.IdleResetMinutesMax}）";
        RestLabel.Text = $"望远倒计时（秒，{AppConfig.RestSecondsMin}–{AppConfig.RestSecondsMax}）";
        FocusBox.Text = focusMinutes.ToString();
        IdleBox.Text = idleResetMinutes.ToString();
        RestBox.Text = restSeconds.ToString();
        Loaded += (_, _) =>
        {
            FocusBox.Focus();
            FocusBox.SelectAll();
        };
    }

    private void OnSaveClick(object sender, RoutedEventArgs e)
    {
        if (!int.TryParse(FocusBox.Text.Trim(), out int focus) ||
            focus < AppConfig.FocusMinutesMin || focus > AppConfig.FocusMinutesMax)
        {
            ShowError($"专注倒计时需为 {AppConfig.FocusMinutesMin}–{AppConfig.FocusMinutesMax} 的整数（分钟）。");
            return;
        }
        if (!int.TryParse(IdleBox.Text.Trim(), out int idle) ||
            idle < AppConfig.IdleResetMinutesMin || idle > AppConfig.IdleResetMinutesMax)
        {
            ShowError($"空闲重置阈值需为 {AppConfig.IdleResetMinutesMin}–{AppConfig.IdleResetMinutesMax} 的整数（分钟）。");
            return;
        }
        if (!int.TryParse(RestBox.Text.Trim(), out int rest) ||
            rest < AppConfig.RestSecondsMin || rest > AppConfig.RestSecondsMax)
        {
            ShowError($"望远倒计时需为 {AppConfig.RestSecondsMin}–{AppConfig.RestSecondsMax} 的整数（秒）。");
            return;
        }
        ErrorText.Visibility = Visibility.Collapsed;
        SaveRequested?.Invoke(focus, idle, rest);
    }

    private void OnCancelClick(object sender, RoutedEventArgs e) => Close();

    private void OnReadScreensClick(object sender, RoutedEventArgs e)
    {
        if (_readScreenParameters == null)
        {
            ScreenStatusText.Text = "无法读取屏幕参数。";
            return;
        }
        try
        {
            ScreenStatusText.Text = _readScreenParameters();
        }
        catch (Exception ex)
        {
            ScreenStatusText.Text = "读取失败：" + ex.Message;
        }
    }

    private void ShowError(string message)
    {
        ErrorText.Text = message;
        ErrorText.Visibility = Visibility.Visible;
    }
}
