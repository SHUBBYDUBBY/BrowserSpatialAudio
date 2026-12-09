<div align="center">

# BrowserSpatialAudio（浏览器分屏空间声道）

**把浏览器拖到左屏，声音就自然偏左；拖到右屏，声音就自然偏右；拖回主屏，恢复居中立体声。**  
*像把电视机摆在副屏一样的直觉听感 · 仅作用于浏览器 · 单文件 ~500KB · 零依赖 · 常驻极低内存*

[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011-0078D6?logo=windows&logoColor=white)](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest)
[![Language](https://img.shields.io/badge/C%2B%2B17-Native%20Win32%20WASAPI-blue)](src/)
[![Size](https://img.shields.io/badge/Single%20EXE-~500%20KB-brightgreen)](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest)
[![License](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Download](https://img.shields.io/badge/下载最新版-Releases-ff69b4?logo=github)](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest)

<br>

<img src="assets/demo.gif" alt="BrowserSpatialAudio 演示：浏览器拖到左屏/主屏/右屏时声道自动平滑跟随" width="780">

</div>

---

## 这是用来干什么的？（大白话版）

如果你平时用**双屏或三屏电脑**，经常喜欢：
- 在**左屏或右屏**用浏览器放 B 站视频、YouTube、直播或播客当背景音；
- 同时在**主屏**写代码、做剪辑、办公或打游戏；

你会发现一个违背直觉的地方：**明明画面在左边屏幕上，声音却直直地从脑袋正中间响起来**，总感觉画面和声音是割裂的。

**BrowserSpatialAudio** 就是专门解决这个小痛点的极简工具：
- 浏览器放在**左屏** → 声音自动偏左（默认 `左 100% / 右 30%`，像把电视机摆在左侧，方向感明确又不闷耳）；
- 浏览器放在**主屏** → 声音恢复居中立体声（`左 100% / 右 100%`）；
- 浏览器放在**右屏** → 声音自动偏右（默认 `左 30% / 右 100%`）；
- **仅作用于浏览器**：主屏上的游戏、音乐播放器、剪辑软件、系统提示音**完全不受影响**！

---

## 两种形态怎么选？（按你的习惯二选一）

| 形态 | 适用场景 | 优点 |
| :--- | :--- | :--- |
| **桌面原生版（`BrowserSpatialAudio.exe`）** | 副屏挂 1 个背景音（或不同浏览器各挂 1 个） | 无需装插件；支持所有浏览器（Chrome/Edge/Firefox/夸克等）；支持全部网页与 DRM 流；纯原生 C++ 单文件 ~500KB |
| **轻量 Chrome/Edge 扩展（`chrome-extension/`）** | **在同一个 Chrome 里同时开多个视频**（例如：左屏 BGM 偏左 + 主屏视频居中 + 右屏实况偏右同时响） | **单标签页独立空间声道**，多路音频可同时分别位于左/中/右；无独立后台进程，静音标签页零占用；同样支持恒定响度补偿与左右声道反转 |

> **注意**：两个版本**二选一**即可（或只保留扩展管 Chrome、在原生版 `config.ini` 中删掉 `chrome.exe` 让原生版管其他浏览器），不要同时对同一个 Chrome 生效以免双重偏音。

---

## 小白 30 秒上手（完全不懂代码也能用）

### 方式 A：桌面原生版（推荐大多数人）

不需要安装 Python、不需要装浏览器插件、不需要配置复杂声卡驱动：

1. **下载程序**：点击页面右侧的 **[Releases](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest)**，下载单文件 `BrowserSpatialAudio.exe`。
2. **放进固定文件夹**：把 `BrowserSpatialAudio.exe` 放到一个你不会误删的文件夹里（例如 `D:\Tools\BrowserSpatialAudio\`），**直接双击运行**。
   > 如果 Windows 弹出蓝色提示「Windows 已保护你的电脑」（因为个人开源免费工具未购买商业签名证书），点 **「更多信息」→「仍要运行」** 即可；懂技术的朋友也可以拉取源码自行编译，或查看本仓库 GitHub Actions 自动构建记录。
3. **立刻体验**：屏幕右下角任务栏托盘会出现一个**带两条声道柱的小图标**（亮左边 = 偏左，两边亮 = 居中，亮右边 = 偏右）。此时把正在放 B 站/YouTube 的浏览器拖到左屏或右屏，立刻就能听到声道丝滑偏过去！
4. **按需微调**：**左键或右键点击托盘图标**即可随时调整：
   - 勾选 **「开机自启」**：以后开机自动在后台静默运行，彻底忘掉它的存在；
   - **声道偏移强度**：提供 5 档（轻微 55% / 适中·推荐 30% / 明显 15% / 极强 5% / 纯单边 0%）；
   - **跟踪模式**：可选择「按屏幕分档（左/中/右屏，默认）」或「随窗口水平位置平滑渐变」；
   - **左右声道反转**：如果你的桌面音箱左右摆反了或线路反接，勾选这一项立刻恢复正确方向！
   - **恒定响度补偿（默认开启）**：采用等响度声像定律（约 -3.8 dB 居中补偿），把浏览器从副屏拖回主屏时，对侧声道平滑上升的同时原发声侧同步轻降，听感上是「声音丝滑滑回正中间」，而不会像普通声道平衡那样在主屏突然变响。

### 方式 B：轻量 Chrome / Edge 扩展（同一个浏览器内多路同时分屏定位）

1. 在 **[Releases](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest)** 下载 `BrowserSpatialAudio-chrome-extension.zip` 并解压到固定文件夹（或直接使用仓库里的 `chrome-extension` 文件夹）。
2. 在 Chrome 地址栏输入 `chrome://extensions` 回车（Edge 为 `edge://extensions`）。
3. 打开右上角的 **「开发者模式」**。
4. 点击左上角 **「加载已解压的扩展程序」**，选中刚才解压的 `chrome-extension` 文件夹。
5. **刷新一下已经打开的视频页**即可生效！点击浏览器右上角扩展图标可实时看到每个正在出声的标签页各自在哪块屏、左右声道百分比，并随时切换偏移强度、恒定响度补偿与左右声道反转。
   - 同时兼容标准 HTML5 `<video>/<audio>`（B 站 / YouTube / Twitch / 抖音等）以及 B 站 `bwp-video`（WASM Web Audio 播放器）；
   - 对极少数未开放跨域（CORS）的外链音频会自动安全跳过，绝不会导致网页静音。

---

## 核心特性与技术亮点

| 特性 | 说明 |
| :--- | :--- |
| **极度轻量、零外部依赖** | 纯原生 Win32 C++17 编写，不依赖 Python / Node / Electron / .NET / WebView2。单文件约 **500 KB**，事件驱动（`SetWinEventHook` + WASAPI 回调），空闲 CPU ≈ 0%，内存极低。 |
| **仅影响浏览器** | 通过 Windows 原生 Core Audio (`WASAPI` / `IChannelAudioVolume`) 精确调整浏览器音频会话的声道比例，不覆盖你在 Windows 音量合成器里设定的总音量，也不碰其他任何软件。 |
| **真正解决 Chrome 多进程 & 多窗口痛点** | ① 自动从 Chrome `AudioService` 子进程反查回对应的主浏览器进程 PID，多实例不串号；<br>② 内置零依赖原生 WinRT **SMTC 媒体标题匹配**（自动兼容 B 站/YouTube 标题后缀差异）+ **播放起始窗口粘性锁定** + **画中画（PiP）优先**。就算你在主屏开着另一个 Chrome 查资料，副屏后台播 B 站时声道依然稳稳锁在副屏。 |
| **跨多屏最大化友好** | 无论副屏上的浏览器是窗口化、贴边分屏还是全屏/最大化，都能准确按所在物理显示器定位声道（支持 Per-Monitor V2 高分屏混合 DPI，自动适配双屏/三屏及热插拔）。 |
| **自然听感 + 恒定响度补偿** | 内置广播级等响度声像补偿（`EqualPower`，左/中/右屏保持一致主观音量，切回主屏绝不突增响度）+ **160 ms** 平滑淡入淡出无爆音；支持双声道耳机/音箱、外置声卡、Voicemeeter 及 5.1/7.1 多声道设备，切换默认输出设备时自动无感重连。 |
| **安全兜底** | 暂停、退出程序、或 Windows 关机/注销时，自动把所有浏览器声道恢复为 `100% / 100%` 居中状态，绝不会留下卡死偏音。 |

---

## 常见问题（FAQ）

<details>
<summary><b>Q1：我把浏览器放到左屏，为什么听起来是右边响？（反了！）</b></summary>

这通常是因为桌面 2.0 音箱左右摆位/接反，或者耳机/转接线左右声道相反。  
直接点右下角托盘图标 → 勾选 **「左右声道反转（音箱/耳机反接时勾选）」** 即可秒修；以后换戴耳机时再点一下取消勾选即可。

</details>

<details>
<summary><b>Q2：如果我想同时「左屏放 BGM + 主屏看正片 + 右屏放播客」，几个声音同时各偏各的，支持吗？</b></summary>

**支持！有两种方式：**
- **方式 1（最省心，同一个 Chrome 直接搞定）**：安装本仓库自带的 **轻量 Chrome 扩展**（见上方「方式 B」），每个标签页在 Chrome 混音前独立调节声道，**同一个 Chrome 里可以同时「左屏偏左 + 主屏居中 + 右屏偏右」**！
- **方式 2（纯桌面原生版，不装扩展）**：用两个不同浏览器分别放（例如 Edge 放右屏挂背景音、Chrome 放主屏看正片），因为系统层面两个浏览器是独立音频会话，同样可以同时左右分离。

</details>

<details>
<summary><b>Q3：默认支持哪些浏览器？能自己加吗？</b></summary>

开箱默认支持：`Chrome`、`Edge`、`Firefox`、`Brave`、`Opera`、`Vivaldi`、`Arc`、`Zen`、`夸克`、`豆包`、`QQ 浏览器`、`360 浏览器`、`CentBrowser`、`Floorp`、`Waterfox`、`LibreWolf`。  
点击托盘图标 → **「打开配置文件 (config.ini)」**，在 `[Targets]` 下的 `Browsers=` 后面按逗号加上你的浏览器进程名（如 `mybrowser.exe`），保存后点托盘 **「重载配置」** 即可生效。

</details>

<details>
<summary><b>Q4：怎么彻底卸载？会留垃圾文件或改坏系统音量吗？</b></summary>

不会修改任何系统驱动或永久音量设置。彻底卸载只需 3 步：
1. 点击托盘图标，取消勾选 **「开机自启」**（会清理注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\BrowserSpatialAudio`）；
2. 点击 **「退出 (自动恢复居中声道)」**；
3. 直接删除 `BrowserSpatialAudio.exe` 所在文件夹即可，零残留。

</details>

---

## 进阶：配置文件与命令行工具

程序首次运行会在同目录生成 `config.ini`（UTF-16 编码，可直接用记事本编辑）：

```ini
[General]
Enabled=1              ; 1=启用, 0=暂停
SwapLeftRight=0        ; 1=反转左右声道输出, 0=标准
EqualPower=1           ; 1=恒定响度补偿(左/中/右屏音量一致，推荐), 0=主屏 100%/100%
PanMode=0              ; 0=按屏幕分档(左/中/右屏), 1=随窗口水平位置平滑渐变
FarChannelGain=0.30    ; 在左/右屏时对侧声道音量比例 (0.00 ~ 0.95)
SmoothMs=160           ; 切屏过渡时长(毫秒)
CenterDeadzone=0.18    ; 渐变模式下主屏中央死区比例

[Targets]
Browsers=chrome.exe,msedge.exe,firefox.exe,brave.exe,...
MediaKeywords=哔哩哔哩,bilibili,youtube,twitch,...
```

命令行辅助参数：
```powershell
BrowserSpatialAudio.exe --diag                # 打印显示器坐标、浏览器窗口、SMTC 标题与 WASAPI 声道状态
BrowserSpatialAudio.exe --reset               # 立即将所有浏览器声道重置回 100% / 100%
BrowserSpatialAudio.exe --install-autostart   # 写入当前用户开机自启
BrowserSpatialAudio.exe --uninstall-autostart # 移除开机自启
BrowserSpatialAudio.exe --no-tray             # 纯后台无托盘模式运行
```

---

## 从源码编译（开发者）

本仓库不依赖任何第三方库，仅需 MinGW-w64（推荐 [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) UCRT x86_64）：

```bat
git clone https://github.com/SHUBBYDUBBY/BrowserSpatialAudio.git
cd BrowserSpatialAudio
build.bat
```

也可以直接查看 [.github/workflows/build.yml](.github/workflows/build.yml) 了解完整编译参数。

---

## English Overview

**BrowserSpatialAudio** is an ultra-lightweight, zero-dependency, native Windows C++17 tray utility (~500 KB single `.exe`) that **dynamically pans stereo audio for web browsers only** based on which monitor the playing browser window sits on.

- **Built for multi-monitor setups**: Put Bilibili, YouTube, Twitch, or a podcast on your left or right monitor (even maximized or fullscreen) while working/gaming on your center screen — browser audio naturally shifts left or right (`100% / 30%` by default with 160 ms smooth ramping), while games, DAWs, music players, and system sounds remain completely untouched.
- **Native multi-process & multi-window browser awareness**: Walks Chrome/Edge `AudioService` child PIDs back to the exact `BrowserMain` PID, uses zero-dependency WinRT **SMTC** media-title matching + **playback-start sticky window pinning** + **Picture-in-Picture (PiP) priority** so browsing in another Chrome window on your center screen never steals panning from background playback on a side screen.
- **Safe & hardware-friendly**: Uses native Windows WASAPI `IChannelAudioVolume` (preserves your Volume Mixer slider), supports hot-plugging audio devices, stereo & 5.1/7.1 endpoints, one-click **Swap L/R Channels** for reversed speakers/headsets, optional Windows startup, and automatically restores `100% / 100%` balance on pause, exit, or shutdown.
- **Quick Start**: Download `BrowserSpatialAudio.exe` from [Releases](https://github.com/SHUBBYDUBBY/BrowserSpatialAudio/releases/latest) and run it — no Python, .NET, WebView2, or browser extension required.

---

## License

[MIT License](LICENSE) — free to use, modify, and share.
