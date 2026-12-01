#pragma once
#include "core/CaptureConfiguration.h"
#include "storage/ProjectStore.h"
#include <QJsonObject>
#include <QMutex>
#include <optional>
namespace dogsc {
enum class RecordingThermalState { nominal, fair, serious, critical, unknown };
QString recordingThermalStateName(RecordingThermalState);
struct RecordingPerformanceSample {
    bool operator==(const RecordingPerformanceSample &) const = default;
    double elapsed = 0, processCPUPercent = 0, systemCPUPercent = 0;
    quint64 processResidentBytes = 0;
    // Windows reports dedicated GPU memory of the adapter in place of Metal's allocation.
    std::optional<quint64> processMetalAllocatedBytes;
    std::optional<qint64> availableDiskBytes;
    RecordingThermalState thermalState = RecordingThermalState::unknown;
    // Clamps non-finite and out-of-range values like the Swift initializer.
    static RecordingPerformanceSample make(double elapsed, double processCPU, double systemCPU,
                                           quint64 residentBytes,
                                           std::optional<quint64> gpuBytes = {},
                                           std::optional<qint64> diskBytes = {},
                                           RecordingThermalState = RecordingThermalState::unknown);
    QJsonObject encode() const;
};
struct RecordingPerformanceSummary {
    bool operator==(const RecordingPerformanceSummary &) const = default;
    qint64 sampleCount = 0;
    double peakProcessCPUPercent = 0, peakSystemCPUPercent = 0;
    quint64 peakProcessResidentBytes = 0;
    std::optional<quint64> peakProcessMetalAllocatedBytes;
    std::optional<qint64> minimumAvailableDiskBytes;
    RecordingThermalState worstThermalState = RecordingThermalState::unknown;
    static RecordingPerformanceSummary from(const RecordingPerformanceSample &);
    static RecordingPerformanceSummary from(const QVector<RecordingPerformanceSample> &);
    RecordingPerformanceSummary including(const RecordingPerformanceSample &) const;
    QJsonObject encode() const;
};
// Samples process/system CPU, working set, adapter memory and free disk space.
class RecordingPerformanceMonitor {
  public:
    explicit RecordingPerformanceMonitor(QString volumePath);
    std::optional<RecordingPerformanceSample> sample();
    std::optional<RecordingPerformanceSummary> summary() const;

  private:
    struct Counters {
        quint64 process100ns = 0, systemUsed100ns = 0, systemTotal100ns = 0, residentBytes = 0;
    };
    static std::optional<Counters> counters();
    QString m_volumePath;
    double m_startedAt;
    mutable QMutex m_mutex;
    std::optional<Counters> m_previous;
    std::optional<double> m_previousUptime;
    std::optional<RecordingPerformanceSummary> m_summary;
};
struct RecordingRecoverySnapshot {
    QString state;
    RecordingSession session;
    int frameRate = 60;
    std::optional<FrameRateMeasurement> measurement;
    // Typed camera/audio diagnostics are encoded by their recorders.
    std::optional<QJsonObject> cameraDiagnostics, systemAudioDiagnostics, microphoneDiagnostics;
    RecordingPerformanceMonitor *performanceMonitor = nullptr;
    bool appendsPerformanceSample = false;
    QString screenRelativePath = QStringLiteral("media/screen-0001.mp4");
};
// Throws std::runtime_error when a write fails.
void writeRecoveryManifest(const RecordingRecoverySnapshot &,
                           const std::optional<RecordingPerformanceSummary> &,
                           QDateTime now = QDateTime::currentDateTimeUtc());
void appendRecordingPerformanceSample(const RecordingPerformanceSample &, const RecordingSession &);
// Serialized persistence of one recovery snapshot (Swift actor RecordingRecoveryJournal).
class RecordingRecoveryJournal {
  public:
    void persist(const RecordingRecoverySnapshot &);

  private:
    QMutex m_mutex;
};
} // namespace dogsc
