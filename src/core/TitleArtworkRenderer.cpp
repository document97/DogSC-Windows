#include "TitleArtworkRenderer.h"
#include <QDir>
#include <QSaveFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <algorithm>
#include <vector>

namespace dogsc {
namespace {
QColor toQColor(const HexColor &c, double opacity = 1.0) {
    QColor out(int((c.rgb24 >> 16) & 0xff), int((c.rgb24 >> 8) & 0xff), int(c.rgb24 & 0xff));
    out.setAlphaF(float(std::clamp(opacity, 0.0, 1.0)));
    return out;
}

// Fast 3-pass separable box blur over a single-channel alpha buffer to produce
// a smooth Gaussian-like halo strictly following the glyph silhouette.
void blurAlphaBuffer(std::vector<uint8_t> &alpha, int width, int height, int radius) {
    if (radius <= 0 || width <= 0 || height <= 0)
        return;
    const int r = std::clamp(radius, 1, 64);
    const int window = r * 2 + 1;
    std::vector<uint8_t> scratch(alpha.size(), 0);
    for (int pass = 0; pass < 3; ++pass) {
        // Horizontal pass
        for (int y = 0; y < height; ++y) {
            const size_t row = size_t(y) * size_t(width);
            int sum = 0;
            for (int dx = -r; dx <= r; ++dx) {
                const int sx = std::clamp(dx, 0, width - 1);
                sum += alpha[row + size_t(sx)];
            }
            for (int x = 0; x < width; ++x) {
                scratch[row + size_t(x)] = uint8_t(std::clamp(sum / window, 0, 255));
                const int remX = std::clamp(x - r, 0, width - 1);
                const int addX = std::clamp(x + r + 1, 0, width - 1);
                sum += int(alpha[row + size_t(addX)]) - int(alpha[row + size_t(remX)]);
            }
        }
        // Vertical pass
        for (int x = 0; x < width; ++x) {
            int sum = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const int sy = std::clamp(dy, 0, height - 1);
                sum += scratch[size_t(sy) * size_t(width) + size_t(x)];
            }
            for (int y = 0; y < height; ++y) {
                alpha[size_t(y) * size_t(width) + size_t(x)] =
                    uint8_t(std::clamp(sum / window, 0, 255));
                const int remY = std::clamp(y - r, 0, height - 1);
                const int addY = std::clamp(y + r + 1, 0, height - 1);
                sum += int(scratch[size_t(addY) * size_t(width) + size_t(x)]) -
                       int(scratch[size_t(remY) * size_t(width) + size_t(x)]);
            }
        }
    }
}

QFont resolveFont(const EditableTitleSpec &spec, double pixelSize, bool isSubtitle) {
    QFont f;
    if (!spec.fontFamily.trimmed().isEmpty()) {
        f.setFamily(spec.fontFamily.trimmed());
    } else if (spec.preset == QLatin1String("editorial")) {
        f.setFamily(QStringLiteral("Georgia"));
    } else {
        f.setFamily(QStringLiteral("Microsoft YaHei UI"));
    }
    f.setPixelSize(std::max(14, int(std::round(pixelSize))));
    const int weight = isSubtitle ? std::clamp(spec.fontWeight - 200, 400, 700)
                                  : std::clamp(spec.fontWeight, 400, 900);
    f.setWeight(static_cast<QFont::Weight>(weight));
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QStringList wrapLines(const QString &text, const QFontMetricsF &metrics, double maxLineWidth) {
    QStringList out;
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            out << QString();
            continue;
        }
        if (metrics.horizontalAdvance(para) <= maxLineWidth) {
            out << para;
            continue;
        }
        QString current;
        for (int i = 0; i < para.size(); ++i) {
            const QString candidate = current + para.at(i);
            if (!current.isEmpty() && metrics.horizontalAdvance(candidate) > maxLineWidth) {
                out << current;
                current = para.at(i);
            } else {
                current = candidate;
            }
        }
        if (!current.isEmpty())
            out << current;
    }
    if (out.isEmpty())
        out << QStringLiteral(" ");
    return out;
}
} // namespace

QVector<TitlePresetInfo> TitleArtworkRenderer::builtInPresets() {
    QVector<TitlePresetInfo> presets;

    EditableTitleSpec clean;
    clean.preset = QStringLiteral("clean");
    clean.text = QStringLiteral("标题文字");
    clean.fontWeight = 700;
    clean.textColor = HexColor{HexColor::white};
    clean.accentColor = HexColor{0x3B82F6};
    clean.backgroundOpacity = 0.0;
    clean.glyphShadowEnabled = true;
    clean.glyphShadowRadius = 18.0;
    clean.glyphShadowOffsetY = 8.0;
    clean.glyphShadowOpacity = 0.58;
    presets.push_back({QStringLiteral("clean"), QStringLiteral("纯净无框"), clean});

    EditableTitleSpec editorial;
    editorial.preset = QStringLiteral("editorial");
    editorial.text = QStringLiteral("章节导语");
    editorial.subtitle = QStringLiteral("副标题说明");
    editorial.fontFamily = QStringLiteral("Georgia");
    editorial.fontWeight = 700;
    editorial.textColor = HexColor{0xFFFBEB};
    editorial.accentColor = HexColor{0xF59E0B};
    editorial.backgroundOpacity = 0.0;
    editorial.glyphShadowEnabled = true;
    editorial.glyphShadowRadius = 22.0;
    editorial.glyphShadowOffsetY = 10.0;
    editorial.glyphShadowOpacity = 0.62;
    presets.push_back({QStringLiteral("editorial"), QStringLiteral("杂志衬线"), editorial});

    EditableTitleSpec boldCard;
    boldCard.preset = QStringLiteral("boldCard");
    boldCard.text = QStringLiteral("重点提示");
    boldCard.fontWeight = 800;
    boldCard.textColor = HexColor{HexColor::white};
    boldCard.accentColor = HexColor{0x2563EB};
    boldCard.backgroundColor = HexColor{0x0F172A};
    boldCard.backgroundOpacity = 0.86;
    boldCard.glyphShadowEnabled = true;
    boldCard.glyphShadowRadius = 10.0;
    boldCard.glyphShadowOffsetY = 4.0;
    boldCard.glyphShadowOpacity = 0.4;
    presets.push_back({QStringLiteral("boldCard"), QStringLiteral("深色卡片"), boldCard});

    EditableTitleSpec kinetic;
    kinetic.preset = QStringLiteral("kinetic");
    kinetic.text = QStringLiteral("核心亮点");
    kinetic.subtitle = QStringLiteral("关键步骤说明");
    kinetic.fontWeight = 800;
    kinetic.textColor = HexColor{HexColor::white};
    kinetic.accentColor = HexColor{0x10B981};
    kinetic.alignment = QStringLiteral("left");
    kinetic.backgroundOpacity = 0.0;
    kinetic.glyphShadowEnabled = true;
    kinetic.glyphShadowRadius = 16.0;
    kinetic.glyphShadowOffsetY = 6.0;
    kinetic.glyphShadowOpacity = 0.55;
    presets.push_back({QStringLiteral("kinetic"), QStringLiteral("左侧色条"), kinetic});

    EditableTitleSpec glassPill;
    glassPill.preset = QStringLiteral("glassPill");
    glassPill.text = QStringLiteral("小节标签");
    glassPill.fontWeight = 700;
    glassPill.textColor = HexColor{HexColor::white};
    glassPill.accentColor = HexColor{0x8B5CF6};
    glassPill.backgroundColor = HexColor{0x1E293B};
    glassPill.backgroundOpacity = 0.72;
    glassPill.glyphShadowEnabled = true;
    glassPill.glyphShadowRadius = 12.0;
    glassPill.glyphShadowOffsetY = 4.0;
    glassPill.glyphShadowOpacity = 0.42;
    presets.push_back({QStringLiteral("glassPill"), QStringLiteral("胶囊徽章"), glassPill});

    return presets;
}

EditableTitleSpec TitleArtworkRenderer::defaultSpecForPreset(const QString &presetId,
                                                             const QString &text) {
    const auto presets = builtInPresets();
    EditableTitleSpec spec = presets.first().defaultSpec;
    for (const auto &p : presets) {
        if (p.id == presetId) {
            spec = p.defaultSpec;
            break;
        }
    }
    if (!text.trimmed().isEmpty())
        spec.text = text.trimmed();
    return spec;
}

QImage TitleArtworkRenderer::render(const EditableTitleSpec &spec, int maxWidth) {
    const int clampedMaxWidth = std::clamp(maxWidth, 320, 2560);
    const QString primaryText =
        spec.text.trimmed().isEmpty() ? QStringLiteral("标题文字") : spec.text;
    const QString subText = spec.subtitle.trimmed();

    const double titlePx = 92.0;
    const double subtitlePx = 42.0;
    const QFont titleFont = resolveFont(spec, titlePx, false);
    const QFont subtitleFont = resolveFont(spec, subtitlePx, true);
    const QFontMetricsF titleFm(titleFont);
    const QFontMetricsF subFm(subtitleFont);

    const double shadowPad =
        spec.glyphShadowEnabled
            ? std::max(24.0, spec.glyphShadowRadius * 1.8 +
                                 std::max(std::abs(spec.glyphShadowOffsetX),
                                          std::abs(spec.glyphShadowOffsetY)))
            : 18.0;
    const bool hasCard = spec.backgroundOpacity > 0.01;
    const bool hasAccentBar = spec.preset == QLatin1String("kinetic");
    const double cardPadX = hasCard ? 46.0 : 12.0;
    const double cardPadY = hasCard ? 30.0 : 12.0;
    const double accentBarW = hasAccentBar ? 14.0 : 0.0;
    const double accentGap = hasAccentBar ? 24.0 : 0.0;

    const double contentMaxW =
        std::max(180.0, double(clampedMaxWidth) - 2.0 * (shadowPad + cardPadX) - accentBarW - accentGap);
    const QStringList titleLines = wrapLines(primaryText, titleFm, contentMaxW);
    const QStringList subLines = subText.isEmpty() ? QStringList{} : wrapLines(subText, subFm, contentMaxW);

    double textBlockW = 0.0;
    for (const QString &line : titleLines)
        textBlockW = std::max(textBlockW, titleFm.horizontalAdvance(line));
    for (const QString &line : subLines)
        textBlockW = std::max(textBlockW, subFm.horizontalAdvance(line));
    textBlockW = std::max(textBlockW, 120.0);

    const double titleLineH = titleFm.height() * 1.12;
    const double subLineH = subFm.height() * 1.18;
    const double subGap = subLines.isEmpty() ? 0.0 : 16.0;
    const double textBlockH =
        titleLineH * double(titleLines.size()) + subGap + subLineH * double(subLines.size());

    const double boxW = textBlockW + accentBarW + accentGap + 2.0 * cardPadX;
    const double boxH = textBlockH + 2.0 * cardPadY;
    const int imgW = std::clamp(int(std::ceil(boxW + 2.0 * shadowPad)), 64, clampedMaxWidth);
    const int imgH = std::clamp(int(std::ceil(boxH + 2.0 * shadowPad)), 64, 1440);

    const double originX = (double(imgW) - boxW) * 0.5;
    const double originY = (double(imgH) - boxH) * 0.5;
    const double textAreaX = originX + cardPadX + accentBarW + accentGap;
    const double textAreaY = originY + cardPadY;

    // Build exact glyph vector paths for both title and subtitle.
    QPainterPath titlePath;
    QPainterPath subtitlePath;
    auto alignedX = [&](double lineW) {
        if (spec.alignment == QLatin1String("left"))
            return textAreaX;
        if (spec.alignment == QLatin1String("right"))
            return textAreaX + (textBlockW - lineW);
        return textAreaX + (textBlockW - lineW) * 0.5;
    };

    double cursorY = textAreaY;
    for (const QString &line : titleLines) {
        const double lineW = titleFm.horizontalAdvance(line);
        titlePath.addText(alignedX(lineW), cursorY + titleFm.ascent(), titleFont, line);
        cursorY += titleLineH;
    }
    if (!subLines.isEmpty()) {
        cursorY += subGap;
        for (const QString &line : subLines) {
            const double lineW = subFm.horizontalAdvance(line);
            subtitlePath.addText(alignedX(lineW), cursorY + subFm.ascent(), subtitleFont, line);
            cursorY += subLineH;
        }
    }

    QImage canvas(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    // 1. Optional preset card/pill background (only when backgroundOpacity > 0).
    if (hasCard) {
        const QRectF cardRect(originX, originY, boxW, boxH);
        const double radius = spec.preset == QLatin1String("glassPill") ? boxH * 0.5 : 28.0;
        painter.setPen(QPen(toQColor(spec.accentColor, 0.45), 2.5));
        painter.setBrush(toQColor(spec.backgroundColor, spec.backgroundOpacity));
        painter.drawRoundedRect(cardRect, radius, radius);
    }

    // 2. Optional kinetic left accent bar.
    if (hasAccentBar) {
        const QRectF barRect(originX + cardPadX, textAreaY + 6.0, accentBarW,
                             std::max(28.0, textBlockH - 12.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(toQColor(spec.accentColor, 1.0));
        painter.drawRoundedRect(barRect, accentBarW * 0.5, accentBarW * 0.5);
    }

    // 3. True glyph-shaped drop shadow: render exact glyph silhouette, blur alpha,
    //    tint with glyphShadowColor, and composite offset behind foreground glyphs.
    if (spec.glyphShadowEnabled && spec.glyphShadowOpacity > 0.01) {
        QImage maskImg(imgW, imgH, QImage::Format_Alpha8);
        maskImg.fill(0);
        {
            QPainter mp(&maskImg);
            mp.setRenderHint(QPainter::Antialiasing, true);
            mp.setPen(Qt::NoPen);
            mp.setBrush(Qt::white);
            mp.translate(spec.glyphShadowOffsetX, spec.glyphShadowOffsetY);
            mp.drawPath(titlePath);
            if (!subtitlePath.isEmpty())
                mp.drawPath(subtitlePath);
        }

        std::vector<uint8_t> alpha(size_t(imgW) * size_t(imgH), 0);
        for (int y = 0; y < imgH; ++y) {
            const uint8_t *src = maskImg.constScanLine(y);
            std::copy(src, src + imgW, alpha.begin() + size_t(y) * size_t(imgW));
        }
        const int blurRadius = std::max(1, int(std::round(spec.glyphShadowRadius * 0.45)));
        blurAlphaBuffer(alpha, imgW, imgH, blurRadius);

        QImage shadowImg(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
        const int sr = int((spec.glyphShadowColor.rgb24 >> 16) & 0xff);
        const int sg = int((spec.glyphShadowColor.rgb24 >> 8) & 0xff);
        const int sb = int(spec.glyphShadowColor.rgb24 & 0xff);
        const double op = std::clamp(spec.glyphShadowOpacity, 0.0, 1.0);
        for (int y = 0; y < imgH; ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(shadowImg.scanLine(y));
            const size_t row = size_t(y) * size_t(imgW);
            for (int x = 0; x < imgW; ++x) {
                const int a = int(std::round(double(alpha[row + size_t(x)]) * op));
                if (a <= 0) {
                    dst[x] = 0;
                } else {
                    const int pr = (sr * a + 127) / 255;
                    const int pg = (sg * a + 127) / 255;
                    const int pb = (sb * a + 127) / 255;
                    dst[x] = qRgba(pr, pg, pb, a);
                }
            }
        }
        painter.drawImage(0, 0, shadowImg);
    }

    // 4. Crisp foreground glyphs.
    painter.setPen(Qt::NoPen);
    painter.setBrush(toQColor(spec.textColor, 1.0));
    painter.drawPath(titlePath);
    if (!subtitlePath.isEmpty()) {
        painter.setBrush(toQColor(spec.accentColor, 0.95));
        painter.drawPath(subtitlePath);
    }
    painter.end();
    return canvas;
}

bool TitleArtworkRenderer::writePng(const EditableTitleSpec &spec, const QString &outputPath,
                                    int maxWidth) {
    if (outputPath.trimmed().isEmpty())
        return false;
    const QFileInfo fi(outputPath);
    if (!QDir().mkpath(fi.absolutePath()))
        return false;
    const QImage image = render(spec, maxWidth);
    if (image.isNull())
        return false;
    QSaveFile out(outputPath);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly) || !image.save(&out, "PNG") || !out.commit()) {
        out.cancelWriting();
        return false;
    }
    return true;
}
} // namespace dogsc
