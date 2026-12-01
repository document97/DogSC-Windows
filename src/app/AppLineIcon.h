#pragma once
#include <QColor>
#include <QPainterPath>
#include <QQuickPaintedItem>
namespace dogsc {
// The app's own stroked glyphs, drawn on an 18-unit grid and scaled to the
// item. Kinds use the original's names ("settings", "shapeCircle", ...).
class AppLineIcon : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
  public:
    explicit AppLineIcon(QQuickItem *parent = nullptr);
    QString kind() const {
        return m_kind;
    }
    void setKind(const QString &);
    QColor color() const {
        return m_color;
    }
    void setColor(const QColor &);
    void paint(QPainter *) override;
    // Empty for an unknown kind.
    static QPainterPath path(const QString &kind);
    static QStringList kinds();
    static double strokeWidth(double size);
  signals:
    void changed();

  private:
    QString m_kind;
    QColor m_color = Qt::black;
};
} // namespace dogsc
