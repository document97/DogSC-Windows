cmake_minimum_required(VERSION 3.25)
project(DogSCWindows VERSION 0.4.5 LANGUAGES CXX)
# cl.exe localizes its /showIncludes prefix (e.g. "注意: 包含文件:") and prints
# it as UTF-8, while CMake's own detection decodes it with the console code
# page. A mismatched prefix makes Ninja silently drop every header dependency,
# so editing a header leaves stale objects. Re-detect the prefix as UTF-8.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(_dogsc_probe "${CMAKE_BINARY_DIR}/CMakeFiles/dogsc-showincludes")
    file(WRITE "${_dogsc_probe}/dogsc_probe.h" "")
    file(WRITE "${_dogsc_probe}/dogsc_probe.cpp" "#include \"dogsc_probe.h\"\n")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c dogsc_probe.cpp
                            /Fodogsc_probe.obj
                    WORKING_DIRECTORY "${_dogsc_probe}" OUTPUT_VARIABLE _dogsc_out
                    ERROR_VARIABLE _dogsc_err ENCODING UTF8)
    string(REGEX MATCH "([^\r\n]*:) +[A-Za-z]:[\\/][^\r\n]*dogsc_probe\\.h" _dogsc_match
           "${_dogsc_out}")
    if(NOT CMAKE_MATCH_1)
        message(FATAL_ERROR "Cannot detect the cl /showIncludes prefix:\n${_dogsc_out}")
    endif()
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(CTest)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui GuiPrivate Quick Widgets Concurrent Network Test)
qt_standard_project_setup(REQUIRES 6.8)
if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive-)
endif()
add_library(dogsc_core STATIC src/core/Timeline.cpp src/core/Timeline.h
    src/core/MediaRotation.h
    src/core/Geometry.cpp src/core/Geometry.h src/core/Primitives.cpp src/core/Primitives.h
    src/core/MediaTimeline.cpp src/core/MediaTimeline.h
    src/core/ProjectStyle.cpp src/core/ProjectStyle.h src/core/JsonContract.h
    src/core/PointerTrack.cpp src/core/PointerTrack.h src/core/BoundedCache.h
    src/core/CaptureConfiguration.cpp src/core/CaptureConfiguration.h
    src/core/Zoom.cpp src/core/Zoom.h
    src/core/ProjectTimeline.cpp src/core/ProjectTimeline.h
    src/core/CameraMotion.cpp src/core/CameraMotion.h
    src/core/RecorderProject.cpp src/core/RecorderProject.h
    src/core/ScreenMotion.cpp src/core/ScreenMotion.h
    src/core/ProjectPointerTrack.cpp src/core/ProjectPointerTrack.h
    src/core/ProjectValidator.cpp src/core/ProjectValidator.h
    src/core/ExportPolicy.cpp src/core/ExportPolicy.h
    src/core/StickerTransition.cpp src/core/StickerTransition.h
    src/core/ProjectEditing.cpp src/core/ProjectEditing.h
    src/core/ProjectEditingCuts.cpp
    src/core/CompositionScene.cpp src/core/CompositionScene.h
    src/core/FocusScene.cpp src/core/FocusScene.h
    src/core/FrameDecoration.cpp src/core/FrameDecoration.h
    src/core/CursorGeometry.cpp src/core/CursorGeometry.h
    src/core/ElementOpening.cpp src/core/ElementOpening.h
    src/core/FrameScene.cpp src/core/FrameScene.h
    src/core/PointerRecording.cpp src/core/PointerRecording.h
    src/core/AutoZoomPlanner.cpp src/core/AutoZoomPlanner.h)
target_sources(dogsc_core PRIVATE src/core/BackgroundPattern.h src/core/BackgroundPattern.cpp)
target_sources(dogsc_core PRIVATE src/core/MediaAnalysis.h src/core/MediaAnalysis.cpp
    src/core/IsoMediaTracks.h src/core/IsoMediaTracks.cpp
    src/core/CameraLetterbox.h src/core/CameraLetterbox.cpp
    src/core/CameraBeauty.h src/core/CameraBeauty.cpp
    src/core/ScreenOptics.h src/core/ScreenOptics.cpp
    src/core/KeyboardHints.h src/core/KeyboardHints.cpp
    src/core/InteractionSound.h src/core/InteractionSound.cpp
    src/core/SubtitleSrt.h src/core/SubtitleSrt.cpp
    src/core/TitleArtworkRenderer.h src/core/TitleArtworkRenderer.cpp
    src/core/HtmlMotionEditing.h src/core/HtmlMotionEditing.cpp
    src/core/SpeechAnalysis.h src/core/SpeechAnalysis.cpp
    src/core/SoundSynth.h src/core/SoundSynth.cpp
    src/core/RecordingHandoff.h src/core/RecordingHandoff.cpp)
target_compile_definitions(dogsc_core PRIVATE DOGSC_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(dogsc_core PUBLIC src)
target_link_libraries(dogsc_core PUBLIC Qt6::Core Qt6::Gui)
add_library(dogsc_storage STATIC src/storage/ProjectStore.h src/storage/ProjectStore.cpp
    src/storage/ProjectOpening.h src/storage/ProjectOpening.cpp
    src/storage/ProjectMediaExchange.h src/storage/ProjectMediaExchange.cpp
    src/storage/RecoveryManifest.cpp
    src/storage/FragmentedMp4Repair.h src/storage/FragmentedMp4Repair.cpp)
target_include_directories(dogsc_storage PUBLIC src)
target_link_libraries(dogsc_storage PUBLIC dogsc_core)
add_library(dogsc_editor STATIC src/editor/ProjectCommand.h src/editor/ProjectCommand.cpp
    src/editor/EditorStore.h src/editor/EditorStore.cpp
    src/editor/ProjectWorkspace.h src/editor/ProjectWorkspace.cpp
    src/editor/AppPreferences.h src/editor/AppPreferences.cpp
    src/editor/EditorSessionContext.h src/editor/EditorSessionContext.cpp
    src/editor/ProjectEditorController.h src/editor/ProjectEditorController.cpp
    src/editor/TimelinePresentation.h src/editor/TimelinePresentation.cpp
    src/editor/TimelineWaveform.h src/editor/TimelineWaveform.cpp
    src/editor/EditorMediaSession.h src/editor/EditorMediaSession.cpp
    src/editor/EditorThumbnails.h src/editor/EditorThumbnails.cpp
    src/editor/TimelineFilmstrip.h src/editor/TimelineFilmstrip.cpp
    src/editor/EditorPlaybackController.h src/editor/EditorPlaybackController.cpp
    src/editor/TimelineComposition.h src/editor/TimelineComposition.cpp
    src/editor/AudioLoudness.h src/editor/AudioLoudness.cpp
    src/editor/TimelineAudio.h src/editor/TimelineAudio.cpp
    src/editor/PreviewPlaybackEvaluation.h src/editor/PreviewPlaybackEvaluation.cpp
    src/editor/EditorExport.h src/editor/EditorExport.cpp)
target_include_directories(dogsc_editor PUBLIC src)
target_link_libraries(dogsc_editor PUBLIC dogsc_core dogsc_storage Qt6::Concurrent)
add_library(dogsc_recording STATIC src/recording/RecordingRun.h src/recording/RecordingRun.cpp
    src/recording/ScreenRecorderRunSafety.h
    src/recording/RecordingTrackFinalizer.h src/recording/RecordingTrackFinalizer.cpp
    src/recording/RecordingDiagnostics.h src/recording/RecordingDiagnostics.cpp
    src/recording/CaptureOutput.h src/recording/CaptureOutput.cpp
    src/recording/CaptureSelection.h src/recording/CaptureSelection.cpp
    src/recording/CameraCaptureDiagnostics.h src/recording/CameraCaptureDiagnostics.cpp)
target_link_libraries(dogsc_recording PUBLIC dogsc_core dogsc_storage)
if(WIN32)
    target_link_libraries(dogsc_recording PRIVATE psapi)
endif()
if(WIN32)
    add_library(dogsc_gpu STATIC src/render/D3D11ImagePipeline.h src/render/D3D11ImagePipeline.cpp)
    target_sources(dogsc_gpu PRIVATE src/render/SharedFrameBackground.h src/render/SharedFrameBackground.cpp
        src/render/ContinuousCornerMask.h src/render/ContinuousCornerMask.cpp
        src/render/WebView2HtmlRenderer.h src/render/WebView2HtmlRenderer.cpp
        src/render/SharedFrameRenderer.h src/render/SharedFrameRenderer.cpp
        src/render/SharedPreviewFramePipeline.h src/render/SharedPreviewFramePipeline.cpp)
    target_compile_definitions(dogsc_gpu PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dogsc_gpu PUBLIC src)
    target_link_libraries(dogsc_gpu PUBLIC dogsc_core PRIVATE d3d11 dxgi d3dcompiler ole32 user32 advapi32)
    add_library(dogsc_capture STATIC src/platform/windows/CaptureEngine.cpp src/platform/windows/CaptureEngine.h
        src/platform/windows/D3D11HardwareAdapter.cpp src/platform/windows/D3D11HardwareAdapter.h
        src/platform/windows/VideoWriter.cpp src/platform/windows/VideoWriter.h
        src/platform/windows/LiveDesktopWallpaperCapture.cpp src/platform/windows/LiveDesktopWallpaperCapture.h
        src/platform/windows/AudioRecorder.cpp src/platform/windows/AudioRecorder.h
        src/platform/windows/VideoReader.cpp src/platform/windows/VideoReader.h
        src/platform/windows/PointerEventRecorder.cpp src/platform/windows/PointerEventRecorder.h
        src/platform/windows/MediaAnalyzer.cpp src/platform/windows/MediaAnalyzer.h
        src/platform/windows/CursorAssetLibrary.cpp src/platform/windows/CursorAssetLibrary.h
        src/platform/windows/WindowsFaceRegionTracker.cpp src/platform/windows/WindowsFaceRegionTracker.h)
    target_compile_definitions(dogsc_capture PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dogsc_capture PUBLIC src)
    target_link_libraries(dogsc_capture PUBLIC Qt6::Gui dogsc_core PRIVATE d3d11 dxgi d3dcompiler windowsapp mfplat mfreadwrite mfuuid strmiids ole32 user32 gdi32 advapi32 dwmapi)
    add_library(dogsc_media STATIC src/platform/windows/TimelinePreviewMedia.h
        src/platform/windows/TimelinePreviewMedia.cpp
    src/platform/windows/ThumbnailFrameDecoder.h src/platform/windows/ThumbnailFrameDecoder.cpp
    src/platform/windows/PlaybackEngine.h src/platform/windows/PlaybackEngine.cpp
    src/platform/windows/WallpaperImageLoading.h src/platform/windows/WallpaperImageLoading.cpp
    src/platform/windows/SystemWallpaperLibrary.h src/platform/windows/SystemWallpaperLibrary.cpp
    src/platform/windows/PreviewWallpaperVideoPlayback.h src/platform/windows/PreviewWallpaperVideoPlayback.cpp
    src/platform/windows/ExportMediaWriter.h src/platform/windows/ExportMediaWriter.cpp)
    target_compile_definitions(dogsc_media PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dogsc_media PUBLIC src)
    target_link_libraries(dogsc_media PUBLIC dogsc_editor dogsc_capture PRIVATE d3d11 dxgi ole32 propsys windowscodecs mfplat mfreadwrite mfuuid strmiids windowsapp)
    add_library(dogsc_preview STATIC src/preview/PreviewCursorOverlay.h src/preview/PreviewCursorOverlay.cpp
        src/preview/SharedPreviewSurface.h src/preview/SharedPreviewSurface.cpp
        src/preview/PreviewSurfaceItem.h src/preview/PreviewSurfaceItem.cpp)
    target_compile_definitions(dogsc_preview PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dogsc_preview PUBLIC src)
    target_link_libraries(dogsc_preview PUBLIC dogsc_media dogsc_gpu Qt6::Quick PRIVATE Qt6::GuiPrivate d3d11)
    add_library(dogsc_recording_win STATIC src/platform/windows/CaptureMediaSink.h
        src/platform/windows/CaptureMediaSink.cpp
        src/platform/windows/DesktopSurfaceMask.h
        src/platform/windows/DesktopSurfaceMask.cpp
        src/platform/windows/SystemAudioCapture.h src/platform/windows/SystemAudioCapture.cpp
        src/platform/windows/WindowsScreenRecorder.h src/platform/windows/WindowsScreenRecorder.cpp
        src/platform/windows/WindowsMicrophoneRecorder.h src/platform/windows/WindowsMicrophoneRecorder.cpp
        src/platform/windows/RecordingSessionController.h src/platform/windows/RecordingSessionController.cpp
        src/platform/windows/WindowsCameraRecorder.h src/platform/windows/WindowsCameraRecorder.cpp
        src/platform/windows/WindowsCameraPreview.h src/platform/windows/WindowsCameraPreview.cpp
        src/platform/windows/CaptureCatalog.h src/platform/windows/CaptureCatalog.cpp
        src/platform/windows/FragmentedMp4Sink.h src/platform/windows/FragmentedMp4Sink.cpp)
    target_compile_definitions(dogsc_recording_win PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(dogsc_recording_win PUBLIC dogsc_recording dogsc_capture PRIVATE dogsc_media d3d11 dxgi d3dcompiler windowsapp
        mfplat mfreadwrite mfuuid strmiids ole32 mmdevapi user32 mf dwmapi version)
    add_library(dogsc_shell STATIC src/app/RecorderGlyph.h src/app/RecorderGlyph.cpp
        src/app/RecorderSurfaces.h src/app/RecorderSurfaces.cpp
        src/app/CaptureSetupController.h src/app/CaptureSetupController.cpp
        src/app/RecorderControl.h src/app/RecorderControl.cpp
        src/app/CaptureDeviceLifecycle.h src/app/CaptureDeviceLifecycle.cpp
        src/app/RecordingMarkerHotKey.h src/app/RecordingMarkerHotKey.cpp
        src/app/RecorderModel.h src/app/RecorderModel.cpp
        src/app/CaptureSelectionGeometry.h src/app/CaptureSelectionGeometry.cpp
        src/app/CaptureWindowSelector.h src/app/CaptureWindowSelector.cpp
        src/app/CaptureScreenMapping.h src/app/CaptureScreenMapping.cpp
        src/app/CameraPreviewController.h src/app/CameraPreviewController.cpp
        src/app/StudioPrompterSpeech.h src/app/StudioPrompterSpeech.cpp
        src/app/StudioPrompterController.h src/app/StudioPrompterController.cpp
        src/app/PermissionOnboarding.h src/app/PermissionOnboarding.cpp)
    target_compile_definitions(dogsc_shell PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(dogsc_shell PUBLIC dogsc_recording_win dogsc_app Qt6::Gui Qt6::Quick PRIVATE dogsc_export cfgmgr32 user32 ole32)
    file(GLOB DOGSC_APP_QML CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/app/qml/*.qml)
    add_library(dogsc_app STATIC src/app/AppLocalization.h src/app/AppLocalization.cpp
        src/app/AppLineIcon.h src/app/AppLineIcon.cpp src/app/AppDialog.h src/app/AppDialog.cpp
        src/app/AppTheme.h src/app/AppTheme.cpp src/app/AppSettingsController.h src/app/AppSettingsController.cpp
        src/app/FirstUseTourController.h src/app/FirstUseTourController.cpp
        src/app/SingleInstanceGuard.h src/app/SingleInstanceGuard.cpp
        src/app/AppShell.h src/app/AppShell.cpp)
    set(DOGSC_UPDATE_REPO "document97/DogSC-Windows" CACHE STRING "GitHub owner/repo used for in-app update checks")
    target_compile_definitions(dogsc_app PUBLIC DOGSC_VERSION="${PROJECT_VERSION}" DOGSC_BUILD="43"
        DOGSC_UPDATE_REPO="${DOGSC_UPDATE_REPO}"
        PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(dogsc_app PUBLIC dogsc_editor Qt6::Quick Qt6::Widgets Qt6::Network PRIVATE dogsc_export dogsc_media winmm shell32 ole32 user32)
    qt_add_resources(dogsc_app dogsc_app_qml PREFIX /dogsc BASE src/app FILES ${DOGSC_APP_QML})
    qt_add_resources(dogsc_app dogsc_i18n PREFIX /dogsc BASE resources FILES
        resources/i18n/en.strings resources/i18n/zh-Hans.strings resources/i18n/windows-en.strings)
    add_library(dogsc_export STATIC src/export/DirectExportPipeline.h src/export/DirectExportPipeline.cpp
        src/export/PreparedVideoCache.h src/export/PreparedVideoCache.cpp
        src/export/TimelinePreviewCache.h src/export/TimelinePreviewCache.cpp
        src/export/VideoExporter.h src/export/VideoExporter.cpp)
    target_compile_definitions(dogsc_export PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(dogsc_export PUBLIC src)
    target_link_libraries(dogsc_export PUBLIC dogsc_media dogsc_gpu PRIVATE ole32 mfplat mfreadwrite mfuuid windowsapp)
    add_library(dogsc_editor_ui STATIC src/app/EditorPresentation.h src/app/EditorPresentation.cpp
        src/app/EditorTimelineController.h src/app/EditorTimelineController.cpp
        src/app/EditorTimelineItems.h src/app/EditorTimelineItems.cpp
        src/app/EditorStylePresetStore.h src/app/EditorStylePresetStore.cpp
        src/app/EditorInspectorController.h src/app/EditorInspectorController.cpp
        src/app/EditorExportController.h src/app/EditorExportController.cpp
        src/app/EditorCanvasInteractionController.h src/app/EditorCanvasInteractionController.cpp
        src/app/EditorClipClipboard.h src/app/EditorClipClipboard.cpp
        src/app/EditorLibraryController.h src/app/EditorLibraryController.cpp
        src/app/WindowsSpeechTranscriber.h src/app/WindowsSpeechTranscriber.cpp
        src/app/AgentMediaDownloader.h src/app/AgentMediaDownloader.cpp
        src/app/EditorAgentBridge.h src/app/EditorAgentBridge.cpp
        src/app/EditorAiAssistantController.h src/app/EditorAiAssistantController.cpp
        src/app/EditorVisualWidgets.h src/app/EditorVisualWidgets.cpp
        src/app/EditorWindowController.h src/app/EditorWindowController.cpp)
    target_compile_definitions(dogsc_editor_ui PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
        DOGSC_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_include_directories(dogsc_editor_ui PUBLIC src)
    target_link_libraries(dogsc_editor_ui PUBLIC dogsc_preview dogsc_export dogsc_recording_win dogsc_shell dogsc_app Qt6::Quick Qt6::Widgets Qt6::Network PRIVATE winmm)
    set(DOGSC_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/dogsc.ico")
    configure_file(resources/dogsc.rc.in "${CMAKE_CURRENT_BINARY_DIR}/dogsc.rc" @ONLY)
    qt_add_executable(dogsc WIN32 src/app/main.cpp "${CMAKE_CURRENT_BINARY_DIR}/dogsc.rc")
    target_link_libraries(dogsc PRIVATE dogsc_shell dogsc_editor_ui dogsc_app Qt6::Quick)
    add_custom_command(TARGET dogsc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/soundtrack"
            "$<TARGET_FILE_DIR:dogsc>/resources/soundtrack"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/agent"
            "$<TARGET_FILE_DIR:dogsc>/resources/agent")
    qt_add_executable(dogsc-cli src/cli/main.cpp)
    target_compile_definitions(dogsc-cli PRIVATE DOGSC_VERSION="${PROJECT_VERSION}")
    target_link_libraries(dogsc-cli PRIVATE Qt6::Core Qt6::Network)
    if(BUILD_TESTING)
        add_test(NAME recorder_shell_smoke COMMAND dogsc --smoke)
        set_tests_properties(recorder_shell_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
        qt_add_executable(dogsc_app_shell_tests tests/AppShellTests.cpp)
        target_link_libraries(dogsc_app_shell_tests PRIVATE dogsc_app Qt6::Test)
        add_test(NAME app_shell_contracts COMMAND dogsc_app_shell_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/app-shell-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/app-shell-results.xml,junitxml)
        set_tests_properties(app_shell_contracts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
        qt_add_executable(dogsc_recorder_control_tests tests/RecorderControlTests.cpp)
        target_link_libraries(dogsc_recorder_control_tests PRIVATE dogsc_shell dogsc_app Qt6::Test)
        add_test(NAME recorder_control_contracts COMMAND dogsc_recorder_control_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/recorder-control-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/recorder-control-results.xml,junitxml)
        set_tests_properties(recorder_control_contracts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
        qt_add_executable(dogsc_editor_window_tests tests/EditorWindowTests.cpp)
        target_link_libraries(dogsc_editor_window_tests PRIVATE dogsc_editor_ui dogsc_app Qt6::Test)
        add_test(NAME editor_window_contracts COMMAND dogsc_editor_window_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/editor-window-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/editor-window-results.xml,junitxml)
        set_tests_properties(editor_window_contracts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
    endif()
endif()
if(BUILD_TESTING)
    qt_add_executable(dogsc_session_tests tests/SessionTests.cpp)
    target_link_libraries(dogsc_session_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_session_contracts COMMAND dogsc_session_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/session-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/session-results.xml,junitxml)
    qt_add_executable(dogsc_media_session_tests tests/MediaSessionTests.cpp)
    target_link_libraries(dogsc_media_session_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_media_session_contracts COMMAND dogsc_media_session_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/media-session-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/media-session-results.xml,junitxml)
    qt_add_executable(dogsc_thumbnail_tests tests/ThumbnailTests.cpp)
    target_link_libraries(dogsc_thumbnail_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_thumbnail_contracts COMMAND dogsc_thumbnail_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/thumbnail-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/thumbnail-results.xml,junitxml)
    qt_add_executable(dogsc_playback_tests tests/PlaybackControllerTests.cpp)
    target_link_libraries(dogsc_playback_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_playback_contracts COMMAND dogsc_playback_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/playback-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/playback-results.xml,junitxml)
    qt_add_executable(dogsc_audio_tests tests/AudioTests.cpp)
    target_link_libraries(dogsc_audio_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_audio_contracts COMMAND dogsc_audio_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/audio-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/audio-results.xml,junitxml)
    qt_add_executable(dogsc_preferences_tests tests/PreferencesTests.cpp)
    target_link_libraries(dogsc_preferences_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME app_preferences_contracts COMMAND dogsc_preferences_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/preferences-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/preferences-results.xml,junitxml)
    qt_add_executable(dogsc_workspace_tests tests/WorkspaceTests.cpp)
    target_link_libraries(dogsc_workspace_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME project_workspace_contracts COMMAND dogsc_workspace_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/workspace-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/workspace-results.xml,junitxml)
    qt_add_executable(dogsc_opening_tests tests/OpeningTests.cpp)
    target_link_libraries(dogsc_opening_tests PRIVATE dogsc_storage Qt6::Test)
    add_test(NAME project_opening_contracts COMMAND dogsc_opening_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/opening-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/opening-results.xml,junitxml)
    qt_add_executable(dogsc_editor_tests tests/EditorTests.cpp)
    target_link_libraries(dogsc_editor_tests PRIVATE dogsc_editor Qt6::Test)
    add_test(NAME editor_command_contracts COMMAND dogsc_editor_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/editor-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/editor-results.xml,junitxml)
    qt_add_executable(dogsc_storage_tests tests/StorageTests.cpp)
    target_link_libraries(dogsc_storage_tests PRIVATE dogsc_storage Qt6::Test)
    add_test(NAME storage_contracts COMMAND dogsc_storage_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/storage-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/storage-results.xml,junitxml)
    qt_add_executable(dogsc_recording_tests tests/RecordingTests.cpp)
    target_link_libraries(dogsc_recording_tests PRIVATE dogsc_recording Qt6::Test)
    add_test(NAME recording_contracts COMMAND dogsc_recording_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/recording-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/recording-results.xml,junitxml)
    qt_add_executable(dogsc_core_tests tests/CoreTests.cpp)
    target_link_libraries(dogsc_core_tests PRIVATE dogsc_core Qt6::Test)
    add_test(NAME core_contracts COMMAND dogsc_core_tests
        -o ${CMAKE_CURRENT_BINARY_DIR}/core-results.txt,txt
        -o ${CMAKE_CURRENT_BINARY_DIR}/core-results.xml,junitxml)
    if(WIN32)
        qt_add_executable(dogsc_render_tests tests/RenderTests.cpp)
        target_link_libraries(dogsc_render_tests PRIVATE dogsc_gpu Qt6::Test)
        add_test(NAME gpu_render_contracts COMMAND dogsc_render_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/render-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/render-results.xml,junitxml)
        qt_add_executable(dogsc_frame_render_tests tests/FrameRenderTests.cpp)
        target_link_libraries(dogsc_frame_render_tests PRIVATE dogsc_gpu Qt6::Test)
        add_test(NAME frame_render_contracts COMMAND dogsc_frame_render_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/frame-render-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/frame-render-results.xml,junitxml)
        qt_add_executable(dogsc_media_preparation_tests tests/MediaPreparationTests.cpp)
        target_link_libraries(dogsc_media_preparation_tests PRIVATE dogsc_media Qt6::Test)
        add_test(NAME media_preparation_contracts COMMAND dogsc_media_preparation_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/media-preparation-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/media-preparation-results.xml,junitxml)
        qt_add_executable(dogsc_native_tests tests/NativeTests.cpp)
        target_link_libraries(dogsc_native_tests PRIVATE dogsc_capture Qt6::Test)
        add_test(NAME native_capture_contracts COMMAND dogsc_native_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/native-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/native-results.xml,junitxml)
        qt_add_executable(dogsc_asset_library_tests tests/AssetLibraryTests.cpp)
        target_link_libraries(dogsc_asset_library_tests PRIVATE dogsc_media Qt6::Test)
        add_test(NAME asset_library_contracts COMMAND dogsc_asset_library_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/asset-library-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/asset-library-results.xml,junitxml)
        qt_add_executable(dogsc_preview_surface_tests tests/PreviewSurfaceTests.cpp)
        target_link_libraries(dogsc_preview_surface_tests PRIVATE dogsc_preview Qt6::Test)
        add_test(NAME preview_surface_contracts COMMAND dogsc_preview_surface_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/preview-surface-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/preview-surface-results.xml,junitxml)
        qt_add_executable(dogsc_preview_item_tests tests/PreviewItemTests.cpp)
        target_link_libraries(dogsc_preview_item_tests PRIVATE dogsc_preview Qt6::Test)
        add_test(NAME preview_item_contracts COMMAND dogsc_preview_item_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/preview-item-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/preview-item-results.xml,junitxml)
        qt_add_executable(dogsc_capture_sink_tests tests/CaptureSinkTests.cpp)
        target_link_libraries(dogsc_capture_sink_tests PRIVATE dogsc_shell dogsc_media d3d11 ole32 Qt6::Test)
        add_test(NAME capture_sink_contracts COMMAND dogsc_capture_sink_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/capture-sink-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/capture-sink-results.xml,junitxml)
        qt_add_executable(dogsc_export_tests tests/ExportTests.cpp)
        target_link_libraries(dogsc_export_tests PRIVATE dogsc_export Qt6::Test)
        add_test(NAME export_contracts COMMAND dogsc_export_tests
            -o ${CMAKE_CURRENT_BINARY_DIR}/export-results.txt,txt
            -o ${CMAKE_CURRENT_BINARY_DIR}/export-results.xml,junitxml)
    endif()
endif()
# The simplified frontend was withdrawn. Source-corresponding views are added
# with their state/event dependencies; no demo executable counts as the port.
# dogsc (src/app) is an interim recorder shell over the ported recording core.
