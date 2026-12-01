#include "EditorPresentation.h"
#include <QCoreApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
QString trKey(const char *key) {
    return QCoreApplication::translate("DogSC", key);
}
} // namespace

QString editorInspectorTabId(EditorInspectorTab tab) {
    switch (tab) {
    case EditorInspectorTab::frame: return QStringLiteral("frame");
    case EditorInspectorTab::opening: return QStringLiteral("opening");
    case EditorInspectorTab::zoom: return QStringLiteral("zoom");
    case EditorInspectorTab::cursor: return QStringLiteral("cursor");
    case EditorInspectorTab::camera: return QStringLiteral("camera");
    case EditorInspectorTab::audio: return QStringLiteral("audio");
    }
    return QStringLiteral("frame");
}

std::optional<EditorInspectorTab> editorInspectorTabFromId(const QString &id) {
    if (id == QLatin1String("frame") || id == QStringLiteral("画面"))
        return EditorInspectorTab::frame;
    if (id == QLatin1String("opening") || id == QStringLiteral("开场"))
        return EditorInspectorTab::opening;
    if (id == QLatin1String("zoom") || id == QStringLiteral("运镜"))
        return EditorInspectorTab::zoom;
    if (id == QLatin1String("cursor") || id == QStringLiteral("光标"))
        return EditorInspectorTab::cursor;
    if (id == QLatin1String("camera") || id == QStringLiteral("摄像头"))
        return EditorInspectorTab::camera;
    if (id == QLatin1String("audio") || id == QStringLiteral("声音"))
        return EditorInspectorTab::audio;
    return std::nullopt;
}

QString editorInspectorTabLabel(EditorInspectorTab tab) {
    switch (tab) {
    case EditorInspectorTab::frame: return QStringLiteral("画面");
    case EditorInspectorTab::opening: return QStringLiteral("开场");
    case EditorInspectorTab::zoom: return QStringLiteral("运镜");
    case EditorInspectorTab::cursor: return QStringLiteral("光标");
    case EditorInspectorTab::camera: return QStringLiteral("摄像头");
    case EditorInspectorTab::audio: return QStringLiteral("声音");
    }
    return QStringLiteral("画面");
}

QString editorInspectorTabLineIcon(EditorInspectorTab tab) {
    switch (tab) {
    case EditorInspectorTab::frame: return QStringLiteral("scene");
    case EditorInspectorTab::opening: return QStringLiteral("opening");
    case EditorInspectorTab::zoom: return QStringLiteral("zoom");
    case EditorInspectorTab::cursor: return QStringLiteral("cursorMotion");
    case EditorInspectorTab::camera: return QStringLiteral("camera");
    case EditorInspectorTab::audio: return QStringLiteral("speaker");
    }
    return QStringLiteral("scene");
}

EditorInspectorTab
EditorInspectorRouting::tabForSelection(const std::optional<EditorSelection> &selection) {
    if (!selection)
        return EditorInspectorTab::frame;
    using K = EditorSelection::Kind;
    switch (selection->kind) {
    case K::canvas:
    case K::screen:
    case K::crop:
    case K::mosaic:
    case K::sticker:
    case K::videoClip:
    case K::subtitle:
    case K::animation: return EditorInspectorTab::frame;
    case K::primarySegment:
    case K::audio:
    case K::audioClip: return EditorInspectorTab::audio;
    case K::zoomTrack:
    case K::zoom:
    case K::screenMotionTrack:
    case K::screenMotion: return EditorInspectorTab::zoom;
    case K::cursor: return EditorInspectorTab::cursor;
    case K::camera:
    case K::cameraMotion: return EditorInspectorTab::camera;
    }
    return EditorInspectorTab::frame;
}

std::optional<EditorInspectorTab> EditorInspectorRouting::explicitTabAfterSelectionChange(
    const std::optional<EditorSelection> &selection, std::optional<EditorInspectorTab> current) {
    if (selection && selection->kind == EditorSelection::Kind::primarySegment)
        return EditorInspectorTab::audio;
    if (!current)
        return std::nullopt;
    if (selection && selection->kind == EditorSelection::Kind::canvas &&
        *current == EditorInspectorTab::opening)
        return current;
    return tabForSelection(selection) == *current ? current : std::nullopt;
}

EditorCropPresentation
EditorCropPresentation::fromInteraction(const std::optional<EditorInteractionDraft> &interaction) {
    EditorCropPresentation result;
    if (!interaction || interaction->tool != EditorTool::crop ||
        interaction->selection.kind != EditorSelection::Kind::crop)
        return result;
    result.toolbarMode = EditorCropToolbarMode::cropControls;
    result.inspectorMode = EditorCropInspectorMode::cropInspector;
    result.canvasMode = EditorCropCanvasMode::cropEditor;
    result.draft = interaction->previewProject.canvas.crop.clamped();
    return result;
}

bool EditorCropPresentation::permits(EditorCropToolbarAction action) const {
    using A = EditorCropToolbarAction;
    if (toolbarMode == EditorCropToolbarMode::standardControls)
        return action == A::changeCanvasAspectRatio || action == A::beginCrop ||
               action == A::openScreenAppearance;
    return action == A::resetCrop || action == A::cancelCrop || action == A::confirmCrop;
}

EditorPersistenceBadgeState editorPersistenceBadgeState(ProjectPersistenceStatus status,
                                                        bool hasDraft) {
    switch (status) {
    case ProjectPersistenceStatus::failed: return EditorPersistenceBadgeState::failed;
    case ProjectPersistenceStatus::saving: return EditorPersistenceBadgeState::saving;
    case ProjectPersistenceStatus::clean:
        return hasDraft ? EditorPersistenceBadgeState::editing : EditorPersistenceBadgeState::saved;
    }
    return EditorPersistenceBadgeState::saved;
}

QString editorPersistenceBadgeKey(EditorPersistenceBadgeState state) {
    switch (state) {
    case EditorPersistenceBadgeState::saved: return QStringLiteral("saved");
    case EditorPersistenceBadgeState::saving: return QStringLiteral("saving");
    case EditorPersistenceBadgeState::editing: return QStringLiteral("editing");
    case EditorPersistenceBadgeState::failed: return QStringLiteral("failed");
    }
    return QStringLiteral("saved");
}

QString editorPersistenceBadgeTitleKey(EditorPersistenceBadgeState state) {
    switch (state) {
    case EditorPersistenceBadgeState::saved: return QStringLiteral("已保存");
    case EditorPersistenceBadgeState::saving: return QStringLiteral("正在保存");
    case EditorPersistenceBadgeState::editing: return QStringLiteral("编辑中");
    case EditorPersistenceBadgeState::failed: return QStringLiteral("保存失败");
    }
    return QStringLiteral("已保存");
}

QString editorPersistenceBadgeAccessibilityKey(EditorPersistenceBadgeState state) {
    switch (state) {
    case EditorPersistenceBadgeState::saved: return QStringLiteral("项目已自动保存");
    case EditorPersistenceBadgeState::saving: return QStringLiteral("正在保存项目");
    case EditorPersistenceBadgeState::editing: return QStringLiteral("正在编辑项目");
    case EditorPersistenceBadgeState::failed: return QStringLiteral("查看自动保存失败原因");
    }
    return QStringLiteral("项目已自动保存");
}

QString editorPersistenceBadgeIdentifier(EditorPersistenceBadgeState state) {
    switch (state) {
    case EditorPersistenceBadgeState::saved: return QStringLiteral("editor.persistence.saved");
    case EditorPersistenceBadgeState::saving: return QStringLiteral("editor.persistence.saving");
    case EditorPersistenceBadgeState::editing: return QStringLiteral("editor.persistence.editing");
    case EditorPersistenceBadgeState::failed: return QStringLiteral("editor.persistence.failed");
    }
    return QStringLiteral("editor.persistence.saved");
}

EditorTransientNoticeContent EditorTransientNoticeContent::fromMessage(const QString &message) {
    QString title, detail;
    const QString overlapMsg =
        trKey("此处已有同轨道动画，无法粘贴完整片段。请在足够长的空白处粘贴。");
    const QString tailMsg =
        trKey("此位置到片尾的时长不足，无法粘贴完整片段。请选择更靠前的位置。");
    const QString openedPrefix = QStringLiteral("项目已打开，但");
    if (message == overlapMsg ||
        message == QStringLiteral("此处已有同轨道动画，无法粘贴完整片段。请在足够长的空白处粘贴。")) {
        title = trKey("这里已有片段");
        detail = trKey("移到空白处，或贴近边缘再粘贴");
    } else if (message == tailMsg ||
               message == QStringLiteral("此位置到片尾的时长不足，无法粘贴完整片段。请选择更靠前的位置。")) {
        title = trKey("剩余空间不够");
        detail = trKey("移到更靠前的位置，保留完整片段");
    } else if (message.startsWith(openedPrefix)) {
        title = trKey("项目已打开，需要留意");
        detail = QCoreApplication::translate("DogSC", message.mid(openedPrefix.size()).toUtf8().constData());
    } else {
        title = trKey("操作未完成");
        detail = QCoreApplication::translate("DogSC", message.toUtf8().constData());
    }
    const double lifetime = std::clamp(double(detail.size()) * 0.08, 5.0, 10.0);
    return {title, detail, lifetime};
}

double EditorWorkspaceGeometry::aspectRatio(const CanvasStyle &canvas, QSizeF sourceSize) {
    if (sourceSize.width() <= 0 || sourceSize.height() <= 0)
        sourceSize = QSizeF(16.0, 9.0);
    if (const auto fixed = canvas.fixedAspectRatio())
        return *fixed;
    const auto crop = canvas.crop.clamped();
    return std::max((sourceSize.width() / std::max(sourceSize.height(), 1.0)) *
                        (crop.width / crop.height),
                    0.01);
}

QSizeF EditorWorkspaceGeometry::aspectFittedSize(double aspectRatio, QSizeF bounds) {
    const double safeAspect = std::max(aspectRatio, 0.01);
    const double w = std::max(bounds.width(), 1.0);
    const double h = std::max(bounds.height(), 1.0);
    if (w / h > safeAspect)
        return QSizeF(h * safeAspect, h);
    return QSizeF(w, w / safeAspect);
}

std::optional<EditorCropGeometry::Handle> EditorCropGeometry::handleFromName(const QString &name) {
    if (name == QLatin1String("topLeft")) return Handle::topLeft;
    if (name == QLatin1String("top")) return Handle::top;
    if (name == QLatin1String("topRight")) return Handle::topRight;
    if (name == QLatin1String("right")) return Handle::right;
    if (name == QLatin1String("bottomRight")) return Handle::bottomRight;
    if (name == QLatin1String("bottom")) return Handle::bottom;
    if (name == QLatin1String("bottomLeft")) return Handle::bottomLeft;
    if (name == QLatin1String("left")) return Handle::left;
    return std::nullopt;
}

NormalizedCrop EditorCropGeometry::movedCrop(const NormalizedCrop &origin, double dx, double dy) {
    const auto clamped = origin.clamped();
    const double x = std::clamp(clamped.x + dx, 0.0, 1.0 - clamped.width);
    const double y = std::clamp(clamped.y + dy, 0.0, 1.0 - clamped.height);
    return NormalizedCrop{x, y, clamped.width, clamped.height};
}

NormalizedCrop EditorCropGeometry::resizedCrop(const NormalizedCrop &origin, Handle handle,
                                               double dx, double dy, QSizeF sourcePixelSize) {
    const double minimumWidth = std::max(24.0 / std::max(sourcePixelSize.width(), 1.0), 0.02);
    const double minimumHeight = std::max(24.0 / std::max(sourcePixelSize.height(), 1.0), 0.02);
    double left = origin.x;
    double right = origin.x + origin.width;
    double top = origin.y;
    double bottom = origin.y + origin.height;
    switch (handle) {
    case Handle::topLeft:
        left = std::min(std::max(left + dx, 0.0), right - minimumWidth);
        top = std::min(std::max(top + dy, 0.0), bottom - minimumHeight);
        break;
    case Handle::top:
        top = std::min(std::max(top + dy, 0.0), bottom - minimumHeight);
        break;
    case Handle::topRight:
        right = std::max(std::min(right + dx, 1.0), left + minimumWidth);
        top = std::min(std::max(top + dy, 0.0), bottom - minimumHeight);
        break;
    case Handle::right:
        right = std::max(std::min(right + dx, 1.0), left + minimumWidth);
        break;
    case Handle::bottomRight:
        right = std::max(std::min(right + dx, 1.0), left + minimumWidth);
        bottom = std::max(std::min(bottom + dy, 1.0), top + minimumHeight);
        break;
    case Handle::bottom:
        bottom = std::max(std::min(bottom + dy, 1.0), top + minimumHeight);
        break;
    case Handle::bottomLeft:
        left = std::min(std::max(left + dx, 0.0), right - minimumWidth);
        bottom = std::max(std::min(bottom + dy, 1.0), top + minimumHeight);
        break;
    case Handle::left:
        left = std::min(std::max(left + dx, 0.0), right - minimumWidth);
        break;
    }
    return NormalizedCrop{left, top, right - left, bottom - top}.clamped();
}

QString EditorSymbolCatalog::lineIconKind(const QString &systemName) {
    static const QHash<QString, QString> table = {
        {"arrow.uturn.backward", "undo"},       {"arrow.uturn.left", "undo"},
        {"arrow.uturn.forward", "redo"},        {"arrow.uturn.right", "redo"},
        {"gearshape", "settings"},              {"gearshape.fill", "settings"},
        {"plus", "plus"},                       {"plus.circle", "plus"},
        {"plus.circle.fill", "plus"},           {"minus", "minus"},
        {"minus.circle", "minus"},              {"slider.horizontal.3", "sliders"},
        {"moon.stars.fill", "moon"},            {"moon.fill", "moon"},
        {"sun.max.fill", "sun"},                {"sun.max", "sun"},
        {"trash", "trash"},                     {"trash.fill", "trash"},
        {"folder", "folder"},                   {"square.3.layers.3d", "layers"},
        {"square.stack.3d.up", "layers"},       {"square.stack", "layers"},
        {"rectangle.stack", "layers"},          {"rectangle.inset.filled", "layout"},
        {"square.on.square", "layout"},         {"rectangle.on.rectangle", "layout"},
        {"macwindow", "window"},                {"photo", "scene"},
        {"photo.on.rectangle.angled", "scene"}, {"grid", "grid"},
        {"waveform", "waveform"},               {"waveform.path", "waveform"},
        {"waveform.path.ecg", "waveform"},      {"waveform.path.ecg.rectangle", "waveform"},
        {"film", "film"},                       {"film.stack", "film"},
        {"film.stack.fill", "film"},            {"timeline.selection", "film"},
        {"crop", "crop"},                       {"scissors", "scissors"},
        {"viewfinder", "zoom"},                 {"scope", "target"},
        {"sparkles.rectangle.stack", "opening"},{"sparkles", "sparkle"},
        {"sparkle", "sparkle"},                 {"speaker.wave.2", "speaker"},
        {"speaker.wave.2.fill", "speaker"},     {"speaker.slash", "speakerOff"},
        {"speaker.slash.fill", "speakerOff"},   {"mic", "microphone"},
        {"mic.fill", "microphone"},             {"video", "camera"},
        {"video.fill", "camera"},               {"video.badge.ellipsis", "camera"},
        {"video.slash", "cameraOff"},           {"video.slash.fill", "cameraOff"},
        {"display", "display"},                 {"pencil", "pencil"},
        {"magnet", "magnet"},                   {"eye", "eye"},
        {"eye.fill", "eye"},                    {"eye.slash", "eyeOff"},
        {"eye.slash.fill", "eyeOff"},           {"clock", "clock"},
        {"clock.badge.checkmark", "clock"},     {"cube", "cube"},
        {"cube.transparent", "cube"},           {"move.3d", "cube"},
        {"link", "link"},                       {"link.badge.plus", "link"},
        {"photo.badge.plus", "photoAdd"},       {"doc.on.clipboard", "paste"},
        {"arrow.up.left.and.arrow.down.right", "expand"},
        {"aspectratio", "aspect"},              {"hand.draw", "move"},
        {"arrow.triangle.2.circlepath", "refresh"},
        {"arrow.clockwise", "refresh"},         {"arrow.counterclockwise", "refresh"},
        {"rotate.right", "refresh"},            {"mappin.and.ellipse", "pin"},
        {"speedometer", "speed"},               {"drop.halffull", "drop"},
        {"circle.lefthalf.filled", "halfCircle"},
        {"bookmark", "bookmark"},               {"bookmark.fill", "bookmark"},
        {"arrow.left.and.right", "swap"},       {"magnifyingglass", "search"},
        {"plus.magnifyingglass", "search"},     {"slash.circle", "noSymbol"},
        {"chevron.left", "chevronLeft"},        {"chevron.up", "chevronUp"},
        {"chevron.right", "chevron"},           {"chevron.down", "chevronDown"},
        {"xmark", "close"},                     {"checkmark", "check"},
        {"checkmark.circle", "checkCircle"},    {"checkmark.circle.fill", "checkCircle"},
        {"exclamationmark.triangle", "warning"},{"exclamationmark.triangle.fill", "warning"},
        {"info", "info"},                       {"info.circle", "info"},
        {"play.fill", "play"},                  {"play", "play"},
        {"rectangle.slash", "noFrame"},         {"rectangle", "shapeWide"},
        {"rectangle.fill", "shapeWide"},        {"rectangle.portrait", "portrait"},
        {"arrow.left", "arrowLeft"},            {"arrow.right", "arrowRight"},
        {"square.and.arrow.down", "download"},  {"cursorarrow.motionlines", "cursorMotion"},
        {"cursorarrow", "cursor"},              {"person", "person"},
        {"person.fill", "person"},              {"arrow.up.left", "arrowUpLeft"},
        {"arrow.down.right", "arrowDownRight"}, {"delete.left", "deleteLeft"},
        {"delete.right", "deleteRight"},        {"list.number", "list"},
        {"list.bullet", "list"},                {"rectangle.3.group", "presets"},
        {"circle", "shapeCircle"},              {"square", "shapeRounded"},
        {"square.fill", "shapeRounded"},
    };
    return table.value(systemName);
}

double EditorSymbolCatalog::snappedSize(double requested) {
    static constexpr double scale[] = {12.0, 14.0, 16.0, 18.0, 20.0};
    double best = scale[0];
    double bestDiff = std::abs(requested - best);
    for (double s : scale) {
        const double diff = std::abs(requested - s);
        if (diff < bestDiff) {
            bestDiff = diff;
            best = s;
        }
    }
    return best;
}

QString EditorTransportFormat::timestamp(double seconds) {
    const double safe = std::isfinite(seconds) ? std::max(seconds, 0.0) : 0.0;
    const int centiseconds = std::max(int(std::floor(safe * 100.0)), 0);
    return QStringLiteral("%1:%2.%3")
        .arg(centiseconds / 6000, 2, 10, QLatin1Char('0'))
        .arg((centiseconds / 100) % 60, 2, 10, QLatin1Char('0'))
        .arg(centiseconds % 100, 2, 10, QLatin1Char('0'));
}

EditorStageDotsItem::EditorStageDotsItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void EditorStageDotsItem::setDotColor(const QColor &color) {
    if (m_dotColor == color)
        return;
    m_dotColor = color;
    update();
    emit changed();
}

void EditorStageDotsItem::paint(QPainter *painter) {
    const qreal w = width(), h = height();
    if (w <= 0 || h <= 0)
        return;
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(m_dotColor);
    constexpr qreal spacing = 18.0;
    constexpr qreal radius = 0.8;
    for (qreal x = spacing / 2.0; x < w; x += spacing)
        for (qreal y = spacing / 2.0; y < h; y += spacing)
            painter->drawEllipse(QPointF(x, y), radius, radius);
}

EditorCropHandleGlyph::EditorCropHandleGlyph(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAntialiasing(true);
}

void EditorCropHandleGlyph::setHandle(const QString &handle) {
    if (m_handle == handle)
        return;
    m_handle = handle;
    update();
    emit changed();
}

void EditorCropHandleGlyph::paint(QPainter *painter) {
    const auto parsed = EditorCropGeometry::handleFromName(m_handle);
    if (!parsed)
        return;
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QPointF c(width() / 2.0, height() / 2.0);
    constexpr qreal arm = 13.0;
    QPainterPath path;
    using H = EditorCropGeometry::Handle;
    switch (*parsed) {
    case H::topLeft:
        path.moveTo(c.x(), c.y() + arm);
        path.lineTo(c);
        path.lineTo(c.x() + arm, c.y());
        break;
    case H::topRight:
        path.moveTo(c.x() - arm, c.y());
        path.lineTo(c);
        path.lineTo(c.x(), c.y() + arm);
        break;
    case H::bottomRight:
        path.moveTo(c.x(), c.y() - arm);
        path.lineTo(c);
        path.lineTo(c.x() - arm, c.y());
        break;
    case H::bottomLeft:
        path.moveTo(c.x() + arm, c.y());
        path.lineTo(c);
        path.lineTo(c.x(), c.y() - arm);
        break;
    case H::top:
    case H::bottom:
        path.moveTo(c.x() - 10.0, c.y());
        path.lineTo(c.x() + 10.0, c.y());
        break;
    case H::left:
    case H::right:
        path.moveTo(c.x(), c.y() - 10.0);
        path.lineTo(c.x(), c.y() + 10.0);
        break;
    }
    // Subtle dark halo so white crop brackets stay legible on bright recordings.
    QPen shadowPen(QColor(0, 0, 0, 115), 5.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(shadowPen);
    painter->drawPath(path.translated(0, 1.0));
    QPen whitePen(Qt::white, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(whitePen);
    painter->drawPath(path);
}

} // namespace dogsc
