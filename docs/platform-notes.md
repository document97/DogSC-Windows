# 平台实现与源格式核对记录

基线：v0.1.7 `167fde3ffb3c0ecb32c9b09c1777ec27b7243e07`（2026-10-17 由 `e207d11b` 升级；以下早期条目在旧基线核对，核心层两版之间只有开场名单重构，结论仍适用）。本文件记录已核对的约束和仍未完成的工作，不能作为应用全功能验收。

Windows Graphics Capture 采集时关闭系统光标，对应 `ScreenRecorder.swift` 的 `showsCursor = false`。作者在编辑和导出阶段根据独立指针记录合成光标；Windows 全局指针记录、素材及合成链仍需接入。

`VideoReader` 目前使用 Media Foundation 软件 RGB 转换，为取帧、分析与测试提供基准。Microsoft 明确说明该模式不适合实时播放，后续播放与合成仍需 GPU 路径。[官方转换说明](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-source-reader-enable-video-processing)。取帧以媒体 PTS 为准，向后查询重新 seek；二维缓冲按实际行跨度读取，支持负跨度。[Lock2D 说明](https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imf2dbuffer-lock2d)。

`VideoWriter` 已覆盖 H.264 与真实采集 PTS，但 HEVC、ProRes、声音混合、导出颜色策略和完整录制配置尚待接入。WASAPI 音频实现已经编译，尚未完成设备选择、长录制和声音混合验收。不能以采集小窗口测试代替这些验收。

`ProjectTimeline.primarySegmentAudioOverrides` 的原类型是 `[UUID: PrimarySegmentAudioOverrides]`。UUID 没有 CodingKeyRepresentable 一致性，因此 Swift 字典采用无键容器，以 UUID 字符串和设置对象交替编码。C++ 保留这个数组格式；不改成 JSON 对象。[Swift 字典编码规则](https://github.com/swiftlang/swift/blob/main/stdlib/public/core/Codable.swift)、[UUID 实现](https://github.com/swiftlang/swift-foundation/blob/main/Sources/FoundationEssentials/UUID.swift)。空的 edited 段序列与 fullRecording 分开解码，合法性由后续时间线校验决定。

原 `CursorStyle` 解码读取 `motionTiltStrength`，其自定义 encode 没有写出该字段。当前 C++ 与此基线一致，记录此差异供后续有依据地处理。`PrimarySegmentAudioOverrides` 的便捷构造器会限制音量，但 Swift 合成解码器不经过它；C++ 解码不提前改变值，留给项目校验器判断。

源码映射仍使用 partial/unported；新增的持久化对象不代表对应运动求值、编辑、界面和渲染已经完成。

项目存储已经按 `ProjectStore.swift` 加入原子暂存/发布、上一份已知有效快照、升级前原字节备份、未来版本拒绝回退、JSONL 与包内素材回滚。Windows 文件路径额外处理反斜杠、驱动器/流路径和保留名。保存仓库在工作线程暂存，发布时再次核对会话与修订号；10 秒超时后晚到的暂存会清除。移动和超时交叉场景也有回归。近期列表、录制恢复诊断、跨卷移动与应用保存队列仍未全部接入。

Windows 指针记录使用独立 `WH_MOUSE_LL` 消息线程，回调立即读取与视频相同域的 QPC 时钟，只收集移动及左右键按下；不改写输入。源码的 240 Hz 移动上限、30 Hz 形状观察、250 ms 窗口范围刷新与暂停扣时已转写。本机已验证安装、暂停/恢复及卸载；长录制、多屏 DPI 与监听失效恢复仍需验收。[Microsoft 回调约束](https://learn.microsoft.com/en-us/windows/win32/winmsg/lowlevelmouseproc)。Windows/Alt/Ctrl/Shift/Caps 映射到原模型的 command/option/control/shift/capsLock；Fn 是否可观察依赖设备驱动，当前没有通用映射。

D3D11 渲染基础使用 sRGB 纹理读入、线性浮点中间表面及 sRGB 输出，覆盖数据使用线性 R8。已执行真实 GPU 的混合/透明度/裁剪/镜像/透视与卷积测试，不能以此替代完整原版效果验收。[Microsoft 颜色空间说明](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/converting-data-color-space)。预览接入 Qt 设备、硬件解码纹理、完整共享效果和导出仍需接入。

外观资源核对项：原 `ContinuousCornerMask.swift` 使用 SwiftUI `.continuous` 路径，系统光标向量由 macOS HI Services 提供，控件图标使用 SF Symbols；这些图形不在当前源代码包中。当前没有将普通圆角或 Windows 替代图标当作原界面等价结果。后续必须分别核对轮廓、字号/字重、热点与动画，不能凭宣传截图自由设计。

编辑模块已继续转写剪辑变换、可逆命令、预览草稿和撤销重做，详细源文件对应与未接入项见 `editor-port-notes.md`。Windows 指针监听已加入提供器启动/刷新异常及消息循环失败处理，失败后清理钩子/定时器并可重新启动；尚未完成系统自动移除低层钩子后的检测恢复，不能将普通异常重启测试称为完整监听恢复验收。

媒体分析（2026-10-12）：`MediaAnalyzer` 以 Media Foundation 输出 16 位交错 PCM，按每个缓冲区的真实时间戳分桶，不用累计样本序号代替时间。AVFoundation 的轨道 `timeRange` 遵循 edit list，Media Foundation 没有逐轨时间范围，因此由 `IsoMediaTracks` 直接读取 moov/trak/tkhd/edts/mdhd/stts：前导空编辑决定起点，`tkhd` 尺寸经矩阵变换得到显示尺寸，标称帧率为样本数除以媒体时长。实测 Media Foundation 的 MPEG-4 源返回媒体时间线时间戳（带 0.5 秒前导空编辑的 AAC 首包为 0，ffprobe 为 0.4787），所以读取器按首个媒体编辑换算到影片时间线；有多段媒体编辑的文件只按第一段换算，尚无样本对照。WAV 等非 ISO 容器的轨道范围为 0 到整体时长。原版 Mac 录制文件尚未实测。