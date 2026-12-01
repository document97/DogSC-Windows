#pragma once
#include "editor/AppPreferences.h"
#include <QHash>
#include <QObject>
#include <QTranslator>
#include <QVariantList>
class QQmlEngine;
namespace dogsc {
// Apple .strings tables ("key" = "value";) keyed by the Chinese source text.
QHash<QString, QString> parseStringsTable(const QString &text);
// "en" or "zh-Hans": the first preferred language either table can serve;
// English when none can (the original's development region).
QString resolveAppLanguage(const QStringList &preferredLanguages);
// String(format:) for the specifiers the tables use: %@ %d %ld %lld %.Nf, %%.
QString appFormat(const QString &format, const QVariantList &arguments);

// Every qsTr / QCoreApplication::translate lookup resolves through the table
// of the current language; a missing key shows the source text.
class AppLocalization : public QTranslator {
    Q_OBJECT
  public:
    explicit AppLocalization(QObject *parent = nullptr);
    // Returns whether the effective language changed.
    bool apply(AppLanguagePreference, const QStringList &systemLanguages);
    QString language() const {
        return m_language;
    }
    QString localized(const QString &key) const;
    QString translate(const char *context, const char *sourceText, const char *disambiguation,
                      int n) const override;
    bool isEmpty() const override {
        return false;
    }

  private:
    QString m_language;
    QHash<QString, QString> m_table;
};

// The saved override plus the live table; QML reads `language` and calls
// select(), which retranslates every open window without rebuilding it.
class AppLanguageSettings : public QObject {
    Q_OBJECT
    Q_PROPERTY(int selection READ selection NOTIFY changed)
    Q_PROPERTY(QString language READ language NOTIFY changed)
    Q_PROPERTY(QStringList labels READ labels NOTIFY changed)
  public:
    AppLanguageSettings(AppPreferences *, QStringList systemLanguages, QObject *parent = nullptr);
    int selection() const {
        return int(m_selection);
    }
    QString language() const {
        return m_localization.language();
    }
    QStringList labels() const;
    AppLocalization *localization() {
        return &m_localization;
    }
    void setEngine(QQmlEngine *engine) {
        m_engine = engine;
    }
    Q_INVOKABLE void select(int preference);
    Q_INVOKABLE void refreshFromPreferences();
    Q_INVOKABLE QString tr(const QString &key) const {
        return m_localization.localized(key);
    }
    Q_INVOKABLE QString format(const QString &key, const QVariantList &arguments) const {
        return appFormat(m_localization.localized(key), arguments);
    }
  signals:
    void changed();

  private:
    AppPreferences *m_preferences;
    QStringList m_systemLanguages;
    AppLanguagePreference m_selection = AppLanguagePreference::system;
    AppLocalization m_localization;
    QQmlEngine *m_engine = nullptr;
};
} // namespace dogsc
