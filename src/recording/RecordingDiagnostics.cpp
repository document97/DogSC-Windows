#include "recording/RecordingDiagnostics.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QThread>
#include <QStorageInfo>
#include <cmath>
#include <stdexcept>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif
namespace dogsc {
namespace {
double finiteOrZero(double value) {
    return std::isfinite(value) ? value : 0;
}
int severity(RecordingThermalState state) {
    return state == RecordingThermalState::unknown ? -1 : int(state);
}
template <class T> std::optional<T> maximum(std::optional<T> a, std::optional<T> b) {
    if (a && b) return std::max(*a, *b);
    return a ? a : b;
}
template <class T> std::optional<T> minimum(std::optional<T> a, std::optional<T> b) {
    if (a && b) return std::min(*a, *b);
    return a ? a : b;
}
double uptimeSeconds() {
#ifdef Q_OS_WIN
    return double(GetTickCount64()) / 1000.0;
#else
    return 0;
#endif
}
} // namespace

QString recordingThermalStateName(RecordingThermalState state) {
    switch (state) {
    case RecordingThermalState::nominal:
        return QStringLiteral("nominal");
    case RecordingThermalState::fair:
        return QStringLiteral("fair");
    case RecordingThermalState::serious:
        return QStringLiteral("serious");
    case RecordingThermalState::critical:
        return QStringLiteral("critical");
    case RecordingThermalState::unknown:
        return QStringLiteral("unknown");
    }
    return {};
}

RecordingPerformanceSample RecordingPerformanceSample::make(double elapsed, double processCPU,
                                                            double systemCPU, quint64 residentBytes,
                                                            std::optional<quint64> gpuBytes,
                                                            std::optional<qint64> diskBytes,
                                                            RecordingThermalState thermal) {
    return {std::max(finiteOrZero(elapsed), 0.0),
            std::max(finiteOrZero(processCPU), 0.0),
            std::clamp(finiteOrZero(systemCPU), 0.0, 100.0),
            residentBytes,
            gpuBytes,
            diskBytes,
            thermal};
}

QJsonObject RecordingPerformanceSample::encode() const {
    QJsonObject o{{"elapsed", elapsed},
                  {"processCPUPercent", processCPUPercent},
                  {"systemCPUPercent", systemCPUPercent},
                  {"processResidentBytes", double(processResidentBytes)},
                  {"thermalState", recordingThermalStateName(thermalState)}};
    if (processMetalAllocatedBytes)
        o["processMetalAllocatedBytes"] = double(*processMetalAllocatedBytes);
    if (availableDiskBytes) o["availableDiskBytes"] = double(*availableDiskBytes);
    return o;
}

RecordingPerformanceSummary RecordingPerformanceSummary::from(const RecordingPerformanceSample &s) {
    return {1,
            s.processCPUPercent,
            s.systemCPUPercent,
            s.processResidentBytes,
            s.processMetalAllocatedBytes,
            s.availableDiskBytes,
            s.thermalState};
}

RecordingPerformanceSummary
RecordingPerformanceSummary::from(const QVector<RecordingPerformanceSample> &samples) {
    std::optional<RecordingPerformanceSummary> summary;
    for (const auto &sample : samples) summary = summary ? summary->including(sample) : from(sample);
    return summary.value_or(RecordingPerformanceSummary{});
}

RecordingPerformanceSummary
RecordingPerformanceSummary::including(const RecordingPerformanceSample &s) const {
    return {sampleCount + 1,
            std::max(peakProcessCPUPercent, s.processCPUPercent),
            std::max(peakSystemCPUPercent, s.systemCPUPercent),
            std::max(peakProcessResidentBytes, s.processResidentBytes),
            maximum(peakProcessMetalAllocatedBytes, s.processMetalAllocatedBytes),
            minimum(minimumAvailableDiskBytes, s.availableDiskBytes),
            severity(s.thermalState) > severity(worstThermalState) ? s.thermalState
                                                                   : worstThermalState};
}

QJsonObject RecordingPerformanceSummary::encode() const {
    QJsonObject o{{"sampleCount", double(sampleCount)},
                  {"peakProcessCPUPercent", peakProcessCPUPercent},
                  {"peakSystemCPUPercent", peakSystemCPUPercent},
                  {"peakProcessResidentBytes", double(peakProcessResidentBytes)},
                  {"worstThermalState", recordingThermalStateName(worstThermalState)}};
    if (peakProcessMetalAllocatedBytes)
        o["peakProcessMetalAllocatedBytes"] = double(*peakProcessMetalAllocatedBytes);
    if (minimumAvailableDiskBytes) o["minimumAvailableDiskBytes"] = double(*minimumAvailableDiskBytes);
    return o;
}

RecordingPerformanceMonitor::RecordingPerformanceMonitor(QString volumePath)
    : m_volumePath(std::move(volumePath)), m_startedAt(uptimeSeconds()) {}

std::optional<RecordingPerformanceMonitor::Counters> RecordingPerformanceMonitor::counters() {
#ifdef Q_OS_WIN
    auto value = [](FILETIME t) { return (quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    FILETIME creation, exit, kernel, user, idle, systemKernel, systemUser;
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) ||
        !GetSystemTimes(&idle, &systemKernel, &systemUser))
        return std::nullopt;
    PROCESS_MEMORY_COUNTERS memory{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) return std::nullopt;
    // System kernel time includes idle time.
    const quint64 total = value(systemKernel) + value(systemUser);
    return Counters{value(kernel) + value(user), total - value(idle), total,
                    quint64(memory.WorkingSetSize)};
#else
    return std::nullopt;
#endif
}

std::optional<RecordingPerformanceSample> RecordingPerformanceMonitor::sample() {
    const auto current = counters();
    if (!current) return std::nullopt;
    const double uptime = uptimeSeconds();
    QStorageInfo storage(QFileInfo(m_volumePath).absoluteFilePath());
    std::optional<qint64> disk;
    if (storage.isValid()) disk = storage.bytesAvailable();
    QMutexLocker lock(&m_mutex);
    const double wall = m_previousUptime ? std::max(uptime - *m_previousUptime, 0.0) : 0;
    const quint64 processDelta = m_previous ? current->process100ns - m_previous->process100ns : 0;
    const quint64 usedDelta = m_previous ? current->systemUsed100ns - m_previous->systemUsed100ns : 0;
    const quint64 totalDelta =
        m_previous ? current->systemTotal100ns - m_previous->systemTotal100ns : 0;
    m_previous = current;
    m_previousUptime = uptime;
    const auto sample = RecordingPerformanceSample::make(
        uptime - m_startedAt, wall > 0 ? double(processDelta) / 1e7 / wall * 100 : 0,
        totalDelta > 0 ? double(usedDelta) / double(totalDelta) * 100 : 0, current->residentBytes,
        std::nullopt, disk, RecordingThermalState::unknown);
    m_summary = m_summary ? m_summary->including(sample) : RecordingPerformanceSummary::from(sample);
    return sample;
}

std::optional<RecordingPerformanceSummary> RecordingPerformanceMonitor::summary() const {
    QMutexLocker lock(&m_mutex);
    return m_summary;
}

void writeRecoveryManifest(const RecordingRecoverySnapshot &snapshot,
                           const std::optional<RecordingPerformanceSummary> &performance,
                           QDateTime now) {
    QJsonObject o{{"state", snapshot.state},
                  {"updatedAt", now.toUTC().toString(Qt::ISODate)},
                  {"screenFile", snapshot.screenRelativePath},
                  {"targetFrameRate", snapshot.frameRate},
                  {"containerMode", "fragmented-mp4"},
                  {"fragmentIntervalSeconds", 2}};
    const QFileInfo screen(snapshot.session.recordingPath(snapshot.screenRelativePath));
    if (screen.exists()) o["screenFileSize"] = double(screen.size());
    if (const auto &m = snapshot.measurement) {
        const auto &d = m->intervalDiagnostics;
        o["receivedFrames"] = double(m->receivedFrames);
        o["deliveredFrames"] = double(m->deliveredFrames);
        o["estimatedDroppedFrames"] = double(m->estimatedDroppedFrames());
        o["actualFramesPerSecond"] = m->actualFramesPerSecond();
        o["maxFrameInterval"] = m->maxFrameInterval;
        o["frameIntervalP50"] = d.p50;
        o["frameIntervalP95"] = d.p95;
        o["frameIntervalP99"] = d.p99;
        o["frameIntervalsOver25Milliseconds"] = double(d.over25Milliseconds);
        o["frameIntervalsOver33Milliseconds"] = double(d.over33Milliseconds);
        o["frameIntervalsOver50Milliseconds"] = double(d.over50Milliseconds);
        o["maximumConsecutiveFrameIntervalsOver33Milliseconds"] =
            double(d.maximumConsecutiveOver33Milliseconds);
    }
    if (snapshot.cameraDiagnostics) o["cameraDiagnostics"] = *snapshot.cameraDiagnostics;
    if (snapshot.systemAudioDiagnostics)
        o["systemAudioDiagnostics"] = *snapshot.systemAudioDiagnostics;
    if (snapshot.microphoneDiagnostics) o["microphoneDiagnostics"] = *snapshot.microphoneDiagnostics;
    if (performance) {
        o["performanceDiagnosticsFile"] = "recovery/recording-performance.jsonl";
        o["performanceSummary"] = performance->encode();
    }
    const QString path = snapshot.session.recoveryManifestPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QByteArray payload = QJsonDocument(o).toJson(QJsonDocument::Indented);
    QString lastErr;
    for (int attempt = 0; attempt < 5; ++attempt) {
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (file.open(QIODevice::WriteOnly) && file.write(payload) == payload.size() &&
            file.commit()) {
            return;
        }
        lastErr = file.errorString();
        file.cancelWriting();
        QThread::msleep(25u * static_cast<unsigned long>(attempt + 1));
    }
    throw std::runtime_error(
        QStringLiteral("无法写入恢复清单：%1").arg(lastErr).toStdString());
}

void appendRecordingPerformanceSample(const RecordingPerformanceSample &sample,
                                      const RecordingSession &session) {
    const QString path = session.recordingDiagnosticsPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QByteArray line = QJsonDocument(sample.encode()).toJson(QJsonDocument::Compact) + '\n';
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append) || file.write(line) != line.size() ||
        !file.flush() || file.error() != QFileDevice::NoError)
        throw std::runtime_error(
            QStringLiteral("无法写入录制性能诊断：%1").arg(file.errorString()).toStdString());
}

void RecordingRecoveryJournal::persist(const RecordingRecoverySnapshot &snapshot) {
    QMutexLocker lock(&m_mutex);
    if (snapshot.appendsPerformanceSample && snapshot.performanceMonitor)
        if (const auto sample = snapshot.performanceMonitor->sample())
            appendRecordingPerformanceSample(*sample, snapshot.session);
    writeRecoveryManifest(snapshot, snapshot.performanceMonitor
                                        ? snapshot.performanceMonitor->summary()
                                        : std::nullopt);
}
} // namespace dogsc
