#include "HtmlMotionEditing.h"
#include <QColor>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>

namespace dogsc {
namespace {
QString escapeHtmlText(const QString &text) {
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar ch : text) {
        if (ch == QLatin1Char('&'))
            out += QLatin1String("&amp;");
        else if (ch == QLatin1Char('<'))
            out += QLatin1String("&lt;");
        else if (ch == QLatin1Char('>'))
            out += QLatin1String("&gt;");
        else
            out += ch;
    }
    return out;
}

QString unescapeHtmlText(QString text) {
    text.replace(QLatin1String("&lt;"), QLatin1String("<"));
    text.replace(QLatin1String("&gt;"), QLatin1String(">"));
    text.replace(QLatin1String("&quot;"), QLatin1String("\""));
    text.replace(QLatin1String("&#39;"), QLatin1String("'"));
    text.replace(QLatin1String("&amp;"), QLatin1String("&"));
    return text;
}

struct TextMatchSpan {
    MotionEditableText item;
    qsizetype contentStart = 0;
    qsizetype contentLength = 0;
};

QVector<TextMatchSpan> scanTextSpans(const QString &html) {
    QVector<TextMatchSpan> spans;
    if (html.trimmed().isEmpty())
        return spans;

    // 1. Explicit data-dogsc-text or data-editable elements (highest priority).
    static const QRegularExpression explicitRe(
        QStringLiteral(
            R"(<([a-zA-Z][a-zA-Z0-9:-]*)\b([^>]*\b(?:data-dogsc-text|data-editable)(?:\s*=\s*["']([^"']*)["'])?[^>]*)>([^<]*)</\1>)"),
        QRegularExpression::CaseInsensitiveOption);

    int explicitIdx = 0;
    auto it = explicitRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString tag = m.captured(1).toLower();
        if (tag == QLatin1String("script") || tag == QLatin1String("style"))
            continue;
        const QString key = m.captured(3).trimmed();
        const QString rawInner = m.captured(4);
        TextMatchSpan span;
        span.item.attrKey = key;
        span.item.id = key.isEmpty() ? QStringLiteral("editable:%1").arg(explicitIdx)
                                     : QStringLiteral("text:%1").arg(key);
        span.item.label = key.isEmpty() ? QStringLiteral("文本 %1").arg(explicitIdx + 1) : key;
        span.item.text = unescapeHtmlText(rawInner.trimmed());
        span.contentStart = m.capturedStart(4);
        span.contentLength = m.capturedLength(4);
        spans.push_back(std::move(span));
        ++explicitIdx;
    }

    if (!spans.isEmpty())
        return spans;

    // 2. Fallback: heading/label elements with direct non-empty text content.
    static const QRegularExpression headingRe(
        QStringLiteral(R"(<(h1|h2|h3|p|span|text|tspan)\b([^>]*)>([^<]+)</\1>)"),
        QRegularExpression::CaseInsensitiveOption);
    int idx = 0;
    auto hit = headingRe.globalMatch(html);
    while (hit.hasNext() && idx < 12) {
        const auto m = hit.next();
        const QString inner = unescapeHtmlText(m.captured(3).trimmed());
        if (inner.isEmpty())
            continue;
        TextMatchSpan span;
        span.item.id = QStringLiteral("node:%1").arg(idx);
        span.item.label = QStringLiteral("%1 #%2").arg(m.captured(1).toUpper()).arg(idx + 1);
        span.item.text = inner;
        span.contentStart = m.capturedStart(3);
        span.contentLength = m.capturedLength(3);
        spans.push_back(std::move(span));
        ++idx;
    }
    return spans;
}

struct ColorBinding {
    QString varName; // empty for non-var matches
    QString hexColor;
    qsizetype valueStart = 0;
    qsizetype valueLength = 0;
    bool isRgba = false;
    QString rgbaAlpha;
};

QVector<ColorBinding> scanColorBindings(const QString &html) {
    QVector<ColorBinding> bindings;
    if (html.trimmed().isEmpty())
        return bindings;

    // Match CSS custom property declarations: --accent: #3B82F6; or --bg: rgba(15, 23, 42, 0.85);
    static const QRegularExpression cssVarRe(
        QStringLiteral(
            R"((--[a-zA-Z0-9_-]+)\s*:\s*(#[0-9a-fA-F]{3,8}|rgba?\(\s*\d{1,3}\s*,\s*\d{1,3}\s*,\s*\d{1,3}(?:\s*,\s*[0-9.]+)?\s*\)))"));
    auto vit = cssVarRe.globalMatch(html);
    while (vit.hasNext()) {
        const auto m = vit.next();
        const QString varName = m.captured(1);
        const QString token = m.captured(2);
        const QString hex = HtmlMotionEditing::normalizeHexColor(token);
        if (hex.isEmpty())
            continue;
        ColorBinding b;
        b.varName = varName;
        b.hexColor = hex;
        b.valueStart = m.capturedStart(2);
        b.valueLength = m.capturedLength(2);
        if (token.startsWith(QLatin1String("rgba("), Qt::CaseInsensitive)) {
            static const QRegularExpression alphaRe(
                QStringLiteral(R"(,\s*([0-9.]+)\s*\)$)"));
            const auto am = alphaRe.match(token);
            if (am.hasMatch()) {
                b.isRgba = true;
                b.rgbaAlpha = am.captured(1);
            }
        }
        bindings.push_back(std::move(b));
    }

    // Also match explicit data-dogsc-color="#RRGGBB"
    static const QRegularExpression dataColorRe(
        QStringLiteral(R"(data-dogsc-color\s*=\s*["'](#[0-9a-fA-F]{3,8})["'])"),
        QRegularExpression::CaseInsensitiveOption);
    auto dit = dataColorRe.globalMatch(html);
    while (dit.hasNext()) {
        const auto m = dit.next();
        const QString hex = HtmlMotionEditing::normalizeHexColor(m.captured(1));
        if (hex.isEmpty())
            continue;
        ColorBinding b;
        b.hexColor = hex;
        b.valueStart = m.capturedStart(1);
        b.valueLength = m.capturedLength(1);
        bindings.push_back(std::move(b));
    }

    // Also match standalone rgba(...) color values inside <style> blocks not already captured by CSS vars.
    static const QRegularExpression styleBlockRe(
        QStringLiteral(R"(<style\b[^>]*>([\s\S]*?)</style>)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression styleRgbaRe(
        QStringLiteral(R"(rgba\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*([0-9.]+)\s*\))"),
        QRegularExpression::CaseInsensitiveOption);
    auto sit = styleBlockRe.globalMatch(html);
    while (sit.hasNext()) {
        const auto sm = sit.next();
        const qsizetype bodyOffset = sm.capturedStart(1);
        const QString body = sm.captured(1);
        auto rit = styleRgbaRe.globalMatch(body);
        while (rit.hasNext()) {
            const auto rm = rit.next();
            const qsizetype absStart = bodyOffset + rm.capturedStart(0);
            bool alreadyCovered = false;
            for (const auto &existing : bindings) {
                if (absStart >= existing.valueStart &&
                    absStart < existing.valueStart + existing.valueLength) {
                    alreadyCovered = true;
                    break;
                }
            }
            if (alreadyCovered)
                continue;
            const QString hex = HtmlMotionEditing::normalizeHexColor(rm.captured(0));
            if (hex.isEmpty())
                continue;
            ColorBinding b;
            b.hexColor = hex;
            b.valueStart = absStart;
            b.valueLength = rm.capturedLength(0);
            b.isRgba = true;
            b.rgbaAlpha = rm.captured(4);
            bindings.push_back(std::move(b));
        }
    }
    return bindings;
}

QString friendlyVarLabel(const QString &varName, int index) {
    if (varName.isEmpty())
        return QStringLiteral("主题色 %1").arg(index + 1);
    QString clean = varName;
    while (clean.startsWith(QLatin1Char('-')))
        clean.remove(0, 1);
    clean.replace(QLatin1Char('-'), QLatin1Char(' '));
    return clean.isEmpty() ? QStringLiteral("主题色 %1").arg(index + 1) : clean;
}
} // namespace

QString HtmlMotionEditing::normalizeHexColor(const QString &colorToken) {
    const QString t = colorToken.trimmed();
    if (t.isEmpty())
        return {};
    if (t.startsWith(QLatin1Char('#'))) {
        if (t.size() == 4) {
            return QStringLiteral("#%1%1%2%2%3%3")
                .arg(t.at(1))
                .arg(t.at(2))
                .arg(t.at(3))
                .toUpper();
        }
        if (t.size() == 7 || t.size() == 9) {
            const QColor c(t.left(7));
            if (c.isValid())
                return c.name(QColor::HexRgb).toUpper();
        }
        return {};
    }
    static const QRegularExpression rgbRe(
        QStringLiteral(R"(^rgba?\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})(?:\s*,\s*[0-9.]+)?\s*\)$)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = rgbRe.match(t);
    if (m.hasMatch()) {
        const int r = std::clamp(m.captured(1).toInt(), 0, 255);
        const int g = std::clamp(m.captured(2).toInt(), 0, 255);
        const int b = std::clamp(m.captured(3).toInt(), 0, 255);
        return QColor(r, g, b).name(QColor::HexRgb).toUpper();
    }
    return {};
}

QVector<MotionEditableText> HtmlMotionEditing::parseEditableTexts(const QString &html) {
    const auto spans = scanTextSpans(html);
    QVector<MotionEditableText> out;
    out.reserve(spans.size());
    for (const auto &s : spans)
        out.push_back(s.item);
    return out;
}

QVector<MotionColorSwatch> HtmlMotionEditing::parseColorSwatches(const QString &html) {
    const auto bindings = scanColorBindings(html);
    QVector<MotionColorSwatch> swatches;
    QHash<QString, qsizetype> indexByHex;
    for (const auto &b : bindings) {
        auto it = indexByHex.constFind(b.hexColor);
        if (it == indexByHex.constEnd()) {
            MotionColorSwatch s;
            const int idx = int(swatches.size());
            s.id = QStringLiteral("swatch:%1").arg(idx);
            s.label = friendlyVarLabel(b.varName, idx);
            s.hexColor = b.hexColor;
            if (!b.varName.isEmpty())
                s.cssVariables << b.varName;
            s.occurrenceCount = 1;
            indexByHex.insert(b.hexColor, swatches.size());
            swatches.push_back(std::move(s));
        } else {
            auto &existing = swatches[*it];
            if (!b.varName.isEmpty() && !existing.cssVariables.contains(b.varName))
                existing.cssVariables << b.varName;
            ++existing.occurrenceCount;
        }
    }
    return swatches;
}

QString HtmlMotionEditing::applyTextEdit(const QString &html, const QString &paramId,
                                         const QString &newText) {
    const auto spans = scanTextSpans(html);
    for (const auto &s : spans) {
        if (s.item.id == paramId) {
            QString updated = html;
            updated.replace(s.contentStart, s.contentLength, escapeHtmlText(newText));
            return updated;
        }
    }
    return html;
}

QString HtmlMotionEditing::applyColorSwatchEdit(const QString &html, const QString &swatchId,
                                                const QString &newHexColor) {
    const QString normalized = normalizeHexColor(newHexColor);
    if (normalized.isEmpty())
        return html;
    const auto swatches = parseColorSwatches(html);
    QString targetHex;
    for (const auto &s : swatches) {
        if (s.id == swatchId) {
            targetHex = s.hexColor;
            break;
        }
    }
    if (targetHex.isEmpty() || targetHex == normalized)
        return html;

    const QColor newColor(normalized);
    auto bindings = scanColorBindings(html);
    // Replace from back to front so earlier offsets stay valid.
    std::sort(bindings.begin(), bindings.end(),
              [](const ColorBinding &a, const ColorBinding &b) { return a.valueStart > b.valueStart; });

    QString updated = html;
    for (const auto &b : bindings) {
        if (b.hexColor != targetHex)
            continue;
        QString replacement = normalized;
        if (b.isRgba && !b.rgbaAlpha.isEmpty()) {
            replacement = QStringLiteral("rgba(%1, %2, %3, %4)")
                              .arg(newColor.red())
                              .arg(newColor.green())
                              .arg(newColor.blue())
                              .arg(b.rgbaAlpha);
        }
        updated.replace(b.valueStart, b.valueLength, replacement);
    }
    return updated;
}
} // namespace dogsc
