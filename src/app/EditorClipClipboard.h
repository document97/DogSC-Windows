// Ports DogSCApp/EditorEffectTransfer.swift: timeline clip clipboard supporting
// full clip duplication and attribute-only transfer across all five effect lanes.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorSessionContext.h"
#include "editor/EditorStore.h"
#include <QByteArray>
#include <QString>
#include <optional>
#include <stdexcept>
#include <variant>

namespace dogsc {

class EditorClipPasteError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

struct EditorPastedClipResult {
    EditorSelection selection;
    double startTime = 0.0;
};

class EditorClipClipboard {
  public:
    static EditorClipClipboard &shared();

    static bool isClipSelection(const std::optional<EditorSelection> &selection);

    bool hasClip() const;
    bool supportsAttributes(const std::optional<EditorSelection> &selection) const;
    void clear();

    void copy(EditorStore *store, const std::optional<EditorSelection> &selection,
              const EditorSessionContext &context);

    bool pasteAttributes(EditorStore *store, const std::optional<EditorSelection> &selection);
    QVariantList availableAttributes() const;
    int pasteSelectedAttributes(EditorStore *store, const QVector<EditorSelection> &targets,
                                const QStringList &attributeKeys);

    std::optional<EditorPastedClipResult>
    pasteClip(EditorStore *store, const EditorSessionContext &context, double proposedTime,
              double outputDuration, double frameDuration, double edgeTolerance);

  private:
    struct CopiedPayload {
        std::variant<ZoomClip, ScreenMotionClip, CameraMotionClip, MosaicClip, StickerClip> clip;
        QString stickerSourcePath;
        double duration() const;
        bool supportsAttributes(const std::optional<EditorSelection> &selection) const;
    };

    std::optional<CopiedPayload> readCopied() const;
    void writePayload(const QByteArray &jsonBytes);
    QByteArray readRawPayload() const;

    QByteArray m_localFallback;
};

} // namespace dogsc
