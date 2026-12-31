# DogSC-Windows 文件导入、保存与文件锁深度审计与修复报告

- **目标仓库**：`outputs/DogSC-Windows`
- **审计范围**：`src/` 下所有文件导入、项目保存/重命名/移动/删除、媒体录制/导出写入、缓存落盘、Windows 文件句柄与路径边界处理
- **文档用途**：完整记录 9 轮排查过程、31 项去重后的独立根因、实际落地的代码修复清单与未展开的架构级遗留项，供 Antigravity 结合 `git diff` 与编译测试逐项审计
- **完成状态**：已完成 31 项中的 **27 项完整修复 + 3 项部分修复 + 1 项延期架构项**，共修改 **37 个源码/QML 文件**（未修改 `resources/dogsc.ico`，未在本地执行编译或 `git commit`，待 Antigravity 统一做 `git diff` 审计与编译验证）

---

## 一、排查过程记录（9 轮系统化审计）

为避免遗漏跨模块、跨线程及 Windows 特有的文件锁问题，排查分 9 轮按不同维度递进推进，累计发现 **51 条原始记录**，按同一根因、同一调用链和同类写盘模式合并去重后收敛为 **31 项独立问题**。

| 轮次 | 核心排查维度 | 关键发现方向 | 新增原始项 |
| --- | --- | --- | --- |
| 第 1 轮 | 核心工程存取与媒体交换主链路 | `ProjectStore` 移动/发布/无包锁、`copyMediaFile` 自覆盖删源、`deleteProject` 未拦导出、固定 `.tmp` 覆写 | 9 |
| 第 2 轮 | 辅助文件落盘、字幕、预设、桥接与单实例 | `AgentMediaDownloader`/AI 对话/SRT/预设非原子写、主线程同步导入与大小写去重、SRT 编码、`SingleInstanceGuard` 竞态 | 8 |
| 第 3 轮 | 崩溃恢复、Media Foundation 录制/导出句柄与诊断日志 | `FragmentedMp4Repair` OOM 与就地截断、`ProjectOpening` 漏修麦克风与未回写清单、录制/导出 `Finalize` 句柄泄漏 | 7 |
| 第 4 轮 | 后台线程生命周期、子进程与缓存锁 | `TimelinePreviewMedia` detached 缓存线程锁句柄、`whisper-cli.exe` 超时未等退出、`replaceCameraFromFile` 大小写误删、`TimelineWaveform` `ReadWrite` 刷 mtime | 5 |
| 第 5 轮 | 音频录制、录完转存与贴图/壁纸导入 | `AudioRecorder` 无 `Truncate` 写 WAV、麦克风录制器超时锁 `.m4a`、录完即跨卷移动、贴图失败未回滚 | 4 |
| 第 6 轮 | WebView2 磁盘缓存、音效合成、分片 MP4 刷盘与桥接快照 | WebView2 固定 `.tmp` 覆写、`SoundSynth` 未检写错误、`FragmentedMp4Sink` 未显式 `flush`/`close`、`agent-snapshot.png` 非原子覆写 | 4 |
| 第 7 轮 | 项目重命名、Windows 保留文件名、WebView2 进程锁、`MAX_PATH` 与 QML 对话框 | `renameProject` 静默吞错与空基名、`sanitizedFilename` 漏保留名/交替尾随点号、WebView2 全局 `%TEMP%` 锁、导出临时名超长、QML 硬拼 `file:///` 与多文件拖放截断 | 5 |
| 第 8 轮 | 重命名后缀联动、`stageWithTimeout` 超时线程、`pointer.jsonl` 容错与标题 PNG | `renameProject` `.dogsc` + `moveSession` `.dogscproject` 双后缀绕过防冲突误删已有工程、`stageWithTimeout` 游离写线程、`readPointers` CRLF/残缺行崩包、`TitleArtworkRenderer` 非原子写 PNG | 4 |
| 第 9 轮 | 工程目录扫描、目录偏好校验、重定位大小写与录制回滚 | `ProjectCatalogSnapshot` 漏 `project.previous.json`、`AppPreferences` 空路径落 CWD 与不验可写性、`relocatedRelativePath` 区分大小写、`refreshRecentRecordings` 主线程同步全读、录制回滚忽略 `removeRecursively()` 返回值 | 5 |

---

## 二、31 项问题根因、修复状态与 Git 审计要点

状态图例：
- `[x]` **已完整修复**：已在对应源码中落地完整修改，可直接对照 `git diff` 审计。
- `[~]` **部分修复**：已修复数据安全/边界核心缺陷，高侵入性的异步或 COM 生命周期重构留作后续独立 PR。
- `[ ]` **延期架构项**：需要较大范围线程/缓存生命周期重构，本轮未修改源码，避免引入隐蔽回归。

### P0：直接丢数据、误删已有文件或破坏原工程（9 项）

- [x] **P0-1. 项目重命名双后缀误删同名工程 + 句柄占用静默吞错 + 空基名**
  - **涉及文件**：`src/app/EditorWindowController.cpp`、`src/editor/ProjectEditorController.cpp`、`src/storage/ProjectStore.cpp`
  - **根因**：`renameProject` 拼 `.dogsc` 后传给 `moveSession` 再强制拼 `.dogscproject` 变为 `新名.dogsc.dogscproject`，绕过冲突检查并将同名已有工程移入回收站；重命名前未释放播放/媒体句柄；`moveProject` 未上报 `result.error`；全点号标题经 `sanitizedPackageBaseName` 裁剪后为空串且无长度上限。
  - **实际修复**：`renameProject()` 统一使用 `.dogscproject`、拦截导出/媒体交换中状态、空基名回退为 `未命名录制`、移动前先释放 `m_playbackController` / `m_mediaSession` 并绑定错误回调；`ProjectEditorController::moveProject()` 在 `result.error` 非空时调用 `setErrorMessage(...)`；`ProjectStore::sanitizedPackageBaseName()` 限制最长 80 字符并循环剥离尾随 `.`/空格及保留名校验。

- [x] **P0-2. `moveSession` 及录完转存入口未释放句柄、跨卷必败且先删目标**
  - **涉及文件**：`src/storage/ProjectStore.cpp`
  - **根因**：`moveSession()` 直接调用 `QDir().rename()`，跨盘符必败，遇句柄或杀软占用无重试，且在移动成功前就先把目标目录移入回收站。
  - **实际修复**：重写 `moveSession()`：先调用 `waitForPendingStaging()` 等待活跃暂存完成；尝试带退避重试的同卷重命名；跨卷时回退到目标同父目录的临时 staging 目录递归拷贝（拷贝前通过 `QStorageInfo` 校验可用空间），仅在 staging 完整就绪后再安全替换/移走旧目标，绝不先删目标。

- [x] **P0-3. `copyMediaFile` 先删目标再复制，自覆盖直接删源**
  - **涉及文件**：`src/storage/ProjectMediaExchange.cpp`、`src/storage/ProjectStore.cpp`
  - **根因**：拷贝前直接删除 `destPath`，源与目标指向同一文件（含 Windows 大小写差异）时直接删源；缺少同包自导入拦截、可用空间校验与原子替换。
  - **实际修复**：在 `ProjectMediaExchange.cpp` 新增 `copyFileAtomically()`（大小写不敏感自覆盖拦截 + `QStorageInfo` 空间校验 + 同目录唯一临时文件拷贝 + `ProjectStore::replaceFileAtomically()`），接入 `copyMediaFile()` 与 `importMediaAssetIntoPackage()`；`importRecordingProjectIntoPackage()` 增加同包自导入拦截；`ProjectStore::importAsset()` 同步改为校验源文件/磁盘空间后经临时文件原子替换。

- [x] **P0-4. 缺少工程包级互斥锁与单实例守卫漏洞**
  - **涉及文件**：`src/storage/ProjectStore.h`、`src/storage/ProjectStore.cpp`、`src/editor/ProjectEditorController.h`、`src/editor/ProjectEditorController.cpp`、`src/app/EditorWindowController.cpp`、`src/app/SingleInstanceGuard.cpp`
  - **根因**：`.dogscproject` 打开与保存未持有 `QLockFile`，并发写盘静默互覆；`SingleInstanceGuard` 在前实例退出窗口存在 `ERROR_ALREADY_EXISTS` 但 `notifyExistingInstance` 失败的竞态。
  - **实际修复**：新增 `ProjectStore::acquirePackageLock()`（`<package>/.dogsc.lock`，`staleLockTime = 0`）；`ProjectEditorController` 持有 `m_packageLock`，在 `publish()` 时获取，在 `moveProject()` / `closeProject()` / `deleteProject()`（经 `releasePackageLock()`）前释放并在 `relocateContext()` 或移动失败时重新获取；`SingleInstanceGuard` 增加 3 次短重试窗口。*(注：若存在独立 CLI 入口直接写包，Antigravity 可在审计时核对其是否复用 `ProjectStore::acquirePackageLock()`。)*

- [x] **P0-5. `FragmentedMp4Repair` 整文件 `readAll()` OOM 且无备份就地截断**
  - **涉及文件**：`src/storage/FragmentedMp4Repair.cpp`
  - **根因**：整文件 `readAll()` 读入内存（大文件易 OOM），并无备份原地截断写回且未校验 `flush()`。
  - **实际修复**：改为流式顶层 MP4 box 扫描（仅读取 `moov` 与小尺寸 `moof`，绝不将 `mdat` 整块读入内存），校验目标卷剩余空间后按 1 MiB 分块写入同目录临时文件、修补 duration 并显式 `flush()`，最后通过 `ProjectStore::replaceFileAtomically()` 原子替换原文件。

- [x] **P0-6. `AudioRecorder` 写 WAV 未带 `Truncate` 且不检 `flush()`**
  - **涉及文件**：`src/platform/windows/AudioRecorder.cpp`
  - **根因**：以 `QIODevice::ReadWrite` 打开未带 `Truncate`，覆盖既有文件会残留尾部旧字节；回写头未校验 `seek()` / `flush()` / `error()`。
  - **实际修复**：打开标志改为 `QIODevice::ReadWrite | QIODevice::Truncate`，回写 WAV 头后检查 `seek()`、`flush()` 与设备错误状态。

- [x] **P0-7. `deleteProject` 未拦截正在导出或媒体交换中的工程**
  - **涉及文件**：`src/app/EditorWindowController.cpp`
  - **根因**：删除前未检查导出中与媒体交换中状态，易与后台读写句柄冲突。
  - **实际修复**：`deleteProject()` 入口拦截导出中与媒体交换中状态并提示用户，删除前等待活跃暂存完成并调用 `m_controller->releasePackageLock()` 释放包锁。

- [x] **P0-8. `replaceCameraFromFile` 大小写敏感判同误删已拷目录**
  - **涉及文件**：`src/app/EditorWindowController.cpp`
  - **根因**：`packagePath` 比较区分大小写，Windows 路径大小写差异可能触发误删；旧 `camera-replacement-*` 目录永不清理。
  - **实际修复**：`packagePath` 比对改用 `Qt::CaseInsensitive`，并在替换成功后清理已被取代的旧 `media/camera-replacement-*` 目录。

- [x] **P0-9. 崩溃工程漏检 `project.previous.json` + 光标文件遇 CRLF/残缺尾行整包打不开**
  - **涉及文件**：`src/storage/ProjectOpening.cpp`、`src/storage/ProjectStore.cpp`
  - **根因**：`ProjectCatalogSnapshot::load` 仅认 `project.json` 漏掉 `project.previous.json`，且 `seenRecoverable` 大小写敏感去重；`readPointers()` 未 `trimmed()` 处理 `\r\n` 空行且遇崩溃截断尾行直接抛异常。
  - **实际修复**：`ProjectCatalogSnapshot::load` 同时识别含 `project.previous.json` 的包并在 Windows 下大小写不敏感去重；`readPointers()` 逐行 `trimmed()` 跳过空行，并对 EOF 处崩溃截断的残缺尾行容错跳过。

---

### P1：Windows 文件锁、句柄泄漏与非原子写入损坏（12 项）

- [x] **P1-10. `publish()` / `ExportFileTransaction::promote()` 单次替换无共享冲突重试**
  - **涉及文件**：`src/storage/ProjectStore.h`、`src/storage/ProjectStore.cpp`、`src/editor/EditorExport.cpp`
  - **根因**：杀软/索引服务短暂占用触发 `ERROR_SHARING_VIOLATION (32)` / `ERROR_ACCESS_DENIED (5)` / `ERROR_LOCK_VIOLATION (33)` 时单次调用即失败。
  - **实际修复**：抽出 `ProjectStore::replaceFileAtomically()`（Windows `MoveFileExW` 8 次指数退避重试）接入 `publish()`；`atomicWrite()` 增加 5 次重试并设 `setDirectWriteFallback(false)`；`ExportFileTransaction::promote()` 同步加入共享冲突重试循环。

- [x] **P1-11. `stageWithTimeout` 超时遗留 detached 写盘线程持续锁目录**
  - **涉及文件**：`src/storage/ProjectStore.h`、`src/storage/ProjectStore.cpp`
  - **根因**：超时抛错后 detached 写盘线程继续锁住工程目录，阻塞后续移动或删除。
  - **实际修复**：引入活跃暂存计数器与条件变量及 `ProjectStore::waitForPendingStaging()`，在 `moveSession()` / `deleteProject()` 等目录操作前等待在途暂存任务退出。

- [~] **P1-12. 屏录/摄像头/麦克风录制器 `Finalize`/`finish` 超时 detached 锁句柄**
  - **涉及文件**：`src/platform/windows/WindowsMicrophoneRecorder.cpp`（已修）；`src/platform/windows/CaptureMediaSink.cpp`、`src/platform/windows/WindowsCameraRecorder.cpp`（待后续架构重构）
  - **根因**：`Finalize()` / `finish()` 超时后 detached 线程继续持有 `IMFSinkWriter` 或 `.m4a` 句柄；麦克风 `start()` 失败残留空/损坏 `.m4a`。
  - **实际修复与遗留说明**：已在 `WindowsMicrophoneRecorder.cpp` 中修复 `start()` 失败路径释放 `writer` 并带重试删除残余 `.m4a`，同时在 `stop()` lambda 中显式 `w.reset()`；`CaptureMediaSink` 与 `WindowsCameraRecorder` 的 `Finalize()` 超时脱离线程涉及 COM/Media Foundation 管线生命周期改造，为避免引入死锁风险，本轮未做侵入式修改，建议 Antigravity 单独评估排期。

- [x] **P1-13. 导出与分片 MP4 写入器异常/收尾未释放句柄或未刷盘**
  - **涉及文件**：`src/platform/windows/ExportMediaWriter.cpp`、`src/platform/windows/FragmentedMp4Sink.cpp`
  - **根因**：`ExportMediaWriter::finish()` 中 `Finalize()` 抛异常会跳过 `d->releaseVideoHardware()`；`FragmentedMp4Sink::drainIoThread()` 未显式 `flush()` / `close()`。
  - **实际修复**：`ExportMediaWriter::finish()` 加入 RAII `ReleaseGuard` 确保异常路径也释放视频硬件句柄；`FragmentedMp4Sink::drainIoThread()` 在收尾显式 `m_file.flush()`（检查错误）并 `m_file.close()`。

- [ ] **P1-14. `TimelinePreviewMedia` detached 缓存线程不可取消**
  - **涉及文件**：`src/platform/windows/TimelinePreviewMedia.cpp`（本轮未修改）
  - **根因**：`CameraLetterboxCache` / `MicrophoneLoudnessCache` 使用不可取消的 detached 线程持有 `VideoReader` / `IMFSourceReader`。
  - **延期原因**：将其改造为可取消线程池并在工程关闭/重命名/删除前统一 join 需要跨控制器协调缓存注册表与退出时序，本轮保持原样并记录为独立架构任务，便于 `git diff` 保持聚焦可控。

- [x] **P1-15. `WindowsSpeechTranscriber` 超时 `kill()` 未 `waitForFinished()`**
  - **涉及文件**：`src/app/WindowsSpeechTranscriber.cpp`
  - **根因**：超时 `proc.kill()` 后直接析构 `QTemporaryDir`，子进程尚未退出导致临时目录清理失败。
  - **实际修复**：在 `proc.kill()` 后增加 `proc.waitForFinished(3000)`。

- [x] **P1-16. WebView2 `UserDataFolder` 全局共享 `%TEMP%\DogSC_WebView2_Cache`**
  - **涉及文件**：`src/render/WebView2HtmlRenderer.cpp`
  - **根因**：多实例或残留 `msedgewebview2.exe` 争抢同一全局 `%TEMP%` 目录锁死，且不校验 `mkpath()`。
  - **实际修复**：隔离至 `AppLocalDataLocation/WebView2Cache/pid-<GetCurrentProcessId()>` 并校验 `mkpath()` 返回值。

- [x] **P1-17. 5 处固定临时名 + 非原子 `remove`+`rename` 覆写**
  - **涉及文件**：`src/render/WebView2HtmlRenderer.cpp`、`src/core/IsoMediaTracks.cpp`、`src/export/PreparedVideoCache.cpp`、`src/app/EditorExportController.cpp`、`src/app/AppSettingsController.cpp`
  - **根因**：固定 `.tmp`/`.faststart`/`.cache.tmp` 先删目标再改名，失败即丢原文件。
  - **实际修复**：WebView2 PNG/meta 缓存与 `PreparedVideoCache` 的 `storeSpanFrames` / `storeMotionFrame` 改用 `QSaveFile(setDirectWriteFallback(false))`；`IsoMediaTracks`、`PreparedVideoCache::store`、`EditorExportController`（复用 `ExportFileTransaction`）、`AppSettingsController` 改用 UUID 唯一临时文件 + 原子替换重试。

- [x] **P1-18. 5 处 JSON/文本/桥接文件非原子覆写且漏错误检查**
  - **涉及文件**：`src/app/AgentMediaDownloader.cpp`、`src/app/EditorAiAssistantController.cpp`、`src/app/EditorTimelineController.cpp`、`src/app/EditorAgentBridge.cpp`
  - **根因**：直接 `WriteOnly | Truncate` 覆写且不检写错误；`removeDiscoveryFile()` 存在 TOCTOU；`agent-snapshot.png` 漏 `m_packagePath.isEmpty()` 校验。
  - **实际修复**：全部改为 `QSaveFile(setDirectWriteFallback(false))` 或临时文件原子替换并检查错误；`removeDiscoveryFile()` 校验 PID 后安全删除；`agent-snapshot.png` 补齐 `m_packagePath` 非空校验并改用 `QSaveFile`。

- [x] **P1-19. 3 处预设/音频/PNG 媒体非原子落盘**
  - **涉及文件**：`src/app/EditorStylePresetStore.cpp`、`src/core/SoundSynth.cpp`、`src/core/TitleArtworkRenderer.cpp`
  - **根因**：预设背景拷贝、WAV 合成、标题 PNG 写入均非原子且缺错误/尺寸校验。
  - **实际修复**：全部改为 `QSaveFile(setDirectWriteFallback(false))` 或临时文件 + `ProjectStore::replaceFileAtomically()`；`ScenePresetBackgroundAsset::retain()` 增加非空尺寸校验与原子拷贝。

- [x] **P1-20. 2 处 `QSaveFile` 缺 `setDirectWriteFallback(false)` 及附加句柄/刷盘问题**
  - **涉及文件**：`src/recording/RecordingDiagnostics.cpp`、`src/editor/TimelineWaveform.cpp`
  - **根因**：`directWriteFallback` 默认开启在 Windows 冲突时会退化为直接截断覆写；诊断 JSONL 追加未 `flush()`；波形缓存命中时以 `ReadWrite` 重开只为刷 mtime。
  - **实际修复**：两处 `QSaveFile` 均设 `setDirectWriteFallback(false)`；`RecordingDiagnostics` 增加 commit 重试与 JSONL `flush()`；`TimelineWaveform` 移除缓存命中时的 `ReadWrite` 重开。

- [x] **P1-21. `saveNow()` 未传错误回调，保存失败对用户静默**
  - **涉及文件**：`src/app/EditorWindowController.cpp`
  - **根因**：调用 `m_controller->save()` 未传回调，写盘失败静默无提示。
  - **实际修复**：为 `saveNow()` 绑定错误回调并在失败时上报 UI。

---

### P2：路径/编码边界、恢复漏项与主线程阻塞（10 项）

- [x] **P2-22. `ProjectOpening` 恢复与重定位覆盖不全**
  - **涉及文件**：`src/storage/ProjectOpening.cpp`
  - **根因**：崩溃修复漏 `microphone` 且不更新 `recovery/manifest.json`；重定位与缺失告警漏掉时间线资产与录制源引用。
  - **实际修复**：`repairInterruptedFragmentedMp4()` 纳入 `microphone` 并通过 `QSaveFile(setDirectWriteFallback(false))` 回写 `state: "recovered"` 到 `recovery/manifest.json`；重定位与缺失告警扩展至 `timeline.mediaAssets`、`videoClips`、`audioClips` 与 `recordingSources`。

- [x] **P2-23. Windows 文件名合法性与 `MAX_PATH` 边界缺陷**
  - **涉及文件**：`src/storage/ProjectMediaExchange.cpp`、`src/editor/EditorExport.cpp`
  - **根因**：`sanitizedFilename` 未拦 `< 0x20` 控制字符、交替尾随点号/空格、保留设备名与超长名；`ExportFileTransaction::makeTemporaryPath` 重复拼完整基名 + 36 位 UUID 易逼近 `MAX_PATH`。
  - **实际修复**：`sanitizedFilename()` 过滤控制字符、截断至 80 字符、循环剥离所有尾随 `.`/空格并转义 `CON/PRN/AUX/NUL/COM1-9/LPT1-9`；`makeTemporaryPath()` 缩短为 `.dogsc-<12hex>.tmp.<ext>`。

- [x] **P2-24. `AppPreferences` 目录设置未校验空路径、只读目录与同名文件占位**
  - **涉及文件**：`src/editor/AppPreferences.cpp`
  - **根因**：空串落入 CWD，`mkpath()` 对已存在只读目录返回 `true`，getter 未验 `isDir()`。
  - **实际修复**：新增 `ensureWritableDirectory()`（拒绝空串/非目录，写入并删除探测文件验证真实写权限），并在 getter 中增加 `isDir()` 校验。

- [x] **P2-25. `EditorAgentBridge` `media_import` 缺少多项前置校验与回滚**
  - **涉及文件**：`src/app/EditorAgentBridge.cpp`
  - **根因**：未校验 `m_packagePath` 非空与 `fi.isFile()`，未清理文件名，非原子拷贝。
  - **实际修复**：补齐前置参数与文件类型校验、文件名清理与原子拷贝落地。

- [~] **P2-26. `EditorWindowController` 媒体导入生命周期、回滚与主线程拷贝缺陷**
  - **涉及文件**：`src/app/EditorWindowController.cpp`
  - **实际修复与遗留说明**：已修复 `addStickerFromFile()` 在 `commitSticker()` 抛异常时调用 `ProjectStore::discardImportedAsset()` 回滚，以及 `replaceCameraFromFile()` 的大小写校验与旧目录清理；`importVideoFile` / `replaceCameraFromFile` 的取消令牌与 `importBackgroundAssetFile` 异步线程化涉及 UI 状态机改造，留作后续迭代。

- [~] **P2-27. `EditorLibraryController` 主线程同步 I/O 与大小写敏感判同**
  - **涉及文件**：`src/app/EditorLibraryController.cpp`
  - **实际修复与遗留说明**：已修复规范路径大小写不敏感去重/自排除、`project.previous.json` 兼容回退，以及 `refreshRecentRecordings()` 的 4 MiB JSON 读取上限；将主线程同步槽函数迁移至后台线程留作后续异步化重构。

- [x] **P2-28. `ProjectStore::relocatedRelativePath` 区分大小写匹配文件名**
  - **涉及文件**：`src/storage/ProjectStore.cpp`
  - **实际修复**：Windows 下改用大小写不敏感比较文件名。

- [x] **P2-29. `importSrtFile()` 无上限 `readAll()` 且仅支持 UTF-8**
  - **涉及文件**：`src/app/EditorTimelineController.cpp`
  - **实际修复**：增加 16 MiB 读取上限，并支持 BOM 自动检测（UTF-8 / UTF-16 LE / UTF-16 BE）及非有效 UTF-8 时回退本地编码解码。

- [x] **P2-30. 录音取消与录制回滚/丢弃删除无重试或忽略返回值**
  - **涉及文件**：`src/app/EditorTimelineController.cpp`、`src/platform/windows/RecordingSessionController.cpp`
  - **实际修复**：`cancelVoiceoverRecording()` 增加删除重试循环；`RecordingSessionController` 的 `discardSession()` 对 `removeRecursively()` 增加重试循环，`discard()` 对 `moveToTrash()` 增加重试并在回收站不可用时回退至 `removeRecursively()`。

- [x] **P2-31. QML 硬拼 `"file:///" + path` 与 `handleDroppedUrls` 拖放缺口**
  - **涉及文件**：`src/app/AppSettingsController.h`、`src/app/qml/EditorLibraryPanel.qml`、`src/app/qml/EditorWindow.qml`、`src/app/qml/RecorderWindow.qml`、`src/app/qml/SettingsGeneralPage.qml`、`src/app/EditorWindowController.cpp`
  - **实际修复**：在 `AppSettingsController` 新增 `projectsFolderUrl` 与 `exportFolderUrl`（底层调用 `QUrl::fromLocalFile(...)`）并替换 4 个 QML 文件中全部 6 处 `"file:///" + ...` 拼接；`handleDroppedUrls()` 增加 `.dogscproject` / `project.previous.json` 识别，并改为循环处理多张拖放贴图而非处理第一张即 `return`。

---

## 三、实际修改文件清单（共 37 个文件）

### 1. 存储与恢复核心（`src/storage/`）
1. `src/storage/ProjectStore.h`
2. `src/storage/ProjectStore.cpp`
3. `src/storage/ProjectMediaExchange.cpp`
4. `src/storage/ProjectOpening.cpp`
5. `src/storage/FragmentedMp4Repair.cpp`

### 2. 编辑器与导出控制（`src/editor/`、`src/export/`、`src/recording/`）
6. `src/editor/EditorExport.cpp`
7. `src/editor/ProjectEditorController.h`
8. `src/editor/ProjectEditorController.cpp`
9. `src/editor/AppPreferences.cpp`
10. `src/editor/TimelineWaveform.cpp`
11. `src/export/PreparedVideoCache.cpp`
12. `src/recording/RecordingDiagnostics.cpp`

### 3. Windows 平台录制/导出与渲染核心（`src/platform/windows/`、`src/render/`、`src/core/`）
13. `src/platform/windows/AudioRecorder.cpp`
14. `src/platform/windows/ExportMediaWriter.cpp`
15. `src/platform/windows/FragmentedMp4Sink.cpp`
16. `src/platform/windows/WindowsMicrophoneRecorder.cpp`
17. `src/platform/windows/RecordingSessionController.cpp`
18. `src/render/WebView2HtmlRenderer.cpp`
19. `src/core/IsoMediaTracks.cpp`
20. `src/core/TitleArtworkRenderer.cpp`
21. `src/core/SoundSynth.cpp`

### 4. 应用层控制器与 QML（`src/app/`、`src/app/qml/`）
22. `src/app/EditorWindowController.cpp`
23. `src/app/SingleInstanceGuard.cpp`
24. `src/app/WindowsSpeechTranscriber.cpp`
25. `src/app/EditorExportController.cpp`
26. `src/app/AppSettingsController.h`
27. `src/app/AppSettingsController.cpp`
28. `src/app/AgentMediaDownloader.cpp`
29. `src/app/EditorAiAssistantController.cpp`
30. `src/app/EditorTimelineController.cpp`
31. `src/app/EditorAgentBridge.cpp`
32. `src/app/EditorStylePresetStore.cpp`
33. `src/app/EditorLibraryController.cpp`
34. `src/app/qml/EditorLibraryPanel.qml`
35. `src/app/qml/EditorWindow.qml`
36. `src/app/qml/RecorderWindow.qml`
37. `src/app/qml/SettingsGeneralPage.qml`

---

## 四、给 Antigravity 的 `git diff` 审计与验证建议

1. **编译与头文件检查**：重点确认新增 Windows API（如 `MoveFileExW`、`GetCurrentProcessId`）与 Qt 头文件（`QStorageInfo`、`QLockFile`、`QSaveFile`、`QUrl`、`QThread`）在 MSVC/CMake 目标下全部通过编译，无缺省 `#include` 或符号冲突。
2. **锁释放顺序核验（P0-4 / P0-1 / P0-2 / P0-7）**：重点审查 `ProjectEditorController::m_packageLock` 在 `moveProject()`、`closeProject()`、`deleteProject()` 中的释放与重获顺序，确保 `.dogsc.lock` 不会在移动或移入回收站时自锁目录。
3. **跨卷移动与流式 MP4 修复回归测试（P0-2 / P0-5）**：建议跑现有单元测试并补充两项验证——不同盘符间 `moveSession()`，以及截断尾部 `mdat` 的分片 MP4 修复后验证原文件在失败时不丢失。
4. **遗留架构项跟踪**：`P1-12`（`CaptureMediaSink` / `WindowsCameraRecorder`）、`P1-14`（`TimelinePreviewMedia`）、`P2-26`/`P2-27`（主线程同步槽函数异步化）已在本报告明确标出，未混入本次 diff，便于按独立任务排期。

---

## 五、复审补漏记录（Antigravity 审计后二次修复）

根据 Antigravity 独立审计发现的 **16 项问题**（3 项编译/头文件问题 + 6 项新引入 P0/P1 缺陷 + 4 项报告与代码偏差/同类漏改 + 3 项未触及文件遗漏），已完成全部二次修复并补充针对性回归单元测试：

### 1. 编译阻塞与头文件补齐（3 项）
1. **`src/storage/ProjectOpening.cpp`**：修正 `VideoClip::sourcePath`、`AudioClip::sourcePath`、`RecorderProject::additionalSources` 字段名，补齐 `p.timeline.animationClips`（`sourcePath`）与 `p.timeline.sourceSequence.segments`（`mediaPath`）；增加 `:/` / `qrc:/` 打包资源与绝对路径守卫，避免对外部/内置路径误报缺失或错误重定位。
2. **`src/app/EditorTimelineController.cpp`**：显式补充 `#include <QThread>`。
3. **`src/platform/windows/RecordingSessionController.cpp`**：显式补充 `#include <chrono>` 与 `#include <thread>`。

### 2. 新引入 P0/P1 缺陷修复（6 项）
4. **`src/storage/FragmentedMp4Repair.h/.cpp` + `src/storage/ProjectOpening.cpp` + `src/editor/ProjectEditorController.h/.cpp`**：
   - 新增 `FragmentedMp4RepairStatus`（`NotNeeded` / `Repaired` / `Failed`）与 `repairInterruptedFragmentedMp4WithStatus()`（保持原函数签名向后兼容）；`ProjectOpening` 仅在所有中断媒体修复均未失败时才写回 `recovery/manifest.json` 的 `state: "recovered"`，失败时保留原状态并追加告警。
   - `ProjectOpenSnapshot::load` 执行中断修复前先短时获取包锁 `ProjectStore::acquirePackageLock(..., 100)`，被占用时跳过破坏性修复并告警。
   - `ProjectEditorController::publish()` 区分同包重开与异包切换，异包获锁失败时调用 `invalidateCurrentSession()`、清空 `m_context` 并释放旧 `EditorStore`，避免悬空上下文；新增 `reacquirePackageLock()`。
5. **`src/app/EditorWindowController.cpp`**：
   - `renameProject()` 移动前完整释放 6 个子控制器（`canvasOverlay`/`exporter`/`library`/`aiAssistant`/`inspector`/`timeline`）、渲染缓存与播放/媒体句柄；`moveProject` 回调中只要 `!result.move.has_value()` 即无条件调用 `onContextChanged()` 恢复绑定。
   - `deleteProject()` 补齐 `m_library->unbind()` 与 `m_aiAssistant->unbind()`；回收站失败时先调 `m_controller->reacquirePackageLock()` 再恢复绑定。
6. **`src/storage/ProjectStore.cpp`**：
   - `acquirePackageLock()` 改用有限超时 `setStaleLockTime(60 * 60 * 1000)`（1 小时），避免跨机同步锁文件永久锁死。
   - Windows 下 `renameDirWithRetry()` 改用 `MoveFileExW(..., MOVEFILE_WRITE_THROUGH)`，仅在 `GetLastError() == ERROR_NOT_SAME_DEVICE` 时回退跨卷拷贝；同卷占用直接报错，杜绝生成幽灵副本。
   - `copyDirectoryRecursively()` 跳过符号链接/联接点（`entry.isSymLink()`）防止递归死循环。
7. **`src/render/WebView2HtmlRenderer.cpp`**：
   - `initOnWorkerThread()` 调用 `cleanupStaleWebView2ProfileDirs()` 通过 `OpenProcess` + `GetExitCodeProcess` 清理已退出 PID 的陈旧 `WebView2Cache/pid-*` 目录；`shutdown()` 退出时尽力删除当前进程目录。
8. **`src/storage/FragmentedMp4Repair.cpp`**：
   - 对 `mvhd`、`tkhd`、`mdhd`、`tfdt`、`mehd` 全部直接字节读取补齐显式越界检查与安全 `Reader::u()` 读取，杜绝 0 字节/截断异常 box 触发 `QByteArray::operator[]` 崩溃。

### 3. 报告偏差与同类漏改补齐（4 项）
9. **`src/app/AppSettingsController.cpp`**：`downloadUpdate()` 改用 UUID 临时名 `.dogsc-update-<12hex>.part`，全程追踪 `writeFailed` 校验每次 `write()`、`flush()` 与设备错误，磁盘满时中止下载并绝不发布截断安装包。
10. **`src/export/PreparedVideoCache.cpp`**：移除 `touchFileMtime()` 的 `ReadWrite` 重开以避免缓存命中写锁冲突；`writeProjectMeta()` 改为 `QSaveFile(setDirectWriteFallback(false))`。
11. **`src/editor/EditorExport.cpp`**：`ExportFileTransaction::promote()` 在 Windows 下统一为 `MoveFileExW(..., MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)` + 共享冲突重试。
12. **`src/app/EditorWindowController.cpp` & `src/app/EditorAgentBridge.cpp`**：`pasteOverlayImage()` 补齐 `discardImportedAsset` 异常回滚；`media_import` 增加 `QStorageInfo` 空间校验、后缀白名单清理（`[A-Za-z0-9]` ≤ 12 字符）及自覆盖跳过。

### 4. 未触及文件漏项补齐（3 项）
13. **`src/app/RecorderModel.h/.cpp`**：新增 `CompletionPreviewGate` 追踪在途 `loadCompletionPreview` 线程，`discardCompletedRecording()` 与 `persistCompletedRecording()` 执行移入回收站/移动前等待预览释放 `VideoReader` 句柄（上限 1500ms）。
14. **`src/app/EditorLibraryController.cpp`**：内置配乐拷贝改用空间校验 + 唯一 `.tmp` + `ProjectStore::replaceFileAtomically()`。
15. **`src/platform/windows/VideoWriter.cpp` & `src/platform/windows/AudioRecorder.cpp`**：`VideoWriter::finish()` 增加 RAII `ReleaseGuard`；`AudioRecorder.cpp` 校验 `QDataStream::Ok` 并按 `UINT32_MAX` 钳制 WAV 头长度。

### 5. 编译与全量 25 组 CTest 验证及回归精修
在本地全量编译与 25 组 CTest 回归中，进一步捕获并修复了 4 处细节回归问题，最终 **25/25 CTest 100% 通过**：
- **`src/platform/windows/FragmentedMp4Sink.cpp`**：`drainIoThread()` 改为仅 `flush()` 与校验错误、不再提前 `m_file.close()`，避免阻断 `finish()` 随后回写 `mvhd`/`mehd` 时长（由 `finish()` 回写完毕后关闭，析构函数兜底关闭）。
- **`src/storage/ProjectStore.cpp`**：`readPointers()` 收紧残缺尾行容错条件为 `!hasNewline && file.atEnd()`，确保以 `\n` 结尾的损坏或非法 schema 行仍严格报错告警，不吞掉错误。
- **`src/editor/TimelineWaveform.cpp`**：Windows 下缓存命中改用 `CreateFileW(FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)` + `SetFileTime` 更新修改时间，既避免 `ReadWrite` 写数据共享锁，又完整保留 LRU 淘汰顺序契约。
- **`src/editor/EditorExport.cpp`**：`makeTemporaryPath()` 保留前缀格式 `.%1.dogsc-export-%2.tmp.%3`（基名截断至 32 字符 + 12 位短 ID），兼顾防 `MAX_PATH` 溢长与既有命名契约。

### 6. 新增回归单元测试（3 个测试文件）
- **`tests/StorageTests.cpp`**：新增 `packageLockPreventsConcurrentAccessAndHasFiniteStaleTime`、`moveSessionRejectsLockedSameVolumeWithoutGhostCopy`、`fragmentedMp4RepairStreamsTruncatedMdatAndSurvivesMalformedZeroByteBoxes`。
- **`tests/OpeningTests.cpp`**：新增 `timelineClipsAdditionalSourcesAndBundledResourcesRelocateWithoutFalseWarnings`、`recoveryManifestStaysRecordingWhenMp4RepairFails`。
- **`tests/ExportTests.cpp`**：新增 `preparedVideoCacheReadsReadOnlyEntriesAndWritesMetaAtomically`。

---

## 六、全仓 388 文件深度补查与修复台账（Round A / B / C / D）

在前置 37 文件 I/O 锁补丁与二次复审 16 项补漏基础上，对 `DogSC-Windows` **全部 388 个源文件**（覆盖 `src/recording/`、`src/platform/windows/`、`src/export/`、`src/preview/`、`src/render/`、`src/core/`、`src/storage/`、`src/editor/`、`src/app/`、`src/app/qml/`、`src/cli/`、`installer/`、`scripts/`）分两轮进行了零遗漏只读深查（Round A + Round B），累计新发现 **30 处未修实锤缺陷**（**7 个 P0、17 个 P1、6 个 P2**），并通过 Round C + Round D 集中修复其中 **29 项**（含原遗留架构项 `P1-12` 与 `P1-14`），仅保留 `P2-26/27` 同步 UI 媒体导入槽接口不变以兼容既有同步 API 契约。

### 1. Round A / Round C（底层录制、平台、渲染、导出与核心：14 项 + `P1-12` + `P1-14`）
- [x] **`RA-P0-1` 导出线程未捕获 `winrt::hresult_error` 触发 `std::terminate()`**（`src/export/VideoExporter.cpp`、`src/export/DirectExportPipeline.cpp`）：补充 `formatWinrtError()`、`catch (const winrt::hresult_error &)` 与 `catch (...)`。
- [x] **`RA-P0-2` `noexcept` WASAPI 回调抛异常**（`src/platform/windows/SystemAudioCapture.cpp`）：`unknown.as<IAudioClient>()` 改为 `unknown.try_as<IAudioClient>()` + 全回调 `try/catch (...)`。
- [x] **`RA-P0-3` + `P1-12` + `RA-P1-1` MF/COM 析构顺序竞争、超时句柄不释放与 `buffer->Lock()` 未校验**（`src/platform/windows/WindowsCameraRecorder.cpp`、`CaptureMediaSink.cpp`、`FragmentedMp4Sink.cpp`）：`CaptureMediaSink` 用首个 RAII `MfSessionScope` + `DxgiDeviceHandleScope` 保证全 COM/MF 成员先于 `MFShutdown()` 释放，`appendAudio()` 校验 `Lock()`，`cancel()` 立即 `Shutdown()` 关闭 `.mp4` 句柄；`WindowsCameraRecorder::stop()` 独立 `Finalize` 线程严格按 `Finalize -> writer=nullptr -> MFShutdown -> CoUninitialize -> set_value` 收尾。
- [x] **`RA-P0-4` Qt Quick 渲染线程漏捕 `winrt::hresult_error` 泄漏 `cb->endExternal()`**（`src/preview/PreviewSurfaceItem.cpp`）：增加 `qScopeGuard([&] { cb->endExternal(); })` + `winrt::hresult_error` / `...` 捕获。
- [x] **`RA-P1-2` 跨设备 D3D11 共享纹理读写竞争**（`src/platform/windows/VideoReader.cpp`、`src/render/D3D11ImagePipeline.cpp`）：扩展为 4 槽 `D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX`，生产/消费端统一同键 `0` 互斥（`AcquireSync(0, 100) == S_OK -> Flush -> ReleaseSync(0)`），失败优雅回退 CPU staging。
- [x] **`RA-P1-3` ISO BMFF 盒解析越界与 `moov` 前置短读静默截断**（`src/core/IsoMediaTracks.cpp`）：`topLevelBoxes()` 增加 `head.size() < 8` 保护；`relocateIsoMovieHeader()` 校验 `moov->size`（≤ 64 MiB）、`seek()` 返回值，并按 `bytes.size()` 推进拷贝循环。
- [x] **`RA-P1-4` 录制启停保存异常导致 `m_active` 永久卡死**（`src/platform/windows/RecordingSessionController.cpp`）：`start()` 将时间线对齐与 `saveProject` 纳入回滚 `try/catch`；`stop()` 用 `qScopeGuard` 兜底 `m_runs.end` 与 `m_active.reset()`。
- [x] **`RA-P1-5` 全部 7 处 Media Foundation URL 原始路径在 `#`/`?`/`%`/长路径失效**（新增 `src/platform/windows/MfByteStreamUtil.h`，替换 `VideoReader` / `PlaybackEngine` / `MediaAnalyzer` / `DirectExportPipeline` / `ExportMediaWriter` / `VideoWriter` / `WindowsCameraRecorder`）：统一经 `MFCreateFile`（含 `\\?\` / `\\?\UNC\` 长路径与清洗后的扩展名 `MF_BYTESTREAM_ORIGIN_NAME`）构造 `IMFByteStream`。
- [x] **`RA-P1-6` WebView2 初始化中途失败泄漏 `HMODULE`/`HWND`/COM**（`src/render/WebView2HtmlRenderer.cpp`）：入口 `qScopeGuard([&] { cleanupOnWorker(); })`，仅成功前 `dismiss()`。
- [x] **`RA-P1-7` Qt 6 `QHash` 扩容 rehash 导致跨线程悬空引用 UAF**（`src/core/InteractionSound.cpp`）：静态缓存改存 `std::shared_ptr<QVector<Take>>`，引用地址跨 rehash 恒定。
- [x] **`RA-P1-8` + `P1-14` 预览媒体分析漏捕 WinRT 异常且无法取消释放句柄**（`src/platform/windows/TimelinePreviewMedia.h/.cpp`）：补充 `winrt::hresult_error`/`...` 捕获，贯通可取消 `cancelled` 回调至 `VideoReader::setInterruption` 与逐 hop 音频分析，取消时不缓存残缺结果。
- [x] **`RA-P2-1` / `RA-P2-2` 后台线程兜底与 WAV 头刷新容错**（`WindowsCameraPreview` / `WindowsCameraRecorder` / `WindowsMicrophoneRecorder` / `AudioRecorder`）：4 处后台线程补全 `catch (...)`；`AudioRecorder` 增加 `nSamplesPerSec > 0` 保护及周期头刷新 `seek()`/`QDataStream::Ok`/`flush()` 校验。

### 2. Round B / Round D（应用层、编辑器、CLI、QML、存储边界与安装器：15 项修复 + 6 项回归单测）
- [x] **`RB-P0-1` 退出时 `QQuickImageProvider` `BlockingQueuedConnection` 死锁与裸指针 UAF**（`src/app/main.cpp`）：改用线程安全 `std::shared_ptr<CachedImageSlot>`（`std::mutex` + `QImage`），由主线程信号同步写入。
- [x] **`RB-P0-2` `EditorAgentBridge` + `AgentMediaDownloader` 嵌套 `QEventLoop` 导致 `QTcpSocket` / `this` UAF 与慢连接泄漏**（`AgentMediaDownloader.h/.cpp`、`EditorAgentBridge.h/.cpp`）：尾包严格执行 25 MB 限制、UA 改用 `DOGSC_VERSION`、新增纯异步 `downloadToPackageAsync()`、为 TCP 连接挂 30 秒空闲超时 + `QPointer` + `m_bindGeneration` 校验，HTTP 异步下载切工程时自动清理临时文件并返回 `409 Conflict`。
- [x] **`RB-P0-3` + `RB-P1-6` `transcribeProjectSpeech` 嵌套 `QEventLoop` UAF、10 分钟 UI 卡死与 `#` 路径截断**（`WindowsSpeechTranscriber.h/.cpp`、`EditorAiAssistantController.h/.cpp`、`EditorAiAssistantPanel.qml`）：本地 `.srt` 保持即时同步，`whisperCli` 迁至 `QtConcurrent::run`，`whisperApi` 改纯异步 `transcribeWithWhisperApiAsync()`（零嵌套 `QEventLoop`），完成时按 `QPointer` + `m_sessionGeneration` + `m_packagePath` 重读最新时间线；QML 改传 `QUrl` 至 `transcribeProjectSpeechUrl()`。
- [x] **`RB-P1-1` + `RB-P1-2` `dogsc-cli` Windows `_O_TEXT` 破坏 MCP `Content-Length` 帧与 8 秒读超时截断**（`src/cli/main.cpp`）：Windows 下启用 `_O_BINARY`；HTTP 客户端增加 `waitForBytesWritten` 排空与 120 秒 `QElapsedTimer` + `Content-Length` 完整帧解析。
- [x] **`RB-P1-3` `EditorMediaThumbnailDecoder::invalidate()` 未等待在途解码释放 `VideoReader` 句柄**（`src/editor/EditorThumbnails.h/.cpp`、`src/editor/EditorMediaSession.cpp`）：新增 `m_activeCalls` + `std::condition_variable m_drained`、`waitForIdle()` 与 `invalidateAndWait()`，并在析构与 `EditorMediaSession::invalidate()` 中调用。
- [x] **`RB-P1-4` `ProjectSessionPersistenceController` 异步 fire-and-forget `invalidate()` 竞态**（`src/editor/ProjectWorkspace.cpp`）：`activate()` 与析构改为同步 `m_backend->invalidate()`。
- [x] **`RB-P1-5` AI CLI 进程 `setWorkingDirectory(m_packagePath)` 锁死工程目录与 `checkCliUpdate` 未追踪竞争**（`src/app/EditorAiAssistantController.h/.cpp`）：改用 `QDir::tempPath()` + `DOGSC_PROJECT_PATH` 环境变量；`checkCliUpdate()` 增加进程追踪、代次防覆盖、10 秒超时与单次完成守卫。
- [x] **`RB-P1-7` + `RB-P2-2` 更新下载取消竞态、未检 `mkpath`、缺传输超时与硬编码旧仓库链接**（`src/app/AppSettingsController.h/.cpp`）：增加析构取消、`m_downloadGeneration` + `QPointer` 守卫、`mkpath` 错误报告、`setTransferTimeout(30000)`，并将回退链接统一到 `DOGSC_UPDATE_REPO`。
- [x] **`RB-P1-8` 媒体导入/导出/替换工作线程漏捕 `winrt::hresult_error` 且 `deleteProject` 捕获裸 `this`**（`src/app/EditorWindowController.cpp`）：3 处 `QtConcurrent::run` 补齐 `winrt::hresult_error`/`...`，`deleteProject()` 回调改用 `QPointer<EditorWindowController>`。
- [x] **`RB-P1-9` 安装脚本漏注册 `.dogscproject` 与管理员模式 PATH 注册表错位**（`installer/DogSC.iss`）：补齐 `.dogscproject` 注册；`AddToUserPath`/`RemoveFromUserPath` 按 `IsAdminInstallMode` 区分 `HKLM`/`HKCU` 并归一尾反斜杠。
- [x] **`RB-P2-1` / `RB-P2-3` 盘符根路径前缀 `"d://"` 缺陷与 `explorer.exe /select,` 空格逗号失效**（`RecoveryManifest.cpp`、`ProjectStore.cpp`、`EditorAiAssistantController.cpp`）：统一盘符根前缀归一化；`revealLocalFile()` 改用 Win32 `ILCreateFromPathW` + `SHOpenFolderAndSelectItems`。

### 3. 新增全仓回归单测（6 个测试文件，全部接入 25 组 CTest）
- `tests/StorageTests.cpp`：`driveRootWorkingProjectAndResolveBoundary`
- `tests/CoreTests.cpp`：截断 `< 8` 字节 MP4 尾部不触发 `Q_ASSERT`/越界
- `tests/AudioTests.cpp`：`InteractionSoundBank::takesForKey` 11 音色全加载指针稳定性
- `tests/ThumbnailTests.cpp`：`EditorMediaThumbnailDecoder::invalidateAndWait` 在途解码排空无 UAF
- `tests/EditorWindowTests.cpp`：`transcribeProjectSpeechUrl` 带 `#` 目录/文件名导入
- `tests/NativeTests.cpp`：带 `#` 与空格路径的 `VideoWriter` + `MediaAnalyzer::probe` + `VideoReader` 完整往返
- `tests/AppShellTests.cpp`：`trayMenuOpensAboveThePointerAndRunsItsCommands` 隔离临时项目目录避免受宿主真实录制数影响

### 4. Round E：原延后项 `RB-P2-4`（`P2-26`/`P2-27`）已完成
- [x] `EditorLibraryController` 的导入录屏 / 导入媒体 / 重连素材 / 内置配乐拷贝改为串行 FIFO 后台队列（`isImporting()` 在排队期间保持为真），切换或关闭工程时丢弃过期结果并清理已拷贝的孤儿文件。
- [x] `EditorExportController` 缓存命中拷贝改为可取消的 4 MiB 分块后台拷贝（失败自动回退为正常导出），导出完成后的 `PreparedVideoCache::store()` 也移到后台。
- [x] `EditorWindowController::deleteProject()` 与 `RecorderModel::discardCompletedRecording()` 的“等待释放 + 移入回收站重试”移到后台；导入进行中禁止删除 / 移动 / 关闭工程。
- [x] 新增 `libraryAsyncFifoQueueAndUnbindMidImportDiscardsStaleWork`、`exportControllerAsyncCacheHitCopyTransitionsCleanly` 两个回归测试；旧测试改为等待异步完成；`editorControllerOpensRenamesUndoesCropsAndSavesThroughWorkspace` 对重命名后重绑定的时序改为重试等待。
