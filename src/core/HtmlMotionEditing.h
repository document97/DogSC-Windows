#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
namespace dogsc {
struct MotionEditableText {
    bool operator==(const MotionEditableText &) const = default;
    QString id;
    QString label;
    QString text;
    QString attrKey;
};

struct MotionColorSwatch {
    bool operator==(const MotionColorSwatch &) const = default;
    QString id;
    QString label;
    QString hexColor; // normalized #RRGGBB
    QStringList cssVariables;
    int occurrenceCount = 0;
};

class HtmlMotionEditing {
  public:
    static QVector<MotionEditableText> parseEditableTexts(const QString &html);
    static QVector<MotionColorSwatch> parseColorSwatches(const QString &html);
    static QString applyTextEdit(const QString &html, const QString &paramId,
                                 const QString &newText);
    static QString applyColorSwatchEdit(const QString &html, const QString &swatchId,
                                        const QString &newHexColor);
    static QString normalizeHexColor(const QString &colorToken);
};
} // namespace dogsc
