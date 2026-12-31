#include "app/AppDialog.h"
#include "app/AppLineIcon.h"
#include "app/AppLocalization.h"
#include "app/AppSettingsController.h"
#include "app/AppShell.h"
#include "app/SingleInstanceGuard.h"
#include "app/AppTheme.h"
#include <QFile>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <future>
#include <thread>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#endif
using namespace dogsc;
namespace {
// Repeater delegates are visual children, so search the item tree.
QQuickItem *findItem(QQuickItem *root, const QString &name) {
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = findItem(child, name))
            return found;
    return nullptr;
}
} // namespace

class AppShellTests : public QObject {
    Q_OBJECT
    QTemporaryDir m_folder;
    std::unique_ptr<QSettings> settingsStore(const QString &name) {
        return std::make_unique<QSettings>(m_folder.filePath(name + ".ini"), QSettings::IniFormat);
    }

  private slots:
    void systemLocaleSurvivesWorkerMtaTeardown() {
#ifdef Q_OS_WIN
        // Regression test: constructing AppShell on an offscreen main thread while a
        // background worker owns the only COM MTA, then tearing down that worker's MTA,
        // must not leave Qt's WinRT GlobalizationPreferences factory cache dangling.
        std::promise<void> entered, release;
        auto enteredFuture = entered.get_future();
        auto releaseFuture = release.get_future();
        std::thread worker([&] {
            const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            entered.set_value();
            releaseFuture.wait();
            if (SUCCEEDED(hr))
                CoUninitialize();
        });
        enteredFuture.wait();
        {
            auto store = settingsStore("mta-first");
            AppShell first(store.get());
            QVERIFY(!first.language()->language().isEmpty());
        }
        release.set_value();
        worker.join();
        {
            auto store = settingsStore("mta-second");
            AppShell second(store.get());
            QVERIFY(!second.language()->language().isEmpty());
        }
#endif
    }
    void stringsTablesParseLikeFoundation() {
        const auto table = parseStringsTable(QStringLiteral(
            "/* block */\n\"a\" = \"A\";\n// line\n\"say \\\"hi\\\"\" = \"x\\ny\\\\z\";\n"
            "\"multi\nline\" = \"\\U00e9\";\n\"no-semicolon\" = \"ok\""));
        QCOMPARE(table.value("a"), QStringLiteral("A"));
        QCOMPARE(table.value("say \"hi\""), QStringLiteral("x\ny\\z"));
        QCOMPARE(table.value("multi\nline"), QStringLiteral("é"));
        QCOMPARE(table.value("no-semicolon"), QStringLiteral("ok"));
        // The shipped tables are the original's, intact.
        QFile english(QStringLiteral(":/dogsc/i18n/en.strings"));
        QVERIFY(english.open(QIODevice::ReadOnly));
        const auto en = parseStringsTable(QString::fromUtf8(english.readAll()));
        QVERIFY2(en.size() > 1500, qPrintable(QString::number(en.size())));
        QCOMPARE(en.value(QStringLiteral("通用")), QStringLiteral("General"));
        QCOMPARE(en.value(QStringLiteral("设置…")), QStringLiteral("Settings…"));
    }
    void languageResolutionPrefersTheFirstServableLanguage() {
        QCOMPARE(resolveAppLanguage({"zh-Hant-TW", "zh-CN"}), QStringLiteral("zh-Hans"));
        QCOMPARE(resolveAppLanguage({"en-GB", "zh-CN"}), QStringLiteral("en"));
        QCOMPARE(resolveAppLanguage({"zh-Hans-CN"}), QStringLiteral("zh-Hans"));
        QCOMPARE(resolveAppLanguage({"zh_CN"}), QStringLiteral("zh-Hans"));
        QCOMPARE(resolveAppLanguage({"fr-FR"}), QStringLiteral("en"));
        QCOMPARE(resolveAppLanguage({}), QStringLiteral("en"));
    }
    void formatFollowsStringFormatSpecifiers() {
        QCOMPARE(appFormat("%@ · %d · %ld · %lld", {"a", 1, 2, 3}), QStringLiteral("a · 1 · 2 · 3"));
        QCOMPARE(appFormat("提前 %.0f ms", {99.6}), QStringLiteral("提前 100 ms"));
        QCOMPARE(appFormat("%.2f%%", {0.5}), QStringLiteral("0.50%"));
        QCOMPARE(appFormat("%2$@ then %1$@", {"one", "two"}), QStringLiteral("two then one"));
    }
    void languageSwitchRetranslatesOpenQml() {
        auto store = settingsStore("language");
        AppPreferences preferences(store.get());
        AppLanguageSettings language(&preferences, {"zh-CN"});
        QCoreApplication::installTranslator(language.localization());
        QCOMPARE(language.language(), QStringLiteral("zh-Hans"));
        QCOMPARE(language.selection(), 0);
        QQmlEngine engine;
        language.setEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nText { text: qsTr(\"通用\") }", {});
        std::unique_ptr<QObject> text(component.create());
        QVERIFY(text);
        QCOMPARE(text->property("text").toString(), QStringLiteral("通用"));
        QSignalSpy changed(&language, &AppLanguageSettings::changed);
        language.select(int(AppLanguagePreference::english));
        QCOMPARE(changed.size(), 1);
        QCOMPARE(language.language(), QStringLiteral("en"));
        QCOMPARE(store->value("AppleLanguages").toStringList(), QStringList{"en"});
        QCOMPARE(text->property("text").toString(), QStringLiteral("General"));
        QCOMPARE(QCoreApplication::translate("DogSC", "关于 DogSC"), QStringLiteral("About DogSC"));
        QCOMPARE(language.format(QStringLiteral("无法设置项目位置：%@"), {"x"}),
                 QStringLiteral("Could not set the project folder: x"));
        // Back to the system language removes the override.
        language.select(int(AppLanguagePreference::system));
        QVERIFY(!store->contains("AppleLanguages"));
        QCOMPARE(text->property("text").toString(), QStringLiteral("通用"));
        QCOMPARE(language.labels().value(2), QStringLiteral("English"));
        QCoreApplication::removeTranslator(language.localization());
    }
    void everyLineIconDrawsInsideItsGrid() {
        QCOMPARE(AppLineIcon::kinds().size(), 94);
        for (const auto &kind : AppLineIcon::kinds()) {
            const auto path = AppLineIcon::path(kind);
            QVERIFY2(!path.isEmpty(), qPrintable(kind));
            const auto bounds = path.boundingRect();
            QVERIFY2(bounds.left() >= -1 && bounds.top() >= -1 && bounds.right() <= 19 &&
                         bounds.bottom() <= 19,
                     qPrintable(kind));
        }
        QVERIFY(AppLineIcon::path("unknown").isEmpty());
        // Redo is undo mirrored across the grid.
        QCOMPARE(AppLineIcon::path("redo").boundingRect().left(),
                 18 - AppLineIcon::path("undo").boundingRect().right());
        QCOMPARE(AppLineIcon::strokeWidth(12), 1.2);
        QCOMPARE(AppLineIcon::strokeWidth(18), 1.5);
        QCOMPARE(AppLineIcon::strokeWidth(28), 2.0);
        AppLineIcon icon;
        icon.setKind("record");
        icon.setColor(Qt::red);
        icon.setSize(QSizeF(36, 36));
        QImage image(36, 36, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        icon.paint(&painter);
        painter.end();
        int inked = 0;
        for (int y = 0; y < 36; ++y)
            for (int x = 0; x < 36; ++x)
                inked += qAlpha(image.pixel(x, y)) > 128;
        QVERIFY2(inked > 60, qPrintable(QString::number(inked)));
        QCOMPARE(qAlpha(image.pixel(18, 18)), 0); // between the ring and the dot
        QVERIFY(qAlpha(image.pixel(18, 4)) > 128);  // the outer ring
    }
    void dialogsChooseTheirDefaultAndCancelActions() {
        using Role = AppDialog::Action::Role;
        AppDialog single{.title = "t", .message = "m", .actions = {{"ok", "好"}}};
        QCOMPARE(single.cancelActionID().value_or(""), QStringLiteral("ok"));
        QCOMPARE(single.defaultActionID().value_or(""), QStringLiteral("ok"));
        AppDialog destructive{.actions = {{"delete", "删除", Role::destructive}}};
        QVERIFY(!destructive.cancelActionID());
        AppDialog three{.actions = {{"cancel", "取消", Role::cancel},
                                    {"other", "其他"},
                                    {"discard", "丢弃", Role::destructive},
                                    {"save", "保存", Role::primary, true}}};
        QCOMPARE(three.defaultActionID().value_or(""), QStringLiteral("save"));
        QStringList order;
        for (const auto &a : three.stackedActions())
            order << a.id;
        QCOMPARE(order, (QStringList{"save", "discard", "other", "cancel"}));
        QVERIFY(!three.isEnabled(three.actions[3], "  "));
        QVERIFY(three.isEnabled(three.actions[3], "name"));
        const auto shown = three.presentation();
        QVERIFY(shown.value("stacked").toBool());
        QCOMPARE(shown.value("actions").toList().first().toMap().value("id"), QVariant("save"));
        three.layout = AppDialog::Layout::projectDecision;
        QCOMPARE(three.presentation().value("actions").toList().size(), 3); // cancel is the close button

        AppDialogPresenter presenter;
        QStringList answers;
        presenter.present(three, [&](const AppDialog::Response &r) {
            answers << r.actionID.value_or("none") + ":" + r.input;
        });
        presenter.present(destructive, [&](const AppDialog::Response &r) {
            answers << r.actionID.value_or("none");
        });
        QCOMPARE(presenter.current().value("title").toString(), three.title);
        QVERIFY(!presenter.chooseDefault(" "));    // save needs a name
        QVERIFY(!presenter.choose("missing"));
        QVERIFY(presenter.chooseDefault("Preset"));
        QVERIFY(presenter.active());               // the next dialog follows
        QVERIFY(presenter.cancel());               // no cancel action: dismissed without one
        QVERIFY(!presenter.active());
        QCOMPARE(answers, (QStringList{"save:Preset", "none"}));
    }
    void themeFollowsTheSavedAppearance() {
        auto store = settingsStore("theme");
        AppPreferences preferences(store.get());
        AppTheme theme(&preferences);
        QVERIFY(theme.dark()); // v0.1.7 defaults to dark
        QCOMPARE(theme.value("base").value<QColor>(), AppTheme::palette(true).value("base").value<QColor>());
        preferences.setValue("app.appearance", "light");
        QVERIFY(!theme.dark());
        QCOMPARE(theme.value("ink").value<QColor>(), AppTheme::palette(false).value("ink").value<QColor>());
        QCOMPARE(theme.value("appearance").toString(), QStringLiteral("light"));
        QVERIFY(AppTheme::palette(false).value("canvas") != AppTheme::palette(true).value("canvas"));
        preferences.setValue("app.appearance", "dark");
        QVERIFY(theme.dark());
    }
    void settingsWriteTheOriginalKeys() {
        auto store = settingsStore("settings");
        AppPreferences preferences(store.get());
        AppSettingsController settings(&preferences);
        int sounds = 0;
        QStringList revealed, opened;
        settings.soundPlayer = [&] { ++sounds; };
        settings.revealer = [&](const QString &path) { revealed << path; };
        settings.privacyOpener = [&](const QString &pane) { opened << pane; };
        QCOMPARE(settings.appearance(), QStringLiteral("dark"));
        settings.setAppearance("system");
        settings.setAppearance("sepia");
        QCOMPARE(store->value("app.appearance").toString(), QStringLiteral("system"));
        settings.setPreviewMode("low");
        QCOMPARE(store->value("editor.previewResolutionMode").toString(), QStringLiteral("low"));
        settings.setCameraShape("sourceAspect");
        QCOMPARE(preferences.cameraPreviewShape(), RecordingCameraPreviewShape::sourceAspect);
        settings.setRecordsMicrophone(true);
        settings.setRecordsSystemAudio(false);
        QVERIFY(preferences.defaultMicrophoneEnabled());
        QVERIFY(!preferences.defaultSystemAudioEnabled());
        settings.setSoundEnabled(false);
        QVERIFY(!preferences.exportCompletionSoundEnabled());
        store->setValue("capture.microphone.device-name", "USB Mic");
        QCOMPARE(settings.microphoneName(), QStringLiteral("USB Mic"));

        const QString projects = m_folder.filePath("chosen/projects");
        settings.chooseProjectsFolder(QUrl::fromLocalFile(projects));
        QVERIFY(settings.fileLocationError().isEmpty());
        QCOMPARE(settings.projectsFolder(), projects);
        QVERIFY(QFileInfo(projects).isDir());
        QFile blocker(m_folder.filePath("a-file"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        settings.chooseExportFolder(QUrl::fromLocalFile(m_folder.filePath("a-file/export")));
        QVERIFY(settings.fileLocationError().contains(QStringLiteral("导出")));
        QVERIFY(settings.exportFolder() != m_folder.filePath("a-file/export"));
        settings.chooseExportFolder(QUrl::fromLocalFile(m_folder.filePath("export")));
        QVERIFY(settings.fileLocationError().isEmpty());
        QCOMPARE(settings.exportFolder(), m_folder.filePath("export"));

        settings.reveal(settings.exportFolder());
        QCOMPARE(revealed, QStringList{settings.exportFolder()});
        settings.playSampleSound();
        QCOMPARE(sounds, 1);
        settings.resetEditorWindowState();
        QVERIFY(settings.didResetWindowState());
    }
    void permissionsReadTheWindowsPrivacySwitches() {
        QCOMPARE(permissionStatus({}).value("status"), QVariant("granted"));
        QCOMPARE(permissionStatus({"Allow", "Deny", ""}).value("label"), QVariant("未授权"));
        QCOMPARE(permissionStatus({"Allow", "Allow", "Deny"}).value("status"), QVariant("missing"));
        QCOMPARE(permissionStatus({"Deny", "Allow", "Allow"}).value("label"), QVariant("系统限制"));

        auto store = settingsStore("permissions");
        AppPreferences preferences(store.get());
        AppSettingsController settings(&preferences);
        QStringList opened;
        settings.privacyOpener = [&](const QString &pane) { opened << pane; };
        QHash<QString, CapabilityConsent> consent{{"webcam", {"Allow", "Deny", ""}}, {"microphone", {}}};
        settings.consentReader = [&](const QString &capability) { return consent.value(capability); };
        QSignalSpy changed(&settings, &AppSettingsController::permissionsChanged);
        settings.refreshPermissions();
        QCOMPARE(changed.size(), 1);
        const auto items = settings.permissions();
        QCOMPARE(items.size(), 3);
        QCOMPARE(items[0].toMap().value("pane"), QVariant("screen"));
        QVERIFY(items[0].toMap().value("required").toBool());
        QCOMPARE(items[1].toMap().value("status"), QVariant("missing"));
        QCOMPARE(items[2].toMap().value("status"), QVariant("granted"));
        QVERIFY(settings.requiredPermissionsReady());
        settings.refreshPermissions();
        QCOMPARE(changed.size(), 1); // nothing changed
        settings.setSection("general");
        consent["webcam"] = {};
        settings.setSection("permissions"); // arriving on the page refreshes
        QCOMPARE(changed.size(), 2);
        settings.openPrivacySettings("webcam");
        settings.openPrivacySettings("screen");
        QCOMPARE(opened, QStringList{"webcam"});
    }
    void settingsWindowShowsEveryPage() {
        auto store = settingsStore("window");
        AppShell shell(store.get());
        shell.settings()->consentReader = [](const QString &) { return CapabilityConsent{}; };
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        shell.showSettings(QStringLiteral("general"));
        auto *window = shell.settingsWindow();
        QVERIFY(window);
        QTRY_VERIFY(window->isVisible());
        auto *loader = findItem(window->contentItem(), QStringLiteral("settings.page"));
        QVERIFY(loader);
        for (const auto *section : {"general", "editor", "recording", "permissions", "about"}) {
            shell.settings()->setSection(QString::fromLatin1(section));
            QTRY_VERIFY(loader->property("status").toInt() == 1); // Loader.Ready
            QTRY_VERIFY2(loader->height() > 150, section);
            QVERIFY(findItem(window->contentItem(), QStringLiteral("settings.section.") + section));
        }
        QTRY_VERIFY(window->height() <= 640 && window->height() >= 240);
        // DOGSC_SNAPSHOT_DIR: save every page in both appearances for review.
        if (const auto folder = qEnvironmentVariable("DOGSC_SNAPSHOT_DIR"); !folder.isEmpty()) {
            for (const auto *appearance : {"dark", "light"}) {
                shell.settings()->setAppearance(QString::fromLatin1(appearance));
                for (const auto *section : {"general", "editor", "recording", "permissions", "about"}) {
                    shell.settings()->setSection(QString::fromLatin1(section));
                    QTest::qWait(900);
                    QVERIFY(window->grabWindow().save(
                        QDir(folder).filePath(QStringLiteral("%1-%2.png").arg(section, appearance))));
                }
            }
            shell.settings()->setAppearance(QStringLiteral("dark"));
        }
        // The page in English after a live language switch.
        shell.language()->select(int(AppLanguagePreference::english));
        QCOMPARE(window->title(), QStringLiteral("DogSC Settings"));
        shell.language()->select(int(AppLanguagePreference::system));
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());
        window->close();
    }
    void dialogWindowAnswersWithTheTypedName() {
        auto store = settingsStore("dialog");
        AppShell shell(store.get());
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        std::optional<AppDialog::Response> answer;
        using Role = AppDialog::Action::Role;
        shell.dialogs()->present(
            AppDialog{.title = "保存预设", .message = "为当前样式命名。", .input = QString(),
                      .actions = {{"cancel", "取消", Role::cancel}, {"save", "保存", Role::primary, true}}},
            [&](const AppDialog::Response &r) { answer = r; });
        QQuickWindow *host = nullptr;
        QTRY_VERIFY((host = [&]() -> QQuickWindow * {
            for (auto *w : QGuiApplication::topLevelWindows())
                if (auto *q = qobject_cast<QQuickWindow *>(w); q && q->isVisible() &&
                    findItem(q->contentItem(), QStringLiteral("app.dialog.card")))
                    return q;
            return nullptr;
        }()));
        auto *input = findItem(host->contentItem(), QStringLiteral("app.dialog.input"));
        QVERIFY(input && input->isVisible());
        QVERIFY(findItem(host->contentItem(), QStringLiteral("app.dialog.action.save")));
        QVERIFY(!shell.dialogs()->chooseDefault(input->property("text").toString()));
        input->setProperty("text", QStringLiteral("演示"));
        QVERIFY(shell.dialogs()->chooseDefault(input->property("text").toString()));
        QVERIFY(answer);
        QCOMPARE(answer->actionID.value_or(""), QStringLiteral("save"));
        QCOMPARE(answer->input, QStringLiteral("演示"));
        QTRY_VERIFY(!host->isVisible());
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());
    }
    void trayMenuOpensAboveThePointerAndRunsItsCommands() {
        const QRect screen(0, 0, 1920, 1040);
        QCOMPARE(trayMenuFrame({1700, 1030}, {232, 200}, screen), QRect(1468, 830, 232, 200));
        QCOMPARE(trayMenuFrame({100, 1030}, {232, 200}, screen), QRect(100, 830, 232, 200));
        QCOMPARE(trayMenuFrame({100, 50}, {232, 200}, screen), QRect(100, 50, 232, 200));
        auto store = settingsStore("tray");
        QTemporaryDir isolatedProjects;
        QVERIFY(isolatedProjects.isValid());
        AppShell shell(store.get());
        shell.preferences()->setSavedProjectsFolder(isolatedProjects.path());
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        shell.showTrayMenu({600, 600});
        auto *menu = shell.trayMenuWindow();
        QVERIFY(menu);
        QTRY_VERIFY(menu->isVisible());
        QVERIFY2(menu->width() >= 162 && menu->width() <= 240, qPrintable(QString::number(menu->width())));
        QVERIFY2(menu->height() > 150 && menu->height() < 360, qPrintable(QString::number(menu->height())));
        QCOMPARE(menu->y() + menu->height(), 600);
        auto *guide = findItem(menu->contentItem(), QStringLiteral("tray.guide"));
        QVERIFY(guide && findItem(menu->contentItem(), QStringLiteral("tray.openEditor")) &&
                findItem(menu->contentItem(), QStringLiteral("tray.quit")));
        if (const auto folder = qEnvironmentVariable("DOGSC_SNAPSHOT_DIR"); !folder.isEmpty()) {
            QTest::qWait(300);
            QVERIFY(menu->grabWindow().save(QDir(folder).filePath(QStringLiteral("tray-menu.png"))));
        }
        QSignalSpy quit(&shell, &AppShell::quitRequested);
        QSignalSpy guided(&shell, &AppShell::firstLaunchGuideRequested);
        QSignalSpy openedEditor(&shell, &AppShell::openEditorRequested);
        shell.runTrayCommand(QStringLiteral("openEditor"));
        QCOMPARE(openedEditor.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(menu, "run", Q_ARG(QVariant, QStringLiteral("quit"))));
        QTRY_COMPARE(quit.count(), 1);
        QVERIFY(!menu->isVisible());
        shell.runTrayCommand(QStringLiteral("guide"));
        QCOMPARE(guided.count(), int(shell.settings()->guideAvailable()));
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());
    }
    void singleInstanceGuardAndSettingWork() {
        auto store = settingsStore("single-instance");
        AppShell shell(store.get());
        QVERIFY(shell.settings()->singleInstanceEnabled());
        shell.settings()->setSingleInstanceEnabled(false);
        QVERIFY(!shell.settings()->singleInstanceEnabled());
        QVERIFY(!shell.preferences()->singleInstanceEnabled());
        shell.settings()->setSingleInstanceEnabled(true);
        QVERIFY(shell.settings()->singleInstanceEnabled());

        const QString key = QStringLiteral("dogsc-test-%1").arg(QCoreApplication::applicationPid());
        SingleInstanceGuard primary(key);
        SingleInstanceGuard secondary(key);
        QSignalSpy spy(&primary, &SingleInstanceGuard::activationRequested);

        QVERIFY(primary.tryAcquireOrActivateExisting());
        QVERIFY(primary.isActive());
        QVERIFY(!secondary.tryAcquireOrActivateExisting(QStringLiteral("C:/demo/video.mp4")));
        QVERIFY(!secondary.isActive());
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("C:/demo/video.mp4"));

        // Releasing the primary guard lets another instance acquire immediately.
        primary.release();
        QVERIFY(!primary.isActive());
        QVERIFY(secondary.tryAcquireOrActivateExisting());
        QVERIFY(secondary.isActive());
        secondary.release();
    }
    void defaultExportSpecSettingsRoundTrip() {
        auto store = settingsStore("default-export-spec");
        AppShell shell(store.get());
        QCOMPARE(shell.settings()->defaultExportCodec(), QStringLiteral("h264"));
        QCOMPARE(shell.settings()->defaultExportQuality(), QStringLiteral("high"));
        QCOMPARE(shell.preferences()->defaultExportVideoCodec(), ExportVideoCodec::h264);
        QCOMPARE(shell.preferences()->defaultExportQuality(), ExportQuality::high);

        shell.settings()->setDefaultExportCodec(QStringLiteral("hevc"));
        shell.settings()->setDefaultExportQuality(QStringLiteral("maximum"));
        QCOMPARE(shell.settings()->defaultExportCodec(), QStringLiteral("hevc"));
        QCOMPARE(shell.settings()->defaultExportQuality(), QStringLiteral("maximum"));
        QCOMPARE(shell.preferences()->defaultExportVideoCodec(), ExportVideoCodec::hevc);
        QCOMPARE(shell.preferences()->defaultExportQuality(), ExportQuality::maximum);

        // Invalid values are ignored.
        shell.settings()->setDefaultExportCodec(QStringLiteral("vp9"));
        shell.settings()->setDefaultExportQuality(QStringLiteral("ultra"));
        QCOMPARE(shell.settings()->defaultExportCodec(), QStringLiteral("hevc"));
        QCOMPARE(shell.settings()->defaultExportQuality(), QStringLiteral("maximum"));
    }
    void updateCheckerContracts() {
        QVERIFY(AppSettingsController::compareSemver(QStringLiteral("0.2.1"), QStringLiteral("v0.3.0")) < 0);
        QVERIFY(AppSettingsController::compareSemver(QStringLiteral("0.2.1"), QStringLiteral("v0.2.1.1")) < 0);
        QCOMPARE(AppSettingsController::compareSemver(QStringLiteral("0.2.1"), QStringLiteral("v0.2.1")), 0);
        QVERIFY(AppSettingsController::compareSemver(QStringLiteral("0.2.1"), QStringLiteral("v0.1.9")) > 0);

        auto store = settingsStore("update-checker");
        AppShell shell(store.get());
        auto *settings = shell.settings();
        QVERIFY(settings->autoCheckUpdates());
        settings->setAutoCheckUpdates(false);
        QVERIFY(!settings->autoCheckUpdates());

        // Newer release available.
        settings->updateFetcher = [](std::function<void(QByteArray, QString)> done) {
            done(QByteArrayLiteral("{\"tag_name\":\"v0.9.0\",\"body\":\"新特性说明\",\"html_url\":\"https://example.com/r\"}"),
                 {});
        };
        settings->checkForUpdates();
        QVERIFY(!settings->checkingUpdates());
        QVERIFY(settings->updateAvailable());
        QCOMPARE(settings->latestVersion(), QStringLiteral("v0.9.0"));
        QCOMPARE(settings->updateReleaseNotes(), QStringLiteral("新特性说明"));
        QCOMPARE(settings->updateDownloadUrl(), QStringLiteral("https://example.com/r"));

        // Already up to date.
        settings->updateFetcher = [](std::function<void(QByteArray, QString)> done) {
            done(QByteArrayLiteral("{\"tag_name\":\"v0.4.3\",\"body\":\"当前版本\",\"html_url\":\"https://example.com/cur\"}"),
                 {});
        };
        settings->checkForUpdates();
        QVERIFY(!settings->updateAvailable());
        QVERIFY(settings->updateStatusText().contains(QStringLiteral("已是最新版本")));

        // Network failure reports error cleanly.
        settings->updateFetcher = [](std::function<void(QByteArray, QString)> done) {
            done({}, QStringLiteral("timeout"));
        };
        settings->checkForUpdates();
        QVERIFY(!settings->updateAvailable());
        QVERIFY(settings->updateStatusText().contains(QStringLiteral("检查更新失败")));

        // SettingsAboutPage loads cleanly in QML.
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        shell.showSettings(QStringLiteral("about"));
        auto *win = shell.settingsWindow();
        QVERIFY(win);
        QTRY_VERIFY(win->isVisible());
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());
    }
    void appIconIsTheRecordMark() {
        const auto icon = appIconImage(64);
        QCOMPARE(icon.size(), QSize(64, 64));
        QCOMPARE(qAlpha(icon.pixel(0, 0)), 0);                      // outside the squircle
        QCOMPARE(icon.pixelColor(32, 32), QColor(Qt::white));        // the dot
        QVERIFY(icon.pixelColor(32, 20).red() > 200);                // the red button
        QVERIFY(icon.pixelColor(10, 32).red() < 80);                 // graphite body
    }
    void phase4FoldersScrollMemoryAndCompactHevcContracts() {
        auto store = settingsStore("phase4-shell");
        AppShell shell(store.get());
        auto *settings = shell.settings();

        // 1. Per-section scroll position memory.
        QCOMPARE(settings->sectionScrollY(QStringLiteral("general")), 0.0);
        settings->setSectionScrollY(QStringLiteral("general"), 142.5);
        settings->setSectionScrollY(QStringLiteral("recording"), 88.0);
        settings->setSectionScrollY(QStringLiteral("ai"), -25.0);
        QCOMPARE(settings->sectionScrollY(QStringLiteral("general")), 142.5);
        QCOMPARE(settings->sectionScrollY(QStringLiteral("recording")), 88.0);
        QCOMPARE(settings->sectionScrollY(QStringLiteral("ai")), 0.0);
        settings->clearSectionScrollMemory();
        QCOMPARE(settings->sectionScrollY(QStringLiteral("general")), 0.0);

        // 2. Tray commands for one-click open projects / export folder.
        QStringList revealed;
        settings->revealer = [&](const QString &p) { revealed.push_back(p); };
        shell.runTrayCommand(QStringLiteral("openProjectsFolder"));
        shell.runTrayCommand(QStringLiteral("openExportFolder"));
        QCOMPARE(revealed.size(), 2);
        QCOMPARE(revealed[0], shell.preferences()->savedProjectsFolder());
        QCOMPARE(revealed[1], shell.preferences()->exportDirectory());

        // 3. Single-window compact HEVC preference persistence.
        QCOMPARE(settings->windowCaptureCompactHevc(), false);
        settings->setWindowCaptureCompactHevc(true);
        QCOMPARE(settings->windowCaptureCompactHevc(), true);
        QCOMPARE(shell.preferences()->windowCaptureCompactHevc(), true);
    }

    void phase11ShortcutsUpdateAndExportCacheSettingsContract() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings settingsStore(temp.filePath(QStringLiteral("phase11.ini")), QSettings::IniFormat);
        AppShell shell(&settingsStore);
        auto *settings = shell.settings();

        // 1. Shortcuts settings page & Windows-native key bindings (no macOS glyphs).
        settings->setSection(QStringLiteral("shortcuts"));
        QCOMPARE(settings->section(), QStringLiteral("shortcuts"));
        const QVariantList groups = settings->shortcutGroups();
        QVERIFY(groups.size() >= 4);
        bool sawCtrl = false, sawAlt = false;
        for (const QVariant &gVar : groups) {
            const QVariantMap g = gVar.toMap();
            QVERIFY(!g.value(QStringLiteral("title")).toString().isEmpty());
            const QVariantList items = g.value(QStringLiteral("items")).toList();
            QVERIFY(!items.isEmpty());
            for (const QVariant &itVar : items) {
                const QString keys = itVar.toMap().value(QStringLiteral("keys")).toString();
                QVERIFY(!keys.isEmpty());
                QVERIFY(!keys.contains(QChar(0x2318))); // no macOS ⌘
                QVERIFY(!keys.contains(QChar(0x2325))); // no macOS ⌥
                if (keys.contains(QStringLiteral("Ctrl")))
                    sawCtrl = true;
                if (keys.contains(QStringLiteral("Alt")))
                    sawAlt = true;
            }
        }
        QVERIFY(sawCtrl);
        QVERIFY(sawAlt);

        // 2. GitHub release asset parsing (.exe preferred over .zip) + injectable update download & install.
        const QByteArray releaseJson =
            "{"
            "\"tag_name\": \"v9.9.9\","
            "\"html_url\": \"https://example.com/r\","
            "\"body\": \"Phase 11 release notes\","
            "\"assets\": ["
            "  {\"name\": \"DogSC-9.9.9-win64.zip\", \"size\": 12000000, \"browser_download_url\": \"mock-asset://win64-zip\"},"
            "  {\"name\": \"DogSC-Setup-9.9.9-x64.exe\", \"size\": 15000000, \"browser_download_url\": \"mock-asset://setup-x64-exe\"}"
            "]"
            "}";
        settings->updateFetcher = [&](std::function<void(QByteArray, QString)> cb) {
            cb(releaseJson, {});
        };
        settings->checkForUpdates();
        QVERIFY(settings->updateAvailable());
        QCOMPARE(settings->latestVersion(), QStringLiteral("v9.9.9"));
        QCOMPARE(settings->updateAssetName(), QStringLiteral("DogSC-Setup-9.9.9-x64.exe"));
        QCOMPARE(settings->updateInstallerUrl(), QStringLiteral("mock-asset://setup-x64-exe"));
        QCOMPARE(settings->updateAssetSizeBytes(), 15000000);

        settings->setUpdateDownloadDirectory(temp.filePath(QStringLiteral("updates")));
        QString launchedInstaller;
        settings->installerLauncher = [&](const QString &path) {
            launchedInstaller = path;
            return true;
        };
        settings->updateDownloader = [&](const QString &url, const QString &destPath,
                                         std::function<void(double)> onProgress,
                                         std::function<void(QString, QString)> onFinished) {
            QCOMPARE(url, QStringLiteral("mock-asset://setup-x64-exe"));
            onProgress(0.5);
            QVERIFY(settings->downloadingUpdate());
            QCOMPARE(settings->updateDownloadProgress(), 0.5);
            QFile f(destPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("MZ-dummy-installer");
            f.close();
            onFinished(destPath, {});
        };
        settings->downloadUpdate();
        QVERIFY(!settings->downloadingUpdate());
        QCOMPARE(settings->updateDownloadProgress(), 1.0);
        QVERIFY(QFileInfo::exists(settings->downloadedUpdatePath()));
        QVERIFY(settings->installDownloadedUpdate());
        QCOMPARE(launchedInstaller, settings->downloadedUpdatePath());

        // 3. Export cache settings & cleanup in isolated cache root.
        const QString cacheRoot = temp.filePath(QStringLiteral("export-cache"));
        QDir().mkpath(cacheRoot);
        {
            QFile dummy(QDir(cacheRoot).filePath(QStringLiteral("abc123.mp4")));
            QVERIFY(dummy.open(QIODevice::WriteOnly));
            dummy.write(QByteArray(8192, 'X'));
        }
        settings->setExportCacheRoot(cacheRoot);
        QCOMPARE(settings->exportCacheEnabled(), true);
        QCOMPARE(settings->exportCacheLimitMB(), 2048);
        QCOMPARE(settings->exportCacheUsageBytes(), 8192);
        QVERIFY(!settings->exportCacheUsageText().isEmpty());

        settings->setExportCacheEnabled(false);
        QCOMPARE(settings->exportCacheEnabled(), false);
        settings->setExportCacheLimitMB(4096);
        QCOMPARE(settings->exportCacheLimitMB(), 4096);

        settings->clearExportCache();
        QCOMPARE(settings->exportCacheUsageBytes(), 0);
        QCOMPARE(settings->exportCacheUsageText(), QStringLiteral("0 B"));
    }

    void phase12I18nCompletenessContract() {
        AppLocalization loc;
        loc.apply(AppLanguagePreference::english, {QStringLiteral("en-US")});
        QCOMPARE(loc.language(), QStringLiteral("en"));

        // Key Phase 6–12 Chinese UI strings must all resolve to non-Chinese English labels.
        const QStringList requiredKeys = {
            QStringLiteral("镜头质感"),
            QStringLiteral("快捷键"),
            QStringLiteral("导出缓存"),
            QStringLiteral("口播精剪"),
            QStringLiteral("字形轮廓阴影"),
            QStringLiteral("扫描停顿与重复句"),
            QStringLiteral("应用勾选剪除"),
            QStringLiteral("语音识别与字幕对齐（零臃肿 ASR）"),
            QStringLiteral("内置配乐 · Mono"),
            QStringLiteral("补录旁白"),
        };
        for (const QString &key : requiredKeys) {
            const QString translated = loc.localized(key);
            QVERIFY2(!translated.isEmpty(), qPrintable(QStringLiteral("Empty translation for: ") + key));
            QVERIFY2(translated != key, qPrintable(QStringLiteral("Untranslated key: ") + key));
        }

        // Verify en.strings and windows-en.strings both parse cleanly with zero empty keys.
        QFile enFile(QStringLiteral(":/dogsc/i18n/en.strings"));
        QVERIFY(enFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const auto enTable = parseStringsTable(QString::fromUtf8(enFile.readAll()));
        QVERIFY(enTable.size() > 3500);

        QFile winEnFile(QStringLiteral(":/dogsc/i18n/windows-en.strings"));
        QVERIFY(winEnFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const auto winEnTable = parseStringsTable(QString::fromUtf8(winEnFile.readAll()));
        QVERIFY(winEnTable.size() >= 350);
    }

    void phase13CustomShortcutsContract() {
        auto store = settingsStore("phase13-shortcuts");
        AppShell shell(store.get());
        auto *settings = shell.settings();

        QCOMPARE(settings->hasCustomShortcuts(), false);
        QCOMPARE(settings->settingsWindowOpen(), false);
        settings->setSettingsWindowOpen(true);
        QCOMPARE(settings->settingsWindowOpen(), true);
        settings->setSettingsWindowOpen(false);

        const QString defaultPlay = settings->shortcutForAction(QStringLiteral("editor.togglePlayback"));
        QVERIFY(!defaultPlay.isEmpty());
        settings->setCustomShortcut(QStringLiteral("editor.togglePlayback"), QStringLiteral("Ctrl+Alt+P"));
        QCOMPARE(settings->hasCustomShortcuts(), true);
        QCOMPARE(settings->shortcutForAction(QStringLiteral("editor.togglePlayback")),
                 QStringLiteral("Ctrl+Alt+P"));

        bool foundCustom = false;
        for (const QVariant &gVar : settings->shortcutGroups()) {
            const QVariantList items = gVar.toMap().value(QStringLiteral("items")).toList();
            for (const QVariant &itVar : items) {
                const QVariantMap it = itVar.toMap();
                if (it.value(QStringLiteral("id")).toString() == QStringLiteral("editor.togglePlayback")) {
                    QCOMPARE(it.value(QStringLiteral("keys")).toString(), QStringLiteral("Ctrl+Alt+P"));
                    QCOMPARE(it.value(QStringLiteral("isCustom")).toBool(), true);
                    foundCustom = true;
                }
            }
        }
        QVERIFY(foundCustom);

        settings->resetCustomShortcut(QStringLiteral("editor.togglePlayback"));
        QCOMPARE(settings->hasCustomShortcuts(), false);
        QCOMPARE(settings->shortcutForAction(QStringLiteral("editor.togglePlayback")), defaultPlay);

        settings->setCustomShortcut(QStringLiteral("editor.split"), QStringLiteral("Ctrl+Alt+U"));
        QCOMPARE(settings->hasCustomShortcuts(), true);
        settings->resetAllCustomShortcuts();
        QCOMPARE(settings->hasCustomShortcuts(), false);

        // SettingsShortcutsPage loads cleanly inside SettingsWindow with zero QML warnings.
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        shell.showSettings(QStringLiteral("shortcuts"));
        auto *win = shell.settingsWindow();
        QVERIFY(win);
        QTRY_VERIFY(win->isVisible());
        QCOMPARE(settings->settingsWindowOpen(), true);
        win->close();
        QTRY_VERIFY(!win->isVisible());
        QCOMPARE(settings->settingsWindowOpen(), false);
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());
    }

    void phase15AutoUpdateOfferDeferralAndI18nContract() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto store = settingsStore("phase15-update-offer");
        AppShell shell(store.get());
        auto *settings = shell.settings();
        QVERIFY(settings);

        // 1. Update found while busy (recording/exporting) stays deferred until cleared.
        settings->setUpdatePresentationDeferred(true);
        QSignalSpy offerSpy(settings, &AppSettingsController::updateOfferReady);
        const QByteArray releaseJson =
            "{"
            "\"tag_name\":\"v9.9.9\","
            "\"body\":\"- Fixed speedup audio transition\\n- Added compact update offer\","
            "\"html_url\":\"mock-release://v9.9.9\","
            "\"assets\":[{"
            "\"name\":\"DogSC-v9.9.9-win64-setup.exe\","
            "\"browser_download_url\":\"mock-asset://setup-9.9.9-exe\","
            "\"size\":12000000"
            "}]"
            "}";
        settings->updateFetcher = [&](std::function<void(QByteArray, QString)> cb) {
            cb(releaseJson, {});
        };
        settings->checkForUpdates();
        QVERIFY(settings->updateAvailable());
        QCOMPARE(settings->updateOfferVisible(), false);
        QCOMPARE(offerSpy.count(), 0);

        // Clearing deferral immediately presents the pending offer.
        settings->setUpdatePresentationDeferred(false);
        QCOMPARE(settings->updateOfferVisible(), true);
        QCOMPARE(offerSpy.count(), 1);

        // "稍后" hides the offer for this version cleanly.
        settings->dismissUpdateOffer();
        QCOMPARE(settings->updateOfferVisible(), false);

        // A newer version offer re-appears and "立即更新" triggers download + synced percent text.
        const QByteArray newerJson =
            "{"
            "\"tag_name\":\"v9.10.0\","
            "\"body\":\"- Faster export cache\","
            "\"html_url\":\"mock-release://v9.10.0\","
            "\"assets\":[{"
            "\"name\":\"DogSC-v9.10.0-win64-setup.exe\","
            "\"browser_download_url\":\"mock-asset://setup-9.10.0-exe\","
            "\"size\":12500000"
            "}]"
            "}";
        settings->updateFetcher = [&](std::function<void(QByteArray, QString)> cb) {
            cb(newerJson, {});
        };
        settings->checkForUpdates();
        QCOMPARE(settings->updateOfferVisible(), true);

        settings->setUpdateDownloadDirectory(temp.filePath(QStringLiteral("updates")));
        QString midPercentText;
        settings->updateDownloader = [&](const QString &url, const QString &destPath,
                                         std::function<void(double)> onProgress,
                                         std::function<void(QString, QString)> onFinished) {
            QCOMPARE(url, QStringLiteral("mock-asset://setup-9.10.0-exe"));
            onProgress(0.65);
            midPercentText = settings->updateDownloadPercentText();
            QFile f(destPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("MZ-dummy-installer");
            f.close();
            onFinished(destPath, {});
        };
        settings->acceptUpdateOffer();
        QCOMPARE(midPercentText, QStringLiteral("65%"));
        QCOMPARE(settings->updateDownloadPercentText(), QStringLiteral("100%"));
        QVERIFY(QFileInfo::exists(settings->downloadedUpdatePath()));

        // 2. UpdateOfferDialog.qml compiles & instantiates with zero QML warnings.
        settings->dismissUpdateOffer();
        QQmlApplicationEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings += errors; });
        shell.install(&engine);
        QQmlComponent comp(&engine, QUrl(QStringLiteral("qrc:/dogsc/qml/UpdateOfferDialog.qml")));
        QVERIFY2(comp.status() == QQmlComponent::Ready, qPrintable(comp.errorString()));
        std::unique_ptr<QObject> dlg(comp.create());
        QVERIFY(dlg != nullptr);
        for (const auto &w : warnings)
            qWarning().noquote() << w.toString();
        QVERIFY(warnings.isEmpty());

        // 3. Key Phase 13–15 strings resolve to English via AppLocalization.
        AppLocalization loc;
        loc.apply(AppLanguagePreference::english, {QStringLiteral("en-US")});
        QCOMPARE(loc.language(), QStringLiteral("en"));
        const QStringList p15Keys = {
            QStringLiteral("标记为已完成"),
            QStringLiteral("清除预渲染缓存"),
            QStringLiteral("清理其他项目"),
            QStringLiteral("预渲染选中范围"),
            QStringLiteral("在资源管理器中显示"),
            QStringLiteral("复制路径"),
            QStringLiteral("发现新版本"),
            QStringLiteral("立即更新"),
            QStringLiteral("稍后"),
        };
        for (const QString &key : p15Keys) {
            const QString translated = loc.localized(key);
            QVERIFY2(!translated.isEmpty() && translated != key,
                     qPrintable(QStringLiteral("Missing EN translation for: ") + key));
        }
    }
};
QTEST_MAIN(AppShellTests)
#include "AppShellTests.moc"
