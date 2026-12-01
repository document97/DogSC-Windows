#include "CaptureWindowSelector.h"
#include "CaptureScreenMapping.h"
#include "CaptureSelectionGeometry.h"
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
namespace dogsc {
CaptureWindowSelector::Dependencies CaptureWindowSelector::liveDependencies() {
    Dependencies d;
    d.catalog = CaptureCatalog::windows;
    d.frontmostAt = [](const QPointF &point) {
        return CaptureCatalog::frontmostWindowAt(CaptureScreenMapping::toNative(point));
    };
    d.geometry = [](quint32 id) -> std::optional<QRectF> {
        const auto frame = CaptureCatalog::windowFrame(id);
        return frame ? std::optional(CaptureScreenMapping::toLogical(*frame)) : std::nullopt;
    };
    d.pointer = [] { return QPointF(QCursor::pos()); };
    return d;
}

CaptureWindowSelector::CaptureWindowSelector(Dependencies dependencies, QObject *parent)
    : QObject(parent), m_dependencies(std::move(dependencies)) {
    connect(&m_timer, &QTimer::timeout, this, &CaptureWindowSelector::tick);
}

void CaptureWindowSelector::start(quint64 token) {
    stop();
    m_token = token;
    m_windows = m_dependencies.catalog();
    m_refreshCounter = 1;
    m_timer.start(m_dependencies.pollMs);
    refreshHover(true);
    emit changed();
}

void CaptureWindowSelector::stop() {
    m_timer.stop();
    const bool wasShowing = m_token || m_recordingHighlight || m_target;
    m_token.reset();
    m_windows.clear();
    m_hovered.reset();
    m_selectedId.reset();
    m_target.reset();
    m_recordingHighlight = false;
    m_refreshCounter = 0;
    if (wasShowing)
        emit changed();
}

std::optional<CaptureWindowInfo> CaptureWindowSelector::catalogWindow(quint32 id) const {
    for (const auto &window : m_windows)
        if (window.id == id)
            return window;
    return std::nullopt;
}

void CaptureWindowSelector::present(const std::optional<CaptureWindowInfo> &window,
                                    const std::optional<QRectF> &target, bool force) {
    if (!force && m_hovered == window && m_target == target)
        return;
    m_hovered = window;
    m_target = target;
    emit changed();
}

void CaptureWindowSelector::tick() {
    if (m_recordingHighlight) {
        if (!m_selectedId)
            return;
        const auto geometry = m_dependencies.geometry(*m_selectedId);
        present(m_hovered, geometry);
        return;
    }
    if (!m_token)
        return;
    if (m_windows.isEmpty() || m_refreshCounter % 8 == 0)
        m_windows = m_dependencies.catalog();
    ++m_refreshCounter;
    if (m_selectedId) {
        const auto geometry = m_dependencies.geometry(*m_selectedId);
        const auto window = catalogWindow(*m_selectedId);
        if (!geometry || !window)
            return unlockMissingSelection();
        present(window, geometry);
        return;
    }
    refreshHover(false);
}

void CaptureWindowSelector::refreshHover(bool force) {
    if (!m_token || m_recordingHighlight || m_selectedId)
        return;
    const QPointF pointer = m_dependencies.pointer();
    std::optional<CaptureWindowInfo> candidate;
    std::optional<QRectF> geometry;
    // Only the exact front-most surface counts; a window the catalog rejects
    // hides whatever is behind it.
    if (const auto id = m_dependencies.frontmostAt(pointer)) {
        const auto window = catalogWindow(*id);
        const auto frame = m_dependencies.geometry(*id);
        if (window && frame && frame->contains(pointer)) {
            candidate = window;
            geometry = frame;
        }
    }
    present(candidate, geometry, force);
}

void CaptureWindowSelector::click(const QPointF &point) {
    if (!m_token || m_recordingHighlight)
        return;
    if (m_selectedId) {
        const auto geometry = m_dependencies.geometry(*m_selectedId);
        const auto window = catalogWindow(*m_selectedId);
        // A click on the locked window keeps it; anywhere else lets it go.
        if (geometry && window && geometry->contains(point))
            return present(window, geometry);
        return unlockMissingSelection();
    }
    const auto id = m_dependencies.frontmostAt(point);
    if (!id)
        return;
    auto window = catalogWindow(*id);
    if (!window) {
        // A window that just opened is not in the last catalog read yet.
        m_windows = m_dependencies.catalog();
        window = catalogWindow(*id);
    }
    const auto geometry = m_dependencies.geometry(*id);
    if (!window || !geometry || !geometry->contains(point))
        return;
    const auto token = *m_token;
    m_selectedId = window->id;
    present(window, geometry, true);
    if (onSelect)
        onSelect(*window, token);
}

void CaptureWindowSelector::startSelected() {
    if (!m_token || !m_selectedId)
        return;
    const auto window = catalogWindow(*m_selectedId);
    if (!window)
        return;
    const auto token = *m_token;
    lockForRecording(window->id);
    if (onSelect)
        onSelect(*window, token);
    if (onStart)
        onStart(*window, token);
}

void CaptureWindowSelector::cancel() {
    if (!m_token)
        return;
    const auto token = *m_token;
    stop();
    if (onCancel)
        onCancel(token);
}

void CaptureWindowSelector::unlockMissingSelection() {
    if (!m_token || !m_selectedId)
        return;
    const auto token = *m_token;
    m_selectedId.reset();
    m_hovered.reset();
    m_target.reset();
    if (onUnlock)
        onUnlock(token);
    if (m_token == token && !m_selectedId)
        refreshHover(true);
}

void CaptureWindowSelector::lockForRecording(quint32 windowId) {
    const auto geometry = m_dependencies.geometry(windowId);
    auto window = catalogWindow(windowId);
    if (!window && m_hovered && m_hovered->id == windowId)
        window = m_hovered;
    if (!window) {
        // A new take has no selector session: rebuild only the guide.
        m_windows = m_dependencies.catalog();
        window = catalogWindow(windowId);
    }
    if (!geometry || !window) {
        stop();
        return;
    }
    m_token.reset();
    m_recordingHighlight = true;
    m_selectedId = windowId;
    m_timer.start(m_dependencies.recordingPollMs);
    present(window, geometry, true);
}

bool CaptureWindowSelector::carriesControls(const QRectF &screenGeometry) const {
    if (!m_target)
        return false;
    QVector<QRectF> frames;
    int index = -1;
    for (QScreen *screen : QGuiApplication::screens()) {
        if (QRectF(screen->geometry()) == screenGeometry)
            index = int(frames.size());
        frames << QRectF(screen->geometry());
    }
    const auto best = CaptureSelectionGeometry::largestIntersectionIndex(*m_target, frames);
    return best && *best == index;
}

bool CaptureWindowSelector::controlsVisible() const {
    return !m_recordingHighlight && m_selectedId && m_hovered && m_hovered->id == *m_selectedId;
}

QString CaptureWindowSelector::appName() const {
    return m_hovered ? m_hovered->applicationName : QString();
}

// A window titled after its own app says nothing new; show its size instead.
QString CaptureWindowSelector::detail() const {
    if (!m_hovered)
        return {};
    if (!m_hovered->title.isEmpty() && m_hovered->title != m_hovered->applicationName)
        return m_hovered->title;
    return QStringLiteral("%1 × %2").arg(m_hovered->frame.width()).arg(m_hovered->frame.height());
}

QString CaptureWindowSelector::appIdentifier() const {
    return m_hovered ? m_hovered->applicationIdentifier : QString();
}
} // namespace dogsc
