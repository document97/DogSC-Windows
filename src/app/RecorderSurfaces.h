#pragma once
#include "editor/AppPreferences.h"
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QTimer>
class QWindow;
namespace dogsc {

// Window geometry of the recorder island and its satellites (y grows down).
namespace RecorderWindowPolicy {
inline constexpr QSize setupSize{374, 56}, progressSize{240, 48};
// Resizes around the current visual centre and keeps the result on screen,
// so a collapse never anchors to the left edge.
QRect panelFrame(const QRectF &current, QSize contentSize, const std::optional<QRect> &visible);
// Below the anchor when it fits, otherwise above it; never off screen.
QRect popoverFrame(const QRect &anchor, int width, int height, const QRect &visible);
// Above the island, right-aligned, unless a saved frame is still usable.
QRect memoFrame(const std::optional<QRect> &saved, const QRect &island, const QRect &visible);
} // namespace RecorderWindowPolicy

// The teleprompter text beside the island; saved 300 ms after the last edit.
class RecorderMemoStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY changed)
    Q_PROPERTY(double fontSize READ fontSize WRITE setFontSize NOTIFY changed)
    Q_PROPERTY(double opacity READ opacity WRITE setOpacity NOTIFY changed)
    Q_PROPERTY(bool editing READ editing WRITE setEditing NOTIFY changed)
    Q_PROPERTY(bool visible READ visible WRITE setVisible NOTIFY changed)
  public:
    explicit RecorderMemoStore(AppPreferences *, QObject *parent = nullptr);
    ~RecorderMemoStore() override;
    QString text() const {
        return m_text;
    }
    void setText(const QString &);
    double fontSize() const {
        return m_fontSize;
    }
    void setFontSize(double);
    double opacity() const {
        return m_opacity;
    }
    void setOpacity(double);
    bool editing() const {
        return m_editing;
    }
    void setEditing(bool);
    bool visible() const {
        return m_visible;
    }
    void setVisible(bool);
    Q_INVOKABLE void toggle() {
        setVisible(!m_visible);
    }
    Q_INVOKABLE void save();
    // Hidden while a capture target is chosen, back afterwards.
    Q_INVOKABLE void suspendForSelection();
    Q_INVOKABLE void resumeAfterSelection();
    Q_INVOKABLE QRect frame(const QRect &island, const QRect &visible) const;
    Q_INVOKABLE void saveFrame(const QRect &);
  signals:
    void changed();

  private:
    void scheduleSave();
    QPointer<AppPreferences> m_preferences;
    QString m_text;
    double m_fontSize = 18, m_opacity = 0.92;
    bool m_editing = true, m_visible = false, m_resumeAfterSelection = false, m_hasChanges = false;
    QTimer m_saveTimer;
};

// The original records the screen without its own app. While a take is
// being prepared, recorded or finished, every DogSC window (the island,
// popovers, the memo, guides, the camera bubble) is kept out of capture.
class RecorderCaptureExclusion : public QObject {
    Q_OBJECT
  public:
    using QObject::QObject;
    void setActive(bool);
    bool active() const {
        return m_active;
    }
    bool eventFilter(QObject *, QEvent *) override;

  private:
    void apply(QWindow *) const;
    bool m_active = false;
};

// Placement helpers and the saved island position for QML.
class RecorderWindows : public QObject {
    Q_OBJECT
  public:
    explicit RecorderWindows(AppPreferences *, QObject *parent = nullptr);
    Q_INVOKABLE QRect panelFrame(const QRectF &current, int width, int height,
                                 const QRect &visible) const;
    // Where the island first appears: its saved spot if a screen still shows
    // it, otherwise centred on the screen under the pointer.
    Q_INVOKABLE QRect initialPanelFrame(int width, int height) const;
    Q_INVOKABLE void savePanelFrame(const QRect &);
    Q_INVOKABLE QRect popoverFrame(const QRect &anchor, int width, int height,
                                   const QRect &visible) const;
    Q_INVOKABLE QRect availableGeometryAt(const QPoint &) const;
    Q_INVOKABLE QPoint cursorPosition() const;

  private:
    QPointer<AppPreferences> m_preferences;
};
} // namespace dogsc
