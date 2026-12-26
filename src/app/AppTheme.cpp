#include "AppTheme.h"
#include <QColor>
#include <QGuiApplication>
#include <QStyleHints>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace dogsc {
namespace {
QColor white(double w, double a = 1) {
    return QColor::fromRgbF(float(w), float(w), float(w), float(a));
}
QColor rgb(double r, double g, double b, double a = 1) {
    return QColor::fromRgbF(float(r), float(g), float(b), float(a));
}
bool reducesMotion() {
#ifdef Q_OS_WIN
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
        return !animations;
#endif
    return false;
}
} // namespace

QVariantMap AppTheme::palette(bool d) {
    auto pick = [d](QColor light, QColor dark) { return d ? dark : light; };
    auto hex = [](quint32 v, double a = 1.0) {
        return QColor::fromRgbF(float(((v >> 16) & 0xFF) / 255.0),
                                float(((v >> 8) & 0xFF) / 255.0),
                                float((v & 0xFF) / 255.0), float(a));
    };
    auto blendWhite = [](QColor c, double f) {
        return QColor::fromRgbF(float(c.redF() + (1.0 - c.redF()) * f),
                                float(c.greenF() + (1.0 - c.greenF()) * f),
                                float(c.blueF() + (1.0 - c.blueF()) * f), 1.0f);
    };
    auto track = [&](QVariantMap &m, const char *prefix, quint32 fill, quint32 lightStroke,
                     quint32 ink, quint32 lightText) {
        const QColor fc = hex(fill);
        const QColor lifted = blendWhite(fc, 0.38);
        const QString p = QString::fromLatin1(prefix);
        m.insert(p + QStringLiteral("Fill"), fc);
        m.insert(p + QStringLiteral("Stroke"), pick(hex(lightStroke), fc));
        m.insert(p + QStringLiteral("Ink"), hex(ink));
        m.insert(p + QStringLiteral("Soft"), pick(hex(fill, 0.24), hex(fill, 0.20)));
        m.insert(p + QStringLiteral("SoftInk"), pick(hex(ink), lifted));
        m.insert(p + QStringLiteral("Text"), pick(hex(lightText), fc));
    };
    QVariantMap result{
        {"chrome", pick(Qt::black, Qt::white)},
        {"ink", pick(white(.10), white(1, .96))},
        {"base", pick(rgb(.992, .992, .996), rgb(.063, .065, .072))},
        {"canvas", pick(rgb(.925, .929, .937), rgb(.028, .029, .033))},
        {"muted", pick(white(.32), white(1, .64))},
        {"faint", pick(white(.44), white(1, .42))},
        {"mint", rgb(.30, .85, .55)},
        {"positiveInk", pick(rgb(.10, .46, .28), rgb(.30, .85, .55))},
        {"selection", pick(white(0, .075), white(1, .14))},
        {"lift", pick(white(0, .14), white(0, .4))},
        {"recording", rgb(1, .27, .23)},
        {"destructiveInk", pick(rgb(.76, .16, .13), rgb(1, .27, .23))},
        {"amberInk", pick(rgb(.55, .34, .08), rgb(.95, .68, .28))},
        {"primaryFill", pick(white(.12), Qt::white)},
        {"onPrimary", pick(Qt::white, white(.08))},
        {"edgeTop", pick(Qt::white, white(1, .17))},
        {"edgeBottom", pick(white(0, .07), white(1, .04))},
        {"thumb", pick(Qt::white, white(1, .13))},
        {"thumbShadow", pick(white(0, .12), white(0, .32))},
        {"mediaOverlay", pick(white(.99, .94), white(0, .55))},
        {"mediaInk", pick(white(.1), Qt::white)},
        // EditorDesignTokens.swift / EditorTheme tokens.
        {"panelSurface", pick(rgb(.975, .977, .982), rgb(.082, .085, .094))},
        {"panelRaised", pick(rgb(.955, .957, .963), rgb(.098, .10, .11))},
        {"platinumAccent", pick(white(.12), white(.97))},
        {"platinumMuted", pick(white(.40), white(.56))},
        {"onAccent", pick(white(1.0), white(.08))},
        {"accentGlow", pick(rgb(.10, .12, .18, .22), white(1.0, .16))},
        {"controlWell", pick(white(0.0, .05), white(1.0, .06))},
        {"hairline", pick(white(0.0, .06), white(1.0, .06))},
        {"controlBorder", pick(white(0.0, .085), white(1.0, .085))},
        {"cardFill", pick(white(0.0, .045), white(1.0, .045))},
        {"islandOutline", pick(rgb(.10, .12, .18, .075), white(1.0, .07))},
        {"softShadow", pick(rgb(.10, .12, .18, .11), white(0.0, .42))},
        {"contactShadow", pick(rgb(.10, .12, .18, .06), white(0.0, .50))},
        {"ambientShadow", pick(rgb(.10, .12, .18, .07), white(0.0, .30))},
        {"primaryText", pick(white(.10), white(.96))},
        {"secondaryText", pick(white(.32), white(.72))},
        {"tertiaryText", pick(white(.46), white(.52))},
        {"popoverSecondaryText", pick(white(.32), white(.86))},
        {"sliderRail", pick(white(0.0, .075), white(1.0, .075))},
        {"sliderInk", pick(white(.12), white(.92))},
        {"sliderThumb", pick(white(1.0), white(.97))},
        {"stageDots", pick(white(0.0, .13), white(1.0, .09))},
        {"waveformInk", pick(white(0.0, .34), white(1.0, .40))},
        {"playhead", rgb(1.0, .27, .23)},
        {"amberAccent", rgb(.95, .68, .28)},
        {"success", rgb(.52, .82, .26)},
        // Phase 11 Mono visual polish contrast tokens.
        {"recessedSurface", pick(rgb(.938, .942, .950), rgb(.048, .050, .058))},
        {"raisedSurface", pick(rgb(.996, .996, .998), rgb(.115, .118, .130))},
        {"subtleDivider", pick(white(0.0, .08), white(1.0, .09))},
        {"focusRingBlue", hex(0x3B82F6)},
    };
    // EditorInspectorPalette.swift / EditorConsole.Track hues.
    track(result, "trackZoom", 0xB5E655, 0x5A9E1C, 0x223400, 0x2F5A05);
    track(result, "trackScreenMotion", 0xF7C548, 0xB98200, 0x3A2800, 0x6E4E00);
    track(result, "trackCameraMotion", 0xFF8A5C, 0xDD5420, 0x3D1200, 0x86300C);
    track(result, "trackOverlay", 0x45CBB8, 0x0F8C7A, 0x00352D, 0x0A5E52);
    track(result, "trackCameraSync", 0xF27E9F, 0xD03B67, 0x4A0A22, 0x9E2449);
    return result;
}

AppTheme::AppTheme(AppPreferences *preferences, QObject *parent)
    : QQmlPropertyMap(this, parent), m_preferences(preferences) {
    insert(QStringLiteral("fontFamily"), QStringLiteral("Microsoft YaHei UI"));
    connect(preferences, &AppPreferences::changed, this, [this](const QString &key) {
        if (key == QLatin1String("app.appearance"))
            refresh();
    });
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this] { refresh(); });
    refresh();
}

void AppTheme::refresh() {
    const auto appearance = m_preferences->appearance();
    auto *hints = QGuiApplication::styleHints();
    const auto requested = appearance == AppAppearancePreference::light  ? Qt::ColorScheme::Light
                           : appearance == AppAppearancePreference::dark ? Qt::ColorScheme::Dark
                                                                         : Qt::ColorScheme::Unknown;
    {
        // Requesting a scheme emits colorSchemeChanged; that echo is ignored.
        static bool requesting = false;
        if (requesting)
            return;
        requesting = true;
        hints->setColorScheme(requested);
        requesting = false;
    }
    const bool isDark = requested == Qt::ColorScheme::Dark ||
                        (requested == Qt::ColorScheme::Unknown &&
                         hints->colorScheme() == Qt::ColorScheme::Dark);
    insert(QStringLiteral("appearance"),
           QString::fromLatin1(appearance == AppAppearancePreference::light  ? "light"
                               : appearance == AppAppearancePreference::dark ? "dark"
                                                                             : "system"));
    insert(QStringLiteral("reducesMotion"), reducesMotion());
    const auto colors = palette(isDark);
    for (auto it = colors.begin(); it != colors.end(); ++it)
        insert(it.key(), it.value());
    insert(QStringLiteral("dark"), isDark);
}
} // namespace dogsc
