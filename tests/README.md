# 测试与验收

测试必须验证转写后的业务语义，不用空测试或占位断言代表功能完成。

本轮新增 `EditorTests.cpp` 与 CTest 目标 `editor_command_contracts`，覆盖可逆批量命令/失败原子性、过期域拒绝、完整内存字段比较、单一文档、预览/提交分离、连续输入策略、外部操作收尾、运镜目标隔离、相邻缩放及创建默认值同次撤销、裁剪选择恢复、导出设置不占编辑撤销栈、贴图继承偏好及叠加内容放置/删除。时间线规则测试覆盖大文档视口筛选、波形媒体时钟、原始传输条布局、输入合并与松手同步刷新。

核心新增裁剪扩展/收缩、删除、重排、恢复首/尾/中间缺口、合并限制、五条效果轨变换、持久化过渡修复及运镜增删改。原生新增指针提供器异常收尾/重启；启动异常断言在无交互桌面的 CI 也执行，刷新失败与钩子测试明确跳过。正式时间线视图与全部手势尚未完成，详见 `docs/editor-port-notes.md`。

- `CoreTests.cpp`：源/输出时间映射、重排、变速、帧 PTS、辅助时钟；schema 23–27、UUID 字典原始编码、各轨道对象、录制标记与校验；拆分和变速后的动画时长；剪切光标过渡、点击精度、自动跟随及有界缓存；缩放与 3D 支点、摄像淡入淡出、贴图交接、焦点效果、装饰颜色和开场参数；预览/4K 几何比例。
- `NativeTests.cpp`：受控自建窗口的 WGC 采集、目标尺寸变化、H.264 编码、真实 PTS、解码取帧、向后寻帧与循环读取。不会自动录制整个桌面。
- `StorageTests.cpp`：滚动快照、未来 schema 禁止回退、迁移原字节备份、JSONL 原格式和取消、包内素材解析/回滚、乱序修订、会话失效、移动屏障与暂存超时清理。只操作测试临时目录。
- `RenderTests.cpp`：D3D11 线性空间混合、透明度、裁剪/镜像/透视、线性覆盖和 GPU 卷积。此项验证渲染基础，不等于已覆盖完整画面效果。
- 指针补充：确定性缓冲测试覆盖 240 Hz 限流、不限流点击、暂停/恢复、形状变化、动态窗口坐标、乱序稳定排序；原生测试启动/停止自建窗口的监听线程，不注入鼠标或键盘输入。自动运镜覆盖连续区间、活动保持、仅修复匹配的旧轨道、源时长裁切与取消。
- `workflow-policy.test.mjs`：README-only 豁免、混合代码变更、许可/工作流变更和无效输入。

CI 环境没有可交互桌面时明确跳过 WGC 窗口测试，仍构建原生后端并执行编码/解码断言。FFprobe 校验已拆为独立测试；缺少 ffprobe 时只跳过该项，编码/解码不会因此被标成跳过。正式验收必须在 Windows 本机执行 WGC 和 FFprobe，不把 CI 跳过视为验证通过。GPU 基础测试使用 D3D11；无硬件设备时回退 WARP 软件设备，不跳过断言。

Qt 视图完成后还需加入真实状态/事件交互测试、同尺寸参考图比对、预览/导出对照、长录制、多设备、完整录制恢复及保存/移动的应用集成测试。这些尚未完成，不计为已覆盖。

本地：加载 Qt/MSVC 环境，构建，再运行 `ctest --test-dir build --output-on-failure --no-tests=error`。工作流策略使用 `node --test tests/workflow-policy.test.mjs`。

CTest 将 Qt Test 详细结果写入构建目录的 `core-results.txt/xml`、`editor-results.txt/xml`、`storage-results.txt/xml`、`render-results.txt/xml` 和 `native-results.txt/xml`，工作流上传全部结果及 CTest 日志。当前原始 Swift 源码没有自动测试目标，本机测试基于逐项转写的源码契约；尚未用原版 Mac 运行结果做完整跨平台画面对照。

2026-10-12 新增 CTest 目标 `editor_media_session_contracts`（`MediaSessionTests.cpp`，结果写入 `media-session-results.txt/xml`），覆盖 EditorMediaSession 的请求相等规则、准备代次与去重、过期结果丢弃、失败重试、取消、重新准备时保留上次就绪媒体和摄像头时钟快速更新。`NativeTests.cpp` 新增真实 WAV / AAC edit list / H.264 edit list 的波形与取帧验证；后两项需要 ffmpeg 生成素材，缺少 ffmpeg 时明确跳过（本机验收必须执行）。
2026-10-18 新增 CTest 目标 `media_preparation_contracts`（`MediaPreparationTests.cpp`，结果写入 `media-preparation-results.txt/xml`），用 ffmpeg 生成的真实主录屏/竖屏摄像头/麦克风样片验证剪辑预览素材准备：原文错误文案与检查顺序、取消、素材清单、媒体计划、摄像头黑边裁剪，以及 EditorMediaSession 接入真实准备函数；摄像头裁剪缓存的并发共享、nil 缓存、文件版本与 8 项淘汰用假分析器验证。

2026-10-18 新增 CTest 目标 `editor_thumbnail_contracts`（`ThumbnailTests.cpp`，结果写入 `thumbnail-results.txt/xml`），用脚本化解码器验证缩略图许可排队与取消、缓存/空闲解码器复用/并发上限、源代次与失效、超时与调用方取消、会话输出时间到文件时间的映射与过期结果丢弃、胶片条按文件时间保留与重新映射，以及胶片条取样与保留规则。`media_preparation_contracts` 新增真实 H.264 取缩略图（显示区域裁剪、只缩小、胶片条尺寸）。

2026-10-18 新增 CTest 目标 `editor_playback_contracts`（`PlaybackControllerTests.cpp`，脚本化传输层：安装/保留上一代、同代摄像头替换、同一主机时刻起播、过期 seek、拖动单在途、悬停预览、空格延迟意图、渲染节拍与摄像头漂移修复、同步试听）与 `editor_audio_contracts`（`AudioTests.cpp`，合成音源：插入/空隙/连续拼接、2×/0.5×/1.5× 保调变速、分段音量边界与钳制）。`MediaSessionTests` 新增剪辑片段表校验与混音规则；`media_preparation_contracts` 新增音频源采样级定位（WAV 与 AAC 编辑列表）和真实播放引擎（时钟推进、画面跟上时钟、定位落帧、播到结尾回开头，测试时音量为 0）。
