#include "editor/AppPreferences.h"
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>
#include <limits>
using namespace dogsc;
class PreferencesTests : public QObject {
    Q_OBJECT
  private slots:
    void presentationIdentitySurvivesWholeSecondSerializationAndRenames() {
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        RecorderProject p;
        p.createdAt = QDateTime::fromMSecsSinceEpoch(978307212987, QTimeZone::UTC);
        QCOMPARE(AppPreferences::projectPresentationIdentity(p), QString("12"));
        QCOMPARE(preferences.timelineTrackVisibility(p), qint64(zoomVisible));
        settings.setValue("editor.timeline.visible-tracks.12002",
                          qint64(zoomVisible | mosaicVisible));
        settings.setValue("editor.timeline.visible-tracks.12999", qint64(stickerVisible));
        settings.setValue("editor.timeline.visible-tracks.13001", qint64(cameraMotionVisible));
        QCOMPARE(preferences.timelineTrackVisibility(p), qint64(stickerVisible));
        QVERIFY(settings.contains("editor.timeline.visible-tracks.v2.12"));
        p.createdAt = QDateTime::fromSecsSinceEpoch(978307212, QTimeZone::UTC);
        p.title = "renamed";
        QCOMPARE(preferences.timelineTrackVisibility(p), qint64(stickerVisible));
        preferences.rememberTimelineTrackVisibility(0, p);
        QCOMPARE(preferences.timelineTrackVisibility(p), qint64(0));
        preferences.rememberTimelineZoom(31.25, p);
        QCOMPARE(preferences.timelineZoom(p), 31.25);
        preferences.rememberTimelineZoom(1e9, p);
        QCOMPARE(preferences.timelineZoom(p), 4096.0);
        preferences.rememberTimelineZoom(std::numeric_limits<double>::quiet_NaN(), p);
        QCOMPARE(preferences.timelineZoom(p), 1.0);
        p.createdAt = QDateTime::fromMSecsSinceEpoch(978307199987, QTimeZone::UTC);
        QCOMPARE(AppPreferences::projectPresentationIdentity(p), QString("-1"));
    }
    void creationDefaultsPreserveGeometryAndRejectCorruptOrFutureSchemas() {
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        StickerClip authored;
        authored.animation = StickerAnimationPreset::slideLeft;
        authored.animationCurve = ElementMotionCurve::gentle;
        authored.exitAnimation = StickerAnimationPreset::fade;
        authored.enterDuration = 4;
        authored.exitDuration = -.1;
        authored.backdropBlur = 80;
        authored.hidesScreen = true;
        preferences.rememberStickerCreationDefaults(authored);
        const auto stored =
            QJsonDocument::fromJson(
                settings.value("editor.sticker.last-used-creation-defaults.v1").toByteArray())
                .object();
        QVERIFY(!stored.contains("id") && !stored.contains("position") &&
                !stored.contains("timing") && !stored.contains("layerIndex"));
        StickerClip fresh;
        fresh.position = {.25, .75};
        fresh.width = .2;
        fresh.layerIndex = 7;
        fresh.timing = {12, 4};
        const auto before = fresh;
        preferences.applyRememberedStickerCreationDefaults(fresh);
        QCOMPARE(fresh.id, before.id);
        QCOMPARE(fresh.position, before.position);
        QCOMPARE(fresh.width, before.width);
        QCOMPARE(fresh.layerIndex, before.layerIndex);
        QCOMPARE(fresh.timing, before.timing);
        QCOMPARE(fresh.animation, StickerAnimationPreset::slideLeft);
        QCOMPARE(fresh.animationCurve, ElementMotionCurve::gentle);
        QCOMPARE(fresh.enterDuration, 2.0);
        QCOMPARE(fresh.exitDuration, 0.0);
        QCOMPARE(fresh.backdropBlur, 60.0);
        QVERIFY(fresh.hidesScreen);
        auto legacy = stored;
        legacy.remove("animationCurve");
        settings.setValue("editor.sticker.last-used-creation-defaults.v1",
                          QJsonDocument(legacy).toJson());
        preferences.applyRememberedStickerCreationDefaults(fresh);
        QCOMPARE(fresh.animationCurve, ElementMotionCurve::swift);
        auto invalid = legacy;
        invalid["version"] = 2;
        settings.setValue("editor.sticker.last-used-creation-defaults.v1",
                          QJsonDocument(invalid).toJson());
        preferences.applyRememberedStickerCreationDefaults(fresh);
        QCOMPARE(fresh.animation, StickerAnimationPreset::pop);
        QCOMPARE(fresh.backdropBlur, 20.0);
        invalid = legacy;
        invalid["hidesCamera"] = "false";
        settings.setValue("editor.sticker.last-used-creation-defaults.v1",
                          QJsonDocument(invalid).toJson());
        preferences.applyRememberedStickerCreationDefaults(fresh);
        QCOMPARE(fresh.animation, StickerAnimationPreset::pop);
    }
    void committedEditorIntentAndUndoFollowTheAuthorsPreferenceRules() {
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences preferences(&settings);
        ProjectDocument document(RecorderProject{});
        EditorStore editor(&document);
        preferences.bind(&editor);
        const auto first = editor.addSticker("assets/a.png", 0, 10);
        editor.setSelection(EditorSelection{EditorSelection::Kind::sticker, first});
        auto timeline = editor.project().timeline;
        timeline.stickerClips[0].animation = StickerAnimationPreset::fade;
        timeline.stickerClips[0].backdropBlur = 12;
        editor.replaceTimeline(timeline, "贴图动画");
        const auto saved = settings.value("editor.sticker.last-used-creation-defaults.v1");
        QVERIFY(saved.isValid());
        timeline = editor.project().timeline;
        timeline.stickerClips[0].position = {.2, .4};
        timeline.stickerClips[0].width = .25;
        timeline.stickerClips[0].rotationDegrees = 30;
        editor.replaceTimeline(timeline, "移动贴图");
        QCOMPARE(settings.value("editor.sticker.last-used-creation-defaults.v1"), saved);
        QVERIFY(editor.undo());
        QCOMPARE(settings.value("editor.sticker.last-used-creation-defaults.v1"), saved);
        QVERIFY(editor.undo());
        StickerClip undone;
        preferences.applyRememberedStickerCreationDefaults(undone);
        QCOMPARE(undone.animation, StickerAnimationPreset::pop);
        QCOMPARE(undone.backdropBlur, 20.0);
        // Source deliberately remembers sticker intent during undo/redo; zoom
        // and screen-motion global defaults have a separate restoresSelection guard.
        QVERIFY(editor.redo());
        QCOMPARE(settings.value("editor.sticker.last-used-creation-defaults.v1"), saved);
        const auto next = editor.addSticker("assets/b.png", 2, 10);
        const auto &created = editor.project().timeline.stickerClips.last();
        QCOMPARE(created.id, next);
        QCOMPARE(created.animation, StickerAnimationPreset::fade);
        QCOMPARE(created.backdropBlur, 12.0);
    }
    void scaleDefaultsAndUserFacingSettingsUseOriginalFallbacks() {
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences p(&settings);
        QCOMPARE(p.appearance(), AppAppearancePreference::dark); // v0.1.7 default
        QVERIFY(p.exportCompletionSoundEnabled());
        QVERIFY(!p.timelineHoverPreviewEnabled());
        QVERIFY(p.defaultSystemAudioEnabled());
        QVERIFY(!p.defaultMicrophoneEnabled());
        QCOMPARE(p.cameraPreviewShape(), RecordingCameraPreviewShape::circle);
        QCOMPARE(p.previewResolutionMode(), EditorPreviewResolutionMode::full);
        QCOMPARE(p.rememberedZoomCreationScale(), 1.6);
        p.rememberZoomCreationScale(9);
        QCOMPARE(p.rememberedZoomCreationScale(), 6.0);
        p.rememberZoomCreationScale(std::numeric_limits<double>::infinity());
        QCOMPARE(p.rememberedZoomCreationScale(), 6.0);
        settings.setValue("editor.zoom.last-used-creation-scale.v1",
                          std::numeric_limits<double>::quiet_NaN());
        QCOMPARE(p.rememberedZoomCreationScale(), 1.6);
        p.setValue("capture.system-audio.scope", "所选窗口 App");
        QCOMPARE(p.defaultSystemAudioScope(), SystemAudioScope::selectedApplication);
        p.setValue("app.appearance", "system");
        QCOMPARE(p.appearance(), AppAppearancePreference::system);
        p.setValue("app.appearance", "light");
        QCOMPARE(p.appearance(), AppAppearancePreference::light);
        p.setValue("app.appearance", "unknown");
        QCOMPARE(p.appearance(), AppAppearancePreference::dark);
        p.setExportDirectory(folder.filePath("exports"));
        QCOMPARE(p.exportDirectory(), folder.filePath("exports"));
        QVERIFY(QFileInfo(p.exportDirectory()).isDir());
    }
    void previewFullResolutionAndDrawableLimitsFollowSourcePolicy() {
        QCOMPARE(previewRasterSize({900.2, 500.1}, 2, EditorPreviewResolutionMode::low,
                                   QSizeF(5120, 2880)),
                 QSizeF(901, 501));
        QCOMPARE(previewRasterSize({900.2, 500.1}, 2, EditorPreviewResolutionMode::full,
                                   QSizeF(5120, 2880)),
                 QSizeF(5120, 2880));
        QCOMPARE(
            previewRasterSize({900.2, 500.1}, 1, EditorPreviewResolutionMode::full, QSizeF(0, 100)),
            QSizeF(901, 501));
        QCOMPARE(previewDrawablePixelSize({20000, 10001}), QSize(16384, 8193));
        QCOMPARE(previewDrawablePixelSize({1, 1}), QSize(2, 2));
    }
    void languagePreferenceParsesCodesAndOnlyStoresOverrides() {
        using L = AppLanguagePreference;
        QCOMPARE(appLanguagePreference(std::nullopt), L::system);
        QCOMPARE(appLanguagePreference(QStringList{}), L::system);
        QCOMPARE(appLanguagePreference(QStringList{"en"}), L::english);
        QCOMPARE(appLanguagePreference(QStringList{"EN-GB", "zh-Hans"}), L::english);
        QCOMPARE(appLanguagePreference(QStringList{"zh-Hans-CN"}), L::simplifiedChinese);
        QCOMPARE(appLanguagePreference(QStringList{"zh-CN"}), L::simplifiedChinese);
        QCOMPARE(appLanguagePreference(QStringList{"zh-SG"}), L::simplifiedChinese);
        QCOMPARE(appLanguagePreference(QStringList{"zh-Hant"}), L::system);
        QCOMPARE(appLanguagePreference(QStringList{"ja"}), L::system);
        QTemporaryDir folder;
        QSettings settings(folder.filePath("prefs.ini"), QSettings::IniFormat);
        AppPreferences p(&settings);
        QCOMPARE(p.languagePreference(), L::system);
        QVERIFY(!p.applicationLanguageOverride());
        QSignalSpy changed(&p, &AppPreferences::changed);
        p.setLanguagePreference(L::english);
        QCOMPARE(p.applicationLanguageOverride(), std::optional(QStringList{"en"}));
        QCOMPARE(p.languagePreference(), L::english);
        p.setLanguagePreference(L::simplifiedChinese);
        QCOMPARE(p.applicationLanguageOverride(), std::optional(QStringList{"zh-Hans"}));
        // Follow System removes the override instead of storing a value.
        p.setLanguagePreference(L::system);
        QVERIFY(!settings.contains("AppleLanguages"));
        QCOMPARE(p.languagePreference(), L::system);
        QCOMPARE(changed.count(), 3);
    }};
QTEST_GUILESS_MAIN(PreferencesTests)
#include "PreferencesTests.moc"
