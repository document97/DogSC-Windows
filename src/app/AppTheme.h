#pragma once
#include "editor/AppPreferences.h"
#include <QQmlPropertyMap>
namespace dogsc {
// RecorderStyle's paper/graphite (light) and ink/silver (dark) tokens as a
// live map: QML reads theme.ink, theme.base, ... and theme.dark. The saved
// appearance also drives native window chrome through the style hints.
class AppTheme : public QQmlPropertyMap {
    Q_OBJECT
  public:
    AppTheme(AppPreferences *, QObject *parent = nullptr);
    bool dark() const {
        return value(QStringLiteral("dark")).toBool();
    }
    // Light and dark values of every colour token.
    static QVariantMap palette(bool dark);
    void refresh();

  private:
    AppPreferences *m_preferences;
};
} // namespace dogsc
