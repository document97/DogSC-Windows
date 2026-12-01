# DogSC for Windows

[DogSC](https://github.com/laogou717/dogsc) 的 **Windows x64 / C++20 / Qt 6 Quick / Direct3D 11** 移植版本。我有空或 issues、pull requests 中有合适内容时我会及时更新、同步上游作者仓库。如果文档有过时内容或疏漏请提醒我改正谢谢。图标未复用目前希望与原作者取得联系。

> **版权与许可声明**：上游 macOS 原版作者为 **神烦老狗**，版权声明为 **Copyright (c) 2026 神烦老狗**，采用 MIT 许可。本仓库完整保留原版权与许可文本（见 [LICENSE](LICENSE)），第三方字体许可见 [resources/Fonts/LICENSE.txt](resources/Fonts/LICENSE.txt)；Qt 6 与系统组件分别适用各自许可协议。

---

## 核心特性

### 录制端
- **多源高清采集**：支持全屏、单窗口、自定义区域录屏，搭配摄像头画中画、麦克风与系统音频同步分段 MP4 录制（意外中断可恢复）。
- **WASAPI 进程级按 App 音频隔离**：支持录制全部系统声音，或按进程树**仅录指定 App** / **排除指定 App**（全屏、区域、窗口模式均可选）。
- **实验性桌面隐私遮罩**：录制画面中可选隐藏桌面图标与任务栏，并保持录制岛自身对录屏排除。
- **录制提词器与全局标记**：内置悬浮提词器（支持 Windows SAPI 5 语音跟随滚屏），支持全局快捷键 `Ctrl+Alt+M` 在录制中打点标记。

### 工作室编辑器与 D3D11 实时渲染
- **统一 D3D11 GPU 合成管线**：预览与导出共用同一渲染管线，支持画布比例与裁切、背景壁纸/渐变/图案、设备与窗口样机、3D 透视旋转、光标平滑轨迹与点击波纹、聚光灯聚焦、马赛克、贴图、画面转场（淡入黑屏等）及开场动画。
- **多轨时间线**：支持屏幕、摄像头、音频、字幕、动效、缩放与标注多轨编辑，提供胶片条、波形、磁吸剪辑、五轨剪贴板、属性传递与录制标记卡片。
- **真实音频波形 VAD 人声闪避**：自动从麦克风与独立人声 PCM 波形中检测人声活跃区间（无需字幕即可生效），并与字幕区间合并，在实时预览与 MP4 导出中自动压低系统音/背景音。
- **字幕轨道与 SRT 互操作**：支持时间线字幕编辑、全局样式定制、SRT 导入导出，以及基于 Windows SAPI 5 的本地语音转字幕。
- **原生 GPU 动效 + WebView2 自定义 HTML 动效**：
  - 内置 5 套原生 GPU 动效模板（标题卡、下三分之一字幕条、提示气泡、进度条、步骤徽章）。
  - 支持 **HTML/CSS/SVG/JS 透明动效**（动态调用系统 Evergreen Microsoft Edge WebView2 Runtime，零额外体积，真透明背景按帧驱动 `window.__dogscSetTime(t, progress, duration)` 与 Web Animations；未安装 WebView2 时自动提示并提供下载入口，不影响其他功能）。
- **Media Foundation 硬件加速导出**：支持 MP4（H.264 / HEVC）与纯音频 M4A 导出，支持选区导出，可在设置中修改默认编码器与画质档位。

### AI 助手、本地 Agent Bridge 与独立 CLI / MCP
- **编辑器内置 AI 助手**：支持 OpenAI 兼容接口 **SSE 流式回复**与多轮项目/时间线查询；同时支持在面板内直接托管本地外部 CLI（`Claude Code`、`Codex CLI` 或自定义命令），自动注入本地 Bridge 环境变量。
- **本地 Agent Bridge**：在设置中启用后暴露受 Token 保护的本地 HTTP 接口，允许外部脚本或 AI 原子化读取项目/时间线并执行可撤销的编辑操作。
- **独立 `dogsc-cli.exe` 与 MCP Server**：随安装包与便携包一同分发，支持：
  ```powershell
  dogsc-cli health
  dogsc-cli project
  dogsc-cli timeline
  dogsc-cli action '{"actions":[{"type":"addSubtitle","start":1.0,"end":3.5,"text":"你好 DogSC"}]}'
  dogsc-cli mcp   # 启动标准 stdio JSON-RPC 2.0 MCP Server（dogsc_get_project / dogsc_get_timeline / dogsc_apply_actions）
  ```

### 应用体验
- **应用内检查更新**：设置 → 关于页直接检查 GitHub Releases 最新版本、查看更新日志并跳转下载。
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

- **暂未移植 / 平台不适用**：不支持 USB 直连录制 iPhone/iPad（但可正常打开编辑 macOS 录制的项目）；暂不包含摄像头人脸美颜与本地 Whisper/ASR 外部大模型权重；不包含 macOS 航拍动态壁纸。
- **Windows 原生适配**：全局菜单栏改为系统托盘右键深色菜单（`Ctrl+,` 设置、`Ctrl+O` 打开项目）；录制标记快捷键对应 `Ctrl+Alt+M`；文件删除移入 Windows 回收站；隐藏桌面图标/任务栏采用显卡壁纸遮罩方案（标记为实验性）；字体采用系统自带「微软雅黑」。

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

推送形如 `v0.2.1` 的 Git Tag 会自动触发 [.github/workflows/release.yml](.github/workflows/release.yml)，在 `windows-2022` 上完成构建、单元测试、Inno Setup 安装包与便携 ZIP 打包，并自动创建 GitHub Release 草稿。

---

## 参考基线与文档

- 上游源码清单：[docs/upstream-manifest.json](docs/upstream-manifest.json)
- 逐文件迁移对应表：[docs/source-map.json](docs/source-map.json)
- 平台实现说明：[docs/platform-notes.md](docs/platform-notes.md)、[docs/editor-port-notes.md](docs/editor-port-notes.md)
- 测试说明：[tests/README.md](tests/README.md)
