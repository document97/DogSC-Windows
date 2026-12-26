#include "app/CameraPreviewController.h"
#include "app/CaptureDeviceLifecycle.h"
#include "app/CaptureSelectionGeometry.h"
#include "app/CaptureSetupController.h"
#include "app/CaptureWindowSelector.h"
#include "app/PermissionOnboarding.h"
#include "app/RecorderControl.h"
#include "app/RecorderGlyph.h"
#include "app/RecorderModel.h"
#include "app/RecorderSurfaces.h"
#include "app/StudioPrompterController.h"
#include "platform/windows/DesktopSurfaceMask.h"
#include "platform/windows/RecordingSessionController.h"
#include "storage/ProjectStore.h"
#include <QPainter>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <thread>
using namespace dogsc;

namespace {
struct FakePresenter : CaptureSetupSelectorPresenting {
    QStringList calls;
    std::optional<quint64> token;
    std::optional<quint32> areaDisplay;
    AreaCompletion areaCompletion;
    std::optional<CaptureConfiguration> recordingPresentation;
    void startDisplay(const QVector<CaptureDisplayInfo> &displays, quint64 t) override {
        calls << QStringLiteral("display:%1").arg(displays.size());
        token = t;
    }
    void startWindow(quint64 t) override {
        calls << QStringLiteral("window");
        token = t;
    }
    void startArea(std::optional<quint32> displayId, quint64 t, AreaCompletion done) override {
        calls << QStringLiteral("area");
        token = t;
        areaDisplay = displayId;
        areaCompletion = std::move(done);
    }
    void stopAll(bool preserving) override {
        calls << (preserving ? QStringLiteral("stop:preserve") : QStringLiteral("stop"));
    }
    void beginRecordingPresentation(const CaptureConfiguration &configuration) override {
        recordingPresentation = configuration;
    }
};

CaptureDisplayInfo display(quint32 id, const QString &name) {
    CaptureDisplayInfo info;
    info.id = id;
    info.name = name;
    info.frame = QRect(0, 0, 1920, 1080);
    info.pixelSize = QSize(1920, 1080);
    info.refreshRate = 60;
    info.isPrimary = id == 1;
    return info;
}

CaptureWindowInfo window(quint32 id, const QString &title) {
    CaptureWindowInfo info;
    info.id = id;
    info.title = title;
    info.applicationName = QStringLiteral("记事本");
    info.applicationIdentifier = QStringLiteral("C:/Windows/notepad.exe");
    info.frame = QRect(10, 10, 640, 480);
    return info;
}

struct Fixture {
    FakePresenter presenter;
    QVector<CaptureDisplayInfo> displays{display(1, QStringLiteral("主显示器")),
                                         display(2, QStringLiteral("副显示器"))};
    QVector<CaptureWindowInfo> windows{window(0x100, QStringLiteral("笔记"))};
    int readinessCalls = 0;
    std::unique_ptr<CaptureSetupController> controller;
    explicit Fixture(CaptureConfiguration configuration = {}) {
        CaptureSetupProviders providers;
        providers.displays = [this] { return displays; };
        providers.windows = [this] { return windows; };
        providers.readiness = [this](int rate, CaptureCodec codec, std::optional<quint32> id) {
            ++readinessCalls;
            return CaptureReadiness::make(QSize(1920, 1080), 60, rate, codec,
                                          id ? std::optional<qint64>(qint64(id.value()) << 40)
                                             : std::nullopt);
        };
        controller = std::make_unique<CaptureSetupController>(configuration, &presenter, providers);
    }
};
} // namespace

class RecorderControlTests : public QObject {
    Q_OBJECT
  private slots:
    void configurationPreservesSupportedFrameRatesAndNormalizesUnsupportedOnes() {
        CaptureConfiguration supported;
        supported.captureFrameRate = 120;
        Fixture f(supported);
        QCOMPARE(f.controller->configuration().captureFrameRate, 120);
        for (int rate : {24, 30, 45, 60, 90, 120, 165}) {
            f.controller->setCaptureFrameRate(rate);
            QCOMPARE(f.controller->configuration().captureFrameRate, rate);
        }
        auto invalid = f.controller->configuration();
        invalid.captureFrameRate = 50;
        f.controller->replaceConfiguration(invalid);
        QCOMPARE(f.controller->configuration().captureFrameRate, 60);
    }

    void choosingADisplayConfirmsAndRequestsStart() {
        Fixture f;
        int started = 0, presentationStarted = 0, presentationEnded = 0;
        f.controller->onStartRequested = [&] { ++started; };
        f.controller->onSelectionPresentationStarted = [&](CaptureSource s) {
            QCOMPARE(s, CaptureSource::display);
            ++presentationStarted;
        };
        f.controller->onSelectionPresentationEnded = [&] { ++presentationEnded; };
        f.controller->selectSource(CaptureSource::display);
        QCOMPARE(f.presenter.calls, QStringList({"stop", "display:2"}));
        QCOMPARE(presentationStarted, 1);
        QCOMPARE(f.controller->selectedSource(), CaptureSource::display);
        QVERIFY(!f.controller->canStartRecording());

        f.presenter.onDisplaySelect(f.displays[1], *f.presenter.token);
        QVERIFY(f.controller->canStartRecording());
        QCOMPARE(f.controller->configuration().displayId, 2u);
        QCOMPARE(f.controller->configuration().displayName, QStringLiteral("副显示器"));
        QCOMPARE(started, 0);

        f.presenter.onDisplayStart(f.displays[1], *f.presenter.token);
        QCOMPARE(started, 1);
        // A double start (click + Enter) is a single request.
        f.presenter.onDisplayStart(f.displays[1], *f.presenter.token);
        QCOMPARE(started, 1);

        const auto plan = f.controller->makeRecordingPlan(QRectF(0, 0, 1920, 1080));
        QCOMPARE(plan.configuration.displayId, 2u);
        f.controller->beginRecordingPresentation(plan);
        QCOMPARE(f.presenter.recordingPresentation->displayId, 2u);
        f.controller->stopPresentation();
        QCOMPARE(presentationEnded, 1);
    }

    void callbacksFromAStaleSessionAreIgnored() {
        Fixture f;
        f.controller->selectSource(CaptureSource::display);
        const auto stale = *f.presenter.token;
        f.controller->selectSource(CaptureSource::window);
        f.presenter.onDisplaySelect(f.displays[0], stale);
        QVERIFY(!f.controller->target());
        QVERIFY(!f.controller->configuration().displayId);
        // A window callback cannot confirm into a display session either.
        f.controller->selectSource(CaptureSource::display);
        f.presenter.onWindowSelect(f.windows[0], *f.presenter.token);
        QVERIFY(!f.controller->target());
    }

    void cancellingRestoresTheBaselineTarget() {
        Fixture f;
        int focusRequests = 0;
        f.controller->onFocusRestorationRequested = [&] { ++focusRequests; };
        f.controller->selectSource(CaptureSource::display);
        f.presenter.onDisplaySelect(f.displays[0], *f.presenter.token);
        const auto confirmed = f.controller->configuration();

        f.controller->selectSource(CaptureSource::window);
        QCOMPARE(f.controller->configuration().source, CaptureSource::window);
        QVERIFY(!f.controller->target());
        f.presenter.calls.clear();
        f.presenter.onWindowCancel(*f.presenter.token);
        QCOMPARE(f.presenter.calls, QStringList({"stop:preserve"}));
        QCOMPARE(f.controller->configuration(), confirmed);
        QVERIFY(f.controller->target());
        QCOMPARE(f.controller->selectedSource(), CaptureSource::display);
        QTRY_COMPARE(focusRequests, 1);
    }

    void cancellingWithoutBaselineClearsTheTargetAndReportsTheError() {
        Fixture f;
        std::optional<QString> lastError;
        f.controller->onError = [&](const std::optional<QString> &e) { lastError = e; };
        f.controller->recorderDisplayId = [] { return std::optional<quint32>(2); };
        f.controller->selectSource(CaptureSource::area);
        QCOMPARE(f.presenter.areaDisplay, 2u);
        f.presenter.areaCompletion(*f.presenter.token,
                                   {CaptureAreaSelectionOutcomeKind::displayUnavailable, 2u, {}, {}});
        QCOMPARE(lastError, QStringLiteral("用于区域录制的显示器已断开，请重新选择。"));
        QVERIFY(!f.controller->selectedSource());
        QVERIFY(!f.controller->configuration().area);

        f.controller->recorderDisplayId = {};
        f.controller->selectSource(CaptureSource::area);
        f.presenter.areaCompletion(*f.presenter.token,
                                   {CaptureAreaSelectionOutcomeKind::displayUnavailable, {}, {}, {}});
        QCOMPARE(lastError, QStringLiteral("没有找到可用于区域录制的显示器。"));
    }

    void anAreaSelectionStartsRecordingAtOnce() {
        Fixture f;
        int started = 0;
        f.controller->onStartRequested = [&] { ++started; };
        f.controller->selectSource(CaptureSource::area);
        // Dragging publishes the area live, before it is confirmed.
        f.presenter.onAreaSelectionChanged({0.1, 0.2, 0.5, 0.5});
        QCOMPARE(f.controller->configuration().area, NormalizedRect({0.1, 0.2, 0.5, 0.5}));
        QVERIFY(!f.controller->canStartRecording());
        CaptureAreaSelectionOutcome outcome;
        outcome.kind = CaptureAreaSelectionOutcomeKind::selected;
        outcome.display = f.displays[0];
        outcome.rect = {0.25, 0.25, 0.5, 0.5};
        const int readinessBefore = f.readinessCalls;
        f.presenter.areaCompletion(*f.presenter.token, outcome);
        QCOMPARE(started, 1);
        QVERIFY(f.readinessCalls > readinessBefore);
        QCOMPARE(f.controller->configuration().displayId, 1u);
        QCOMPARE(f.controller->configuration().area, outcome.rect);
    }

    void windowSelectionUsesThePickerLabelAndCanBeUnlocked() {
        Fixture f;
        auto configuration = f.controller->configuration();
        configuration.systemAudioScope = SystemAudioScope::selectedApplication;
        f.controller->replaceConfiguration(configuration);
        f.controller->selectSource(CaptureSource::window);
        QCOMPARE(f.controller->availableWindows().size(), 1);
        f.presenter.onWindowSelect(f.windows[0], *f.presenter.token);
        const auto &c = f.controller->configuration();
        QCOMPARE(c.windowId, 0x100u);
        QCOMPARE(c.windowName, QStringLiteral("记事本 · 笔记"));
        QCOMPARE(c.selectedApplicationName, QStringLiteral("记事本"));
        QCOMPARE(c.systemAudioScope, SystemAudioScope::selectedApplication);
        f.presenter.onWindowUnlock(*f.presenter.token);
        QVERIFY(!f.controller->target());
        QVERIFY(!f.controller->configuration().windowId);
        QCOMPARE(f.controller->selectedSource(), CaptureSource::window);
        // Leaving window capture drops the per-application audio scope.
        f.controller->selectSource(CaptureSource::display);
        QCOMPARE(f.controller->configuration().systemAudioScope, SystemAudioScope::all);
    }

    void windowListFailureIsReported() {
        Fixture f;
        std::optional<QString> lastError;
        f.controller->onError = [&](const std::optional<QString> &e) { lastError = e; };
        CaptureSetupProviders providers;
        providers.displays = [] { return QVector<CaptureDisplayInfo>(); };
        providers.windows = []() -> QVector<CaptureWindowInfo> {
            throw std::runtime_error("拒绝访问");
        };
        CaptureSetupController controller({}, &f.presenter, providers);
        controller.onError = f.controller->onError;
        controller.selectSource(CaptureSource::window);
        QCOMPARE(lastError, QStringLiteral("读取窗口列表失败：拒绝访问"));
    }

    void startThatDidNotProceedKeepsTheTarget() {
        Fixture f;
        int focusRequests = 0;
        f.controller->onFocusRestorationRequested = [&] { ++focusRequests; };
        f.controller->selectSource(CaptureSource::display);
        f.presenter.onDisplayStart(f.displays[0], *f.presenter.token);
        f.controller->recordingStartDidNotProceed();
        QVERIFY(f.controller->canStartRecording());
        QTRY_COMPARE(focusRequests, 1);
        // Without a pending start request this is a no-op.
        f.controller->recordingStartDidNotProceed();
        QTest::qWait(20);
        QCOMPARE(focusRequests, 1);
    }

    void resetInvalidatesTheSessionBeforeClosingPickers() {
        Fixture f;
        f.controller->selectSource(CaptureSource::display);
        const auto token = *f.presenter.token;
        f.controller->reset();
        f.presenter.onDisplaySelect(f.displays[0], token);
        QVERIFY(!f.controller->target());
        QVERIFY(!f.controller->selectedSource());
    }

    void deviceSettersFollowTheOriginal() {
        Fixture f;
        CaptureInputDeviceInfo camera{QStringLiteral("cam-1"), QStringLiteral("USB 摄像头"), true};
        f.controller->setCameraCaptureResolution(CameraCaptureResolution{1280, 720});
        QVERIFY(!f.controller->configuration().cameraCaptureResolution);
        f.controller->setCamera(camera);
        f.controller->setCameraCaptureResolution(CameraCaptureResolution{1280, 720});
        QVERIFY(f.controller->configuration().recordsCamera);
        // Same device keeps the resolution; another device resets it.
        f.controller->setCamera(camera);
        QVERIFY(f.controller->configuration().cameraCaptureResolution);
        f.controller->setCamera(CaptureInputDeviceInfo{QStringLiteral("cam-2"), QStringLiteral("B"), false});
        QVERIFY(!f.controller->configuration().cameraCaptureResolution);
        QVERIFY(!f.controller->clearCamera(QStringLiteral("cam-1")));
        QVERIFY(f.controller->clearCamera(QStringLiteral("cam-2")));
        QVERIFY(!f.controller->configuration().recordsCamera);

        f.controller->setMicrophone(CaptureInputDeviceInfo{QStringLiteral("mic"), QStringLiteral("麦克风"), true});
        QVERIFY(f.controller->configuration().recordsMicrophone);
        QVERIFY(f.controller->clearMicrophone(QStringLiteral("mic")));
        QVERIFY(!f.controller->configuration().microphoneDeviceName);

        f.controller->setSystemAudio(false);
        QVERIFY(!f.controller->configuration().recordsSystemAudio);
        f.controller->setSurfaceVisibility(true, std::nullopt);
        QVERIFY(f.controller->configuration().hidesDesktopFiles);
        QVERIFY(!f.controller->configuration().hidesDock);
        const int before = f.readinessCalls;
        f.controller->setCaptureCodec(CaptureCodec::h264);
        f.controller->setResolutionLimit(CaptureResolutionLimit::fullHD);
        QCOMPARE(f.readinessCalls, before + 2);
        QCOMPARE(f.controller->readiness().captureCodec, CaptureCodec::h264);
    }

    void changedIsEmittedOnlyForRealChanges() {
        Fixture f;
        QSignalSpy spy(f.controller.get(), &CaptureSetupController::changed);
        f.controller->setSystemAudio(true);
        QCOMPARE(spy.count(), 0);
        f.controller->setSystemAudio(false);
        QCOMPARE(spy.count(), 1);
    }

    void startAvailabilityWaitsForTheCamera() {
        QCOMPARE(startAvailability(false, RecorderCameraReadiness::ready),
                 RecorderStartAvailability::needsCaptureTarget);
        QCOMPARE(startAvailability(true, cameraReadiness(true, std::nullopt)),
                 RecorderStartAvailability::preparingCamera);
        QCOMPARE(startAvailability(true, cameraReadiness(true, CameraRuntimeFormat{1280, 720, 30})),
                 RecorderStartAvailability::ready);
        QCOMPARE(startAvailability(true, cameraReadiness(false, std::nullopt)),
                 RecorderStartAvailability::ready);
    }

    void inputDevicesResolveOnlyWithinTheirIdentity() {
        const QVector<CaptureInputDeviceInfo> devices{
            {QStringLiteral("a"), QStringLiteral("A"), false},
            {QStringLiteral("b"), QStringLiteral("B"), true}};
        QCOMPARE(resolveInputDevice(CaptureInputDeviceRole::camera, QStringLiteral("a"), devices).id,
                 QStringLiteral("a"));
        QCOMPARE(resolveInputDevice(CaptureInputDeviceRole::camera, std::nullopt, devices).id,
                 QStringLiteral("b"));
        try {
            resolveInputDevice(CaptureInputDeviceRole::microphone, QStringLiteral("gone"), devices);
            QFAIL("an exact request never falls back");
        } catch (const CaptureInputDeviceResolutionError &e) {
            QCOMPARE(QString::fromUtf8(e.what()), QStringLiteral("所选麦克风已断开或不可用，请重新选择。"));
        }
        try {
            resolveInputDevice(CaptureInputDeviceRole::camera, std::nullopt, {devices[0]});
            QFAIL("no default device");
        } catch (const CaptureInputDeviceResolutionError &e) {
            QCOMPARE(QString::fromUtf8(e.what()), QStringLiteral("没有找到可用的摄像头。"));
        }
    }

    void displayResolutionNeverDegradesARequestedId() {
        const QVector<CaptureDisplayInfo> displays{display(1, "A"), display(2, "B")};
        const auto id = [](const CaptureDisplayInfo &d) { return std::optional<quint32>(d.id); };
        QVERIFY(!resolveCaptureDisplay(std::optional<quint32>(9), displays, id, 1u));
        QCOMPARE(resolveCaptureDisplay(std::optional<quint32>(2), displays, id, 1u)->id, 2u);
        QCOMPARE(resolveCaptureDisplay(std::nullopt, displays, id, 2u)->id, 2u);
        QCOMPARE(resolveCaptureDisplay(std::nullopt, displays, id, 7u)->id, 1u);
    }

    void markersIgnoreRepeatsAndNumberSequentially() {
        QVector<RecordingMarker> markers;
        QVERIFY(appendRecordingMarker(markers, 1.0));
        QVERIFY(!appendRecordingMarker(markers, 1.2));
        QVERIFY(appendRecordingMarker(markers, 1.31));
        QVERIFY(!appendRecordingMarker(markers, std::numeric_limits<double>::quiet_NaN()));
        QCOMPARE(markers.size(), 2);
        QCOMPARE(markers[0].number, 1);
        QCOMPARE(markers[1].number, 2);
        QVERIFY(markers[0].id != markers[1].id);
    }

    void deviceGenerationsRejectSupersededWork() {
        CaptureDeviceGenerationState state;
        const auto first = state.begin(CaptureDeviceOperationDomain::camera);
        const auto microphone = state.begin(CaptureDeviceOperationDomain::microphone);
        QVERIFY(state.isCurrent(first));
        const auto second = state.begin(CaptureDeviceOperationDomain::camera);
        QVERIFY(!state.isCurrent(first));
        QVERIFY(state.isCurrent(second));
        QVERIFY(state.isCurrent(microphone));
    }

    void deviceLifecycleRefreshesInABurstAndStopsCleanly() {
        int refreshes = 0;
        CaptureDeviceLifecycle lifecycle([&] { ++refreshes; }, {0, 10, 10});
        lifecycle.start();
        QVERIFY(lifecycle.isObserving());
        QCOMPARE(refreshes, 1);
        lifecycle.scheduleCatalogRefresh();
        QTRY_COMPARE(refreshes, 4);
        QTest::qWait(40);
        QCOMPARE(refreshes, 4);
        // A queued notification from an old session is rejected.
        lifecycle.connectionChanged(999);
        QTest::qWait(30);
        QCOMPARE(refreshes, 4);
        lifecycle.scheduleCatalogRefresh();
        lifecycle.stop();
        QTest::qWait(40);
        QCOMPARE(refreshes, 4);
        QVERIFY(!lifecycle.isObserving());
    }
    void qualityWarningNeedsABurstOrTwoWindowsAndClearsAfterFive() {
        RecordingQualityWarningMonitor monitor;
        FrameRateMeasurement m;
        const auto step = [&](qint64 delivered, qint64 dropped) {
            m.elapsed += 1;
            m.deliveredFrames += delivered;
            m.writerDroppedFrames += dropped;
            monitor.consume(m, false);
        };
        step(60, 0);
        step(59, 1); // one isolated drop: diagnostics only
        QVERIFY(!monitor.warning());
        step(60, 0);
        step(57, 3); // a burst
        QVERIFY(monitor.warning());
        QCOMPARE(monitor.warning()->title, QStringLiteral("画面写入出现丢帧"));
        QCOMPARE(monitor.warning()->recentDroppedFramesText, QStringLiteral("最近 1.0 秒明确丢弃 3 帧"));
        QCOMPARE(monitor.warning()->droppedFramesText, QStringLiteral("本次录制累计明确丢弃 4 帧"));
        for (int i = 0; i < 4; ++i)
            step(60, 0);
        QVERIFY(monitor.warning());
        step(60, 0);
        QVERIFY(!monitor.warning());
        step(59, 1);
        step(59, 1); // drops in two windows in a row
        QVERIFY(monitor.warning());
        monitor.consume(std::nullopt, false);
        QVERIFY(!monitor.warning());
    }

    void automaticTitlesNameTheSource() {
        CaptureConfiguration c;
        const QDateTime at(QDate(2026, 11, 1), QTime(9, 30, 5));
        QCOMPARE(RecordingProjectNaming::title(c, at), QStringLiteral("屏幕 · 2026-11-01 09-30-05"));
        c.source = CaptureSource::window;
        c.windowName = QStringLiteral("记事本 · 笔记");
        QCOMPARE(RecordingProjectNaming::title(c, at), QStringLiteral("记事本 · 笔记 · 2026-11-01 09-30-05"));
        c.selectedApplicationName = QStringLiteral(" 记事本 ");
        QCOMPARE(RecordingProjectNaming::title(c, at), QStringLiteral("记事本 · 2026-11-01 09-30-05"));
        c.source = CaptureSource::area;
        QVERIFY(RecordingProjectNaming::isAutomaticTitle(QStringLiteral(" 区域 · 2026-11-01 09-30-05 "), c, at));
    }

    void islandResizesAroundItsCentreAndStaysOnScreen() {
        const QRect screen(0, 0, 1920, 1040);
        QCOMPARE(RecorderWindowPolicy::panelFrame(QRectF(800, 500, 374, 56), {240, 48}, screen),
                 QRect(867, 504, 240, 48));
        QCOMPARE(RecorderWindowPolicy::panelFrame(QRectF(1800, 1020, 374, 56), {374, 56}, screen),
                 QRect(1546, 984, 374, 56));
        QCOMPARE(RecorderWindowPolicy::panelFrame(QRectF(-100, -10, 100, 20), {374, 56}, std::nullopt),
                 QRect(-237, -28, 374, 56));
        // A popover goes below its anchor, or above it near the bottom edge.
        QCOMPARE(RecorderWindowPolicy::popoverFrame(QRect(500, 100, 44, 44), 290, 200, screen),
                 QRect(376, 160, 290, 200));
        QCOMPARE(RecorderWindowPolicy::popoverFrame(QRect(1900, 980, 44, 44), 290, 200, screen),
                 QRect(1618, 764, 290, 200));
        // The memo sits above the island, right-aligned, unless saved.
        const QRect island(800, 900, 374, 56);
        QCOMPARE(RecorderWindowPolicy::memoFrame(std::nullopt, island, screen), QRect(784, 466, 390, 420));
        // A saved frame too small to use falls back; an oversized one is clamped.
        QCOMPARE(RecorderWindowPolicy::memoFrame(QRect(10, 10, 2000, 100), island, screen),
                 QRect(784, 466, 390, 420));
        QCOMPARE(RecorderWindowPolicy::memoFrame(QRect(10, 10, 2000, 300), island, screen),
                 QRect(12, 12, 760, 300));
        QCOMPARE(RecorderWindowPolicy::memoFrame(QRect(100, 100, 500, 500), island, screen),
                 QRect(100, 100, 500, 500));
    }

    void memoStoreClampsSavesAndReturnsAfterSelection() {
        QTemporaryDir dir;
        QSettings store(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        {
            RecorderMemoStore memo(&preferences);
            QVERIFY(memo.editing());
            QCOMPARE(memo.fontSize(), 18.0);
            memo.setFontSize(2);
            QCOMPARE(memo.fontSize(), 8.0);
            memo.setFontSize(100);
            QCOMPARE(memo.fontSize(), 40.0);
            memo.setOpacity(0.1);
            QCOMPARE(memo.opacity(), 0.55);
            memo.setText(QStringLiteral("开场白"));
            QTRY_COMPARE(preferences.value("recorder.memo.text").toString(), QStringLiteral("开场白"));
            memo.setVisible(true);
            memo.suspendForSelection();
            QVERIFY(!memo.visible());
            memo.resumeAfterSelection();
            QVERIFY(memo.visible());
            memo.setVisible(false);
            memo.resumeAfterSelection(); // closed by the user: stays closed
            QVERIFY(!memo.visible());
        }
        RecorderMemoStore reopened(&preferences);
        QCOMPARE(reopened.text(), QStringLiteral("开场白"));
        QCOMPARE(reopened.fontSize(), 40.0);
        QVERIFY(reopened.editing());
    }

    void everyIslandGlyphDrawsInsideTheGrid() {
        QVERIFY(RecorderGlyph::kinds().size() >= 30);
        for (const auto &kind : RecorderGlyph::kinds()) {
            const auto shape = RecorderGlyph::shape(kind);
            QVERIFY2(!shape.stroke.isEmpty() || !shape.fill.isEmpty(), qPrintable(kind));
            const QRectF bounds = shape.stroke.boundingRect().united(shape.fill.boundingRect());
            QVERIFY2(bounds.left() >= 0 && bounds.top() >= 0 && bounds.right() <= 18 && bounds.bottom() <= 18,
                     qPrintable(kind));
            QImage image(36, 36, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            RecorderGlyph item;
            item.setKind(kind);
            item.setSize(QSizeF(36, 36));
            QPainter painter(&image);
            item.paint(&painter);
            painter.end();
            bool drawn = false;
            for (int y = 0; y < 36 && !drawn; ++y)
                for (int x = 0; x < 36 && !drawn; ++x)
                    drawn = qAlpha(image.pixel(x, y)) > 0;
            QVERIFY2(drawn, qPrintable(kind));
        }
    }

    void recorderModelDrivesSetupFromPreferencesAndDevices() {
        QTemporaryDir dir;
        QSettings store(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        preferences.setValue(CaptureDevicePreferenceKey::systemAudioEnabled, false);
        preferences.setValue(CaptureDevicePreferenceKey::microphoneEnabled, true);
        preferences.setValue(CaptureDevicePreferenceKey::microphoneId, QStringLiteral("mic-2"));
        preferences.setValue(CaptureDevicePreferenceKey::cameraEnabled, true);
        preferences.setValue(CaptureDevicePreferenceKey::cameraId, QStringLiteral("cam-1"));
        preferences.setValue("recorder.capture-mode", "area");
        QVector<CaptureInputDeviceInfo> cameras{{"cam-1", "USB 摄像头", true}};
        QVector<CaptureInputDeviceInfo> microphones{{"mic-1", "阵列麦克风", true}, {"mic-2", "耳机", false}};
        QStringList monitored;
        std::optional<CameraRuntimeFormat> nextFormat = CameraRuntimeFormat{1280, 720, 30};
        RecorderModel::Dependencies d;
        d.registersMarkerHotKey = false;
        d.cameras = [&] { return cameras; };
        d.microphones = [&] { return microphones; };
        d.cameraResolutions = [](const QString &) {
            return QVector<CameraCaptureResolution>{{1920, 1080}, {1280, 720}};
        };
        d.cameraFormatProbe = [&](const QString &, std::optional<CameraCaptureResolution>) { return nextFormat; };
        d.startMicrophoneMonitoring = [&](const QString &id) { monitored << id; };
        d.stopMicrophoneMonitoring = [&](const QString &) { monitored << QStringLiteral("stop"); };
        d.microphoneLevel = [] { return 0.5; };
        d.setup.displays = [] { return QVector<CaptureDisplayInfo>{display(1, "主显示器")}; };
        d.setup.windows = [] { return QVector<CaptureWindowInfo>(); };
        d.setup.readiness = [](int rate, CaptureCodec codec, std::optional<quint32>) {
            return CaptureReadiness::make(QSize(1920, 1080), 30, rate, codec, std::nullopt);
        };
        d.deviceRefreshDelaysMs = {0};
        RecorderModel model(&preferences, dir.filePath("work"), d);
        QCOMPARE(model.mode(), QStringLiteral("area"));
        QVERIFY(!model.configuration().recordsSystemAudio);
        // The first catalog read restores the preferred camera and microphone.
        QTRY_VERIFY(model.configuration().recordsCamera);
        QCOMPARE(model.configuration().cameraDeviceId, QStringLiteral("cam-1"));
        QTRY_COMPARE(model.configuration().microphoneDeviceId, QStringLiteral("mic-2"));
        QTRY_COMPARE(monitored.value(0), QStringLiteral("mic-2"));
        QTRY_VERIFY(model.microphoneLevel() > 0.4);
        QTRY_COMPARE(model.cameraResolutions().size(), 2);
        QTRY_COMPARE(model.cameraFormatLabel(), QStringLiteral("720p · 16:9 · 30.0 FPS"));
        QCOMPARE(model.frameRateWarning(),
                 QStringLiteral("目标为 60 FPS，但显示器当前仅报告 30 Hz；录制会保留实际帧率，不会补帧冒充。"));

        // Rolling the wheel skips device capture and remembers the mode.
        model.rollMode(1);
        QCOMPARE(model.mode(), QStringLiteral("display"));
        model.rollMode(-1);
        model.rollMode(-1);
        QCOMPARE(model.mode(), QStringLiteral("window"));
        QCOMPARE(preferences.value("recorder.capture-mode").toString(), QStringLiteral("window"));

        // Start needs a target, then a live camera format.
        QCOMPARE(model.startAvailabilityName(), QStringLiteral("needsCaptureTarget"));
        model.selectCaptureSource(QStringLiteral("display"));
        model.selector()->chooseDisplay(1);
        QCOMPARE(model.startAvailabilityName(), QStringLiteral("ready"));
        nextFormat.reset();
        model.selectCameraCaptureResolution(1920, 1080);
        QCOMPARE(model.startAvailabilityName(), QStringLiteral("preparingCamera"));
        QCOMPARE(model.configuration().cameraCaptureResolution, CameraCaptureResolution({1920, 1080}));

        // A disconnected camera clears itself on the next catalog read.
        cameras.clear();
        model.refreshCaptureDevices();
        QTRY_VERIFY(!model.configuration().recordsCamera);
        QCOMPARE(model.startAvailabilityName(), QStringLiteral("ready"));
        // Turning the microphone off is remembered and stops its meter.
        model.setDefaultMicrophoneRecordingEnabled(false);
        QVERIFY(!model.configuration().recordsMicrophone);
        QVERIFY(!preferences.defaultMicrophoneEnabled());
        QTRY_COMPARE(monitored.last(), QStringLiteral("stop"));
        model.setDefaultSystemAudioRecordingEnabled(true, QStringLiteral("all"));
        QVERIFY(model.configuration().recordsSystemAudio);
        QCOMPARE(preferences.value(CaptureDevicePreferenceKey::systemAudioScope).toString(),
                 QStringLiteral("全部系统声音"));
        model.setCaptureCodec(QStringLiteral("H.264"));
        model.setResolutionLimit(QStringLiteral("最高 1080p"));
        QCOMPARE(model.configurationMap().value("captureCodec").toString(), QStringLiteral("H.264"));
        QCOMPARE(model.configuration().captureResolutionLimit, CaptureResolutionLimit::fullHD);
        QThreadPool::globalInstance()->waitForDone();
    }

    void setupErrorsBecomeADialogWithTheirRecovery() {
        QTemporaryDir dir;
        QSettings store(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        RecorderModel::Dependencies d;
        d.registersMarkerHotKey = false;
        d.cameras = [] { return QVector<CaptureInputDeviceInfo>(); };
        d.microphones = [] { return QVector<CaptureInputDeviceInfo>(); };
        d.setup.displays = [] { return QVector<CaptureDisplayInfo>(); };
        d.setup.windows = [] { return QVector<CaptureWindowInfo>(); };
        d.setup.readiness = [](int, CaptureCodec, std::optional<quint32>) { return CaptureReadiness(); };
        RecorderModel model(&preferences, dir.filePath("work"), d);
        AppDialogPresenter dialogs;
        model.setDialogPresenter(&dialogs);
        QString opened;
        model.openPrivacySettings = [&](const QString &pane) { opened = pane; };

        model.startRecording();
        QCOMPARE(model.errorMessage(), QStringLiteral("请先选择显示器、窗口、区域或设备。"));
        QTRY_VERIFY(dialogs.active());
        QCOMPARE(dialogs.current().value("title").toString(), QStringLiteral("操作未完成"));
        QVERIFY(dialogs.choose(QStringLiteral("acknowledge")));
        QVERIFY(model.errorMessage().isEmpty());

        model.setErrorMessage(QStringLiteral("没有摄像头采集权限。"));
        QCOMPARE(model.errorRecovery(), QStringLiteral("camera"));
        QTRY_VERIFY(dialogs.active());
        QVERIFY(dialogs.choose(QStringLiteral("settings")));
        QCOMPARE(opened, QStringLiteral("webcam"));
        model.setErrorMessage(QStringLiteral("没有麦克风权限。"));
        QCOMPARE(model.errorRecovery(), QStringLiteral("microphone"));
        model.setErrorMessage(QStringLiteral("保存目录不可用：X"));
        QCOMPARE(model.errorRecovery(), QStringLiteral("projectFolder"));
        // Recording-only actions do nothing outside a take.
        model.confirmAbandon(QStringLiteral("discard"));
        model.addRecordingMarker();
        QCOMPARE(model.markerCount(), 0);
    }
    void selectionCardsSitBelowAboveOrInsideTheTarget() {
        namespace G = CaptureSelectionGeometry;
        const QRectF screen(0, 0, 1920, 1080);
        QCOMPARE(G::windowCardFrame({400, 200, 800, 500}, screen), QRectF(582, 714, 436, 60));
        QCOMPARE(G::windowCardFrame({400, 500, 800, 560}, screen), QRectF(582, 426, 436, 60));
        QCOMPARE(G::windowCardFrame({0, 0, 1920, 1080}, screen), QRectF(742, 22, 436, 60));
        QCOMPARE(G::windowCardFrame({1800, 200, 100, 100}, screen), QRectF(1464, 314, 436, 60));
        QCOMPARE(G::keyScreenIndex({2500, 10}, {{0, 0, 1920, 1080}, {1920, 0, 1920, 1080}}), 1);
        QCOMPARE(G::keyScreenIndex({-50, 10}, {{0, 0, 1920, 1080}}), 0);
        QCOMPARE(G::largestIntersectionIndex({1800, 0, 400, 300}, {{0, 0, 1920, 1080}, {1920, 0, 1920, 1080}}), 1);
        QVERIFY(!G::largestIntersectionIndex({5000, 0, 10, 10}, {{0, 0, 1920, 1080}}));
        QCOMPARE(G::areaInterfaceScale(screen), 1.0);
        QCOMPARE(G::areaToolbarScale(screen), 0.85);
        const QRectF bar = G::areaToolbarFrame({600, 300, 400, 300}, screen, 0.85);
        QCOMPARE(bar.top(), 600 + 14 * 0.85);
        QCOMPARE(bar.width(), 642 * 0.85);
        QCOMPARE(G::areaToolbarFrame({600, 300, 400, 760}, screen, 1).top(), 300 - 14 - 60.0);
    }

    void areaRegionsFollowTheOriginalDragRules() {
        namespace G = CaptureSelectionGeometry;
        const QRectF screen(0, 0, 1000, 800);
        QCOMPARE(G::dragRect({100, 100}, {300, 250}, std::nullopt, screen), QRectF(100, 100, 200, 150));
        QCOMPARE(G::dragRect({300, 250}, {100, 100}, std::nullopt, screen), QRectF(100, 100, 200, 150));
        // A preset grows the short side, then stays on screen.
        QCOMPARE(G::dragRect({100, 100}, {260, 110}, 2.0, screen), QRectF(100, 100, 160, 80));
        QCOMPARE(G::dragRect({900, 100}, {1200, 900}, std::nullopt, screen), QRectF(900, 100, 100, 700));
        const QRectF region(200, 200, 400, 300);
        QCOMPARE(G::resizedRect(region, G::AreaHandle::left, {650, 0}, std::nullopt, screen),
                 QRectF(576, 200, 24, 300));
        QCOMPARE(G::resizedRect(region, G::AreaHandle::bottom, {0, 2000}, std::nullopt, screen),
                 QRectF(200, 200, 400, 600));
        QCOMPARE(G::resizedRect(region, G::AreaHandle::topLeft, {100, 150}, std::nullopt, screen),
                 QRectF(100, 150, 500, 350));
        QCOMPARE(G::movedRect(region, {900, -40}, screen), QRectF(600, 0, 400, 300));
        QCOMPARE(G::handleNear({205, 495}, region, 1), G::AreaHandle::bottomLeft);
        QCOMPARE(G::handleNear({400, 200}, region, 1), G::AreaHandle::top);
        QVERIFY(!G::handleNear({400, 350}, region, 1));
        const QRectF square = G::aspectRect(1, region, screen);
        QCOMPARE(square.width(), square.height());
        QCOMPARE(square.center(), QPointF(400, 350));
        const QRectF centred = G::centeredRect(16.0 / 9, screen);
        QCOMPARE(centred.center().toPoint(), QPoint(500, 400));
        QVERIFY(std::abs(centred.width() / centred.height() - 16.0 / 9) < 0.02);
        QCOMPARE(G::manualRect(801, 600, 2, region, screen), QRectF(200, 200, 400, 300));
        QVERIFY(!G::manualRect(63, 600, 1, region, screen));
        QVERIFY(!G::manualRect(4000, 600, 2, region, screen));
        const auto n = G::normalized({250, 200, 500, 400}, screen);
        QCOMPARE(n.x, 0.25);
        QCOMPARE(n.y, 0.25);
        QCOMPARE(G::denormalized(n, screen), QRectF(250, 200, 500, 400));
    }

    void displaySelectionFramesOneDisplayAndCancelsWhenItsScreenGoes() {
        CaptureDisplayInfo main;
        main.id = 1;
        main.name = QStringLiteral("内置显示器");
        main.isPrimary = true;
        main.pixelSize = QSize(2560, 1600);
        CaptureDisplayInfo side = main;
        side.id = 2;
        side.name = QStringLiteral("DELL U2720Q");
        side.isPrimary = false;
        RecorderSelectorBridge bridge;
        QVector<quint32> selected, started;
        QVector<quint64> cancelled;
        bridge.onDisplaySelect = [&](const CaptureDisplayInfo &d, quint64) { selected << d.id; };
        bridge.onDisplayStart = [&](const CaptureDisplayInfo &d, quint64) { started << d.id; };
        bridge.onDisplayCancel = [&](quint64 token) { cancelled << token; };

        // One display: framed at once, so the take can start straight away.
        bridge.startDisplay({main}, 11);
        QVERIFY(!bridge.selectedDisplayId().isValid());
        QTRY_COMPARE(selected, QVector<quint32>{1});
        QCOMPARE(bridge.selectedDisplayId().toUInt(), 1u);
        bridge.startSelectedDisplay();
        QCOMPARE(started, QVector<quint32>{1});

        // Two displays: nothing is chosen until a click.
        selected.clear();
        started.clear();
        bridge.startDisplay({main, side}, 12);
        QCoreApplication::processEvents();
        QVERIFY(selected.isEmpty());
        bridge.startSelectedDisplay();
        QVERIFY(started.isEmpty());
        bridge.chooseDisplay(2);
        QCOMPARE(bridge.selectedDisplayId().toUInt(), 2u);

        // A new screen joins the list; the choice stays.
        CaptureDisplayInfo third = side;
        third.id = 3;
        QVector<CaptureDisplayInfo> connected{main, side, third};
        bridge.displaysProvider = [&] { return connected; };
        bridge.refreshDisplays();
        QCOMPARE(bridge.displays().size(), 3);
        QVERIFY(cancelled.isEmpty());
        // The chosen screen leaves: cancel, never fall back to another one.
        connected = {main, third};
        bridge.refreshDisplays();
        QCOMPARE(cancelled, QVector<quint64>{12});
        QVERIFY(started.isEmpty());
    }
    void permissionPageShowsOnceThenOnlyAsAReview() {
        QTemporaryDir dir;
        QSettings store(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        {
            PermissionOnboarding first(&preferences);
            QSignalSpy presented(&first, &PermissionOnboarding::presentRequested);
            QSignalSpy finished(&first, &PermissionOnboarding::finished);
            first.start();
            QVERIFY(first.gate() && first.visible() && first.ready() && !first.review());
            QCOMPARE(presented.size(), 1);
            QCOMPARE(presented.first().first().toBool(), true);
            QVERIFY(!first.presentManually()); // already showing
            first.markIntroductionSeen();
            QVERIFY(!first.playsIntroduction());
            // Recording phases never show the required page.
            first.setRecorderPhase(QStringLiteral("preparing"));
            QVERIFY(!first.visible());
            first.complete();
            QCOMPARE(finished.size(), 0);
            first.setRecorderPhase(QStringLiteral("setup"));
            QVERIFY(first.visible());
            QCOMPARE(presented.size(), 2);
            first.complete();
            QCOMPARE(finished.size(), 1);
            QCOMPARE(finished.first().first().toBool(), false);
            QVERIFY(!first.visible() && first.completed());
        }
        QVERIFY(store.value(PermissionOnboarding::completedKey).toBool());
        QVERIFY(store.value(PermissionOnboarding::introductionSeenKey).toBool());

        PermissionOnboarding later(&preferences);
        QSignalSpy presented(&later, &PermissionOnboarding::presentRequested);
        QSignalSpy finished(&later, &PermissionOnboarding::finished);
        later.start();
        QVERIFY(!later.visible());
        QCOMPARE(presented.size(), 0);
        // The replay always plays the introduction and ends with 完成.
        QVERIFY(later.presentManually());
        QVERIFY(later.review() && later.visible() && !later.gate());
        QCOMPARE(presented.last().first().toBool(), true);
        later.complete();
        QCOMPARE(finished.last().first().toBool(), true);
        QVERIFY(!later.visible());
        // Closing the window ends a review; starting to record does too.
        QVERIFY(later.presentManually());
        later.dismiss();
        QVERIFY(!later.visible());
        QCOMPARE(finished.size(), 2);
        QVERIFY(later.presentManually());
        later.setRecorderPhase(QStringLiteral("preparing"));
        QVERIFY(!later.visible() && !later.review());
        QVERIFY(!later.presentManually());
        later.setRecorderPhase(QStringLiteral("setup"));
        // A screen capture that goes away brings the required page back.
        later.screenCaptureAvailable = [] { return false; };
        later.refresh();
        QVERIFY(later.gate() && !later.ready());
        later.complete();
        QVERIFY(later.visible());
        QVERIFY(!store.value(PermissionOnboarding::completedKey).toBool());
    }
    void smokeRunsLeaveThePermissionPreferencesAlone() {
        QTemporaryDir dir;
        QSettings store(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&store);
        PermissionOnboarding smoke(&preferences, false);
        smoke.start();
        QVERIFY(!smoke.visible());
        QVERIFY(smoke.presentManually());
        smoke.markIntroductionSeen();
        smoke.complete();
        QVERIFY(!store.contains(PermissionOnboarding::completedKey));
        QVERIFY(!store.contains(PermissionOnboarding::introductionSeenKey));
    }
    void completionMetadataShowsDurationAndSize() {
        CompletionPreview preview;
        QCOMPARE(preview.metadata(), QStringLiteral("屏幕录制"));
        preview.duration = 2.9;
        QCOMPARE(preview.metadata(), QStringLiteral("00:02"));
        preview.duration = 3725;
        preview.size = QSize(2880, 1800);
        QCOMPARE(preview.metadata(), QStringLiteral("62:05 · 2880 × 1800"));
        preview.duration = std::numeric_limits<double>::quiet_NaN();
        QCOMPARE(preview.metadata(), QStringLiteral("2880 × 1800"));
        preview.duration = -1;
        preview.size.reset();
        QCOMPARE(preview.metadata(), QStringLiteral("00:00"));
    }
    void cameraPreviewFramesAreSmallAndChooseAModestFormat() {
        // 1080p NV12 becomes at most 480 wide; white, black and a red pixel
        // keep their colours.
        const int w = 1920, h = 1080;
        QByteArray nv12(w * h * 3 / 2, char(16));
        std::fill(nv12.begin() + w * h, nv12.end(), char(128));
        std::fill(nv12.begin(), nv12.begin() + w, char(235));
        const QImage image = CameraPreviewFrames::fromNv12(
            reinterpret_cast<const uchar *>(nv12.constData()), w, w, h);
        QCOMPARE(image.size(), QSize(480, 270));
        QCOMPARE(QColor(image.pixel(10, 0)), QColor(255, 255, 255));
        QCOMPARE(QColor(image.pixel(10, 100)), QColor(0, 0, 0));
        QByteArray red(4 * 4 * 3 / 2, char(81));
        red[16] = char(90);
        red[17] = char(240);
        const QColor reddish = QColor(CameraPreviewFrames::fromNv12(
                                          reinterpret_cast<const uchar *>(red.constData()), 4, 4, 4)
                                          .pixel(0, 0));
        QVERIFY(reddish.red() > 230 && reddish.green() < 20 && reddish.blue() < 20);
        QVERIFY(CameraPreviewFrames::fromNv12(nullptr, 4, 4, 4).isNull());

        using CameraPreviewFrames::preferredFormatIndex;
        QCOMPARE(preferredFormatIndex({{3840, 2160}, {1920, 1080}, {1280, 720}, {1080, 1920}}), 1);
        // Nothing within the 1080p class: the largest landscape format.
        QCOMPARE(preferredFormatIndex({{3840, 2160}, {2560, 1440}}), 0);
        QCOMPARE(preferredFormatIndex({{720, 1280}, {1080, 1920}}), 1);
        QCOMPARE(preferredFormatIndex({{1920, 1080}, {3840, 2160}}, false), 1);
        QVERIFY(!preferredFormatIndex({{0, 0}}));

        // A landscape picture inside a portrait buffer is scaled past its bars.
        QCOMPARE(CameraPreviewImage::correctionScale({1280, 720}), 1.0);
        QVERIFY(qFuzzyCompare(CameraPreviewImage::correctionScale({1080, 1920}), 1920.0 / 1080 * 1.04));
        const QRectF fill = CameraPreviewImage::fillRect({480, 270}, {240, 240}, {1920, 1080});
        QVERIFY(qFuzzyCompare(fill.height(), 240 * 1.1));
        QVERIFY(qFuzzyCompare(fill.center().x(), 120));
        QVERIFY(qFuzzyCompare(fill.center().y(), 120));
    }

    void cameraPreviewConnectsGoesLiveFollowsTheRecorderAndReportsLoss() {
        QStringList calls;
        WindowsCameraPreview::Callbacks live;
        CameraPreviewController::Dependencies d;
        d.start = [&](const CameraPreviewController::Request &r, WindowsCameraPreview::Callbacks c) {
            calls << QStringLiteral("start:") + r.deviceId;
            live = std::move(c);
        };
        d.stop = [&] { calls << QStringLiteral("stop"); };
        CameraPreviewController preview(d);
        QSignalSpy formats(&preview, &CameraPreviewController::formatChanged);
        QCOMPARE(preview.state(), QStringLiteral("hidden"));
        const CameraPreviewController::Request request{QStringLiteral("cam-1"), QStringLiteral("内置摄像头"), {}};
        preview.setRequest(request);
        QCOMPARE(preview.state(), QStringLiteral("connecting"));
        QCOMPARE(preview.deviceName(), QStringLiteral("内置摄像头"));
        preview.setRequest(request);
        QCOMPARE(calls.count(QStringLiteral("start:cam-1")), 1);

        // Frames arrive on the reader's thread; only the newest is shown.
        QImage frame(32, 18, QImage::Format_RGB32);
        frame.fill(Qt::green);
        std::thread([&] {
            live.format(QSize(1280, 720), 30);
            for (int i = 0; i < 5; ++i)
                live.frame(frame, QSize(1280, 720));
        }).join();
        QTRY_COMPARE(preview.state(), QStringLiteral("live"));
        QCOMPARE(preview.frame().pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(preview.sourceSize(), QSize(1280, 720));
        QCOMPARE(formats.size(), 1);

        // The take opens the camera itself: the reader lets go first and the
        // recorder's frames keep the bubble live.
        calls.clear();
        preview.beginRecording(QStringLiteral("内置摄像头"));
        QCOMPARE(calls, QStringList{QStringLiteral("stop")});
        QCOMPARE(preview.state(), QStringLiteral("live"));
        live.frame(frame, QSize(1280, 720));
        QCoreApplication::processEvents();
        frame.fill(Qt::blue);
        std::thread([&] { preview.deliver(frame, QSize(1920, 1080)); }).join();
        QTRY_COMPARE(preview.frame().pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(preview.sourceSize(), QSize(1920, 1080));
        preview.setRequest(request);
        QVERIFY(!calls.contains(QStringLiteral("start:cam-1")));
        preview.endRecording();
        QCOMPARE(preview.state(), QStringLiteral("hidden"));
        preview.deliver(frame, QSize(1920, 1080));
        QCoreApplication::processEvents();
        QCOMPARE(preview.state(), QStringLiteral("hidden"));

        // Back in setup the camera is read again; when it goes away the
        // bubble says so, then hides.
        preview.setRequest(request);
        QCOMPARE(calls.count(QStringLiteral("start:cam-1")), 1);
        live.failed(QStringLiteral("摄像头已断开"));
        QTRY_COMPARE(preview.state(), QStringLiteral("disconnected"));
        QTRY_COMPARE_WITH_TIMEOUT(preview.state(), QStringLiteral("hidden"), 2000);
        preview.setRequest(std::nullopt);
        QCOMPARE(preview.state(), QStringLiteral("hidden"));
    }
    void windowSelectorHoversLocksAndGuides() {
        CaptureWindowInfo notes;
        notes.id = 7;
        notes.title = QStringLiteral("笔记");
        notes.applicationName = QStringLiteral("记事本");
        notes.frame = QRect(0, 0, 800, 600);
        CaptureWindowInfo plain = notes;
        plain.id = 9;
        plain.title = QStringLiteral("画图");
        plain.applicationName = QStringLiteral("画图");
        plain.frame = QRect(0, 0, 640, 480);
        QVector<CaptureWindowInfo> catalog{notes};
        QMap<quint32, QRectF> frames{{7, QRectF(100, 100, 400, 300)}, {9, QRectF(600, 100, 320, 240)}};
        QPointF pointer(150, 150);
        CaptureWindowSelector::Dependencies d;
        d.catalog = [&] { return catalog; };
        d.frontmostAt = [&](const QPointF &p) -> std::optional<quint32> {
            for (auto it = frames.cbegin(); it != frames.cend(); ++it)
                if (it.value().contains(p))
                    return it.key();
            return std::nullopt;
        };
        d.geometry = [&](quint32 id) -> std::optional<QRectF> {
            return frames.contains(id) ? std::optional(frames.value(id)) : std::nullopt;
        };
        d.pointer = [&] { return pointer; };
        d.pollMs = d.recordingPollMs = 100000;
        CaptureWindowSelector selector(d);
        QStringList events;
        selector.onSelect = [&](const CaptureWindowInfo &w, quint64 t) { events << QStringLiteral("select:%1:%2").arg(w.id).arg(t); };
        selector.onStart = [&](const CaptureWindowInfo &w, quint64) { events << QStringLiteral("start:%1").arg(w.id); };
        selector.onUnlock = [&](quint64) { events << QStringLiteral("unlock"); };
        selector.onCancel = [&](quint64) { events << QStringLiteral("cancel"); };

        selector.start(3);
        QVERIFY(selector.active());
        QCOMPARE(selector.target(), QRectF(100, 100, 400, 300));
        QCOMPARE(selector.appName(), QStringLiteral("记事本"));
        QCOMPARE(selector.detail(), QStringLiteral("笔记"));
        QVERIFY(!selector.controlsVisible());
        // Not in the catalog: the window behind it is not offered either.
        pointer = QPointF(700, 150);
        selector.tick();
        QVERIFY(!selector.hasTarget());
        // A window that just opened is found by its click.
        catalog << plain;
        selector.click({700, 150});
        QCOMPARE(events, QStringList{"select:9:3"});
        QVERIFY(selector.locked() && selector.controlsVisible());
        QCOMPARE(selector.detail(), QStringLiteral("640 × 480"));
        // The locked frame follows its window and ignores the pointer.
        frames[9] = QRectF(620, 120, 320, 240);
        pointer = QPointF(150, 150);
        selector.tick();
        QCOMPARE(selector.target(), QRectF(620, 120, 320, 240));
        // A click elsewhere unlocks and hovers what is under the pointer.
        selector.click({150, 150});
        QCOMPARE(events.last(), QStringLiteral("unlock"));
        QVERIFY(!selector.locked());
        QCOMPARE(selector.hoveredId(), std::optional<quint32>(7));
        // A locked window that closes unlocks itself.
        selector.click({150, 150});
        frames.remove(7);
        selector.tick();
        QCOMPARE(events.last(), QStringLiteral("unlock"));
        frames[7] = QRectF(100, 100, 400, 300);
        selector.click({150, 150});
        selector.startSelected();
        QCOMPARE(events.mid(events.size() - 2), (QStringList{"select:7:3", "start:7"}));
        QVERIFY(selector.recordingHighlight() && !selector.active() && !selector.controlsVisible());
        selector.click({150, 150});
        QCOMPARE(events.last(), QStringLiteral("start:7"));
        frames[7] = QRectF(0, 0, 500, 400);
        selector.tick();
        QCOMPARE(selector.target(), QRectF(0, 0, 500, 400));
        frames.remove(7);
        selector.tick();
        QVERIFY(!selector.hasTarget() && selector.recordingHighlight());
        selector.stop();
        QVERIFY(!selector.recordingHighlight());
        selector.start(4);
        selector.cancel();
        QCOMPARE(events.last(), QStringLiteral("cancel"));
        QVERIFY(!selector.active());
        // A new take rebuilds only the guide for its window.
        frames[7] = QRectF(100, 100, 400, 300);
        selector.lockForRecording(7);
        QVERIFY(selector.recordingHighlight());
        QCOMPARE(selector.appName(), QStringLiteral("记事本"));
        selector.lockForRecording(42);
        QVERIFY(!selector.recordingHighlight() && !selector.hasTarget());
    }

    void desktopSurfaceMaskRendersAllWallpaperModesAndComputesOccludedMaskRects() {
        // 1. Solid fallback when no wallpaper image is provided.
        DesktopWallpaperSpec solid;
        solid.monitorSize = QSize(20, 10);
        solid.backgroundColor = QColor(12, 34, 56);
        const QImage solidOut = renderCleanDesktopWallpaper(solid);
        QCOMPARE(solidOut.size(), QSize(20, 10));
        QCOMPARE(solidOut.pixelColor(0, 0), QColor(12, 34, 56));
        QCOMPARE(solidOut.pixelColor(19, 9), QColor(12, 34, 56));

        // Build a deterministic 4x2 wallpaper: left half red, right half blue.
        QImage wp(4, 2, QImage::Format_ARGB32);
        wp.fill(Qt::red);
        for (int y = 0; y < 2; ++y)
            for (int x = 2; x < 4; ++x)
                wp.setPixelColor(x, y, Qt::blue);

        // Center mode on 10x6 monitor: wallpaper centered at (3, 2)..(6, 3), border is background.
        DesktopWallpaperSpec centerSpec;
        centerSpec.monitorSize = QSize(10, 6);
        centerSpec.backgroundColor = Qt::green;
        centerSpec.position = DesktopWallpaperPosition::center;
        centerSpec.wallpaperImage = wp;
        const QImage centerImg = renderCleanDesktopWallpaper(centerSpec);
        QCOMPARE(centerImg.pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(centerImg.pixelColor(3, 2), QColor(Qt::red));
        QCOMPARE(centerImg.pixelColor(6, 3), QColor(Qt::blue));

        // Tile mode repeats every 4x2.
        DesktopWallpaperSpec tileSpec = centerSpec;
        tileSpec.position = DesktopWallpaperPosition::tile;
        const QImage tileImg = renderCleanDesktopWallpaper(tileSpec);
        QCOMPARE(tileImg.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(tileImg.pixelColor(2, 0), QColor(Qt::blue));
        QCOMPARE(tileImg.pixelColor(4, 2), QColor(Qt::red));
        QCOMPARE(tileImg.pixelColor(6, 4), QColor(Qt::blue));

        // Stretch mode fills entire 10x6 monitor.
        DesktopWallpaperSpec stretchSpec = centerSpec;
        stretchSpec.position = DesktopWallpaperPosition::stretch;
        const QImage stretchImg = renderCleanDesktopWallpaper(stretchSpec);
        QCOMPARE(stretchImg.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(stretchImg.pixelColor(9, 5), QColor(Qt::blue));

        // Fit mode on 8x8 monitor keeps 2:1 aspect (8x4 centered vertically, green letterbox top/bottom).
        DesktopWallpaperSpec fitSpec;
        fitSpec.monitorSize = QSize(8, 8);
        fitSpec.backgroundColor = Qt::green;
        fitSpec.position = DesktopWallpaperPosition::fit;
        fitSpec.wallpaperImage = wp;
        const QImage fitImg = renderCleanDesktopWallpaper(fitSpec);
        QCOMPARE(fitImg.pixelColor(4, 0), QColor(Qt::green));
        QCOMPARE(fitImg.pixelColor(1, 4), QColor(Qt::red));
        QCOMPARE(fitImg.pixelColor(6, 4), QColor(Qt::blue));
        QCOMPARE(fitImg.pixelColor(4, 7), QColor(Qt::green));

        // Fill mode on 8x8 monitor scales height to 8 (16x8 centered horizontally -> no green).
        DesktopWallpaperSpec fillSpec = fitSpec;
        fillSpec.position = DesktopWallpaperPosition::fill;
        const QImage fillImg = renderCleanDesktopWallpaper(fillSpec);
        QCOMPARE(fillImg.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(fillImg.pixelColor(7, 7), QColor(Qt::blue));

        // Span mode across two 10x10 monitors (virtual 20x10): left monitor gets red, right gets blue.
        DesktopWallpaperSpec spanLeft;
        spanLeft.monitorSize = QSize(10, 10);
        spanLeft.monitorRect = QRect(0, 0, 10, 10);
        spanLeft.virtualDesktopRect = QRect(0, 0, 20, 10);
        spanLeft.position = DesktopWallpaperPosition::span;
        spanLeft.wallpaperImage = wp;
        const QImage spanLeftImg = renderCleanDesktopWallpaper(spanLeft);
        QCOMPARE(spanLeftImg.pixelColor(2, 5), QColor(Qt::red));

        DesktopWallpaperSpec spanRight = spanLeft;
        spanRight.monitorRect = QRect(10, 0, 10, 10);
        const QImage spanRightImg = renderCleanDesktopWallpaper(spanRight);
        QCOMPARE(spanRightImg.pixelColor(7, 5), QColor(Qt::blue));

        // 2. Occlusion subtraction & visible mask rect computation.
        const QRect icon(100, 100, 80, 80);
        // Center cutout produces 4 strips (top, bottom, left, right) whose area equals 80*80 - 20*20.
        const auto split = subtractOcclusionRects(icon, {QRect(130, 130, 20, 20)});
        QCOMPARE(split.size(), 4);
        int totalArea = 0;
        for (const QRect &r : split)
            totalArea += r.width() * r.height();
        QCOMPARE(totalArea, 80 * 80 - 20 * 20);
        // Full occlusion produces zero rects.
        QVERIFY(subtractOcclusionRects(icon, {QRect(90, 90, 100, 100)}).isEmpty());

        // Area crop coordinate translation + taskbar masking independent of occluders.
        const QRect monitorRect(1920, 0, 1920, 1080);
        const QVector<QRect> icons = {
            QRect(1940, 40, 60, 60),   // partially occluded by window
            QRect(2100, 40, 60, 60),   // fully occluded by window
            QRect(2500, 40, 60, 60),   // outside crop (crop x is 1930..2330)
        };
        const QVector<QRect> taskbars = {QRect(1920, 1040, 1920, 40)};
        const QVector<QRect> occluders = {QRect(1970, 0, 300, 200)};
        const QRect crop(10, 20, 400, 1060); // monitor-local crop reaching the taskbar
        const auto rects = computeVisibleDesktopMaskRects(
            monitorRect, icons, taskbars, occluders, crop, true, true);
        // Icon 0 clipped to crop -> global (1940..2000, 40..100), occluded at x>=1970 -> global (1940..1970, 40..100)
        // Local relative to activeArea (1930, 20): (10, 20, 30, 60).
        // Taskbar clipped to crop -> global (1930..2330, 1040..1080) -> local (0, 1020, 400, 40).
        QCOMPARE(rects.size(), 2);
        QCOMPARE(rects[0], QRect(10, 20, 30, 60));
        QCOMPARE(rects[1], QRect(0, 1020, 400, 40));

        // Disabling both flags yields empty rects.
        QVERIFY(computeVisibleDesktopMaskRects(monitorRect, icons, taskbars, occluders, std::nullopt,
                                               false, false)
                    .isEmpty());

        // 3. RecorderModel experimental surface visibility toggles & persistence.
        QTemporaryDir dir;
        QSettings settings(dir.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        RecorderModel::Dependencies deps;
        deps.cameras = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.microphones = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.setup.displays = [] { return QVector<CaptureDisplayInfo>{display(1, QStringLiteral("主屏"))}; };
        deps.setup.windows = [] { return QVector<CaptureWindowInfo>{}; };
        deps.registersMarkerHotKey = false;
        deps.deviceRefreshDelaysMs = {};
        {
            RecorderModel model(&prefs, dir.filePath("work"), deps);
            QCOMPARE(model.configurationMap().value("hidesDesktopFiles").toBool(), false);
            QCOMPARE(model.configurationMap().value("hidesDock").toBool(), false);
            model.setHidesDesktopFiles(true);
            model.setHidesDock(true);
            QCOMPARE(model.configurationMap().value("hidesDesktopFiles").toBool(), true);
            QCOMPARE(model.configurationMap().value("hidesDock").toBool(), true);
        }
        // Restored on next RecorderModel instance from AppPreferences.
        {
            RecorderModel restored(&prefs, dir.filePath("work"), deps);
            QCOMPARE(restored.configurationMap().value("hidesDesktopFiles").toBool(), true);
            QCOMPARE(restored.configurationMap().value("hidesDock").toBool(), true);
        }
    }
    void cameraStudioBeautyAndTeleprompterContracts() {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("studio.ini"), QSettings::IniFormat);
        AppPreferences prefs(&settings);
        RecorderModel::Dependencies deps;
        deps.cameras = [] {
            return QVector<CaptureInputDeviceInfo>{
                {QStringLiteral("cam-a"), QStringLiteral("Front Cam"), true},
                {QStringLiteral("cam-b"), QStringLiteral("USB Cam"), false}};
        };
        deps.microphones = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.cameraResolutions = [](const QString &) {
            return QVector<CameraCaptureResolution>{{1920, 1080}, {1280, 720}};
        };
        deps.cameraFormatProbe = [](const QString &, std::optional<CameraCaptureResolution>) {
            return CameraRuntimeFormat{1920, 1080, 30.0};
        };
        deps.cameraPreview.start = [](const CameraPreviewController::Request &,
                                      WindowsCameraPreview::Callbacks) {};
        deps.cameraPreview.stop = [] {};
        deps.setup.displays = [] { return QVector<CaptureDisplayInfo>{display(1, QStringLiteral("主屏"))}; };
        deps.setup.windows = [] { return QVector<CaptureWindowInfo>{}; };
        deps.registersMarkerHotKey = false;
        deps.deviceRefreshDelaysMs = {};

        RecorderModel model(&prefs, dir.filePath("work"), deps);
        QTRY_COMPARE(model.cameras().size(), 2);

        // Beauty toggles on with upstream defaults (25% / 10%), remembers custom sliders across off/on.
        QVERIFY(!model.beautyEnabled());
        model.setBeautyEnabled(true);
        QVERIFY(model.beautyEnabled());
        QVERIFY(qFuzzyCompare(model.beautySmoothing(), 0.25));
        QVERIFY(qFuzzyCompare(model.beautyWhitening(), 0.10));
        model.setBeautySmoothing(0.6);
        model.setBeautyWhitening(0.4);
        QCOMPARE(model.cameraPreview()->beauty(), (CameraBeautySettings{0.6, 0.4}));
        model.setBeautyEnabled(false);
        QVERIFY(!model.beautyEnabled());
        model.setBeautyEnabled(true);
        QVERIFY(qFuzzyCompare(model.beautySmoothing(), 0.6));
        QVERIFY(qFuzzyCompare(model.beautyWhitening(), 0.4));

        // Entering Camera Studio borrows a camera without overwriting screen-recording camera prefs.
        QVERIFY(!model.configuration().recordsCamera);
        model.openCameraStudio();
        QVERIFY(model.cameraStudioOpen());
        QTRY_VERIFY(model.configuration().recordsCamera);
        QTRY_VERIFY(model.canStartRecording());
        QCOMPARE(model.configuration().cameraDeviceId.value_or(QString()), QStringLiteral("cam-a"));
        model.selectCamera(QStringLiteral("cam-b"));
        QCOMPARE(model.configuration().cameraDeviceId.value_or(QString()), QStringLiteral("cam-b"));
        QVERIFY(!prefs.value(CaptureDevicePreferenceKey::cameraEnabled, false).toBool());

        // Leaving Camera Studio restores prior camera-off state.
        model.leaveCameraStudio();
        QVERIFY(!model.cameraStudioOpen());
        QVERIFY(!model.configuration().recordsCamera);

        // Teleprompter reading-break layout, centered 3-row cursor, speech alignment & persistence.
        const QString manuscript =
            QStringLiteral("大家好，欢迎来到今天的演示。这个版本支持 100 万像素高清录制！我们马上开始体验。");
        const auto script = StudioPrompterScript::layout(manuscript, 260, 20);
        QVERIFY(script.lines().size() >= 3);
        // First sentence breaks cleanly at punctuation.
        QVERIFY(script.lines().first().text.endsWith(QStringLiteral("。")) ||
                script.lines().first().text.endsWith(QStringLiteral("，")));

        StudioPrompterCursor cursor;
        QCOMPARE(cursor.visibleLineIndices(3), (QVector<int>{-1, 0, 1}));
        cursor.seek(1);
        QCOMPARE(cursor.visibleLineIndices(3), (QVector<int>{0, 1, 2}));
        cursor.seek(0);
        cursor.hear(script.lines().first().text, script);
        QCOMPARE(cursor.index(), 1);
        QVERIFY(!cursor.offScript());

        RecorderMemoStore memo(&prefs);
        memo.setText(manuscript);
        StudioPrompterController prompter(&memo, &prefs, &model);
        prompter.setOpen(true);
        prompter.setLineCount(3);
        prompter.updateLayout(260, 20);
        QCOMPARE(prompter.visibleLines().size(), 3);
        QVERIFY(prompter.visibleLines().at(0).toMap().value("isEmpty").toBool());
        QVERIFY(prompter.visibleLines().at(1).toMap().value("isCurrent").toBool());
        prompter.stepNext();
        QCOMPARE(prompter.currentIndex(), 1);
        prompter.setSpeedCharsPerSec(6.0);
        QVERIFY(qFuzzyCompare(prompter.speedCharsPerSec(), 6.0));
        QVERIFY(!prompter.voiceFollowEnabled());
        prompter.resetToTop();
        QCOMPARE(prompter.currentIndex(), 0);
        prompter.feedSpeechHypothesis(script.lines().first().text);
        QCOMPARE(prompter.currentIndex(), 1);

        // Per-application WASAPI process loopback scope (include / exclude process tree).
        model.selectSystemAudioApp(4242, QStringLiteral("Spotify"), QStringLiteral("excludeApplication"));
        QCOMPARE(model.configuration().systemAudioScope, SystemAudioScope::excludeApplication);
        QCOMPARE(model.configuration().systemAudioProcessId, std::optional<quint32>(4242));
        QCOMPARE(model.configuration().systemAudioAppName, std::optional<QString>(QStringLiteral("Spotify")));
        const auto rtCfg = CaptureConfiguration::decode(model.configuration().encode());
        QCOMPARE(rtCfg.systemAudioScope, SystemAudioScope::excludeApplication);
        QCOMPARE(rtCfg.systemAudioProcessId, std::optional<quint32>(4242));
        QCOMPARE(rtCfg.systemAudioAppName, std::optional<QString>(QStringLiteral("Spotify")));
    }

    void phase3BCountdownStorageEstimateAndExportPreferencesContract() {
        // 1. Multi-FPS primary track storage estimation scales monotonically across all 7 Windows frame rates
        //    (respecting the 12 Mbps 1080p floor at 24/30 fps, then strictly increasing from 30 through 165 fps).
        QVector<qint64> estimates;
        qint64 prevBytes = 0;
        for (int fps : {24, 30, 45, 60, 90, 120, 165}) {
            const qint64 bytes = CaptureReadiness::estimatedRecordingBytes(
                QSize(1920, 1080), fps, CaptureCodec::hevc, 60.0);
            QVERIFY(bytes > 0);
            QVERIFY(bytes >= prevBytes);
            estimates.push_back(bytes);
            prevBytes = bytes;
        }
        for (int i = 2; i < estimates.size(); ++i)
            QVERIFY(estimates[i] > estimates[i - 1]);

        // 2. Preferences default OFF for countdown, ON for floating preview, and persist export defaults.
        QTemporaryDir dir;
        QSettings store(dir.filePath(QStringLiteral("p3b.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        QCOMPARE(prefs.recordingCountdownEnabled(), false);
        QCOMPARE(prefs.floatingCameraPreviewEnabled(), true);
        QCOMPARE(prefs.defaultHidesDesktopFiles(), false);
        QCOMPARE(prefs.defaultHidesDock(), false);
        prefs.setDefaultExportVideoCodec(ExportVideoCodec::hevc);
        prefs.setDefaultExportQuality(ExportQuality::maximum);
        QCOMPARE(prefs.defaultExportVideoCodec(), ExportVideoCodec::hevc);
        QCOMPARE(prefs.defaultExportQuality(), ExportQuality::maximum);

        // 3. Cancellable 3s countdown state machine in RecorderModel.
        RecorderModel::Dependencies deps;
        deps.cameras = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.microphones = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.setup.displays = [] { return QVector<CaptureDisplayInfo>{display(1, QStringLiteral("主屏"))}; };
        deps.setup.windows = [] { return QVector<CaptureWindowInfo>{}; };
        deps.setup.readiness = [](int rate, CaptureCodec codec, std::optional<quint32>) {
            CaptureReadiness r;
            r.availableDiskBytes = qint64(20) * 1024 * 1024 * 1024;
            r.estimatedOneMinuteBytes =
                CaptureReadiness::estimatedRecordingBytes(QSize(1920, 1080), rate, codec, 60.0);
            r.targetFrameRate = rate;
            r.captureCodec = codec;
            return r;
        };
        deps.registersMarkerHotKey = false;
        deps.deviceRefreshDelaysMs = {};
        deps.countdownTickMs = 150;

        RecorderModel model(&prefs, dir.filePath(QStringLiteral("work")), deps);
        QCOMPARE(model.countdownEnabled(), false);
        QCOMPARE(model.countingDown(), false);
        QCOMPARE(model.countdownSeconds(), 0);
        QVERIFY(model.storageEstimateText().contains(QStringLiteral("主轨估算")));

        const qint64 est60 = model.estimatedOneMinuteBytes();
        model.setCaptureFrameRate(120);
        QVERIFY(model.estimatedOneMinuteBytes() > est60);

        // Confirm display target so startAvailability() == ready.
        model.selectCaptureSource(QStringLiteral("display"));
        model.selector()->chooseDisplay(1);
        QVERIFY(model.canStartRecording());

        // Enable countdown, start recording, verify 3s countdown starts and can be cancelled mid-flight.
        model.setCountdownEnabled(true);
        QCOMPARE(prefs.recordingCountdownEnabled(), true);
        model.startRecording();
        QCOMPARE(model.countingDown(), true);
        QCOMPARE(model.countdownSeconds(), 3);
        QCOMPARE(model.phase(), QStringLiteral("setup"));

        QTRY_COMPARE_WITH_TIMEOUT(model.countdownSeconds(), 2, 1000);
        model.cancelCountdown();
        QCOMPARE(model.countingDown(), false);
        QCOMPARE(model.countdownSeconds(), 0);
        QCOMPARE(model.phase(), QStringLiteral("setup"));
    }

    void phase4CompactHevcStorageEstimateAndModeReboundContracts() {
        // 1. CaptureReadiness compact HEVC reduces HEVC estimate without altering H.264 or FPS support.
        const qint64 normalHevc = CaptureReadiness::estimatedRecordingBytes(
            QSize(1920, 1080), 60, CaptureCodec::hevc, 60.0, false);
        const qint64 compactHevc = CaptureReadiness::estimatedRecordingBytes(
            QSize(1920, 1080), 60, CaptureCodec::hevc, 60.0, true);
        QVERIFY(compactHevc < normalHevc);
        const qint64 normalH264 = CaptureReadiness::estimatedRecordingBytes(
            QSize(1920, 1080), 60, CaptureCodec::h264, 60.0, false);
        const qint64 compactH264 = CaptureReadiness::estimatedRecordingBytes(
            QSize(1920, 1080), 60, CaptureCodec::h264, 60.0, true);
        QCOMPARE(compactH264, normalH264);

        // 2. RecorderModel persistence + single-window estimate scaling + mode rebound on cancel.
        QTemporaryDir dir;
        QSettings store(dir.filePath(QStringLiteral("p4_rec.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        RecorderModel::Dependencies deps;
        deps.cameras = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.microphones = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.setup.displays = [] { return QVector<CaptureDisplayInfo>{display(1, QStringLiteral("主屏"))}; };
        deps.setup.windows = [] { return QVector<CaptureWindowInfo>{}; };
        deps.setup.readiness = [](int rate, CaptureCodec codec, std::optional<quint32>) {
            return CaptureReadiness::make(QSize(1920, 1080), 60, rate, codec,
                                          qint64(20) * 1024 * 1024 * 1024);
        };
        deps.registersMarkerHotKey = false;
        deps.deviceRefreshDelaysMs = {};

        {
            RecorderModel model(&prefs, dir.filePath(QStringLiteral("work")), deps);
            QCOMPARE(model.windowCaptureCompactHevc(), false);
            model.setMode(QStringLiteral("display"));
            const qint64 displayBefore = model.estimatedOneMinuteBytes();
            model.setWindowCaptureCompactHevc(true);
            QCOMPARE(model.windowCaptureCompactHevc(), true);
            // Display mode is unaffected by single-window compact HEVC.
            QCOMPARE(model.estimatedOneMinuteBytes(), displayBefore);
            // Switching to single-window mode applies compact HEVC estimate savings.
            model.setMode(QStringLiteral("window"));
            QVERIFY(model.estimatedOneMinuteBytes() < displayBefore);

            // Selecting an area and cancelling rebounds cleanly to prior confirmed display mode.
            model.selectCaptureSource(QStringLiteral("display"));
            model.selector()->chooseDisplay(1);
            QCOMPARE(model.confirmedSource(), QStringLiteral("display"));
            model.selectCaptureSource(QStringLiteral("area"));
            model.selector()->cancel();
            QCOMPARE(model.confirmedSource(), QStringLiteral("display"));
        }
        {
            RecorderModel restored(&prefs, dir.filePath(QStringLiteral("work")), deps);
            QCOMPARE(restored.windowCaptureCompactHevc(), true);
        }
    }

    void phase6NewRecordingCursorDefaultsAndInheritanceContracts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings store(dir.filePath(QStringLiteral("p6_cursor.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);

        // 1. Fresh preferences default new recordings to 1.3x cursor size, while legacy JSON stays 1.25x.
        const CursorStyle freshDefault = prefs.defaultRecordingCursorStyle();
        QCOMPARE(freshDefault.size, CursorStyle::recordingDefaultSize);
        QCOMPARE(freshDefault.isVisible, true);
        QCOMPARE(freshDefault.pressesOnClick, true);

        const CursorStyle legacyDecoded = CursorStyle::decode(QJsonObject{});
        QCOMPARE(legacyDecoded.size, CursorStyle::legacyDefaultSize);

        RecorderProject freshProject;
        QCOMPARE(freshProject.cursorStyle.size, CursorStyle::legacyDefaultSize);
        prefs.applyNewRecordingCursorDefaults(freshProject);
        QCOMPARE(freshProject.cursorStyle.size, CursorStyle::recordingDefaultSize);

        // 2. Remembered cursor style is inherited by subsequent new recordings and cleared cleanly.
        CursorStyle remembered;
        remembered.assetId = QStringLiteral("system.pointer");
        remembered.size = 1.65;
        remembered.pressesOnClick = false;
        remembered.timeOffset = -0.15;
        remembered.clickEffectStyle = CursorClickEffectStyle::ripple;
        prefs.rememberRecordingCursorStyle(remembered);

        RecorderProject nextProject;
        prefs.applyNewRecordingCursorDefaults(nextProject);
        QCOMPARE(nextProject.cursorStyle.assetId, QStringLiteral("system.pointer"));
        QVERIFY(std::abs(nextProject.cursorStyle.size - 1.65) < 1e-4);
        QCOMPARE(nextProject.cursorStyle.pressesOnClick, false);
        QVERIFY(std::abs(nextProject.cursorStyle.timeOffset - (-0.15)) < 1e-4);
        QCOMPARE(nextProject.cursorStyle.clickEffectStyle, CursorClickEffectStyle::ripple);

        prefs.clearRememberedRecordingCursorStyle();
        RecorderProject resetProject;
        prefs.applyNewRecordingCursorDefaults(resetProject);
        QCOMPARE(resetProject.cursorStyle.size, CursorStyle::recordingDefaultSize);
        QCOMPARE(resetProject.cursorStyle.pressesOnClick, true);
    }

    void phase7KeyboardHintsPreferenceDefaultOffAndPersistenceContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString iniPath = dir.filePath(QStringLiteral("p7-kb.ini"));
        {
            QSettings store(iniPath, QSettings::IniFormat);
            AppPreferences prefs(&store);
            QCOMPARE(prefs.recordsKeyboardHints(), false);
            prefs.setRecordsKeyboardHints(true);
            QCOMPARE(prefs.recordsKeyboardHints(), true);
        }
        {
            QSettings store(iniPath, QSettings::IniFormat);
            AppPreferences prefs(&store);
            QCOMPARE(prefs.recordsKeyboardHints(), true);
        }
        CaptureConfiguration cfg;
        QCOMPARE(cfg.recordsKeyboardHints, false);
        QVERIFY(!cfg.encode().contains(QStringLiteral("recordsKeyboardHints")));
        cfg.recordsKeyboardHints = true;
        const auto decoded = CaptureConfiguration::decode(cfg.encode());
        QCOMPARE(decoded.recordsKeyboardHints, true);
    }

    void phase8MicNoticeAndTakeReviewPreservationContract() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings store(dir.filePath(QStringLiteral("p8-rec.ini")), QSettings::IniFormat);
        AppPreferences prefs(&store);
        const QString workDir = dir.filePath(QStringLiteral("work"));
        QDir().mkpath(workDir);

        RecorderModel::Dependencies deps;
        deps.cameras = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.microphones = [] { return QVector<CaptureInputDeviceInfo>{}; };
        deps.cameraResolutions = [](const QString &) { return QVector<CameraCaptureResolution>{}; };
        deps.startMicrophoneMonitoring = [](const QString &) {};
        deps.stopMicrophoneMonitoring = [](const QString &) {};
        deps.microphoneLevel = [] { return 0.0; };
        deps.deviceRefreshDelaysMs = {};
        deps.registersMarkerHotKey = false;

        RecorderModel recorder(&prefs, workDir, std::move(deps));

        // 1. Microphone interruption notice propagates cleanly and can be cleared.
        QVERIFY(recorder.microphoneNotice().isEmpty());
        recorder.reportMicrophoneNotice(QStringLiteral("麦克风连接已中断：USB 设备断开"),
                                        QStringLiteral("warning"));
        QCOMPARE(recorder.microphoneNotice(), QStringLiteral("麦克风连接已中断：USB 设备断开"));
        QCOMPARE(recorder.microphoneNoticeSeverity(), QStringLiteral("warning"));
        recorder.clearMicrophoneNotice();
        QVERIFY(recorder.microphoneNotice().isEmpty());

        // 2. Post-recording dual-track take review and preserved-take protection before returning to setup.
        const QString takeDir = QDir(workDir).filePath(QStringLiteral("take-1.dogsc"));
        QVERIFY(QDir().mkpath(takeDir));
        const QString screenFile = QDir(takeDir).filePath(QStringLiteral("screen.mp4"));
        QFile f(screenFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("fake-mp4");
        f.close();

        RecordingSession session(takeDir);
        RecorderProject project;
        project.title = QStringLiteral("Phase 8 Take");
        MediaManifest manifest;
        manifest.camera = MediaReference{QStringLiteral("camera.mp4")};
        project.media = manifest;

        recorder.presentCompletedTakeForReview(session, project, screenFile, 6.0);
        QCOMPARE(recorder.phase(), QStringLiteral("recordingComplete"));
        QCOMPARE(recorder.takeReviewHasCamera(), true);
        QCOMPARE(recorder.takeReviewDuration(), 6.0);

        recorder.toggleTakeReviewPlayback();
        QCOMPARE(recorder.takeReviewPlaying(), true);
        recorder.seekTakeReview(2.5);
        QVERIFY(std::abs(recorder.takeReviewPosition() - 2.5) < 1e-4);

        // Returning to setup preserves the take on disk instead of trashing/overwriting it.
        recorder.returnToSetupPreservingTake();
        QCOMPARE(recorder.phase(), QStringLiteral("setup"));
        QCOMPARE(recorder.takeReviewPlaying(), false);
        QCOMPARE(recorder.preservedTakePath(), takeDir);
        QVERIFY(QDir(takeDir).exists());
        QVERIFY(QFileInfo::exists(screenFile));
    }
};

QTEST_MAIN(RecorderControlTests)
#include "RecorderControlTests.moc"
