using System.Drawing;
using System.Windows.Forms;

namespace EyeTimer;

/// <summary>托盘图标与右键菜单。</summary>
internal sealed class TrayIconService : IDisposable
{
    private readonly NotifyIcon _icon;
    private readonly Icon _ownedIcon;
    private readonly bool _ownsIcon;
    private readonly ToolStripMenuItem _overlayItem;
    private readonly ToolStripMenuItem _autostartItem;
    private string _tooltip = string.Empty;

    public TrayIconService(
        Action<bool> onOverlayToggle,
        Action<bool> onAutostartToggle,
        Action onSettings,
        Action onReloadConfig,
        Action onTrayDoubleClick,
        Action onExit)
    {
        var menu = new ContextMenuStrip();
        _overlayItem = new ToolStripMenuItem("显示小浮窗") { CheckOnClick = true };
        _overlayItem.Click += (_, _) => onOverlayToggle(_overlayItem.Checked);
        _autostartItem = new ToolStripMenuItem("开机自启") { CheckOnClick = true };
        _autostartItem.Click += (_, _) => onAutostartToggle(_autostartItem.Checked);

        var settingsItem = new ToolStripMenuItem("设置...");
        settingsItem.Click += (_, _) => onSettings();
        var reloadItem = new ToolStripMenuItem("重新加载配置");
        reloadItem.Click += (_, _) => onReloadConfig();
        var exitItem = new ToolStripMenuItem("退出");
        exitItem.Click += (_, _) => onExit();

        menu.Items.Add(_overlayItem);
        menu.Items.Add(_autostartItem);
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add(settingsItem);
        menu.Items.Add(reloadItem);
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add(exitItem);

        Icon icon;
        bool ownsIcon = false;
        try
        {
            icon = Icon.ExtractAssociatedIcon(Environment.ProcessPath!) ?? SystemIcons.Application;
            ownsIcon = !ReferenceEquals(icon, SystemIcons.Application);
        }
        catch
        {
            icon = SystemIcons.Application;
        }
        _ownedIcon = icon;
        _ownsIcon = ownsIcon;

        _icon = new NotifyIcon
        {
            Icon = icon,
            ContextMenuStrip = menu,
            Visible = true,
            Text = "护眼定时器",
        };
        _icon.DoubleClick += (_, _) => onTrayDoubleClick();
    }

    public void SetOverlayChecked(bool value) => _overlayItem.Checked = value;

    public void SetAutostartChecked(bool value) => _autostartItem.Checked = value;

    public void SetTooltip(string text)
    {
        if (text.Length > 63) text = text[..63];
        if (text == _tooltip) return;
        _tooltip = text;
        _icon.Text = text;
    }

    public void ShowBalloon(string title, string text)
    {
        try
        {
            _icon.ShowBalloonTip(3000, title, text, ToolTipIcon.Info);
        }
        catch
        {
            // 托盘气球失败不影响主流程
        }
    }

    public void Dispose()
    {
        _icon.Visible = false;
        _icon.Dispose();
        if (_ownsIcon) _ownedIcon.Dispose();
    }
}
