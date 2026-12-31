# EyeTimer 护眼定时器 V2.0.0

Windows 托盘小工具：连续用电脑 20 分钟后提醒望远 60 秒。支持多显示器、混合 DPI 与可选小浮窗。

仅 Windows x64；原生 C++ / Win32（MSVC v143、静态 CRT、GDI+ 分层窗口）；单文件 exe，不依赖 .NET 运行时。

版本变更见 [CHANGELOG.md](CHANGELOG.md)。

## 截图

| 望远倒计时 | 倒计时结束 |
|---|---|
| <img src="src/example/rest-countdown.png" width="420" alt="望远倒计时弹窗"> | <img src="src/example/rest-awaiting.png" width="420" alt="倒计时结束弹窗"> |

| 专注倒计时浮窗 | 设置窗口 |
|---|---|
| <img src="src/example/overlay-focus.png" width="360" alt="专注倒计时浮窗"> | <img src="src/example/setting.png" width="360" alt="设置窗口"> |

## 功能

- 专注倒计时默认 20 分钟，从最近一次键盘/鼠标操作起算；启动时若最近 5 分钟内有操作，则从那次操作倒推起算。
- 专注中空闲达到 5 分钟：清零回待机，不弹窗；下一次操作从 0 重新开始。
- 到期在每块真实物理屏幕上弹出一个居中置顶弹窗：「您需要望远」+ 60 秒倒计时；休息中操作不干预。
- 倒计时结束弹窗保留，提示改为两行：「望远倒计时已结束」/「操作电脑以开始下一轮专注计时」；操作电脑后全部自动关闭并开始下一轮。右上角 ✕ / Esc / Alt+F4 可关闭全部弹窗。
- 锁屏、睡眠/唤醒视为离开并清零。空闲检测只读取最后一次输入时间，不记录按键内容，不需要管理员权限。
- 托盘常驻、无主窗口；可选小浮窗（置顶、点击穿透，长按 Ctrl + 左键拖动）；开机自启默认开启。
- 托盘菜单：显示小浮窗、开机自启、设置…、重新加载配置、退出。双击托盘：浮窗开启时重新显示浮窗，否则打开设置。
- 多屏：排除虚拟显示/镜像/远程显示，每块物理屏一个弹窗；显示器插拔、Win+P、分辨率或 DPI 变化会自动刷新屏幕参数。设置里「读取当前屏幕参数」可手动刷新。

## 运行

- 从 [Releases](https://github.com/Harold-Luxy/Eyetimer/releases) 下载已发布的 `EyeTimer.exe`，或按下方构建步骤从当前源码生成原生版，运行时放到可写目录。
- 原生版不需要 .NET 运行时。首次运行在同目录生成 `config.json`；默认开启开机自启（托盘右键可关闭）。
- 直接编辑 `config.json` 后点托盘「重新加载配置」；或在「设置...」修改三个时长并立即生效。

## 配置

| 键 | 默认值 | 说明 |
|---|---|---|
| `focusMinutes` | `20` | 专注时长（分钟，1–600） |
| `idleResetMinutes` | `5` | 空闲清零阈值（分钟，1–120） |
| `restSeconds` | `60` | 望远倒计时（秒，1–600） |
| `autostart` | `true` | 开机自启（HKCU Run） |
| `overlayEnabled` | `true` | 显示小浮窗 |
| `overlayX`, `overlayY` | `-1`, `-1` | 浮窗左上角（DIP）；`-1` = 主屏右上角自动 |
| `width`, `height` | `0`, `0` | `0` 自动尺寸；均 > 0 时固定（DIP） |
| `paddingX`, `paddingY` | `12`, `6` | 浮窗内边距（DIP） |
| `cornerRadius` | `8` | 背景圆角（DIP） |
| `fontSize`, `fontFace` | `16`, `Microsoft YaHei UI` | 字体 |
| `backgroundColor` | `#50000000` | `#AARRGGBB`（AA 为透明度；也支持 `#RRGGBB`） |
| `focusColor`, `restColor`, `idleColor` | `#FFFFFFFF`, `#FFFFE066`, `#FF9E9E9E` | 状态文字色 |

- `config.json` 与 exe 同目录。解析失败时程序使用默认值并禁止保存，修正后点「重新加载配置」恢复；保存保留未知键。
- 专注中改专注时长会按新时长重算当前截止时间；改望远时长只影响下一轮休息。

## 构建

需要 Visual Studio 2022 Build Tools 的 C++ 工具链（MSVC v143 x64，含 Windows SDK）。在项目目录运行：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

脚本先编译并运行两个原生测试程序（状态机 55 条、配置 29 条，共 84 条），再用 MSVC 编译静态 CRT 的 `dist\EyeTimer.exe`；已有的 `dist\config.json` 会原样保留。加 `-SkipTests` 可跳过测试。版本号统一来自根目录 `VERSION`（当前 `V2.0.0`）并写入 exe 版本资源。调试日志：设置 `EYETIMER_DEBUG=1`，exe 同目录生成 `debug.log`。

## 已知限制

- 仅 Windows x64；空闲检测作用于当前登录会话。
- 虚拟显示适配器（如 Parsec VDA）、镜像与远程显示不弹窗；识别不到物理屏时回退全部屏幕。
- 混合 DPI 下拖动后的浮窗位置可能有少量偏差。
- 休息期间不阻止继续使用电脑；独占全屏、UAC 安全桌面或锁屏期间可能看不到浮窗。

## License

[MIT](LICENSE)
