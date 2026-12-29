// DogSCApp/VideoExporter.swift: the editor's export job owner. It validates
// and loads every input on a worker, runs the video or audio-only pipeline
// into a sibling temporary file and promotes it atomically, and publishes
// progress, stage and time estimates to the GUI thread.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "DirectExportPipeline.h"
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <thread>
namespace dogsc {
class VideoExporter : public QObject {
    Q_OBJECT
  public:
    explicit VideoExporter(QObject *parent = nullptr);
    // Cancels a running job and waits for its worker.
    ~VideoExporter() override;
    bool isExporting() const {
        return m_isExporting;
    }
    double exportProgress() const {
        return m_progress;
    }
    QString lastExportPath() const {
        return m_lastExportPath;
    }
    QString errorMessage() const {
        return m_errorMessage;
    }
    const ExportStatus &status() const {
        return m_status;
    }
    int cachedSpanHits() const {
        return m_cachedSpanHits;
    }
    int totalSpans() const {
        return m_totalSpans;
    }
    double cacheReuseRatio() const {
        return m_totalSpans > 0 ? double(m_cachedSpanHits) / double(m_totalSpans) : 0.0;
    }
    // The original plays a system sound when the preference allows it; the
    // shell supplies that policy here.
    void setCompletionSound(std::function<void()> sound) {
        m_completionSound = std::move(sound);
    }

    void startExport(const EditorExportRequest &);
    void cancelExport();
    // An export result belongs to the editor generation that produced it.
    void resetResultForNewEditorSession();
    void resetResultForNewExportSelection() {
        resetResultForNewEditorSession();
    }

    // The worker body: loads every input of the request, then runs the
    // pipeline. Throws std::exception (ExportError, EditorExportRequestError).
    static void performExport(const EditorExportRequest &,
                              const QHash<QString, CursorRenderSource> &cursorSources,
                              const ExportCallbacks &);

  signals:
    void changed();
    void finished();

  private:
    struct Job;
    void setStage(ExportStage);
    void refreshStatus();
    void deliverProgress();
    void complete(quint64 jobId, bool succeeded, const QString &error, const QString &outputPath);

    bool m_isExporting = false;
    double m_progress = 0;
    int m_cachedSpanHits = 0;
    int m_totalSpans = 0;
    QString m_lastExportPath, m_errorMessage;
    ExportStatus m_status;
    ExportTimeEstimator m_estimator;
    QElapsedTimer m_started;
    QTimer m_statusTimer;
    quint64 m_jobId = 0;
    std::shared_ptr<Job> m_job;
    std::thread m_worker;
    std::function<void()> m_completionSound;
};
} // namespace dogsc
