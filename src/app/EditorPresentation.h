// Pure presentation, layout, crop, symbol and routing rules ported from
// DogSCApp/EditorView.swift, EditorWorkspaceLayout.swift,
// EditorWorkspaceSurface.swift, EditorCropPresentation.swift,
// EditorPersistenceIndicator.swift, EditorTransientNotice.swift,
// EditorSymbol.swift and EditorCanvasPreview.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/ProjectStyle.h"
#include "editor/EditorStore.h"
#include "editor/ProjectWorkspace.h"
#include <QColor>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <optional>
namespace dogsc {

enum class EditorInspectorTab { frame, opening, zoom, cursor, camera, audio };
QString editorInspectorTabId(EditorInspectorTab);
std::optional<EditorInspectorTab> editorInspectorTabFromId(const QString &id);
QString editorInspectorTabLabel(EditorInspectorTab);
QString editorInspectorTabLineIcon(EditorInspectorTab);

namespace EditorInspectorRouting {
EditorInspectorTab tabForSelection(const std::optional<EditorSelection> &);
std::optional<EditorInspectorTab>
explicitTabAfterSelectionChange(const std::optional<EditorSelection> &selection,
                                std::optional<EditorInspectorTab> current);
} // namespace EditorInspectorRouting

enum class EditorCropToolbarMode { standardControls, cropControls };
enum class EditorCropInspectorMode { selectedInspector, cropInspector };
enum class EditorCropCanvasMode { composition, cropEditor };
enum class EditorCropToolbarAction {
    changeCanvasAspectRatio,
    beginCrop,
    openScreenAppearance,
    resetCrop,
    cancelCrop,
    confirmCrop
};

struct EditorCropPresentation {
    EditorCropToolbarMode toolbarMode = EditorCropToolbarMode::standardControls;
    EditorCropInspectorMode inspectorMode = EditorCropInspectorMode::selectedInspector;
    EditorCropCanvasMode canvasMode = EditorCropCanvasMode::composition;
    std::optional<NormalizedCrop> draft;
    bool operator==(const EditorCropPresentation &) const = default;
    static EditorCropPresentation fromInteraction(const std::optional<EditorInteractionDraft> &);
    bool isActive() const {
        return toolbarMode == EditorCropToolbarMode::cropControls;
    }
    bool permits(EditorCropToolbarAction) const;
};

enum class EditorPersistenceBadgeState { saved, saving, editing, failed };
EditorPersistenceBadgeState editorPersistenceBadgeState(ProjectPersistenceStatus, bool hasDraft);
QString editorPersistenceBadgeKey(EditorPersistenceBadgeState);
QString editorPersistenceBadgeTitleKey(EditorPersistenceBadgeState);
QString editorPersistenceBadgeAccessibilityKey(EditorPersistenceBadgeState);
QString editorPersistenceBadgeIdentifier(EditorPersistenceBadgeState);

struct EditorTransientNoticeContent {
    QString title;
    QString detail;
    double lifetimeSeconds = 5.0;
    bool operator==(const EditorTransientNoticeContent &) const = default;
    static EditorTransientNoticeContent fromMessage(const QString &message);
};

namespace EditorChromeMetrics {
inline constexpr double titleBarHeight = 46.0;
inline constexpr double inspectorMinWidth = 340.0;
inline constexpr double inspectorDefaultWidth = 384.0;
inline constexpr double inspectorMaxWidth = 480.0;
inline constexpr QSizeF minimumWindowSize{840.0, 600.0};
} // namespace EditorChromeMetrics

namespace EditorWorkspaceGeometry {
double aspectRatio(const CanvasStyle &canvas, QSizeF sourceSize);
QSizeF aspectFittedSize(double aspectRatio, QSizeF bounds);
} // namespace EditorWorkspaceGeometry

namespace EditorCropGeometry {
enum class Handle { topLeft, top, topRight, right, bottomRight, bottom, bottomLeft, left };
std::optional<Handle> handleFromName(const QString &name);
NormalizedCrop movedCrop(const NormalizedCrop &origin, double dx, double dy);
NormalizedCrop resizedCrop(const NormalizedCrop &origin, Handle handle, double dx, double dy,
                           QSizeF sourcePixelSize);
} // namespace EditorCropGeometry

namespace EditorSymbolCatalog {
// Maps SF Symbol names from the Swift source to AppLineIcon kinds.
QString lineIconKind(const QString &systemName);
// Snaps requested icon size to the editor's scale [12, 14, 16, 18, 20].
double snappedSize(double requested);
} // namespace EditorSymbolCatalog

namespace EditorTransportFormat {
// Clamped, floor-to-centisecond MM:SS.cc matching EditorView.transportTimestamp.
QString timestamp(double seconds);
} // namespace EditorTransportFormat

// Static workspace stage dot field (EditorStageDots in EditorWorkspaceSurface.swift).
class EditorStageDotsItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QColor dotColor READ dotColor WRITE setDotColor NOTIFY changed)
  public:
    explicit EditorStageDotsItem(QQuickItem *parent = nullptr);
    QColor dotColor() const {
        return m_dotColor;
    }
    void setDotColor(const QColor &);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    QColor m_dotColor = QColor(255, 255, 255, 23);
};

// Crop handle glyph (L-brackets at corners, short bars on edges).
class EditorCropHandleGlyph : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString handle READ handle WRITE setHandle NOTIFY changed)
  public:
    explicit EditorCropHandleGlyph(QQuickItem *parent = nullptr);
    QString handle() const {
        return m_handle;
    }
    void setHandle(const QString &);
    void paint(QPainter *) override;
  signals:
    void changed();

  private:
    QString m_handle;
};

} // namespace dogsc
