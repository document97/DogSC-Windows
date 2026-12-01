# 编辑模块续接记录（2026-10-09）

固定源码提交自 2026-10-17 起为上游 v0.1.7 167fde3ffb3c0ecb32c9b09c1777ec27b7243e07（此前为 e207d11b），处理当前基线全部功能；更新的上游版本暂缓。本地工程之后由用户自行上传。MIT 原版权与完整许可必须保留。用户要求的全功能和原界面范围不变。

## 已转写的源码与实现

| 原始源码/职责 | Windows/Qt 实现 | 关键契约 |
|---|---|---|
| ProjectTimelineEditing.swift / Transforms.swift | core/ProjectEditing.cpp、ProjectEditingCuts.cpp | 拆分、变速、左右裁剪扩展/收缩、删除、重排、首/尾/中间缺口恢复、合并、运镜增删改、旧持久化过渡修复 |
| EditorStore.swift 的 ProjectCommand / ProjectReducer | editor/ProjectCommand.cpp | 命令逆序撤销、批量失败不发布、过期字段拒绝覆盖、域独立校验、缩放删除与返回修复同次撤销 |
| ProjectDocument.swift / EditorStore.swift / EditorInteractionLifecycle.swift | editor/EditorStore.cpp | 单一持久项目所有者，临时预览不保存，域隔离，连续输入策略，外部操作收尾，撤销/重做与选择恢复 |
| EditorTimelineView.swift 的 presentation helpers | editor/TimelinePresentation.cpp | 视口缓冲分桶、二分筛选、保留活动索引、波形窗口和编辑后的媒体时钟 |
| EditorTimelineLayout.swift / ClipGeometry.swift / Interaction.swift 的部分规则 | editor/TimelinePresentation.cpp | 四组传输条原始位置、局部命中区、波形带、1–4096 倍缩放、1.24 轮增量、显示帧输入合并和同步 flush |

所有对应仍为 partial；上表描述具体迁入范围，不表示原文件全面验收完成。

## 必须保留的行为

- 删除中间素材时，缩放和运镜入口/返回从剪接点近侧恢复，不直接推进到远侧相位。尾部删除保留作者的过渡意图，由场景求值限制可见时间。
- 恢复素材只移动插入点之后的片段，延长跨插入点的保持区间；贴图入场/退场的原始时长不随媒体剪切被改写。
- 重排根据效果起点所归属的源片段平移，并按作者规则处理新形成的重叠；不能按效果终点独立搬动另一半。
- 只有源范围连续、速度相同且片段声音覆盖相等，才允许合并。删掉最后一个主片段必须拒绝。
- 项目内存比较不通过 encode/decode：CursorStyle 在基线编码中省略 motionTiltStrength，但撤销和过期状态检测仍必须比较它。
- 修改选定运镜不能覆盖基础画布或其他运镜目标；缩放手势允许同次提交相邻缩放修复，其他轨道不随草稿意外保存。
- 输入自动提交策略与临时拖拽取消策略必须在选择切换、导出、窗口失活、关闭和换项目时统一调用。
- 缩放倍率与其创建默认值属于同一可逆命令。导出设置保存不占视频编辑撤销栈。裁剪撤销恢复 screen 选择，不能留下 crop 工具状态。
- 贴图位置、尺寸、旋转不能改写创建偏好；继承字段比较按作者的时长 0–2 秒/背景模糊 0–60 范围归一。

## 集成尚未完成

正式 QML 视图、完整吸附/拖拽/分组手势、快捷键与窗口级撤销、真实音频波形读取仍未接入。2026-10-10 已加入 AppPreferences 全局持久化、工作区异步保存和项目打开/切换/移动会话控制；旧工程过渡修复在 ProjectOpening 阶段调用，没有放到 JSON 解码器里改写原始存档。显示刷新率仍需由实际窗口提供，不能跟随媒体导出帧率。

当前没有可用的正式主应用可执行文件。测试程序不是移植成品，也不能代替录制/编辑/保存重开/完整导出验收。

## 验证入口

CoreTests.cpp 验证剪辑与五条效果轨；EditorTests.cpp 验证命令、事务、撤销、偏好和时间线呈现规则；NativeTests.cpp 验证指针提供器异常收尾及重启。CTest 自动执行这些目标，并写入 core/editor/native-results.txt 与 JUnit XML。工作流已包含 editor_command_contracts，README-only 豁免保持原规则。

2026-10-10 新增 OpeningTests、WorkspaceTests、PreferencesTests、SessionTests，验证后台快照、自动保存边界、持久偏好和编辑会话代次。完整状态和重新执行的测试结果见《移植进度报表-2026-10-10.md》。

### 2026-10-10 按用户要求暂停

用户明确要求：进度报表写好后可以停止，另有机会再通知继续移植。已更新工程 docs/移植进度报表-2026-10-10.md，并停止本次实现。

报表初版后加入五种背景图案、部分动态背景/壁纸/GPU 缓存和线性预乘透明度上传；当时构建及核心/GPU 两组定向测试通过（核心 59、GPU 9，均 0 失败/跳过），没有重跑全量 9 组。后续 QColor 字面量警告修正尚未重新构建。MediaAnalysis.h/.cpp 已加入 CMake，但尚未编译/测试，原生音频读取器尚未实现。当前源码不能按此前全量成功结果认定已构建通过。

下次从有真实时间戳的 PCM 波形累积器契约测试、原生音频读取与音频文件验证接续，并刷新背景/媒体分析源码对应表；auroraFluid 尚未实现。正式应用、原界面和完整媒体链路仍未完成，全部交付范围及 MIT、工作流/tests、本地完成后用户自行上传、上游后续 PR 暂缓约定不变。不得自行继续实施，等待用户通知。

### 2026-10-12 继续实施后按用户要求在阶段节点暂停

本轮完成媒体分析（含 Media Foundation 的 edit list 时间线换算）、时间线波形缓存/加载/合并包络、摄像头黑边检测核心与 EditorMediaSession 生命周期，并修正 `VideoReader` 的影片时间线与前跳 seek。发现本地 Ninja 一直丢失 MSVC 头文件依赖（`/showIncludes` 前缀编码不一致），已在 CMakeLists 中按 UTF-8 重新探测，清空 build 后完整重建验证：10 个 CTest 目标、Qt Test 160 项全部通过。源码对应表 65 partial / 191 unported。详见 docs/移植进度报表-2026-10-12.md。

下次从 Windows 媒体准备层 `dogsc_media`（TimelinePreviewCompositionLoader.prepare 的 Windows 对应）开始，然后是缩略图/胶片条解码器。暂停时没有半成品代码。范围与各项约定不变；等待用户通知再继续。
### 2026-10-17 基线升级到 v0.1.7（用户决定：先升级再做界面）

固定基线由 e207d11b 升级为上游 v0.1.7 提交 167fde3ffb3c0ecb32c9b09c1777ec27b7243e07。320 个 blob 逐项核对 Git SHA-1；reference/upstream 替换为新 Sources 与 Package.swift，并新增中英文 Localizable.strings 作为界面文案依据（纳入 verify-baseline）。LICENSE 与字体逐字节未变。旧版 README 截图（含已被上游移除的录制条、导出面板）保存在 reference/images/legacy-e207d11b，新版编辑器/运镜截图在 reference/images。

上游变化几乎都在界面层：新增 25 个 Swift 文件，86 个尚未迁移的文件有变更。已迁移的 10 个变更文件逐一复核：开场名单方法（OpeningSequence.availableElements / participatingElements）、未设置时默认深色外观、界面语言偏好、“添加柔化”撤销名称已同步到 C++；传输条旧布局公式已被上游删除，对应 C++ 函数和测试一并移除；其余仅涉及尚未迁移的界面层。对应表为 65 partial / 216 unported（共 281）。验证：10 个 CTest 目标、162 项 Qt Test 全部通过，基线校验 284 份、工作流策略 6 项、actionlint 均通过。

更新的上游版本仍按约定暂缓。下一步不变：Windows 媒体准备层 dogsc_media，然后是缩略图/胶片条解码器，再进入按 v0.1.7 源码与截图的正式界面。
## 2026-10-18 Windows 媒体准备层

新增静态库 dogsc_media（src/platform/windows/TimelinePreviewMedia），对应 TimelinePreviewCompositionLoader.prepare 的素材准备与 CameraLetterboxAnalysis 的文件级分析：先检查主录屏并读取其视频轨，再检查项目声明的摄像头/麦克风；摄像头九帧裁剪与元数据读取并行；裁剪结果按文件版本缓存（最多 8 个，nil 也缓存，并发调用共享一次分析，不随单次准备取消）。Windows 没有 AVComposition，准备结果直接携带共享媒体计划。对应表：TimelineCompositionBuilder.swift 转为 partial。验证：11 个 CTest 目标全部通过（新增 media_preparation_contracts 6 项），基线校验通过。下一步：缩略图/胶片条解码器。

## 2026-10-18 缩略图与胶片条解码

新增 src/editor/EditorThumbnails（许可与解码器调度，平台无关）、src/editor/TimelineFilmstrip（胶片条取样与保留规则）和 src/platform/windows/ThumbnailFrameDecoder（VideoReader 取帧）。EditorMediaSession 增加 thumbnail / filmstripThumbnail / filmstripCachedFrames，任务在会话自有线程池上运行，结果回到会话线程再做代次检查。Windows 没有主合成，输出时间经主计划映射回文件时间。VideoReader 新增可中断解码、容差内就近取帧，并修正：Media Foundation 输出按编码尺寸（H.264 高度按 16 对齐，例如 180 变 192），现在按显示区域裁剪；摄像头黑边分析因此更准确。对应表 68 partial / 213 unported。验证：12 个 CTest 目标全部通过，计时相关的 3 个目标连续 15 轮稳定。下一步：预览播放与基础渲染。

## 2026-10-18 预览播放（控制器 + Windows 引擎）

EditorPlaybackController 按原版转写（含拖动、暂停帧、悬停预览、时间线观察者），AVPlayer 换成抽象传输/视频输出接口，用脚本化传输测试。新增跨平台剪辑片段表 TimelineComposition（补上原版合成阶段的片段校验与报错，之前的准备层漏了这一步）和输出时钟音频 TimelineAudio（插入、空隙、拼接、WSOLA 保调变速、分段混音）。Windows 引擎 PlaybackEngine：Media Foundation 音频源（重采样到设备格式、按编辑列表对齐、定位前多解 0.1 秒以免 AAC 首帧失真）、WASAPI 共享模式输出（设备已播放位置即主时钟，无设备时退回主机时钟）、视频解码线程（按时钟预解码最多 4 帧、自行丢弃过期帧、跨片段跳转、严重落后时跳帧）、暂停帧解码器。已知待办：从按下播放到时钟起走约 180 毫秒，需测量优化；视频仍走 CPU RGB 转换，GPU 解码路径待做；音频在实时线程里直接解码，后续改为预取缓冲。对应表 74 partial / 207 unported。验证：14 个 CTest 目标全部通过，引擎相关目标连续 8 轮稳定。

## 2026-10-18 共享渲染器（1A 断点）

- `src/render/SharedFrameRenderer` 在 D3D11 上转写 SharedFrameRenderer / CursorRenderer / OverlayRenderer / Compositor；坐标全部换成左上原点，原版 Core Image 中依赖 y 向上的旋转方向、阴影偏移、外框分隔线位置均已逐项换算并由像素测试锁定。
- `D3D11ImagePipeline` 新增：连续圆角九宫格蒙版采样、渐变（线性/径向/高斯/双侧带）、画布蒙版、混合（blendWithMask）、降采样高斯模糊、帧内纹理池、视频帧复用上传、sRGB 呈现。
- 已知差异：CIGaussianGradient 公式未公开，按 σ=半径/3 近似；外框与卡片蒙版重复相乘造成的边缘加深未复刻。
- 未完成（1B/1C）：光标素材库、壁纸库、预览窗口接入与播放联动、GPU 解码。

## 2026-10-25 光标与壁纸资源库（1B 断点）

- `CursorAssetLibrary`：运行时读取用户当前的 Windows 光标方案（`HKCU\Control Panel\Cursors`，回退 OCR 系统光标），不打包任何光标图片；触控圆点用 QPainter 绘制。偏差：Windows 没有张开/握拳手光标，两者都映射到 SizeAll；内置光标按 128 px 测量。
- `WallpaperImageLoading`：WIC 取代 ImageIO（按 EXIF 方向旋转，可用系统已装的 HEIF/WebP/JXR 编解码器）。
- `SystemWallpaperLibrary`：扫描 `%WINDIR%\Web\Screen`、`Web\Wallpaper`、`Web\4K\Wallpaper`、`%LOCALAPPDATA%\Microsoft\Windows\Themes`，当前桌面由 `IDesktopWallpaper` 解析（回退注册表与 TranscodedWallpaper）。文件夹名作为系列名，`img0`/`img19` 对应浅色/深色，4K 的 `_WxH` 后缀去掉后与普通版本合并、保留最大文件。系统目录、主题与 Packages 下的文件只作本地引用，不复制进工程。
- 目录轮询（2 秒）、缩略图 LRU（42 张 / 16 MB，视频最多 2 个并发解码）与原实现一致。
- 验证：`tests/AssetLibraryTests.cpp`（10 项，仅 CPU）。

## 2026-10-25 Qt Quick 预览面（1C 断点）

- `PreviewSurfaceItem`（QQuickRhiItem）在 Qt Quick 自己的 D3D11 设备上，于 `beginExternal/endExternal` 之间调用共享渲染器合成，再呈现到颜色缓冲；颜色缓冲固定为所选栅格尺寸（PRE-007），由 Qt Quick 缩放进视图。
- `SharedPreviewSurface` 是与后端解耦的主线程状态机：取帧、视觉签名去重、暂停 1 帧/播放 3 帧在途背压与脏标记追帧、展示纪元、摄像头帧连续性、休眠遮罩与资源退役/恢复，均照原版。
- 独立光标：原版的 CALayer 改为场景图叠加项 `PreviewCursorOverlayItem`，按屏上像素尺寸栅格化，指针移动不触发整幅重合成。
- 显示链接：`QQuickWindow::afterAnimating` 驱动并限 60Hz；目标时间为当前时钟加一个刷新周期（Windows 无 CADisplayLink 目标时间戳）。
- 视频壁纸：`VideoReader` 后台线程跟随输出时钟循环、暂停精确帧、播放预读 3 帧。
- 偏差：Qt Quick 每帧只能显示一张图，同一同步周期内较旧的播放帧报告为已提交未呈现；呈现完成在 render() 结束时上报（无 vsync 回执）；CA 阴影半径按 2 倍高斯 σ 近似；应用失去焦点即休眠（同原版），可用 `setSuspendsWhenApplicationInactive(false)` 关闭（仅测试使用）。
- 验证：`tests/PreviewSurfaceTests.cpp`（14 项，CPU）、`tests/PreviewItemTests.cpp`（GPU：出图、叠加层、退役恢复、真实引擎播放 2.1 秒出 58 帧，30fps 片源，无黑帧）。全量 18 个 CTest 通过。

## 2026-10-25 MP4 导出（导出断点）

- `src/editor/EditorExport`（平台无关）：导出请求构建器（素材按文件版本冻结；会话、代次、时间线、清单逐项校验；扩展名、输出与素材冲突、选区容差、默认文件名与 `-2` 不覆盖后缀）、错误文案、临时文件事务、阶段/剩余时间估算、进度合并器、摄像头跨切点保帧、120 秒看门狗。
- `src/platform/windows/ExportMediaWriter`：Media Foundation 写入器取代 AVAssetWriter。H.264 High（>4096 用 HEVC Main），码率沿用原版公式，GOP 为 2 秒，无 B 帧，标记 BT.709 原色与矩阵、sRGB 传输、有限范围；AAC 48 kHz 立体声 192 kbps。合成结果按"叠在黑底上"转为 NV12，与原版把预乘图像写进不透明编码缓冲一致。
- `src/export/DirectExportPipeline`：按输出帧网格逐帧取帧。合成表逐片读取：进入新片段时定位一次，片内顺序读取，切点立即用首帧。摄像头读取同样逐片，跨切点保留上一帧，黑边按预览同一规则裁掉。之后用共享渲染器在导出自己的 D3D11 设备上合成；不随时间变化的背景只降级一次。回读后编码。混音（剪切、变速、分段音量）沿用 `TimelineAudio`，随视频推进交错写入。纯音频导出为 M4A。
- `src/export/VideoExporter`：工作线程内再次校验素材版本，探测轨道（缺轨、几何、时间范围的报错与原版相同），计算画布尺寸，先写同目录临时文件，成功后原子替换目标文件（失败或取消都不会动到已有文件）。状态每秒刷新，进度最多每秒约 15 次；导出期间阻止系统休眠；完成提示音由外壳注入。
- 偏差：
  - 视频与音频在同一个工作线程中串行处理（Media Foundation 写入器自带背压），原版是两个队列。
  - "网络优化"（moov 在 mdat 之前）：MF 自带的 `MF_MPEG4SINK_MOOV_BEFORE_MDAT` 在本机写出了缺 mdat 头的损坏文件，因此改为写完后由 `relocateIsoMovieHeader` 重排，并修正 stco/co64 偏移。
  - >4K 的 HEVC 依赖系统装有 HEVC 编码器，本机尚未验证。
  - 合成后回读到 CPU 再转 NV12；GPU 直通编码器留作优化项。
- 验证：`tests/ExportTests.cpp`，共 15 项，全部通过。
  - CPU 部分：码率与编解码器、文件事务、文件名、状态与估算、进度合并、看门狗、错误文案、请求构建器（含素材被替换）。
  - 真实文件部分：
    - 640×360 30fps 的 2 秒片段导出约 0.84 秒。ffprobe 确认 H.264 共 60 帧，AAC 48k 立体声，moov 前置。
    - 混音电平正好是源的 0.82 倍。
    - 红/蓝剪切夹具：切点前后的画面颜色正确；选区导出从 0 开始，共 9 帧。
    - M4A 导出：静音剪辑报"没有可导出的声音"。
    - 取消后原文件保持不变，且没有残留临时文件。
    - `VideoExporter` 完整走通一次成功和一次取消。
- 全量 19 个 CTest 中 18 个通过；未通过的是已知的计时抖动项 `playbackEngineRunsOnTheMasterClock`（暂停后时钟多走一个采样，与导出无关）。2026-11-01 已修复：`pause()` 改为先暂停传输再取样，连续 6 次通过。

## 2026-10-30 录制核心 R1（录制断点）

- 平台无关层 `src/recording/`（库 `dogsc_recording`）：
  - 录制计划与运行代次：`RecordingRun`，含 `CaptureSelectionTarget`。
  - 录制安全状态机：`ScreenRecorderRunSafety`。
  - 轨道收尾器：`RecordingTrackFinalizer`。
  - 性能采样、恢复清单和恢复日志：`RecordingDiagnostics`。
  - 采集输出：`CaptureOutput`，负责暂停补偿、倒序丢弃、系统声音降级、首帧等待和墙钟测量。
  - 测试：`tests/RecordingTests.cpp`，CTest 名 `recording_contracts`，20 项。
- Windows 层（库 `dogsc_recording_win`）：
  - `CaptureMediaSink`：用 D3D11 VideoProcessor 把 BGRA 转成 NV12，写入 MF 样本池表面，再由 MF 硬件 H.264/HEVC 编码成分片 MP4，音频为 AAC。
  - `SystemAudioCapture`：WASAPI 环回，可录全部声音或单个进程树；没有声音时补静音。
  - `WindowsScreenRecorder`：WGC 录显示器、窗口或区域。显示器 id 取 `DISPLAYn` 中的 n，窗口 id 为 HWND。
  - `WindowsMicrophoneRecorder`：WASAPI 采集后输出 AAC m4a。
  - `RecordingSessionController`：AppModel 开始、暂停、停止流程的非界面部分。
  - 测试：`tests/CaptureSinkTests.cpp`，CTest 名 `capture_sink_contracts`。会真机录屏，但只监听不播放声音。麦克风真机测试需设 `DOGSC_TEST_MICROPHONE=1`。
- 与原版的偏差：
  - 没有 ProRes。
  - MF 分片间隔由编码器决定。
  - 热状态报 unknown；GPU 内存暂不采样。
  - 自动缩放按有效采集时长裁剪（原版按文件时长）。
  - 录屏文件可用性按文件大小判断（原版用 AVAsset 校验）。
- 已踩的坑：
  - DXGI 表面缓冲区必须 `SetCurrentLength`，否则 `WriteSample` 返回 `E_INVALIDARG`。
  - VP 的 YCbCr 背景色会被驱动当成 RGB 处理（黑边变青），改用 RGB 黑。
- 待做：
  - 摄像头和 iOS 设备（R2）。
  - 显示器、窗口、设备目录与选择器，`pointerCaptureFrame`，2 秒恢复心跳定时，录完自动移到保存目录（R3 和外壳）。

## 2026-10-30 录制 R2 和 R3（非 UI 部分）
- R2 摄像头：`WindowsCameraRecorder` 用 Media Foundation 源读取器采集，再用接收器写入器编码 H.264。文件名沿用 `camera-0001.mov`，实际是 MPEG-4 容器。
  - 帧按主机时钟对齐，暂停时会扣除暂停间隙。
  - 控制器的启动顺序是：指针 → 摄像头 → 麦克风 → 屏幕。
  - `E_ACCESSDENIED` 会映射为 `permissionDenied`。
  - 本机的系统级相机访问是关闭的（HKLM ConsentStore webcam = Deny），所以可选的实录测试会自动跳过。等用户打开"相机访问"后，用 `DOGSC_TEST_CAMERA=1` 重跑。
  - iOS 设备在 Windows 上没有对应路径，选它会抛出 `unsupportedSource`。
- R3：
  - `CaptureSelection.h` 实现了选择状态、归约器和令牌协调器，旧选择器的回调无法改动当前选择。
  - `CaptureReadiness` 负责一分钟磁盘预留和刷新率提示。
  - `CaptureCatalog::display/pointerCaptureFrame/readiness` 已完成。区域坐标以左上角为原点；窗口已关闭或显示器缺失时会显式失败。
  - `RecordingSessionController::keepCompleted` 会把工作包移到保存目录。
- 外壳（`src/app`，可执行文件 `dogsc`）：
  - 这是建在录制核心上的临时录制外壳，不算移植了原版视图。
  - 最初由临时的 `RecorderShell` 负责整个流程，U2-B1 起由 `RecorderModel` 和录制岛取代（见下文）。
  - 控制器调用都在单线程池里串行执行，2 秒恢复心跳也排在同一个池里。
  - 测试：`tests/CaptureSinkTests.cpp` 用默认 HEVC 连录两段并保留；CTest `recorder_shell_smoke` 在 offscreen 平台加载 QML，有警告就判失败。
- HEVC 分片（与原版一致）：
  - MF 自带的分片 MP4 接收器不支持 HEVC：BeginWriting 报 0xc00d36b4，透传带参数集的 HEVC 也一样被拒。
  - 因此 HEVC 走我们自己的 `FragmentedMp4Sink`：一个自定义 `IMFMediaSink`，接在 `MFCreateSinkWriterFromMediaSink` 后面。编码仍由 MF 硬件编码器完成；接收器拿到 HEVC/AAC 样本后，自己写 ftyp/moov（hev1+hvcC、mp4a+esds、mvex）和约 1 秒一段的 moof/mdat。
  - 正常结束时回填 mvhd/mehd 时长，因为 MF 的 `MF_PD_DURATION` 需要它，编辑器的 `VideoReader` 要靠它才能打开文件。
  - 测试覆盖：60 帧和颜色、AAC、分片标记、截掉后 1/3 后仍至少能解出 15 帧、编辑器 `VideoReader` 读出 1.5 秒处的画面颜色。H.264 也加了同样的截断和读取检查。
  - 默认采集编码恢复为与原版一致的 HEVC；恢复清单统一为 `fragmented-mp4`。
  - 切段按时间戳跨度判断，因为编码器给的样本时长可能缺失。切段时只带走截至关键帧时刻的音频，保证每段音画一起结束。
- 崩溃恢复（`storage/FragmentedMp4Repair`）：
  - 打开被中断的项目时（`ProjectOpenSnapshot::load`，恢复清单未到 complete），对屏幕和摄像头文件逐个修复：保留完整的 moof+mdat，截掉末尾残段，按 tfdt 和 trun（没有 tfdt 时按轨道连续累计）算出真实时长，写进 mvhd/mehd。
  - MF 自己写的 H.264 文件和我们写的 HEVC 文件都修得好。
  - 原版靠 AVFoundation 直接读残缺文件；MF 做不到，所以多了这一步。
  - 测试：两种编码都截掉后 1/3，修复后时长与剩余帧数一致，编辑器 `VideoReader` 能打开；控制器测试用默认 HEVC 真实录约 3 秒，伪装崩溃后走打开流程，验证文件被修好且能读。
- 区域拖选：在目标显示器上弹出全屏半透明遮罩，拖出矩形后按比例传给 `selectArea`，Esc 取消。显示器通过 HMONITOR 的设备名（`\.\DISPLAYn`）对应到 QScreen。真实平台的冒烟测试会检查每块显示器都能对上 QScreen。
- iOS 设备录制：按用户决定，Windows 上不提供。录制侧的 Device 目标、iosDevice 输入角色、设备轨道和收尾步骤都已删除；CaptureSource::device 保留，用来打开 macOS 上录制的项目。README 已写明。
- 仍待做：原版完整 UI。

## 2026-11-01 U1（应用外壳、设置、多语言）

- 新库 `dogsc_app`（`src/app/`）：
  - `AppLocalization`：解析原版 `.strings`，自定义翻译器，语言切换立即重译所有 QML 窗口；Windows 独有文字在 `resources/i18n/windows-en.strings`。
  - `AppLineIcon`：93 种线条图标逐一移植。
  - `AppDialog` / `AppDialogPresenter` 与 `qml/AppDialogWindow.qml`：对话框模型、默认与取消动作、排队呈现。
  - `AppTheme`：原版浅色和深色配色，保存的外观同时驱动原生标题栏。
  - `AppSettingsController` 与 `qml/Settings*.qml`：五个设置页，写入原版相同的偏好键。
  - `AppShell`：托盘菜单代替菜单栏，Ctrl+, 打开设置，应用图标。
- `AppPreferences` 新增项目目录（默认 视频/DogSC/项目）与未保存项目目录（本地应用数据/DogSC/未保存项目），与原版一致。
- 测试 `app_shell_contracts` 14 项；设置环境变量 `DOGSC_SNAPSHOT_DIR` 可导出各设置页在深浅两种外观下的截图。
- 修复不稳定测试 `playbackEngineRunsOnTheMasterClock`：暂停时先停传输再取样。
- 全量 CTest 23/23 通过。源码映射：28 已移植 / 104 部分 / 149 未移植。

## 2026-11-01 U2-B1（录制岛与录制编排）

- 控制层（`src/app`，库 `dogsc_shell`）：
  - `CaptureSetupController`：选择会话令牌、确认 / 取消 / 恢复基线、区域选完即开录、窗口解锁，逐项照原版迁移。
  - `RecorderControl`：开始可用性与摄像头就绪、输入设备与显示器解析、设备代次、画面丢帧提示（一次孤立丢帧只进诊断；连续丢帧或两个窗口连续丢帧才提示，五个健康窗口后清除）、录制标记 0.3 秒去抖。
  - `CaptureDeviceLifecycle`：用 CM_Register_Notification 监听设备插拔，按 0–5 秒的累计延迟突发刷新。
  - `RecordingMarkerHotKey`：录制期间注册全局 Ctrl+Alt+M。
  - `RecorderModel`：取代 `RecorderShell`。负责阶段与过渡标题、偏好设备恢复、麦克风电平、摄像头分辨率与格式、开始 / 暂停 / 停止 / 标记、重录与丢弃（移到回收站）、设置错误对话框及其恢复动作。依赖可注入，便于测试。
  - `RecordingSessionController` 新增阶段回调、带标记停止和 `discard`；`ProjectStore` 新增自动标题（"屏幕 · yyyy-MM-dd HH-mm-ss"，窗口用应用名）。
- 界面（`src/app/qml/Recorder*.qml`）：
  - 录制岛：设置条（模式滚轮、三个输入按钮、保存配置、录制）和录制条。
  - 弹层：麦克风、摄像头、系统声音、保存与录制配置。
  - 提词器窗口。
  - `RecorderGlyph`：35 种图标，代替原版系统符号。
  - 岛围绕视觉中心缩放并留在屏幕内，位置会被记住。
  - 临时界面：显示器 / 窗口选择卡片与区域拖选待 U2-B2，完成页待 U2-B3。
- 测试：
  - `recorder_control_contracts` 27 项，包括丢帧提示、自动标题、窗口几何、提词器保存、全部图标绘制，以及用假设备驱动 `RecorderModel` 和设置错误对话框。
  - `capture_sink_contracts` 用 `RecorderModel` 实录两段，覆盖暂停、继续、标记和保存。
  - `dogsc --smoke` 逐个打开弹层和提词器，有 QML 警告就判失败；设置 `DOGSC_SNAPSHOT_DIR` 时导出截图。
- 已知缺口：
  - 岛、弹层和提词器的透明圆角还不能点击穿透，也没有外阴影。
  - "隐藏桌面文件"和"隐藏程序坞"暂不提供。
  - 摄像头预览目前只做格式探测。
- 全量 CTest 24/24 通过。源码映射：28 已移植 / 124 部分 / 129 未移植。
- 用户验收后调整：
  - 托盘菜单从系统 QMenu 换成 `qml/TrayMenuWindow.qml`，用录制岛的表面样式和图标，菜单底边对齐鼠标，放不下时向左或向下翻转（`trayMenuFrame`，`app_shell_contracts` 有测试）。
  - 提词器默认字号由 22 改为 18，可调下限由 16 扩到 8。

## 2026-11-02 U2-B2（选择层与摄像头预览）

- 窗口选择：
  - `CaptureCatalog`：程序名取可执行文件的说明（如"记事本"），过滤 160×100 以下窗口，按名称排序；新增指针下最前窗口与窗口实时边框查询。
  - `CaptureWindowSelector`：悬停、单击锁定、跟随移动、点框外解锁、被锁窗口关闭即解锁；录制期间框留在被录窗口上，可穿透。
  - `qml/RecorderWindowSelection.qml`：每屏一层，镂空加白框、锁定光环、卡片。
- 显示器选择：`qml/RecorderDisplaySelection.qml`，取景框收拢动画、底部小条、单屏自动选中、选中屏被拔掉就取消（`RecorderSelectorBridge` 记录选中项并监听屏幕增减）。
- 区域选择：`qml/RecorderAreaSelection.qml`，几何规则在 `CaptureSelectionGeometry`（坐标改为 y 向下）；录制期间 `qml/RecorderAreaGuide.qml` 显示暗色与虚线框。
- 录制期间所有 DogSC 窗口对截图与录屏不可见（`RecorderCaptureExclusion`，`WDA_EXCLUDEFROMCAPTURE`）。
- 摄像头预览：
  - `WindowsCameraPreview`：设置阶段独立读取摄像头，格式按原版 `CameraCaptureFormatSelector` 选择，NV12 直接降采样成小 RGB 帧。
  - `WindowsCameraRecorder::setPreviewSink`：录制时设备归录制器，写入前分出小帧。开始录制前先让预览释放设备。
  - `CameraPreviewController` + `CameraPreviewImage` + `qml/CameraPreviewWindow.qml`：形状、过扫描、竖缓冲校正、镜像、连接中 / 已断开。实时格式会替换原先的配置猜测。
- 测试：
  - `recorder_control_contracts` 33 项，新增卡片位置、区域拖选规则、窗口选择流程、显示器选择、摄像头帧与格式选择、预览状态流转。
  - `dogsc --smoke` 依次打开窗口 / 显示器 / 区域选择层并截图，区域选择通过真实鼠标事件拖出选区；`DOGSC_SMOKE_CAMERA=1` 另外打开第一个摄像头，必须进入实时状态（只取视频）。
- 已知缺口：选择层的入场 / 退场过渡（`CaptureSelectionTransition`）、无效选区提示音、完成页（U2-B3）。
- 全量 CTest 24/24 通过。源码映射：30 已移植 / 129 部分 / 122 未移植。

## 2026-11-03 U2-B3（完成页与首次授权页）

- 完成页：
  - 录制结束后不再自动保存，录制留在未保存项目目录。`RecorderModel` 新增 `saveCompletedRecording` / `editCompletedRecording`，都在工作线程里移到保存目录；失败时卡片保留并累加"保存项目失败：…"，成功后回到设置阶段。进入编辑发出 `editorRequested(path)`。
  - `qml/RecordingCompletionWindow.qml`：录制岛隐藏，卡片从工作区右下滑入。首帧预览由 `completionPreview` 依赖在后台读取，经 `image://completion` 显示。关闭转为卡内"保留这次录制吗？"。回到设置时录制岛安静出现，不抢焦点。
  - 录制完成时收起备忘录（原版 `WindowCoordinator.apply`）。
- 首次授权页：
  - `PermissionOnboarding`：必需页在设置阶段代替录制岛，完成一次后不再出现。设置和托盘的"首次使用引导…"以回顾模式重放。`--smoke` 下不读写偏好。
  - `qml/PermissionOnboardingWindow.qml` + `qml/PermissionIntroduction.qml`：页面与全屏开场，时间线照原版。
- 测试：
  - `capture_sink_contracts` 的两段真实录制改为：第一段保存，第二段先遇到保存目录失效（报错且录制仍在），再进入编辑（发出编辑请求）。两段都核对首帧预览与尺寸。
  - `recorder_control_contracts` 36 项，新增完成页元数据、授权页只出现一次 / 回顾 / 录制阶段关闭 / 屏幕不可用时重新出现、冒烟不写偏好。
  - `DOGSC_SMOKE_RECORD=1`：真实录制 3 秒，截取完成卡与决定页。`DOGSC_SMOKE_ONBOARDING=1`：重放授权页，截取开场与页面，点完成后录制岛必须回来。
- 已知缺口：
  - 编辑器在 U3，进入编辑暂时在资源管理器中显示项目。
  - 完成卡两页之间没有轮廓形变。
  - 首次使用分步引导（FirstUseTour）未移植。
  - 录制期间隐藏桌面图标 / 任务栏待定。
- 全量 CTest 23/24 通过：`media_preparation_contracts` 的 `playbackEngineRunsOnTheMasterClock` 计时断言偶发失败（600 ms 后时钟只到 0.55 s），单独重跑通过，与本阶段改动无关。
- 源码映射：32 已移植 / 133 部分 / 116 未移植。

## 2026-11-28 U3-A（编辑器窗口壳、项目打开与预览画布）

- 新静态库 `dogsc_editor_ui`（`src/app/EditorPresentation.h/.cpp`、`src/app/EditorWindowController.h/.cpp`）：
  - `EditorPresentation`：检查器页签路由与开场保留规则（`EditorInspectorRouting`）、裁切三面模式与动作门控（`EditorCropPresentation`）、保存状态胶囊（`EditorPersistenceBadgeState`）、临时提示分类映射与时长公式（`EditorTransientNoticeContent`）、画布宽高比与裁切移动/缩放几何（`EditorWorkspaceGeometry`、`EditorCropGeometry`）、图标目录映射（`EditorSymbolCatalog`）、时间码格式化（`EditorTransportFormat`），以及自定义绘制项 `EditorStageDotsItem`、`EditorCropHandleGlyph`。
  - `EditorWindowController`：转写 `RecordingProjectEditor` 与 `EditorView` 会话/命令/预览管线桥接——独立工作区与保存屏障（`openProject`、`closeForReplacement`、`flushForTermination`）、自动保存状态驱动、内联重命名与项目包改名、回收站删除确认、撤销/重做及 1.4 秒吐司、画布比例预设/横竖切换/自定义比例校验、裁切交互草稿与提交/取消、播放/逐帧步进/拖动/悬停预览、添加柔化与导入/粘贴贴图，以及与 `PreviewSurfaceItem` / `SharedPreviewSurface` / `EditorPlaybackController` / `EditorMediaSession` / 壁纸与贴图异步加载 / 40px 磨砂休眠遮罩的完整联动。
  - `AppTheme` 补齐 `EditorTheme` 与 `EditorConsole.Track` 五条效果轨颜色令牌；`RecorderTransitionStage` 合并为 `src/core/Primitives.h` 单一定义。
- 界面（`src/app/qml/Editor*.qml`）：
  - `EditorWindow.qml`（46 pt 顶栏、点阵预览舞台、10 pt 圆角监控框与 `PreviewSurfaceItem`、浮动胶囊 HUD、340 pt 右侧检查器栏、底部时间线拖动区、全套 Windows 快捷键）。
  - `EditorPersistenceBadge.qml`、`EditorActionMenu.qml`、`EditorCanvasRatioSelector.qml`、`EditorCropOverlay.qml`、`EditorInspectorTabBar.qml`、`EditorTransientNotice.qml`、`EditorShortcutCheatsheet.qml`。
- 应用接线（`src/app/main.cpp`、`AppShell`、`TrayMenuWindow.qml`）：
  - 录制完成卡“进入编辑”不再只打开资源管理器，改为通过 `closeForReplacement` 切入真实编辑器窗口；托盘菜单新增“打开项目…”（Ctrl+O）；退出应用经过 `flushForTermination` 保存屏障。
- 测试与校验：
  - 新增 `tests/EditorWindowTests.cpp`（CTest `editor_window_contracts`，8 项全部通过），覆盖路由、裁切门控、布局几何、状态胶囊、提示卡、控制器全链路（打开/重命名/比例/裁切/播放/叠加/自动保存/替换与退出屏障）及 `EditorWindow.qml` 零警告加载。
  - 沙盒内 23/23 非 WGC CTest 目标全绿（含 `recorder_shell_smoke` 与 `editor_window_contracts`），基线校验 284 份、工作流策略 6 项均通过。
- 下一步：U3-B（完整多轨时间线视图、胶片条/波形渲染、磁吸与剪辑手势），随后 U3-C（右侧 6 页属性检查器与场景预设）与 U3-D（导出面板）。

## 2026-11-28 U3-B（完整多轨时间线视图）

- 控制层与纯几何模块（`src/app/EditorTimelineController.h/.cpp`、`src/app/EditorTimelineItems.h/.cpp`）：
  - `EditorTimelineRuler`：1/2/5 主刻度步长、二级细分刻度与可见刻度枚举。
  - `EditorTimelineMagneticSnap`：7 px 捕获 / 14 px 逃逸滞回、初始边抑制、Shift 旁路与边界校验。
  - `EditorTimelineMath`：缩放片段 fit/move/resize/split/退出过渡修复、屏幕/摄像头运镜时序调整与拆分、作者顺序归一化。
  - `EditorTimelineController`：1–4096× 缩放、轨道显隐位掩码（缩放/屏幕 3D/摄像头运动/叠加）、磁吸/悬停预览/波形模式/折叠轨头偏好、主片段与剪切接缝、四条效果轨数据投影、录制标记、总览标记、异步波形加载（`EditorTimelineWaveformLoader`）、异步胶片条解码（`EditorMediaSession::filmstripThumbnail`）、以及 S/Q/W/D/Delete 与主片段裁切/变速/合并/还原/重排、效果轨移动/缩放/拖选创建。
  - 四个自定义 `QQuickPaintedItem`：`TimelineRulerItem`、`TimelineWaveformItem`、`TimelineFilmstripItem`、`TimelineOverviewItem`（注册到 `DogSC` QML 模块）。
- 界面（`src/app/qml/EditorTimelineView.qml`、`EditorWindow.qml`）：
  - 完整时间线控制条（分割/左右剪裁/删除/波形切换/录制标记跳转/磁吸/悬停预览/总览图/1–4096× 缩放滑块）、可折叠轨头与轨道显隐弹层、水平同步滚动标尺与轨道区、主轨胶片条+波形+剪切接缝按钮、四条配色效果轨（移动/边缘缩放/空区拖建）、磁吸辅助线与红色播放头。
  - 编辑器快捷键补齐 `S`（分割）、`Q`/`W`（剪掉播放头左/右）、`D`/`Delete`/`Backspace`（删除选中）、`Esc`（退出裁切或取消选择）。
- 测试与校验：
  - `tests/EditorWindowTests.cpp` 新增 `timelineRulerMagneticSnapAndClipMath` 与 `timelineControllerEditsPrimaryZoomMotionOverlayAndMarkers`（`editor_window_contracts` 10/10 通过），`recorder_shell_smoke` 零警告通过。
- 下一步：U3-C（右侧检查器 6 页完整控件与场景预设）与 U3-D（导出面板接入 `VideoExporter`）。

## 2026-11-28 U3-C（右侧属性检查器、6 大任务页与场景预设）

- 控制层与预设持久化（`src/app/EditorInspectorController.h/.cpp`、`src/app/EditorStylePresetStore.h/.cpp`）：
  - `EditorStylePresetStore`：场景预设编码/解码/容错回退、默认预设与上次使用样式回放、旧版 v1 预设保留裁切与摄像头显隐语义、背景素材本地固化、以及摄像头布局预设持久化。
  - `EditorInspectorController`：统一驱动六个任务页（画面：壁纸/5 种纹理网格/3 种动态流体背景/自定义背景 + 布局外观 + 9 种样机；开场：开关/方式/节奏/总时长/间隔/元素顺序/从头预览；运镜：缩放自动与手动焦点/倍率/进出时长/应用到全部/径向聚焦 + 屏幕 3D 构图/俯仰偏航/平面旋转/透视/线性虚化/动画时间；光标：系统/触控圆点/隐藏、大小/静止隐藏/时间偏移校准/5 种点击反馈与颜色/4 种移动手感与弹簧参数；摄像头：显隐/5 种形状/外观/播放头布局动画/缩放联动/蒙版内取景/全片与分段音画同步 + 摄像头运动片段；声音：全片调音台与选中主片段音频覆盖），以及裁切像素步进、主片段信息与操作、柔化/突出与贴图完整属性面板。
  - 所有滑块与二维定位盘严格经由 `EditorStore` 连续事务接口（`beginContinuousInteraction` / `updateInteraction` / `commitInteraction` / `cancelInteraction`），单次拖动合并为单步撤销且不触发中间自动保存。
  - `main.cpp` 新增异步 `image://wallpaper-thumb` 提供器，复用 `SystemWallpaperThumbnailLoader` 加载本机壁纸缩略图。
- 界面（`src/app/qml/`）：
  - 通用工作室控件：`EditorSectionCard.qml`、`EditorBarSlider.qml`、`EditorSegmentedControl.qml`、`EditorToggleSwitch.qml`、`EditorPositionPad.qml`、`EditorColorPicker.qml`。
  - 完整检查器与场景预设：`EditorInspectorView.qml`、`EditorInspectorFramePage.qml`、`EditorInspectorMotionPage.qml`、`EditorInspectorMediaPage.qml`、`EditorScenePresetMenu.qml`。
- 验证：
  - `tests/EditorWindowTests.cpp` 新增 `inspectorControlsContinuousUndoAndScenePresets`，验证连续拖动合并撤销、规范背景预设持久化 round-trip、全部 6 页参数与场景预设保存/应用，并确认 `EditorWindow.qml` 零警告加载。

## 2026-11-28 U3-D（导出面板接入 `VideoExporter`）

- 控制层（`src/app/EditorExportController.h/.cpp`）：
  - 移植 `EditorExportEstimate`（视频/仅音频字节数估算）与 `ExportSheet` 完整状态机，链接 `dogsc_export` 并直接驱动 `VideoExporter` 与 `EditorExportRequestBuilder`。
  - 支持全片导出（`Ctrl+E`）与主片段选区导出（`Alt+X`）、文件名规范化与非法字符校验、不覆盖冲突自动追加 `-2` 后缀、导出目录记忆、视频 MP4（原始/1080p/1440p/4K、30/60fps）与仅音频 M4A 切换（修改导出规格通过 `EditorStore::replaceExportSettings` 不污染视频编辑撤销栈）、导出进度/已用与预计剩余时间/取消/完成后在资源管理器定位以及按偏好播放 Windows 完成提示音。
- 界面（`src/app/qml/EditorExportSheet.qml`、`EditorWindow.qml`）：
  - 820 pt 双栏导出弹窗接入工具栏「导出」按钮与 `Ctrl+E` / `Alt+X` / `Esc` 快捷键，移除 U3-A 占位提示。
- 验证：
  - `tests/EditorWindowTests.cpp` 新增 `exportControllerEstimatesValidatesSettingsAndDrivesSheet`（`editor_window_contracts` 12/12 通过）。
  - 沙盒内 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流策略测试（6 项）全部通过。

## 2026-11-28 U3-E（画布直接操作、浮动快捷条与交互式曲线控件）

- 画布直接操作（`src/app/EditorCanvasInteractionController.h/.cpp`、`src/app/qml/EditorCanvasOverlay.qml`）：
  - 复用 `evaluateFrameScene` 计算与 D3D11 合成帧一致的屏幕、摄像头、柔化/突出与贴图命中区域，在预览舞台直接支持选中、移动、摄像头/柔化/贴图四角缩放、贴图旋转手柄（3° 磁吸到 `0/±90/±180°`）与 8 px 智能中心/边缘吸附辅助线；所有拖拽走 `EditorStore` 交互草稿，单次拖拽合并为单步撤销。
  - 柔化/突出与贴图选中后在目标上方（贴顶时自动翻到下方）弹出浮动快捷条，提供模式/仅背景切换与快速删除。
- 交互式检查器可视化控件（`src/app/EditorVisualWidgets.h/.cpp`、`src/app/qml/EditorOpeningTimeline.qml`、`EditorInspectorMotionPage.qml`）：
  - `EditorZoomEnvelopeItem`：对数坐标（1×–6×）缩放包络绘制、播放头圆点与 `enterEnd`/`holdEnd`/`exitEnd` 三节点直接拖拽。
  - `EditorOpeningTimeline`：开场参与元素交错时序条，支持首行/右端拖拽总时长与后续行拖拽元素间隔。
- 验证：`editor_window_contracts` 新增 `canvasDirectManipulationSnapsAndCommitsAndZoomEnvelopePaints`（13/13 通过），`recorder_shell_smoke` 零警告通过。

## 2026-11-28 U3-F（项目源文件互换、线性虚化画布叠加层、录制标记卡片与摄像头同步轨）

- 项目媒体互换（`src/storage/ProjectMediaExchange.h/.cpp`、`EditorWindowController`、`EditorWindow.qml`）：
  - 完整转写 `ProjectMediaExchange.swift`：SRC-001 导出原始录屏/摄像头/麦克风源文件（`<标题>-源文件` 自动去重 `-2`/`-3` 后缀，失败自动清理目录）与 SRC-003 替换外部对齐摄像头文件（经 `MediaAnalyzer::probe` 校验视频轨与时长、复制到 `media/camera-replacement-<uuid>/camera.<ext>`、就地更新 `project.media.camera` 与会话上下文并重新准备预览）。
  - `EditorWindow.qml` 项目菜单启用“导出项目源文件…”与“替换当前项目摄像头…”。
- 线性虚化画布直接交互（`EditorCanvasInteractionController.h/.cpp`、`EditorCanvasOverlay.qml`）：
  - 选中开启线性虚化的屏幕 3D 片段时，按 `ProjectedScreenPointMapper` 投影绘制清晰带两条实线、羽化两条虚线、中心移动 `+` 手柄与旋转圆钮；支持带内移动、旋转、清晰带宽度与羽化宽度直接拖拽并单步提交撤销（“调整线性虚化”）。
- 录制标记卡片与摄像头同步时间线轨（`EditorMarkerListPopup.qml`、`EditorTimelineController`、`EditorTimelineView.qml`）：
  - 录制标记按钮升级为无边框工作室卡片，展示计数、时间戳胶囊、空状态提示、点击跳转与悬停删除图标。
  - 时间线新增摄像头同步点轨，绘制偏移折线与可垂直拖动偏移锚点（双击添加、右键删除、事务撤销）。
- 滑块行内数值输入（`EditorBarSlider.qml`）：点击右侧等宽数值即可键入精确数字（支持 `%`/`pt`/`s`/`×`/`°`），`Enter` 提交撤销、`Esc` 取消。
- 验证：`editor_window_contracts` 新增 `projectMediaExchangeLinearFocusAndCameraSyncContracts`（14/14 全部通过）；全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流策略测试（6/6）全绿。

## 2026-11-28 U3-G（片段剪贴板/属性传递、画布实时拖拽 HUD、时间线悬停导引与屏幕 3D 创建默认样式）

- 片段剪贴板与属性传递（`src/app/EditorClipClipboard.h/.cpp`、`EditorTimelineController`、`EditorTimelineView.qml`、`EditorWindow.qml`）：
  - 完整转写 `EditorEffectTransfer.swift`：支持缩放、屏幕 3D、摄像运动、柔化/突出与贴图五条效果轨的 `Ctrl+C` 复制片段、`Ctrl+V` 粘贴完整片段（自动对齐邻接边界或帧网格、拒绝重叠/越界与跨项目导入贴图源文件）以及 `Ctrl+Shift+V` 粘贴属性（保留目标片段时间位置、分组与贴图素材，仅同步效果与样式参数，并修剪后继返回过渡）；四条效果轨右键菜单同步提供“复制片段 / 粘贴片段 / 粘贴属性”。
- 屏幕 3D 创建默认样式（`src/core/ScreenMotion.h/.cpp`、`EditorTimelineController.cpp`）：
  - 转写 `ScreenMotionCreationStyle`，支持 `fromClip` / `isValid` / `makeClip` 与 `project.motion.defaultScreenMotion` JSON 编解码，新建屏幕 3D 片段时自动继承已保存的默认 3D 样式。
- 画布实时拖拽读数 HUD（`EditorCanvasInteractionController`、`EditorCanvasOverlay.qml`）：
  - 拖拽或缩放/旋转屏幕、摄像头、柔化/突出、贴图时在预览舞台上方或下方（按目标 Y 位置自动避让）浮出深色数值胶囊（含贴图 `90° · 已吸附` 等实时状态），同时在横纵吸附线相交处绘制交点圆点。
- 时间线悬停辅助线与时间码胶囊（`EditorTimelineView.qml`）：
  - 开启悬停预览时通过被动 `HoverHandler` 绘制贯穿全轨的虚线导引与钳位在视口内的 `m:ss.cc` 时间码胶囊。
- 验证：`editor_window_contracts` 新增 `clipClipboardEffectTransferDragHudAndScreenMotionDefaults`（15/15 全部通过）；全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流策略测试（6/6）全绿。

## 2026-11-28 U3-H（首次使用聚光灯引导、实时画面微型预览与样机旋转转盘）

- 首次使用引导（`src/app/FirstUseTourController.h/.cpp`、`src/app/qml/FirstUseTourOverlay.qml`、`EditorWindow.qml`）：
  - 转写 `FirstUseTour.swift` 与 `FirstUseTourHighlight.swift`：支持录制端（3 步）与编辑器（4 步）聚光灯引导、四方向非重叠卡片布局算法（`cardFrame`）、`onboarding.tour.<kind>.completed` 持久化、挂起/恢复、`Esc` 跳过以及项目菜单“重播编辑器引导”。
- 画面检查器视觉升级（`src/app/qml/EditorFramePreviewCard.qml`、`src/app/qml/EditorMockupTurntable.qml`、`EditorInspectorFramePage.qml`）：
  - `EditorFramePreviewCard`：画面页顶部 146 pt 实时微型预览卡，联动背景类型/壁纸缩略图、边距、圆角、描边、阴影、素材位置与窗口/浏览器/设备框体。
  - `EditorMockupTurntable`：9 款样机环形旋转转盘，支持水平拖动惯性定位、点击侧卡、左右圆钮与胶囊页码指示。
- 验证：`editor_window_contracts` 新增 `firstUseTourCardPlacementStateAndPersistence`（16/16 全部通过）；全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流策略测试（6/6）全绿。

## 2026-11-28 U3-I（工作室控制台组件与最近项目目录）

- 工作室控制台组件（`EditorZoomPhaseBar.qml`、`EditorMixerStrip.qml`、`EditorRotaryKnob.qml`）：
  - `EditorZoomPhaseBar`：在缩放检查器包络下方展示“进入 / 保持 / 退出”渐变阶段胶囊与分界细线。
  - `EditorMixerStrip`：在声音页以双列调音台呈现系统声音与麦克风通道，内置 14 段电平灯、142 pt 垂直推子、百分比读数、静音胶囊以及未录制通道的虚线占位条。
  - `EditorRotaryKnob`：270° 弧形旋钮（支持拖拽、Shift 精调、滚轮步进与点击数值键入），接入屏幕 3D 俯仰/偏航/平面旋转三联旋钮行。
- 最近与可恢复项目目录（`src/storage/ProjectOpening.h/.cpp`、`EditorWindowController`、`EditorWindow.qml`）：
  - 转写 `ProjectCatalogSnapshot` 扫描已保存项目与可恢复工作项目，接入编辑器项目菜单一键切换最近项目。
- 验证：`editor_window_contracts` 新增 `projectCatalogSnapshotAndRecentProjectsContract`（17/17 全部通过）；全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流策略测试（6/6）全绿。

## 2026-11-28 U3-J（托盘最近/可恢复项目目录与屏幕 3D 默认样式交互）

- 托盘目录集成（`AppShell.h/.cpp`、`TrayMenuWindow.qml`、`main.cpp`）：
  - `AppShell` 在打开托盘菜单时刷新 `ProjectCatalogSnapshot`，动态列出最近 4 个已保存项目与最多 2 个可恢复录制，点击后经 `openProjectPathRequested` + `closeForReplacement` 直接在编辑器打开。
- 屏幕 3D 默认样式控制（`EditorInspectorController.h/.cpp`、`EditorInspectorMotionPage.qml`）：
  - 空间姿态卡片新增“设为新建 3D 默认样式”与“恢复默认”按钮，写入 `project.motion.defaultScreenMotion` 与 `AppPreferences::rememberScreenMotionCreationStyle`。
- 验证：`editor_window_contracts` 17/17、全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流测试（6/6）全绿。

## 2026-11-28 U3-K（壁纸手风琴切片、样机还原样式与作用域提示）

- 壁纸手风琴切片（`src/app/qml/EditorWallpaperAccordion.qml`、`EditorInspectorFramePage.qml`）：
  - 转写 `EditorWallpaperAccordion.swift`，默认以水平伸缩切片（悬停权重 5 / 选中 3.4 / 其余 1 + 底部胶囊标题）呈现本机壁纸，点击“查看全部壁纸”展开完整网格。
- 样机“还原样式”（`EditorInspectorController`、`EditorInspectorFramePage.qml`）：
  - 新增 `resetScreenFrameDefaults()` 还原当前样机比例/顶栏/圆角默认值，同时保留用户填写的窗口标题与网址。
- 作用域提示与定位（`EditorInspectorController`、`EditorInspectorMotionPage.qml`、`EditorInspectorMediaPage.qml`）：
  - 缩放面板接入 `resolveZoomTransitions` 约束检测，在片尾或邻接剪裁过渡时显示“已按可用时间适配 · 实际进入 / 退出”。
  - 片段声音面板显示片段时间范围、“定位到此段”按钮与播放头位于片段外时的提示。
- 验证：`editor_window_contracts` 17/17、全部 23/23 非 WGC CTest 目标、基线校验（284 份）与工作流测试（6/6）全绿；源码对应表推进至 74 ported / 170 partial / 37 unported（剩余 37 项主要为 macOS 专属 AppKit/CoreAudio/ScreenCaptureKit 适配器）。

## 2026-11-28 U4（实验性：录制画面中隐藏桌面文件与任务栏）

- 干净桌面合成与遮挡矩形引擎（`src/platform/windows/DesktopSurfaceMask.h/.cpp`）：
  - 实现 6 种 Windows 壁纸摆放模式（center/tile/stretch/fit/fill/span）与纯色回退、窗口遮挡矩形差集（`subtractOcclusionRects`）与区域裁剪坐标映射（`computeVisibleDesktopMaskRects`）。
  - Windows 实时探测：`IDesktopWallpaper` + WIC 壁纸解码、主/副屏任务栏（`Shell_TrayWnd`/`Shell_SecondaryTrayWnd`）、只读 `SysListView32` 桌面图标格、以及跳过本进程/隐藏/Cloaked 窗口的 `DWMWA_EXTENDED_FRAME_BOUNDS` 遮挡窗口集合。
- GPU 帧纹理按矩形替换与录制中实时开关（`WindowsScreenRecorder`、`RecordingSessionController`、`RecorderModel`、`RecorderSavePopover.qml`、`RecorderRecordingBar.qml`）：
  - 在 `WindowsScreenRecorder::Run::receive()` 的帧拷贝后、编码前直接对可见图标与任务栏矩形执行 `CopySubresourceRegion`；支持录制前（保存配置弹层）与录制中（更多录制操作弹层）随时切换，录窗口时隐藏这两项，菜单项旁标明“实验性”胶囊。
- 测试与文档：
  - `recorder_control_contracts` 新增 `desktopSurfaceMaskRendersAllWallpaperModesAndComputesOccludedMaskRects` 覆盖 6 种壁纸模式、遮挡切分、区域裁剪映射与偏好持久化；`capture_sink_contracts` 新增 `hidingTaskbarReplacesTaskbarPixelsWithCleanWallpaper` 供交互桌面真机录制 1 秒核对首帧任务栏像素。
  - 更新 `README.md` 差异说明（列明 4 项限制）、`docs/待办.md` 与 `docs/source-map.json`（`CaptureSurfaceFilter.swift` -> `partial`，推进至 74 ported / 171 partial / 36 unported）。

## 2026-11-28 U4-B（工作室交互打磨与源码对应表诚实校准）

- 非线性滑块刻度（`EditorBarSlider.qml`）：
  - 转写 `EditorSliderScale.swift`，对非负区间的倍率（`knee = 1`）、时长秒数（`knee = 0.5`）和点数（`knee = max(span/8, 1)`）采用对数行程与反算，并在轨道内绘制间距 ≥ 38 px 的辅助刻度线。
- 预览舞台实时调参取景框 HUD（`EditorWindow.qml`、`EditorBarSlider.qml`、`EditorRotaryKnob.qml`）：
  - 转写 `EditorInspectorMotion.swift` 的 `EditorConsoleHUD` / `EditorConsoleHUDOverlay`：拖拽检查器滑块或旋转旋钮时，预览画面四角浮出取景框角标与左下角实时参数读数胶囊。
- 片段声音微型胶片映射条（`EditorInspectorMediaPage.qml`）：
  - 转写 `EditorInspectorArtwork.swift` 的 `EditorSegmentMap`：在片段声音卡片顶部用按输出时长比例排布的胶囊条直观标示当前编辑段。
- 源码对应表校准（`docs/source-map.json`）：
  - 逐一核对剩余未标记文件，将已完整转写至 `src/core` / `src/app` 的 `TimelineTrackOrdering.swift`、`EditorSliderScale.swift`、`EditorMagnetIcon.swift`、`ProjectPackageDisposal.swift` 标为 `ported`，将已有 Windows / Qt 等价实现的底层适配与编辑器辅助文件诚实标为 `partial`，保留真正未移植或 macOS 专属条目为 `unported` 并写明原因。推进至 **78 ported / 193 partial / 10 unported**。
- 验证：全量构建通过；全部 **25/25 CTest** 目标全绿（含交互桌面真机执行的 `native_capture_contracts` 与 `capture_sink_contracts`（含 U4 隐藏任务栏 1 秒首帧壁纸像素核对）、`recorder_shell_smoke` 零 QML 警告、`recorder_control_contracts` 37/37、`editor_window_contracts` 17/17）、基线校验（284/284 blobs）与工作流策略测试（6/6）全部通过。






