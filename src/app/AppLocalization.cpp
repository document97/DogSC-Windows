#include "AppLocalization.h"
#include <QFile>
#include <QQmlEngine>
#include <QRegularExpression>
namespace dogsc {
QHash<QString, QString> parseStringsTable(const QString &text) {
    QHash<QString, QString> table;
    const qsizetype n = text.size();
    qsizetype i = 0;
    auto skipSpaceAndComments = [&] {
        while (i < n) {
            if (text[i].isSpace()) {
                ++i;
            } else if (text.mid(i, 2) == QLatin1String("/*")) {
                const auto end = text.indexOf(QLatin1String("*/"), i + 2);
                i = end < 0 ? n : end + 2;
            } else if (text.mid(i, 2) == QLatin1String("//")) {
                const auto end = text.indexOf(QLatin1Char('\n'), i);
                i = end < 0 ? n : end + 1;
            } else {
                return;
            }
        }
    };
    auto quoted = [&]() -> std::optional<QString> {
        if (i >= n || text[i] != QLatin1Char('"'))
            return std::nullopt;
        QString value;
        for (++i; i < n; ++i) {
            const QChar c = text[i];
            if (c == QLatin1Char('"')) {
                ++i;
                return value;
            }
            if (c != QLatin1Char('\\') || i + 1 >= n) {
                value += c;
                continue;
            }
            const QChar e = text[++i];
            if (e == QLatin1Char('n')) {
                value += QLatin1Char('\n');
            } else if (e == QLatin1Char('t')) {
                value += QLatin1Char('\t');
            } else if (e == QLatin1Char('r')) {
                value += QLatin1Char('\r');
            } else if ((e == QLatin1Char('U') || e == QLatin1Char('u')) && i + 4 < n) {
                bool ok = false;
                const uint code = text.mid(i + 1, 4).toUInt(&ok, 16);
                if (ok) {
                    value += QChar(char16_t(code));
                    i += 4;
                } else {
                    value += e;
                }
            } else {
                value += e;
            }
        }
        return std::nullopt;
    };
    while (true) {
        skipSpaceAndComments();
        const auto key = quoted();
        if (!key)
            break;
        skipSpaceAndComments();
        if (i >= n || text[i] != QLatin1Char('='))
            break;
        ++i;
        skipSpaceAndComments();
        const auto value = quoted();
        if (!value)
            break;
        skipSpaceAndComments();
        if (i < n && text[i] == QLatin1Char(';'))
            ++i;
        table.insert(*key, *value);
    }
    return table;
}

QString resolveAppLanguage(const QStringList &preferredLanguages) {
    for (const auto &raw : preferredLanguages) {
        const QString language = raw.toLower().replace(QLatin1Char('_'), QLatin1Char('-'));
        if (language == QLatin1String("en") || language.startsWith(QLatin1String("en-")))
            return QStringLiteral("en");
        if (language == QLatin1String("zh") || language.startsWith(QLatin1String("zh-hans")) ||
            language == QLatin1String("zh-cn") || language == QLatin1String("zh-sg"))
            return QStringLiteral("zh-Hans");
    }
    return QStringLiteral("en");
}

QString appFormat(const QString &format, const QVariantList &arguments) {
    static const QRegularExpression specifier(
        QStringLiteral("%(?:(\\d+)\\$)?(?:\\.(\\d+))?(?:ll|l|h)?([@dDiuUfs%])"));
    QString result;
    qsizetype last = 0;
    int next = 0;
    auto it = specifier.globalMatch(format);
    while (it.hasNext()) {
        const auto m = it.next();
        result += format.mid(last, m.capturedStart() - last);
        last = m.capturedEnd();
        const QChar kind = m.captured(3).at(0);
        if (kind == QLatin1Char('%')) {
            result += QLatin1Char('%');
            continue;
        }
        const int index = m.captured(1).isEmpty() ? next++ : m.captured(1).toInt() - 1;
        const QVariant value = arguments.value(index);
        if (kind == QLatin1Char('f')) {
            const int precision = m.captured(2).isEmpty() ? 6 : m.captured(2).toInt();
            result += QString::number(value.toDouble(), 'f', precision);
        } else if (kind == QLatin1Char('@') || kind == QLatin1Char('s')) {
            result += value.toString();
        } else {
            result += QString::number(value.toLongLong());
        }
    }
    result += format.mid(last);
    return result;
}

AppLocalization::AppLocalization(QObject *parent) : QTranslator(parent) {}

bool AppLocalization::apply(AppLanguagePreference preference, const QStringList &systemLanguages) {
    const auto preferred = preferredLanguages(preference).value_or(systemLanguages);
    const QString next = resolveAppLanguage(preferred);
    if (next == m_language)
        return false;
    // The original table, then the Windows-only labels for the same language.
    m_table.clear();
    for (const auto &name : {next, QStringLiteral("windows-") + next}) {
        QFile file(QStringLiteral(":/dogsc/i18n/%1.strings").arg(name));
        if (file.open(QIODevice::ReadOnly))
            m_table.insert(parseStringsTable(QString::fromUtf8(file.readAll())));
    }
    m_language = next;
    return true;
}

QString AppLocalization::localized(const QString &key) const {
    return m_table.value(key, key);
}

QString AppLocalization::translate(const char *, const char *sourceText, const char *, int) const {
    if (!sourceText)
        return {};
    return m_table.value(QString::fromUtf8(sourceText));
}

AppLanguageSettings::AppLanguageSettings(AppPreferences *preferences, QStringList systemLanguages,
                                         QObject *parent)
    : QObject(parent), m_preferences(preferences), m_systemLanguages(std::move(systemLanguages)) {
    m_selection = preferences->languagePreference();
    m_localization.apply(m_selection, m_systemLanguages);
}

QStringList AppLanguageSettings::labels() const {
    return {m_localization.localized(QStringLiteral("跟随系统")),
            m_localization.localized(QStringLiteral("简体中文")), QStringLiteral("English")};
}

void AppLanguageSettings::select(int preference) {
    if (preference < 0 || preference > 2)
        return;
    m_preferences->setLanguagePreference(AppLanguagePreference(preference));
    refreshFromPreferences();
}

void AppLanguageSettings::refreshFromPreferences() {
    const auto preference = m_preferences->languagePreference();
    const bool languageChanged = m_localization.apply(preference, m_systemLanguages);
    const bool selectionChanged = std::exchange(m_selection, preference) != preference;
    if (languageChanged && m_engine)
        m_engine->retranslate();
    if (languageChanged || selectionChanged)
        emit changed();
}
} // namespace dogsc
