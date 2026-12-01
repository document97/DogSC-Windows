#include "RecorderSurfaces.h"
#include "editor/AppPreferences.h"
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#include <cmath>
#include <windows.h>
namespace dogsc {
namespace {
QString encodeRect(const QRect &r) {
    return QStringLiteral("%1 %2 %3 %4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

std::optional<QRect> decodeRect(const QString &text) {
    const auto parts = text.split(' ', Qt::SkipEmptyParts);
    if (parts.size() != 4)
        return std::nullopt;
    int values[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        values[i] = parts[i].toInt(&ok);
        if (!ok)
            return std::nullopt;
    }
    return QRect(values[0], values[1], values[2], values[3]);
}

QRect clampInto(QRect frame, const QRect &visible) {
    frame.moveLeft(std::min(std::max(frame.left(), visible.left()),
                            std::max(visible.right() + 1 - frame.width(), visible.left())));
    frame.moveTop(std::min(std::max(frame.top(), visible.top()),
                           std::max(visible.bottom() + 1 - frame.height(), visible.top())));
    return frame;
}

constexpr auto memoTextKey = "recorder.memo.text";
constexpr auto memoFontKey = "recorder.memo.font-size";
constexpr auto memoOpacityKey = "recorder.memo.background-opacity";
constexpr auto memoFrameKey = "recorder.memo.frame";
constexpr auto panelFrameKey = "recorder.panel.last-frame";
// The original's 22 pt reads large in Microsoft YaHei on Windows.
constexpr double defaultMemoFontSize = 18;
// The original stops at 16; on Windows the memo can shrink to 8.
constexpr double minimumMemoFontSize = 8;
} // namespace

namespace RecorderWindowPolicy {
QRect panelFrame(const QRectF &current, QSize size, const std::optional<QRect> &visible) {
    QRect frame(int(std::round(current.center().x() - size.width() / 2.0)),
                int(std::round(current.center().y() - size.height() / 2.0)), size.width(),
                size.height());
    return visible ? clampInto(frame, *visible) : frame;
}

QRect popoverFrame(const QRect &anchor, int width, int height, const QRect &visible) {
    const QRect safe = visible.adjusted(12, 12, -12, -12);
    height = std::min(height, safe.height() - 16);
    const int x = std::min(std::max(anchor.center().x() - width / 2, safe.left()),
                           safe.right() + 1 - width);
    const int below = anchor.bottom() + 1 + 16;
    const int y = below + height <= safe.bottom() + 1
                      ? below
                      : std::max(anchor.top() - 16 - height, safe.top());
    return QRect(x, y, width, height);
}

QRect memoFrame(const std::optional<QRect> &saved, const QRect &island, const QRect &visible) {
    const QRect safe = visible.adjusted(12, 12, -12, -12);
    QRect proposed;
    if (saved && saved->width() >= 280 && saved->height() >= 240) {
        proposed = *saved;
    } else {
        const QSize size(390, 420);
        const int above = island.top() - 14 - size.height();
        const int y = above >= safe.top() ? above : island.bottom() + 1 + 14;
        proposed = QRect(island.right() + 1 - size.width(), y, size.width(), size.height());
    }
    const int width = std::clamp(proposed.width(), std::min(300, safe.width()), std::min(760, safe.width()));
    const int height =
        std::clamp(proposed.height(), std::min(280, safe.height()), std::min(1000, safe.height()));
    return clampInto(QRect(proposed.topLeft(), QSize(width, height)), safe);
}
} // namespace RecorderWindowPolicy

RecorderMemoStore::RecorderMemoStore(AppPreferences *preferences, QObject *parent)
    : QObject(parent), m_preferences(preferences) {
    if (m_preferences) {
        m_text = m_preferences->value(memoTextKey).toString();
        bool ok = false;
        const double size = m_preferences->value(memoFontKey, defaultMemoFontSize).toDouble(&ok);
        m_fontSize = ok && std::isfinite(size) ? std::clamp(size, minimumMemoFontSize, 40.0) : defaultMemoFontSize;
        const double opacity = m_preferences->value(memoOpacityKey, 0.92).toDouble(&ok);
        m_opacity = ok && std::isfinite(opacity) ? std::clamp(opacity, 0.55, 1.0) : 0.92;
    }
    // v0.1.8: memo stays directly editable across restarts (no read-only lock).
    m_editing = true;
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(300);
    connect(&m_saveTimer, &QTimer::timeout, this, &RecorderMemoStore::save);
}

RecorderMemoStore::~RecorderMemoStore() {
    save();
}

void RecorderMemoStore::setText(const QString &text) {
    if (m_text == text)
        return;
    m_text = text;
    scheduleSave();
}

void RecorderMemoStore::setFontSize(double size) {
    size = std::clamp(size, minimumMemoFontSize, 40.0);
    if (m_fontSize == size)
        return;
    m_fontSize = size;
    scheduleSave();
}

void RecorderMemoStore::setOpacity(double opacity) {
    opacity = std::clamp(opacity, 0.55, 1.0);
    if (m_opacity == opacity)
        return;
    m_opacity = opacity;
    scheduleSave();
}

void RecorderMemoStore::setEditing(bool editing) {
    if (m_editing == editing)
        return;
    m_editing = editing;
    save();
    emit changed();
}

void RecorderMemoStore::setVisible(bool visible) {
    m_resumeAfterSelection = false;
    if (m_visible == visible)
        return;
    if (!visible)
        save();
    m_visible = visible;
    emit changed();
}

void RecorderMemoStore::scheduleSave() {
    m_hasChanges = true;
    m_saveTimer.start();
    emit changed();
}

void RecorderMemoStore::save() {
    m_saveTimer.stop();
    if (!m_hasChanges || !m_preferences)
        return;
    m_hasChanges = false;
    m_preferences->setValue(memoTextKey, m_text);
    m_preferences->setValue(memoFontKey, m_fontSize);
    m_preferences->setValue(memoOpacityKey, m_opacity);
}

void RecorderMemoStore::suspendForSelection() {
    const bool wasVisible = m_visible || m_resumeAfterSelection;
    setVisible(false);
    m_resumeAfterSelection = wasVisible;
}

void RecorderMemoStore::resumeAfterSelection() {
    if (!m_resumeAfterSelection)
        return;
    setVisible(true);
}

QRect RecorderMemoStore::frame(const QRect &island, const QRect &visible) const {
    const auto saved = m_preferences ? decodeRect(m_preferences->value(memoFrameKey).toString())
                                     : std::nullopt;
    return RecorderWindowPolicy::memoFrame(saved, island, visible);
}

void RecorderMemoStore::saveFrame(const QRect &frame) {
    if (m_preferences)
        m_preferences->setValue(memoFrameKey, encodeRect(frame));
}

void RecorderCaptureExclusion::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    if (active)
        qApp->installEventFilter(this);
    else
        qApp->removeEventFilter(this);
    for (QWindow *window : QGuiApplication::topLevelWindows())
        apply(window);
}

bool RecorderCaptureExclusion::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::Show)
        if (auto *window = qobject_cast<QWindow *>(object); window && window->isTopLevel())
            apply(window);
    return false;
}

void RecorderCaptureExclusion::apply(QWindow *window) const {
    if (!window || !window->handle())
        return;
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(window->winId()),
                             m_active ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
}

RecorderWindows::RecorderWindows(AppPreferences *preferences, QObject *parent)
    : QObject(parent), m_preferences(preferences) {}

QRect RecorderWindows::panelFrame(const QRectF &current, int width, int height,
                                  const QRect &visible) const {
    return RecorderWindowPolicy::panelFrame(current, QSize(width, height),
                                            visible.isValid() ? std::optional(visible) : std::nullopt);
}

QRect RecorderWindows::initialPanelFrame(int width, int height) const {
    const auto saved = m_preferences ? decodeRect(m_preferences->value(panelFrameKey).toString())
                                     : std::nullopt;
    if (saved)
        for (QScreen *screen : QGuiApplication::screens())
            if (screen->geometry().intersects(*saved))
                return RecorderWindowPolicy::panelFrame(*saved, QSize(width, height),
                                                        screen->availableGeometry());
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect visible = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
    return RecorderWindowPolicy::panelFrame(visible, QSize(width, height), visible);
}

void RecorderWindows::savePanelFrame(const QRect &frame) {
    if (m_preferences)
        m_preferences->setValue(panelFrameKey, encodeRect(frame));
}

QRect RecorderWindows::popoverFrame(const QRect &anchor, int width, int height,
                                    const QRect &visible) const {
    return RecorderWindowPolicy::popoverFrame(anchor, width, height, visible);
}

QPoint RecorderWindows::cursorPosition() const {
    return QCursor::pos();
}

QRect RecorderWindows::availableGeometryAt(const QPoint &point) const {
    QScreen *screen = QGuiApplication::screenAt(point);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    return screen ? screen->availableGeometry() : QRect();
}
} // namespace dogsc
