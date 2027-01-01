# DogSC for Windows

[DogSC](https://github.com/laogou717/dogsc) 的 **Windows x64 / C++20 / Qt 6 Quick / Direct3D 11** 移植版本。我有空或 issues、pull requests 中有合适内容时我会及时更新、同步上游作者仓库。如果文档有过时内容或疏漏请提醒我改正谢谢。图标未复用目前希望与原作者取得联系。

> **项目主页（GitHub Pages）**：[https://document97.github.io/DogSC-Windows/](https://document97.github.io/DogSC-Windows/)（[English](https://document97.github.io/DogSC-Windows/en/)）
>
> **当前同步基线**：已跟进上游 [laogou717/dogsc](https://github.com/laogou717/dogsc) 至 **v0.4.5**（Commit `648c2d7`）。
>
> **精简声明**：上游 v0.4.5 新增的内置装饰性图标/贴纸素材包（27 个 Ink 贴纸）及内置预制标题动效包（32 个标题模板与配套预制素材）属于用户或 AI 可自由创建/导入的内容，**本仓库刻意未加入，也不计划在后续版本中加入**；Windows 端完整保留本地图片/贴纸/视频/音频/自定义 HTML 动效/SRT 字幕/壁纸的自由导入与创作能力。
>
> **版权与许可声明**：上游 macOS 原版作者为 **神烦老狗**，版权声明为 **Copyright (c) 2026 神烦老狗**，采用 MIT 许可。本仓库完整保留原版权与许可文本（见 [LICENSE](LICENSE)），第三方字体许可见 [resources/Fonts/LICENSE.txt](resources/Fonts/LICENSE.txt)；Qt 6 与系统组件分别适用各自许可协议。

---

## 核心特性

### 录制端
- **多源高刷硬件采集**：支持全屏、单窗口、自定义区域录屏，搭配摄像头画中画、麦克风与系统音频同步分段 MP4 录制（意外中断可恢复）；自动适配多显卡 D3D11 / Media Foundation 硬编硬解，支持 **`24 / 30 / 45 / 60 / 90 / 120 / 165 fps`** 七档帧率与单窗口紧凑 HEVC 录制开关。
- **自然感 GPU 摄像头美颜**：基于 D3D11 HLSL 单通道自然感美颜与异步 WinRT `FaceDetector` 人脸区域蒙版，无涂抹塑料感且不阻塞采集。
- **WASAPI 进程级按 App 音频隔离**：支持录制全部系统声音，或按进程树**仅录指定 App** / **排除指定 App**（全屏、区域、窗口模式均可选），并支持麦克风中断提醒与录制完成卡片即时试看。
- **隐私安全键盘提示**：在「设置 → 录制」可开启「记录键盘提示」（默认关闭，绝不保存具体键入字符），支持录制窗口焦点快捷键提示并在编辑器内二次调整。
- **实验性桌面隐私遮罩、提词器与全局标记**：可选隐藏桌面图标与任务栏并保持录制岛对录屏排除；内置悬浮提词器（支持 Windows SAPI 5 语音跟随滚屏）；支持全局快捷键 `Ctrl+Alt+M` 录制打点，跨录制自动平滑衔接视角。

### 工作室编辑器与 D3D11 实时渲染
- **零拷贝 D3D11 实时预览管线**：预览与导出共用统一 D3D11 渲染管线；预览播放采用 `ID3D11VideoProcessor` 硬件等比缩放 + 3 槽 DXGI 共享纹理纯显存导入（暂停逐帧查看与导出保持原分辨率）；实时视频壁纸支持零拷贝/池化纹理与大半径降采样模糊；画中画视频叠层独立后台线程异步解码，摄像头去黑边全程 GPU UV 裁剪。
- **画面光学、镜头质感与单段调色**：支持景深、暗角、运动模糊与 6 种镜头质感（`crt` / `vhs` / `fisheye` / `film` / `macro` / `prism`），提供全片 / 仅镜头 / 画面特效轨 / 单镜覆写 4 层作用域、6 套单段调色预设，并自动记忆镜头光学默认值。
- **光标增强、交互音效与内置 Mono 配乐**：支持光标时间偏移、显隐、点击按压与波纹；内置 4 种打字声、3 种点击声、2 种运镜音效（检查器悬停试听）与 Mono 原声配乐，预览与导出混音一致。
- **多轨时间线与专业剪辑**：支持屏幕、摄像头、音频、字幕、动效、缩放、画面特效与标注多轨编辑，支持轨道锁、点状与区间范围标记（`point` / `note` / `done`，双击/Alt 拖拽创建、内联改名、起止两端磁吸）、多选批量检查器、选择性属性粘贴（`Ctrl+Shift+V` / `Ctrl+Alt+V`）、编辑器内跟播补录旁白、独立监看倍速（`0.5x–2.0x`）与循环播放，全界面采用统一 Mono 风格右键菜单。
- **真实音频波形 VAD 人声闪避**：自动从麦克风与独立人声 PCM 波形中检测人声区间并与字幕合并，在预览与导出中自动压低系统音/背景音。
- **原生 GPU 动效 + WebView2 自定义 HTML 动效**：
  - 内置 5 套可编辑标题/GPU 动效样式（支持检查器实时修改文本与同色分组色板）。
  - 支持 **HTML/CSS/SVG/JS 透明动效**（动态调用系统 Evergreen Microsoft Edge WebView2 Runtime，零安装包体积增量，支持 `DogSCMotion.js` 与 `window.__dogscSetTime` 协议、96 MB LRU + 不依赖字幕的磁盘帧缓存，播放期非阻塞异步预热）。
- **预渲染与硬件加速分段导出**：支持时间轴绿色选择性预渲染缓存与 10 秒 GOP 分段级 SHA-256 导出缓存（显示缓存复用率、磁盘充足时取消导出保留已完成分片、支持一键「清理其他项目」缓存）；Media Foundation 硬编导出 MP4（H.264 / HEVC）与 M4A。

### AI 助手、口播精剪与独立 CLI / MCP
- **编辑器内置 AI 助手**：支持 OpenAI 兼容接口 **SSE 流式回复**与多轮项目/时间线查询，支持在面板内直接托管本机外部 CLI（`Claude Code`、`Codex CLI`、`Antigravity CLI` 或自定义命令），自动注入本地 Bridge 环境变量；回复中的本地文件路径支持点击打开、定位与复制。
- **本地声学口播精剪与语音转写**：纯本地声学停顿/重复句检测与音频分析缓存复用（视觉编辑不使精剪方案失效）；支持 Whisper 兼容 API、自动探测本机 `whisper-cli` 以及一键 SRT 导入（保留已手改字幕）。
- **本地 Agent Bridge 与独立 `dogsc-cli.exe` / MCP Server**：受 Token 保护的本地 HTTP 接口，配合随包分发的 `dogsc-cli.exe` 支持完整项目/时间线/标记/动效/字幕/精剪等原子化可撤销操作：
  ```powershell
  dogsc-cli health
  dogsc-cli project
  dogsc-cli timeline
  dogsc-cli action '{"actions":[{"type":"addSubtitle","start":1.0,"end":3.5,"text":"你好 DogSC"}]}'
  dogsc-cli mcp   # 启动标准 stdio JSON-RPC 2.0 MCP Server
  ```

### 应用体验
- **自定义快捷键与完整中英双语**：独立「快捷键」设置页（全 Windows 键位自定义，`Ctrl+/` 快捷跳转）；支持简体中文与 100% 英文界面实时切换。
- **应用内自动更新**：支持启动与每日自动检查 GitHub Releases、紧凑型更新提示弹窗（录制/导出期间自动延后打扰）以及应用内下载进度与一键安装。
- **单实例守护**：默认开启，双击 `.dogsc` 项目或再次启动时唤醒已有窗口（可在设置中关闭）。

---

## 下载与安装

前往 [Releases](https://github.com/document97/DogSC-Windows/releases) 下载最新 Windows x64 构建：

- **安装包（推荐）**：`DogSC-vX.Y.Z-win64-setup.exe`
  - 默认当前用户免管理员安装，支持创建快捷方式、关联 `.dogsc` 项目文件，以及可选将 `dogsc-cli.exe` 加入用户 `PATH`。
- **免安装便携版**：`DogSC-vX.Y.Z-win64-portable.zip`
  - 解压即用，已内置精简后的 Qt 6 与 MSVC 2022 运行库，内含 `dogsc.exe` 与 `dogsc-cli.exe`。
- **校验文件**：`SHA256SUMS.txt`

### 系统要求
- **系统**：Windows 10（2004 / Build 19041 及以上）或 Windows 11 x64
- **WebView2 Runtime**：Windows 11 默认自带；仅「自定义 HTML 动效」需要，未安装不影响主功能
- **SmartScreen 提示**：由于开源版本暂未购买商业代码签名证书，首次运行可能弹出 Windows SmartScreen 提示，核对 `SHA256SUMS.txt` 后点击「更多信息 → 仍要运行」即可

---

## 与 macOS 上游原版的主要差异

- **平台不适用 / 未随安装包打包**：不支持 USB 直连录制 iPhone/iPad（但可正常打开编辑 macOS 录制的项目）；不包含 macOS 航拍动态壁纸；为避免安装包体积膨胀，不内置离线 Whisper 大模型权重（语音转写可通过 Whisper API、本机 `whisper-cli` 或 SRT 导入完成）。
- **Windows 端扩展与原生适配**：
  - 支持 7 种常见录屏帧率（最高 `165 fps`）、多显卡 D3D11/MF 硬编硬解、DXGI 共享纹理零拷贝预览与单窗口紧凑 HEVC 开关。
  - 全局菜单栏改为系统托盘右键深色菜单（`Ctrl+,` 设置、`Ctrl+O` 打开项目、`Ctrl+/` 快捷键）；录制标记对应 `Ctrl+Alt+M`；文件删除移入 Windows 回收站；隐藏桌面图标/任务栏采用显卡壁纸遮罩方案（标记为实验性）；字体采用系统自带「微软雅黑」。

---

## 从源码构建与打包

构建环境要求：**Visual Studio 2022 (MSVC x64)**、**Qt 6.8+**（支持 Qt 6.10 / 6.12，含 `Core`、`Gui`、`Quick`、`Widgets`、`Concurrent`、`Network`、`Test`）、**CMake 3.25+**、**Ninja**（可选）。

```powershell
# 1. 加载 Qt 与 MSVC 2022 x64 环境（按本机路径调整）
. 'D:\Qt\bin\qt-env.ps1'

# 2. 配置、编译并运行单元测试
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure --no-tests=error

# 3. 运行工作流策略校验
node --test tests/workflow-policy.test.mjs

# 4. 一键瘦身并打包（生成便携 ZIP、SHA256SUMS；安装 Inno Setup 6 时自动生成 setup.exe）
.\scripts\package-release.ps1 -QtRoot 'D:\Qt'
```

推送形如 `v0.4.3` 的 Git Tag 会自动触发 [.github/workflows/release.yml](.github/workflows/release.yml)，在 `windows-2022` 上完成构建、单元测试、Inno Setup 安装包与便携 ZIP 打包，并自动创建 GitHub Release 草稿。

---

## 参考基线与文档

- 上游源码清单：[docs/upstream-manifest.json](docs/upstream-manifest.json)
- 逐文件迁移对应表：[docs/source-map.json](docs/source-map.json)
- 平台实现说明：[docs/platform-notes.md](docs/platform-notes.md)、[docs/editor-port-notes.md](docs/editor-port-notes.md)
- 测试说明：[tests/README.md](tests/README.md)
