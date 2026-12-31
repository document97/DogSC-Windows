// DogSCApp/ProjectStore.swift RecoveryManifest and RecorderCore diagnostics schemas.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "ProjectStore.h"
#include "core/JsonContract.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
namespace dogsc {
namespace {
void integers(const QJsonObject &o, const QStringList &required, const QStringList &optional = {}) {
    for (const auto &key : required)
        (void)json::requiredInteger(o, key);
    for (const auto &key : optional)
        if (json::present(o, key))
            (void)json::requiredInteger(o, key);
}
void numbers(const QJsonObject &o, const QStringList &required, const QStringList &optional = {}) {
    for (const auto &key : required)
        (void)json::requiredNumber(o, key);
    for (const auto &key : optional)
        if (json::present(o, key))
            (void)json::requiredNumber(o, key);
}
void unsignedInteger(const QJsonObject &o, const QString &key, bool optional, double upper) {
    if (optional && !json::present(o, key))
        return;
    const auto number = json::requiredNumber(o, key);
    if (number < 0 || number >= upper || std::trunc(number) != number)
        json::fail(key);
}
std::optional<QJsonObject> cameraDiagnostics(const QJsonObject &manifest) {
    if (!json::present(manifest, "cameraDiagnostics"))
        return {};
    auto o = json::requiredObject(manifest, "cameraDiagnostics");
    integers(o,
             {"receivedFrames", "appendedFrames", "systemLateDrops", "systemOutOfBufferDrops",
              "systemDiscontinuityDrops", "systemUnknownDrops", "encoderBackpressureDrops",
              "nonMonotonicTimestampDrops", "normalizedFrames", "formatChanges"},
             {"invalidSampleDrops", "initialWidth", "initialHeight", "finalWidth", "finalHeight",
              "initialPlaneCount", "finalPlaneCount", "sessionInterruptionCount",
              "sessionRuntimeErrorCount"});
    for (const auto &key : {"initialPixelFormat", "finalPixelFormat"})
        unsignedInteger(o, key, true, 4294967296.0);
    for (const auto &key : {"initialBytesPerRow", "finalBytesPerRow"})
        if (json::present(o, key))
            for (const auto &entry : json::array(o, key))
                (void)json::requiredInteger(QJsonObject{{"value", entry}}, "value");
    numbers(o, {"elapsed", "maximumFrameInterval"});
    // The author's compatibility decoder defaults only these evolved counters.
    for (const auto &key :
         {"invalidSampleDrops", "sessionInterruptionCount", "sessionRuntimeErrorCount"})
        if (!json::present(o, key))
            o[key] = 0;
    return o;
}
std::optional<QJsonObject> audioDiagnostics(const QJsonObject &manifest, const QString &key) {
    if (!json::present(manifest, key))
        return {};
    const auto o = json::requiredObject(manifest, key);
    // Audio's synthesized Codable does not inherit the initializer's defaults.
    integers(o, {"receivedSampleBuffers", "appendedSampleBuffers", "ingressDrops",
                 "writerBackpressureDrops", "invalidTimestampDrops", "nonMonotonicTimestampDrops",
                 "formatChangeDrops", "otherDrops"});
    numbers(o, {"elapsed", "maximumSampleInterval"});
    return o;
}
std::optional<QJsonObject> performanceSummary(const QJsonObject &manifest) {
    if (!json::present(manifest, "performanceSummary"))
        return {};
    const auto o = json::requiredObject(manifest, "performanceSummary");
    integers(o, {"sampleCount"}, {"minimumAvailableDiskBytes"});
    numbers(o, {"peakProcessCPUPercent", "peakSystemCPUPercent"});
    unsignedInteger(o, "peakProcessResidentBytes", false, 18446744073709551616.0);
    unsignedInteger(o, "peakProcessMetalAllocatedBytes", true, 18446744073709551616.0);
    (void)json::choice(json::requiredString(o, "worstThermalState"),
                       {"nominal", "fair", "serious", "critical", "unknown"}, "worstThermalState");
    return o;
}
} // namespace
bool ProjectStore::isWorkingProject(const QString &packagePath, const QString &workingFolder) {
    if (workingFolder.isEmpty())
        return false;
    auto child = QDir::cleanPath(QFileInfo(packagePath).absoluteFilePath());
    auto root = QDir::cleanPath(QFileInfo(workingFolder).absoluteFilePath());
#ifdef Q_OS_WIN
    child = child.toCaseFolded();
    root = root.toCaseFolded();
#endif
    const QString prefix = root.endsWith(QLatin1Char('/')) ? root : (root + QLatin1Char('/'));
    return child.startsWith(prefix);
}
std::optional<RecoveryManifestInfo> ProjectStore::recoveryManifest(const QString &packagePath) {
    try {
        const RecordingSession session(packagePath);
        QFile file(session.recoveryManifestPath());
        if (!file.open(QIODevice::ReadOnly))
            return {};
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(file.readAll(), &error);
        if (file.error() != QFileDevice::NoError || error.error != QJsonParseError::NoError ||
            !document.isObject())
            return {};
        const auto o = document.object();
        RecoveryManifestInfo result;
        result.state = json::requiredString(o, "state");
        result.updatedAt = json::requiredString(o, "updatedAt");
        result.screenFile = json::requiredString(o, "screenFile");
        integers(o, {"targetFrameRate", "fragmentIntervalSeconds"},
                 {"screenFileSize", "receivedFrames", "deliveredFrames", "estimatedDroppedFrames",
                  "frameIntervalsOver25Milliseconds", "frameIntervalsOver33Milliseconds",
                  "frameIntervalsOver50Milliseconds",
                  "maximumConsecutiveFrameIntervalsOver33Milliseconds"});
        (void)json::requiredString(o, "containerMode");
        numbers(o, {},
                {"actualFramesPerSecond", "maxFrameInterval", "frameIntervalP50",
                 "frameIntervalP95", "frameIntervalP99"});
        result.cameraDiagnostics = cameraDiagnostics(o);
        result.systemAudioDiagnostics = audioDiagnostics(o, "systemAudioDiagnostics");
        result.microphoneDiagnostics = audioDiagnostics(o, "microphoneDiagnostics");
        result.performanceSummary = performanceSummary(o);
        if (json::present(o, "performanceDiagnosticsFile"))
            result.performanceDiagnosticsFile =
                json::requiredString(o, "performanceDiagnosticsFile");
        const auto screen = resolve(result.screenFile, session);
        if (result.state.isEmpty() || screen.isEmpty())
            return {};
        // File bytes on disk are authoritative; stale cached size is ignored.
        result.fileSize = QFileInfo(screen).size();
        return result;
    } catch (const std::invalid_argument &) {
        return {};
    }
}
bool ProjectStore::isRecoverableProject(const QString &packagePath) {
    const auto manifest = recoveryManifest(packagePath);
    return manifest && QStringList{"recording", "paused", "failed"}.contains(manifest->state) &&
           manifest->fileSize > 1024;
}
} // namespace dogsc
