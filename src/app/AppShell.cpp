#include "AppShell.h"
#include "storage/ProjectOpening.h"
#include "AppLineIcon.h"
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QGuiApplication>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickWindow>
#include <QScreen>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#ifdef Q_OS_WIN
#include <windows.h>
#include <objbase.h>
#endif
namespace dogsc {
namespace {
#ifdef Q_OS_WIN
void pinProcessMtaForWinRt() {
    // Qt 6's QLocale::system().uiLanguages() uses C++/WinRT
    // GlobalizationPreferences::Languages(), which only calls
    // CoIncrementMTAUsage when RoGetActivationFactory returns
    // CO_E_NOTINITIALIZED. If a background worker holds an MTA via
    // CoInitializeEx(COINIT_MULTITHREADED) during the first query, WinRT
    // caches the factory pointer without pinning the MTA; once that worker
    // calls CoUninitialize(), COM tears down the MTA and invalidates the
    // cached factory, causing a 0xc0000005 crash on later calls (notably
    // under QT_QPA_PLATFORM=offscreen).
    static const bool pinned = [] {
        CO_MTA_USAGE_COOKIE cookie = nullptr;
        return SUCCEEDED(CoIncrementMTAUsage(&cookie));
    }();
    (void)pinned;
}
#endif
class AppIconProvider : public QQuickImageProvider {
  public:
    AppIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *size, const QSize &requested) override {
        const int side = std::max({requested.width(), requested.height(), 64});
        if (size)
            *size = QSize(side, side);
        return appIconImage(side);
    }
};
QString text(const char *key) {
    return QCoreApplication::translate("DogSC", key);
}
} // namespace

QImage appIconImage(int size) {
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF tile(size * .06, size * .06, size * .88, size * .88);
    QLinearGradient body(tile.topLeft(), tile.bottomLeft());
    body.setColorAt(0, QColor::fromRgbF(.17f, .18f, .21f));
    body.setColorAt(1, QColor::fromRgbF(.06f, .065f, .075f));
    painter.setPen(Qt::NoPen);
    painter.setBrush(body);
    painter.drawRoundedRect(tile, tile.width() * .2237, tile.height() * .2237);
    painter.setPen(QPen(QColor::fromRgbF(1, 1, 1, .17f), std::max(1.0, size / 128.0)));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(tile.adjusted(.5, .5, -.5, -.5), tile.width() * .2237, tile.height() * .2237);
    const QPointF center = tile.center();
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor::fromRgbF(1, .27f, .23f));
    painter.drawEllipse(center, size * .25, size * .25);
    painter.setBrush(Qt::white);
    painter.drawEllipse(center, size * .085, size * .085);
    return image;
}

QRect trayMenuFrame(const QPoint &pointer, QSize size, const QRect &visible) {
    int x = pointer.x();
    if (x + size.width() > visible.right() + 1)
        x = pointer.x() - size.width();
    int y = pointer.y() - size.height();
    if (y < visible.top())
        y = pointer.y();
    x = std::clamp(x, visible.left(), std::max(visible.left(), visible.right() + 1 - size.width()));
    y = std::clamp(y, visible.top(), std::max(visible.top(), visible.bottom() + 1 - size.height()));
    return QRect(QPoint(x, y), size);
}

AppShell::AppShell(QSettings *settings, QObject *parent) : QObject(parent) {
    if (!settings) {
        m_ownedSettings = std::make_unique<QSettings>(QStringLiteral("DogSC"), QStringLiteral("DogSC"));
        settings = m_ownedSettings.get();
    }
    m_preferences = std::make_unique<AppPreferences>(settings);
#ifdef Q_OS_WIN
    pinProcessMtaForWinRt();
#endif
    m_language = std::make_unique<AppLanguageSettings>(m_preferences.get(), QLocale::system().uiLanguages());
    QCoreApplication::installTranslator(m_language->localization());
    m_theme = std::make_unique<AppTheme>(m_preferences.get());
    m_settings = std::make_unique<AppSettingsController>(m_preferences.get());
    connect(m_settings.get(), &AppSettingsController::firstLaunchGuideRequested, this,
            &AppShell::firstLaunchGuideRequested);
    connect(m_language.get(), &AppLanguageSettings::changed, this, [this] {
        m_settings->refreshPermissions();
        retranslateTray();
    });
}

AppShell::~AppShell() {
    if (m_settingsWindow)
        delete m_settingsWindow.data();
    if (m_trayMenuWindow)
        delete m_trayMenuWindow.data();
    QCoreApplication::removeTranslator(m_language->localization());
}

void AppShell::install(QQmlApplicationEngine *engine) {
    m_engine = engine;
    m_language->setEngine(engine);
    qmlRegisterType<AppLineIcon>("DogSC", 1, 0, "AppLineIcon");
    engine->addImageProvider(QStringLiteral("dogsc"), new AppIconProvider);
    auto *context = engine->rootContext();
    context->setContextProperty(QStringLiteral("theme"), m_theme.get());
    context->setContextProperty(QStringLiteral("language"), m_language.get());
    context->setContextProperty(QStringLiteral("settings"), m_settings.get());
    context->setContextProperty(QStringLiteral("dialogs"), &m_dialogs);
    context->setContextProperty(QStringLiteral("appShell"), this);
    context->setContextProperty(QStringLiteral("homeFolder"), QDir::homePath());
    // The original project's pages; the support sheet shows its fallback
    // until a build carries an appreciation image.
    context->setContextProperty(
        QStringLiteral("appLinks"),
        QVariantMap{{"source", QStringLiteral("https://github.com/laogou717/dogsc")},
                    {"feedback", QStringLiteral("https://github.com/laogou717/dogsc/issues")},
                    {"appreciationImage", QString()}});
    QQmlComponent dialogHost(engine, QUrl(QStringLiteral("qrc:/dogsc/qml/AppDialogWindow.qml")));
    if (auto *host = dialogHost.create())
        host->setParent(this);
}

QQuickWindow *AppShell::settingsWindow() const {
    return qobject_cast<QQuickWindow *>(m_settingsWindow.data());
}

void AppShell::showSettings(const QString &section) {
    if (!m_engine)
        return;
    if (!m_settingsWindow) {
        QQmlComponent component(m_engine, QUrl(QStringLiteral("qrc:/dogsc/qml/SettingsWindow.qml")));
        m_settingsWindow = component.create();
        if (!m_settingsWindow) {
            qWarning().noquote() << component.errorString();
            return;
        }
    }
    QMetaObject::invokeMethod(m_settingsWindow, "show", Q_ARG(QVariant, section));
}

QQuickWindow *AppShell::trayMenuWindow() const {
    return qobject_cast<QQuickWindow *>(m_trayMenuWindow.data());
}

void AppShell::refreshProjectCatalog() {
    const QString saved = m_preferences ? m_preferences->savedProjectsFolder() : QString{};
    const QString working = AppPreferences::workingProjectsFolder();
    const auto snap = ProjectCatalogSnapshot::load(saved, working, 4);
    QVariantList rec, recov;
    for (const auto &e : snap.recent) {
        rec.append(QVariantMap{{QStringLiteral("path"), e.path}, {QStringLiteral("title"), e.title}});
    }
    for (const auto &e : snap.recoverable) {
        recov.append(QVariantMap{{QStringLiteral("path"), e.path}, {QStringLiteral("title"), e.title}});
    }
    if (rec != m_recentProjects || recov != m_recoverableProjects) {
        m_recentProjects = std::move(rec);
        m_recoverableProjects = std::move(recov);
        emit catalogChanged();
    }
}

void AppShell::showTrayMenu(const QPoint &pointer) {
    if (!m_engine)
        return;
    refreshProjectCatalog();
    if (!m_trayMenuWindow) {
        QQmlComponent component(m_engine, QUrl(QStringLiteral("qrc:/dogsc/qml/TrayMenuWindow.qml")));
        m_trayMenuWindow = component.create();
        if (!m_trayMenuWindow) {
            qWarning().noquote() << component.errorString();
            return;
        }
    }
    const QSize size(m_trayMenuWindow->property("menuWidth").toInt(),
                     m_trayMenuWindow->property("menuHeight").toInt());
    QScreen *screen = QGuiApplication::screenAt(pointer);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect visible = screen ? screen->availableGeometry() : QRect(pointer - QPoint(400, 400), QSize(800, 800));
    const QRect frame = trayMenuFrame(pointer, size, visible);
    QMetaObject::invokeMethod(m_trayMenuWindow, "popup", Q_ARG(QVariant, frame.x()), Q_ARG(QVariant, frame.y()));
}

void AppShell::runTrayCommand(const QString &command) {
    if (command == QLatin1String("open"))
        emit showMainWindowRequested();
    else if (command == QLatin1String("openEditor"))
        emit openEditorRequested();
    else if (command == QLatin1String("openProject"))
        emit openProjectRequested();
    else if (command.startsWith(QLatin1String("openProjectPath:")))
        emit openProjectPathRequested(command.mid(16));
    else if (command == QLatin1String("openProjectsFolder") && m_settings && m_preferences)
        m_settings->reveal(m_preferences->savedProjectsFolder());
    else if (command == QLatin1String("openExportFolder") && m_settings && m_preferences)
        m_settings->reveal(m_preferences->exportDirectory());
    else if (command == QLatin1String("settings"))
        showSettings();
    else if (command == QLatin1String("guide") && m_settings->guideAvailable())
        emit firstLaunchGuideRequested();
    else if (command == QLatin1String("about"))
        showSettings(QStringLiteral("about"));
    else if (command == QLatin1String("quit"))
        emit quitRequested();
}

void AppShell::installTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = std::make_unique<QSystemTrayIcon>(QIcon(QPixmap::fromImage(appIconImage(64))));
    connect(m_tray.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Context)
            showTrayMenu(QCursor::pos());
        else if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            emit showMainWindowRequested();
    });
    retranslateTray();
    m_tray->show();
}

void AppShell::retranslateTray() {
    if (m_tray)
        m_tray->setToolTip(QStringLiteral("DogSC"));
}
} // namespace dogsc
