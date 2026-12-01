#pragma once
#include "AppDialog.h"
#include "AppLocalization.h"
#include "AppSettingsController.h"
#include "AppTheme.h"
#include <QImage>
#include <QPointer>
#include <QRect>
#include <QSettings>
#include <QVariantList>
#include <memory>
class QQmlApplicationEngine;
class QSystemTrayIcon;
class QQuickWindow;
namespace dogsc {
// The app mark: a graphite squircle carrying the record button.
QImage appIconImage(int size);
// Where the tray menu opens: its bottom-left corner at the pointer, flipped
// left or below when that would leave the visible area.
QRect trayMenuFrame(const QPoint &pointer, QSize size, const QRect &visible);

// Application-wide services every window shares: stored preferences, the
// live language, the theme, the settings window, dialogs and the tray menu
// that stands in for the original's menu-bar commands.
class AppShell : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList recentProjects READ recentProjects NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList recoverableProjects READ recoverableProjects NOTIFY catalogChanged)
  public:
    // `settings` defaults to the per-user registry store.
    explicit AppShell(QSettings *settings = nullptr, QObject *parent = nullptr);
    ~AppShell() override;
    AppPreferences *preferences() {
        return m_preferences.get();
    }
    AppLanguageSettings *language() {
        return m_language.get();
    }
    AppTheme *theme() {
        return m_theme.get();
    }
    AppSettingsController *settings() {
        return m_settings.get();
    }
    AppDialogPresenter *dialogs() {
        return &m_dialogs;
    }
    // Registers the context objects and QML types and starts the dialog host.
    void install(QQmlApplicationEngine *);
    // Shows the system-tray entry with the application commands.
    void installTrayIcon();
    QQuickWindow *settingsWindow() const;
    QQuickWindow *trayMenuWindow() const;
    void showTrayMenu(const QPoint &pointer);
    // "open", "openProject", "openProjectPath:<path>", "settings", "guide", "about" or "quit".
    Q_INVOKABLE void runTrayCommand(const QString &command);
    Q_INVOKABLE void refreshProjectCatalog();
    QVariantList recentProjects() const {
        return m_recentProjects;
    }
    QVariantList recoverableProjects() const {
        return m_recoverableProjects;
    }
  public slots:
    void showSettings(const QString &section = {});
  signals:
    void showMainWindowRequested();
    void openEditorRequested();
    void openProjectRequested();
    void openProjectPathRequested(const QString &path);
    void firstLaunchGuideRequested();
    void quitRequested();
    void catalogChanged();

  private:
    void retranslateTray();
    std::unique_ptr<QSettings> m_ownedSettings;
    std::unique_ptr<AppPreferences> m_preferences;
    std::unique_ptr<AppLanguageSettings> m_language;
    std::unique_ptr<AppTheme> m_theme;
    std::unique_ptr<AppSettingsController> m_settings;
    AppDialogPresenter m_dialogs;
    QPointer<QQmlApplicationEngine> m_engine;
    QPointer<QObject> m_settingsWindow, m_trayMenuWindow;
    std::unique_ptr<QSystemTrayIcon> m_tray;
    QVariantList m_recentProjects;
    QVariantList m_recoverableProjects;
};
} // namespace dogsc
