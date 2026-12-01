#pragma once
#include <QColor>
#include <QPainterPath>
#include <QQuickPaintedItem>
namespace dogsc {
// The recorder island's pictograms on an 18-unit grid: the three capture
// modes in the app's own stroke, and filled or struck-through input glyphs
// standing in for the original's system symbols.
class RecorderGlyph : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY changed)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY changed)
  public:
    struct Shape {
        QPainterPath stroke, fill;
        double strokeUnits = 1.6; // line width in grid units
    };
    explicit RecorderGlyph(QQuickItem *parent = nullptr);
    QString kind() const {
        return m_kind;
    }
    void setKind(const QString &);
    QColor color() const {
        return m_color;
    }
    void setColor(const QColor &);
    void paint(QPainter *) override;
    static Shape shape(const QString &kind);
    static QStringList kinds();
  signals:
    void changed();

  private:
    QString m_kind;
    QColor m_color = Qt::black;
};
} // namespace dogsc
