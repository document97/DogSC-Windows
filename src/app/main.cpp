#include "AppDialog.h"
#include "AppSettingsController.h"
#include "AppShell.h"
#include "CameraPreviewController.h"
#include "CaptureSelectionGeometry.h"
#include "EditorPresentation.h"
#include "EditorTimelineItems.h"
#include "EditorVisualWidgets.h"
#include "EditorWindowController.h"
#include "PermissionOnboarding.h"
#include "RecorderGlyph.h"
#include "RecorderModel.h"
#include "RecorderSurfaces.h"
#include "SingleInstanceGuard.h"
#include "StudioPrompterController.h"
#include "preview/PreviewSurfaceItem.h"
#include <QApplication>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QThread>
#include <QTimer>
#include <memory>
#include <mutex>
#ifdef Q_OS_WIN
#include <dxgi1_6.h>
#include <wrl/client.h>
#endif

namespace {
// image://appicon/<executable path>: the icon the shell shows for a program.
class ApplicationIconProvider : public QQuickImageProvider {
  public:
    ApplicationIconProvider() : QQuickImageProvider(QQuickImageProvider::Pixmap) {}
    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &requested) override {
        const int side = std::max({requested.width(), requested.height(), 32});
        const QPixmap pixmap =
            QFileIconProvider().icon(QFileInfo(QUrl::fromPercentEncoding(id.toUtf8()))).pixmap(side, side);
        if (size)
            *size = pixmap.size();
        return pixmap;
    }
};

struct CachedImageSlot {
    std::mutex mutex;
    QImage image;
};

// image://completion/<serial>: the finished take's first frame.
class CompletionPreviewProvider : public QQuickImageProvider {
  public:
    explicit CompletionPreviewProvider(std::shared_ptr<CachedImageSlot> slot)
        : QQuickImageProvider(QQuickImageProvider::Image), m_slot(std::move(slot)) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override {
        QImage image;
        if (m_slot) {
            std::lock_guard lock(m_slot->mutex);
            image = m_slot->image;
        }
        if (size)
            *size = image.size();
        return image;
    }

  private:
    std::shared_ptr<CachedImageSlot> m_slot;
};
// image://editor-resting/<serial>: the frosted paused frame shown while the editor sleeps.
class EditorRestingCoverProvider : public QQuickImageProvider {
  public:
    explicit EditorRestingCoverProvider(std::shared_ptr<CachedImageSlot> slot)
        : QQuickImageProvider(QQuickImageProvider::Image), m_slot(std::move(slot)) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override {
        QImage image;
        if (m_slot) {
            std::lock_guard lock(m_slot->mutex);
            image = m_slot->image;
        }
        if (size)
            *size = image.size();
        return image;
    }

  private:
    std::shared_ptr<CachedImageSlot> m_slot;
};
// image://wallpaper-thumb/<encoded-path>: async thumbnail decoded via SystemWallpaperThumbnailLoader.
class WallpaperThumbnailProvider : public QQuickImageProvider {
  public:
    WallpaperThumbnailProvider()
        : QQuickImageProvider(QQuickImageProvider::Image,
                              QQuickImageProvider::ForceAsynchronousImageLoading) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        const QString path = QUrl::fromPercentEncoding(id.toUtf8());
        if (path.isEmpty())
            return {};
        const bool isVideo = dogsc::SystemWallpaperLibrary::isVideoPath(path);
        QImage img = dogsc::SystemWallpaperThumbnailLoader::shared().image(path, isVideo).result();
        if (size)
            *size = img.size();
        return img;
    }
};
// The recorder's display under the island, so an area selection starts there.
std::optional<quint32> displayIdUnder(QWindow *window) {
    if (!window)
        return std::nullopt;
    const QPoint centre = window->geometry().center();
    for (const auto &display : dogsc::CaptureCatalog::displays())
        if (display.frame.contains(centre * window->devicePixelRatio()) || display.frame.contains(centre))
            return display.id;
    return std::nullopt;
}
#ifdef Q_OS_WIN
bool hasActiveWindowsHdrDisplay() {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory)
        return false;
    for (UINT ai = 0;; ++ai) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(ai, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        if (!adapter)
            continue;
        for (UINT oi = 0;; ++oi) {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(oi, &output) == DXGI_ERROR_NOT_FOUND)
                break;
            Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
            if (output && SUCCEEDED(output.As(&output6)) && output6) {
                DXGI_OUTPUT_DESC1 desc1{};
                if (SUCCEEDED(output6->GetDesc1(&desc1)) &&
                    desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
                    return true;
            }
        }
    }
    return false;
}
#endif
} // namespace

int main(int argc, char *argv[]) {
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QSG_RHI_HDR") && hasActiveWindowsHdrDisplay())
        qputenv("QSG_RHI_HDR", "scrgb");
#endif
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    QQuickWindow::setDefaultAlphaBuffer(true);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DogSC"));
    app.setOrganizationName(QStringLiteral("DogSC"));
    app.setApplicationVersion(QStringLiteral(DOGSC_VERSION));
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI")));
    app.setQuitOnLastWindowClosed(false);
    dogsc::AppShell appShell;
    app.setWindowIcon(QIcon(QPixmap::fromImage(dogsc::appIconImage(256))));
    qmlRegisterType<dogsc::RecorderGlyph>("DogSC", 1, 0, "RecorderGlyph");
    qmlRegisterType<dogsc::CameraPreviewImage>("DogSC", 1, 0, "CameraPreviewImage");
    qmlRegisterUncreatableType<dogsc::CameraPreviewController>("DogSC", 1, 0, "CameraPreviewController",
                                                               QStringLiteral("Owned by the recorder"));
    qmlRegisterType<dogsc::PreviewSurfaceItem>("DogSC", 1, 0, "PreviewSurfaceItem");
    qmlRegisterType<dogsc::EditorStageDotsItem>("DogSC", 1, 0, "EditorStageDotsItem");
    qmlRegisterType<dogsc::EditorCropHandleGlyph>("DogSC", 1, 0, "EditorCropHandleGlyph");
    qmlRegisterType<dogsc::TimelineRulerItem>("DogSC", 1, 0, "TimelineRulerItem");
    qmlRegisterType<dogsc::TimelineWaveformItem>("DogSC", 1, 0, "TimelineWaveformItem");
    qmlRegisterType<dogsc::TimelineFilmstripItem>("DogSC", 1, 0, "TimelineFilmstripItem");
    qmlRegisterType<dogsc::TimelineOverviewItem>("DogSC", 1, 0, "TimelineOverviewItem");
    qmlRegisterType<dogsc::EditorZoomEnvelopeItem>("DogSC", 1, 0, "EditorZoomEnvelopeItem");

    auto *preferences = appShell.preferences();
    const bool smoke = app.arguments().contains(QStringLiteral("--smoke"));
    QString initialPathArg;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (!args[i].startsWith(QLatin1Char('-')) && QFileInfo::exists(args[i])) {
            initialPathArg = QFileInfo(args[i]).absoluteFilePath();
            break;
        }
    }
    dogsc::SingleInstanceGuard singleInstance;
    if (!smoke && preferences->singleInstanceEnabled()) {
        if (!singleInstance.tryAcquireOrActivateExisting(initialPathArg))
            return 0;
    }
    QObject::connect(preferences, &dogsc::AppPreferences::changed, &singleInstance,
                     [preferences, &singleInstance, smoke](const QString &key) {
                         if (smoke || key != QLatin1String("app.single-instance.enabled"))
                             return;
                         if (preferences->singleInstanceEnabled())
                             singleInstance.tryAcquireOrActivateExisting();
                         else
                             singleInstance.release();
                     });
    const QString workingFolder =
        smoke ? qEnvironmentVariable("DOGSC_WORKING_FOLDER", dogsc::AppPreferences::workingProjectsFolder())
              : dogsc::AppPreferences::workingProjectsFolder();
    dogsc::RecorderModel recorder(preferences, workingFolder);
    dogsc::EditorWindowController::Dependencies editorDeps;
    editorDeps.revealPath = [&](const QString &path) { appShell.settings()->reveal(path); };
    editorDeps.suspendsWhenInactive = !smoke;
    dogsc::EditorWindowController editorController(preferences, workingFolder, std::move(editorDeps));
    editorController.setDialogPresenter(appShell.dialogs());
    dogsc::RecorderMemoStore memo(preferences);
    dogsc::StudioPrompterController studioPrompter(&memo, preferences, &recorder);
    dogsc::PermissionOnboarding onboarding(preferences, !smoke);
    dogsc::RecorderWindows recorderWindows(preferences);
    recorder.openPrivacySettings = [&](const QString &pane) {
        appShell.settings()->openPrivacySettings(pane);
    };
    recorder.useDefaultProjectsFolder = [&] {
        preferences->setValue(QStringLiteral("cn.laogou.dogsc.projects-folder"), QVariant());
    };
    recorder.revealPath = [&](const QString &path) { appShell.settings()->reveal(path); };
    dogsc::RecorderCaptureExclusion captureExclusion;
    QObject::connect(&recorder, &dogsc::RecorderModel::changed, &captureExclusion, [&] {
        using Phase = dogsc::RecorderModel::Phase;
        const auto phase = recorder.phaseValue();
        captureExclusion.setActive(phase == Phase::preparing || phase == Phase::recording ||
                                   phase == Phase::finishing);
        onboarding.setRecorderPhase(recorder.phase());
    });
    // The memo belongs to setting up and recording; the permission page and
    // a finished take close it.
    const auto followWorkspace = [&] {
        using Phase = dogsc::RecorderModel::Phase;
        const auto phase = recorder.phaseValue();
        if (onboarding.visible() || (phase != Phase::setup && phase != Phase::preparing && phase != Phase::recording))
            memo.setVisible(false);
        appShell.settings()->setGuideAvailable(phase == Phase::setup && !onboarding.visible());
    };
    QObject::connect(&recorder, &dogsc::RecorderModel::changed, &app, followWorkspace);
    QObject::connect(&onboarding, &dogsc::PermissionOnboarding::changed, &app, followWorkspace);
    QObject::connect(&appShell, &dogsc::AppShell::firstLaunchGuideRequested, &onboarding,
                     &dogsc::PermissionOnboarding::presentManually);
    QObject::connect(preferences, &dogsc::AppPreferences::changed, &recorder, [&](const QString &key) {
        if (key == QLatin1String("cn.laogou.dogsc.projects-folder"))
            recorder.savedFolderChanged();
    });

    dogsc::CaptureSelectionGeometryHelper selectionGeometry;
    QQmlApplicationEngine engine;
    bool warned = false;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [&](const QList<QQmlError> &errors) {
        warned = true;
        for (const auto &error : errors)
            qWarning().noquote() << error.toString();
    });
    appShell.install(&engine);
    recorder.setDialogPresenter(appShell.dialogs());
    engine.rootContext()->setContextProperty(QStringLiteral("recorder"), &recorder);
    engine.rootContext()->setContextProperty(QStringLiteral("editor"), &editorController);
    engine.rootContext()->setContextProperty(QStringLiteral("recorderMemo"), &memo);
    engine.rootContext()->setContextProperty(QStringLiteral("studioPrompter"), &studioPrompter);
    engine.rootContext()->setContextProperty(QStringLiteral("onboarding"), &onboarding);
    engine.rootContext()->setContextProperty(QStringLiteral("recorderWindows"), &recorderWindows);
    engine.rootContext()->setContextProperty(QStringLiteral("selectionGeometry"), &selectionGeometry);
    auto completionSlot = std::make_shared<CachedImageSlot>();
    auto syncCompletion = [completionSlot, &recorder] {
        const QImage img = recorder.completedPreviewImage();
        std::lock_guard lock(completionSlot->mutex);
        completionSlot->image = img;
    };
    syncCompletion();
    QObject::connect(&recorder, &dogsc::RecorderModel::changed, &app, syncCompletion);

    auto restingSlot = std::make_shared<CachedImageSlot>();
    auto syncResting = [restingSlot, &editorController] {
        const QImage img = editorController.frostedRestingImage();
        std::lock_guard lock(restingSlot->mutex);
        restingSlot->image = img;
    };
    syncResting();
    QObject::connect(&editorController, &dogsc::EditorWindowController::restingCoverChanged, &app,
                     syncResting);
    QObject::connect(&editorController, &dogsc::EditorWindowController::sessionChanged, &app,
                     syncResting);

    engine.addImageProvider(QStringLiteral("appicon"), new ApplicationIconProvider);
    engine.addImageProvider(QStringLiteral("completion"),
                            new CompletionPreviewProvider(completionSlot));
    engine.addImageProvider(QStringLiteral("editor-resting"),
                            new EditorRestingCoverProvider(restingSlot));
    engine.addImageProvider(QStringLiteral("wallpaper-thumb"), new WallpaperThumbnailProvider);

    // Recording completion hands off directly to the editor window after flushing any open project.
    QObject::connect(&recorder, &dogsc::RecorderModel::editorRequested, &app,
                     [&](const QString &path) {
                         editorController.closeForReplacement([&editorController, path](bool ok) {
                             if (ok)
                                 editorController.openProject(path);
                         });
                     });
    QObject::connect(&appShell, &dogsc::AppShell::openEditorRequested, &app,
                     [&] { editorController.presentEditor(); });
    QObject::connect(&appShell, &dogsc::AppShell::openProjectRequested, &app, [&] {
        const QString dir = QFileDialog::getExistingDirectory(
            nullptr, QCoreApplication::translate("DogSC", "打开项目"),
            preferences->savedProjectsFolder());
        if (!dir.isEmpty())
            editorController.openProject(dir);
    });
    QObject::connect(&appShell, &dogsc::AppShell::openProjectPathRequested, &app,
                     [&](const QString &path) {
                         if (path.isEmpty())
                             return;
                         editorController.closeForReplacement([&editorController, path](bool ok) {
                             if (ok)
                                 editorController.openProject(path);
                         });
                     });

    engine.load(QUrl(QStringLiteral("qrc:/dogsc/qml/RecorderWindow.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *island = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QQmlComponent editorComponent(&engine, QUrl(QStringLiteral("qrc:/dogsc/qml/EditorWindow.qml")));
    std::unique_ptr<QObject> editorWindow(editorComponent.create());
    if (!editorWindow) {
        qWarning().noquote() << editorComponent.errorString();
        return 1;
    }
    recorder.setRecorderDisplayId([island] { return displayIdUnder(island); });
    QObject::connect(&editorController, &dogsc::EditorWindowController::toggleRecorderBarRequested, &app,
                     [&] {
                         if (!island)
                             return;
                         if (island->isVisible()) {
                             island->hide();
                         } else {
                             QMetaObject::invokeMethod(island, "present");
                             island->requestActivate();
                         }
                     });
    QObject::connect(&editorController, &dogsc::EditorWindowController::openShortcutsSettingsRequested, &app,
                     [&] { appShell.showSettings(QStringLiteral("shortcuts")); });
    QObject::connect(&editorController, &dogsc::EditorWindowController::sessionChanged, &app,
                     [&] {
                         if (appShell.settings())
                             appShell.settings()->setActiveProjectPackagePath(
                                 editorController.packagePath());
                     });
    const auto syncUpdateDeferral = [&] {
        if (!appShell.settings())
            return;
        const QString phase = recorder.phase();
        const bool recBusy = (phase != QLatin1String("setup") && phase != QLatin1String("recordingComplete"));
        const bool expBusy = editorController.exporter() &&
                             editorController.exporter()->isExporting();
        appShell.settings()->setUpdatePresentationDeferred(recBusy || expBusy);
    };
    QObject::connect(&recorder, &dogsc::RecorderModel::changed, &app, syncUpdateDeferral);
    if (auto *expCtrl = editorController.exporter()) {
        QObject::connect(expCtrl, &dogsc::EditorExportController::stateChanged, &app,
                         syncUpdateDeferral);
    }
    syncUpdateDeferral();
    if (!smoke && appShell.settings())
        appShell.settings()->scheduleAutomaticUpdateChecks();
    QObject::connect(&appShell, &dogsc::AppShell::quitRequested, &app, [&] {
        editorController.flushForTermination([&app](bool ok) {
            if (ok)
                app.quit();
        });
    });
    onboarding.start();
    followWorkspace();
    QMetaObject::invokeMethod(island, "present");

    const auto openOrWake = [&](const QString &payload) {
        if (!payload.isEmpty() && QFileInfo::exists(payload)) {
            editorController.presentEditor();
            editorController.handleDroppedUrls({QUrl::fromLocalFile(payload)});
            return;
        }
        auto *editorQuick = qobject_cast<QQuickWindow *>(editorWindow.get());
        if (editorController.isOpen() || (editorQuick && editorQuick->isVisible())) {
            editorController.presentEditor();
        } else {
            QMetaObject::invokeMethod(island, "present");
            if (island)
                island->requestActivate();
        }
    };
    QObject::connect(&singleInstance, &dogsc::SingleInstanceGuard::activationRequested, &app, openOrWake);
    if (auto *ai = editorController.aiAssistant(); ai && ai->bridge()) {
        ai->bridge()->setApplicationServices(&appShell, &recorder, [openOrWake]() { openOrWake({}); });
        if (!preferences || preferences->agentBridgeEnabled())
            ai->bridge()->start(0);
    }
    if (!smoke && !initialPathArg.isEmpty())
        QTimer::singleShot(0, &app, [openOrWake, initialPathArg] { openOrWake(initialPathArg); });

    // --smoke: open every popover, the memo and every settings page once;
    // QML warnings fail. On the real platform every display must also map to
    // a QScreen. DOGSC_SNAPSHOT_DIR saves each recorder surface as a PNG.
    if (app.arguments().contains(QStringLiteral("--smoke"))) {
        const QString snapshots = qEnvironmentVariable("DOGSC_SNAPSHOT_DIR");
        const auto snapshot = [&](const QString &name) {
            if (snapshots.isEmpty())
                return;
            int index = 0;
            for (QWindow *window : QGuiApplication::topLevelWindows())
                if (auto *quick = qobject_cast<QQuickWindow *>(window); quick && quick->isVisible())
                    quick->grabWindow().save(QStringLiteral("%1/recorder-%2-%3.png")
                                                 .arg(snapshots, name)
                                                 .arg(index++));
        };
        appShell.showSettings();
        const QStringList steps{QStringLiteral("recorder.microphone"), QStringLiteral("recorder.camera"),
                                QStringLiteral("recorder.system-audio"), QStringLiteral("recorder.destination")};
        for (int i = 0; i <= steps.size(); ++i)
            QTimer::singleShot(400 + 500 * i, &app, [&, i, steps] {
                if (i > 0)
                    snapshot(steps[i - 1].mid(9));
                if (i == steps.size())
                    return;
                if (auto *button = island->findChild<QQuickItem *>(steps[i]))
                    QMetaObject::invokeMethod(button, "clicked");
                else
                    warned = true;
            });
        const int afterPopovers = 400 + 500 * int(steps.size()) + 200;
        QTimer::singleShot(afterPopovers, &app, [&] {
            for (const auto *section : {"editor", "recording", "shortcuts", "ai", "permissions", "about", "general"})
                appShell.settings()->setSection(QString::fromLatin1(section));
            memo.setVisible(true);
            recorder.rollMode(1);
        });
        QTimer::singleShot(afterPopovers + 1200, &app, [&] {
            snapshot(QStringLiteral("memo"));
            memo.setVisible(false);
            recorder.rollMode(-1);
            recorder.selectCaptureSource(QStringLiteral("window"));
        });
        QTimer::singleShot(afterPopovers + 2200, &app, [&] {
            snapshot(QStringLiteral("window-selection"));
            auto *selector = recorder.selector()->windowSelector();
            if (!selector->active())
                warned = true;
            selector->cancel();
            recorder.selectCaptureSource(QStringLiteral("display"));
        });
        QTimer::singleShot(afterPopovers + 3400, &app, [&] {
            snapshot(QStringLiteral("display-selection"));
            if (recorder.selector()->source() != QLatin1String("display"))
                warned = true;
            recorder.selector()->cancel();
            recorder.selectCaptureSource(QStringLiteral("area"));
        });
        // A region drawn through the area selector's own mouse handling.
        QTimer::singleShot(afterPopovers + 4400, &app, [&] {
            for (QWindow *window : QGuiApplication::topLevelWindows()) {
                if (!window->isVisible() || window->title() != QLatin1String("DogSC Area"))
                    continue;
                const QPointF from(window->width() / 4.0, window->height() / 4.0);
                const QPointF to(window->width() * 0.75, window->height() * 0.66);
                const auto send = [window](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
                    QMouseEvent event(type, at, window->mapToGlobal(at), Qt::LeftButton, buttons, {});
                    QCoreApplication::sendEvent(window, &event);
                };
                send(QEvent::MouseButtonPress, from, Qt::LeftButton);
                send(QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
                send(QEvent::MouseMove, to, Qt::LeftButton);
                send(QEvent::MouseButtonRelease, to, Qt::NoButton);
            }
        });
        QTimer::singleShot(afterPopovers + 5400, &app, [&] {
            snapshot(QStringLiteral("area-selection"));
            if (recorder.selector()->source() != QLatin1String("area"))
                warned = true;
            recorder.selector()->cancel();
            bool screensMatch = true;
            if (QGuiApplication::platformName() == QLatin1String("windows"))
                for (const auto &display : dogsc::CaptureCatalog::displays())
                    screensMatch = screensMatch && recorder.selector()->screenFor(display.id);
            const int code = warned ? 2 : screensMatch ? 0 : 3;
            // DOGSC_SMOKE_RECORD=1 records the main display for 3 s into the
            // working folder (set DOGSC_WORKING_FOLDER to a scratch folder) and
            // checks the completion card and its keep-or-trash decision. The
            // take is left in the working folder; nothing is saved or trashed.
            const auto record = [&](int code) {
                if (code || !qEnvironmentVariableIsSet("DOGSC_SMOKE_RECORD"))
                    return app.exit(code);
                recorder.selectCaptureSource(QStringLiteral("display"));
                QTimer::singleShot(800, &app, [&] {
                    recorder.selector()->startSelectedDisplay();
                    QTimer::singleShot(3500, &app, [&] { recorder.stopRecording(); });
                });
                auto *wait = new QTimer(&app);
                wait->start(250);
                QObject::connect(wait, &QTimer::timeout, &app, [&, wait, waited = 0]() mutable {
                    waited += 250;
                    const bool complete = recorder.phaseValue() == dogsc::RecorderModel::Phase::recordingComplete;
                    if (!(complete && !recorder.completedPreviewLoading()) && waited < 30000)
                        return;
                    wait->deleteLater();
                    if (!complete) {
                        qWarning().noquote() << "smoke recording ended in" << recorder.phase() << recorder.errorMessage();
                        return app.exit(5);
                    }
                    QTimer::singleShot(1500, &app, [&] {
                        snapshot(QStringLiteral("completion"));
                        const bool previewed = !recorder.completedPreview().isEmpty();
                        for (QWindow *window : QGuiApplication::topLevelWindows())
                            if (window->isVisible() && window->title() == QStringLiteral("录制完成"))
                                QMetaObject::invokeMethod(window, "requestClose");
                        QTimer::singleShot(800, &app, [&, previewed] {
                            snapshot(QStringLiteral("completion-decision"));
                            app.exit(previewed ? 0 : 6);
                        });
                    });
                });
            };
            // DOGSC_SMOKE_ONBOARDING=1 replays the permission page with its
            // introduction, then enters DogSC and expects the island back.
            const auto onboard = [&, record](int code) {
                if (code || !qEnvironmentVariableIsSet("DOGSC_SMOKE_ONBOARDING"))
                    return record(code);
                if (!onboarding.presentManually())
                    return app.exit(7);
                QTimer::singleShot(1500, &app, [&] { snapshot(QStringLiteral("introduction")); });
                QTimer::singleShot(4400, &app, [&, record] {
                    snapshot(QStringLiteral("onboarding"));
                    const bool islandHidden = !island->isVisible();
                    onboarding.complete();
                    QTimer::singleShot(600, &app, [&, record, islandHidden] {
                        const bool back = !onboarding.visible() && island->isVisible();
                        record(islandHidden && back ? 0 : 7);
                    });
                });
            };
            // DOGSC_SMOKE_CAMERA=1 also opens the first camera's live bubble
            // (video only) and must see it go live.
            const auto cameras = recorder.cameras();
            if (!qEnvironmentVariableIsSet("DOGSC_SMOKE_CAMERA") || cameras.isEmpty())
                return onboard(code);
            recorder.selectCamera(cameras.first().toMap().value(QStringLiteral("id")).toString());
            QTimer::singleShot(4000, &app, [&, code, onboard] {
                snapshot(QStringLiteral("camera"));
                const bool live = recorder.cameraPreview()->state() == QLatin1String("live");
                recorder.selectCamera({});
                QTimer::singleShot(500, &app, [code, live, onboard] { onboard(code ? code : live ? 0 : 4); });
            });
        });
        return app.exec();
    }
    appShell.installTrayIcon();
    return app.exec();
}
