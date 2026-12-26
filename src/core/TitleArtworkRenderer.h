#pragma once
#include "ProjectTimeline.h"
#include <QImage>
#include <QString>
#include <QVector>
namespace dogsc {
struct TitlePresetInfo {
    QString id;
    QString name;
    EditableTitleSpec defaultSpec;
};

class TitleArtworkRenderer {
  public:
    static QVector<TitlePresetInfo> builtInPresets();
    static EditableTitleSpec defaultSpecForPreset(const QString &presetId,
                                                  const QString &text = {});
    // Renders a crisp transparent ARGB32_Premultiplied title artwork with true
    // glyph-shaped drop shadows (never a rectangular box shadow).
    static QImage render(const EditableTitleSpec &spec, int maxWidth = 1280);
    // Renders and writes the portable PNG file, creating parent directories if needed.
    static bool writePng(const EditableTitleSpec &spec, const QString &outputPath,
                         int maxWidth = 1280);
};
} // namespace dogsc
