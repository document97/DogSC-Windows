#include "TimelineWaveform.h"
#include <QCryptographicHash>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <algorithm>
#include <bit>
#include <cmath>
namespace dogsc {
namespace {
constexpr qint32 envelopeSchemaVersion = 2;
constexpr char envelopeMagic[] = "DGWF";
const QString entrySuffix = QStringLiteral(".waveform");
bool validSamples(const QVector<double> &samples, qsizetype count) {
    return samples.size() == count && std::all_of(samples.begin(), samples.end(), [](double v) {
               return std::isfinite(v) && v >= 0 && v <= 1;
           });
}
QString bits(double value) {
    return QString::number(std::bit_cast<quint64>(value));
}
template <typename T> QString optionalNumber(const std::optional<T> &value) {
    return value ? QString::number(*value) : QStringLiteral("-");
}
// Date.timeIntervalSinceReferenceDate: seconds since 2001-01-01T00:00:00Z.
double referenceInterval(const QDateTime &date) {
    static const QDateTime reference(QDate(2001, 1, 1), QTime(0, 0), QTimeZone::UTC);
    return double(reference.msecsTo(date)) / 1000.0;
}
} // namespace

EditorTimelineWaveformData::EditorTimelineWaveformData(EditorMediaFileVersion v, MediaTimeRange r,
                                                       QVector<double> s)
    : version(std::move(v)), sourceRange(r), samples(std::move(s)),
      displayGain(timelineWaveformDisplayGain(samples)) {}

EditorTimelineWaveformCache::EditorTimelineWaveformCache(QString directory, int entryLimit)
    : m_directory(directory.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
                            "/cn.laogou.dogsc/Waveforms"
                      : std::move(directory)),
      m_entryLimit(std::max(entryLimit, 1)) {}

EditorTimelineWaveformCache &EditorTimelineWaveformCache::shared() {
    static EditorTimelineWaveformCache cache;
    return cache;
}

QString EditorTimelineWaveformCache::cachePath(const EditorMediaInput &input, MediaTimeRange range,
                                               qsizetype sampleCount) const {
    const auto &version = input.version;
    const QString modification =
        version.modificationDate ? bits(referenceInterval(*version.modificationDate)) : "-";
    const QStringList identity{"waveform-v1",
                               version.standardizedPath,
                               optionalNumber(version.fileSystemNumber),
                               optionalNumber(version.fileNumber),
                               optionalNumber(version.fileSize),
                               modification,
                               bits(range.start),
                               bits(range.duration),
                               QString::number(sampleCount)};
    const auto digest = QCryptographicHash::hash(identity.join(QChar(0)).toUtf8(),
                                                 QCryptographicHash::Sha256)
                            .toHex();
    return m_directory + '/' + QString::fromLatin1(digest) + entrySuffix;
}

std::optional<QVector<double>> EditorTimelineWaveformCache::samples(const EditorMediaInput &input,
                                                                    MediaTimeRange range,
                                                                    qsizetype count) {
    std::lock_guard lock(m_mutex);
    const QString path = cachePath(input, range, count);
    QFile file(path);
    QVector<double> samples;
    bool valid = false;
    if (file.open(QIODevice::ReadOnly)) {
        QDataStream in(&file);
        in.setVersion(QDataStream::Qt_6_8);
        char magic[4] = {};
        qint32 schema = 0;
        if (in.readRawData(magic, 4) == 4 && std::equal(magic, magic + 4, envelopeMagic)) {
            in >> schema >> samples;
            valid = in.status() == QDataStream::Ok && in.atEnd() &&
                    schema == envelopeSchemaVersion && validSamples(samples, count);
        }
        file.close();
    }
    if (!valid) {
        QFile::remove(path);
        return std::nullopt;
    }
    // Update modification time for LRU recency without opening write data access
    // (FILE_WRITE_ATTRIBUTES + full sharing avoids Windows ReadWrite share locks).
#ifdef Q_OS_WIN
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    HANDLE h = CreateFileW(nativePath.c_str(), FILE_WRITE_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        SetFileTime(h, nullptr, nullptr, &ft);
        CloseHandle(h);
    }
#endif
    return samples;
}

void EditorTimelineWaveformCache::store(const QVector<double> &samples,
                                        const EditorMediaInput &input, MediaTimeRange range,
                                        qsizetype count) {
    if (!validSamples(samples, count))
        return;
    std::lock_guard lock(m_mutex);
    // A disposable acceleration cache: read-only volumes, storage pressure or
    // cleanup races must never block the editor, so every failure is ignored.
    if (!QDir().mkpath(m_directory))
        return;
    QSaveFile file(cachePath(input, range, count));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return;
    QDataStream out(&file);
    out.setVersion(QDataStream::Qt_6_8);
    out.writeRawData(envelopeMagic, 4);
    out << envelopeSchemaVersion << samples;
    if (out.status() != QDataStream::Ok || !file.commit()) {
        file.cancelWriting();
        return;
    }
    removeOverflowEntries();
}

void EditorTimelineWaveformCache::removeOverflowEntries() {
    const auto entries = QDir(m_directory).entryInfoList({"*" + entrySuffix},
                                                         QDir::Files | QDir::NoDotAndDotDot,
                                                         QDir::Time | QDir::Reversed);
    // Oldest modification first, as the Swift sort ascending by date.
    for (qsizetype index = 0; index < entries.size() - m_entryLimit; ++index)
        QFile::remove(entries[index].absoluteFilePath());
}

qsizetype EditorTimelineWaveformLoader::sampleCount(MediaTimeRange range) {
    // 高密度采样支持超高缩放（120x）下每帧拥有 4~8 个采样点。
    const double raw = range.duration * 240;
    const qsizetype truncated =
        std::isfinite(raw) ? qsizetype(std::clamp(raw, -1e15, 1e15)) : qsizetype(1024);
    return std::min(std::max(truncated, qsizetype(1024)), qsizetype(36000));
}

std::optional<EditorTimelineWaveformData> EditorTimelineWaveformLoader::load(
    const std::optional<EditorMediaInput> &input, std::optional<MediaTimeRange> range,
    const std::optional<EditorTimelineWaveformData> &cached, const Analyze &analyze,
    EditorTimelineWaveformCache &cache, const std::function<bool()> &cancelled) {
    if (!input || !range)
        return std::nullopt;
    if (cached && cached->version == input->version && cached->sourceRange == *range)
        return cached;
    const qsizetype count = sampleCount(*range);
    if (auto samples = cache.samples(*input, *range, count))
        return EditorTimelineWaveformData(input->version, *range, std::move(*samples));
    QVector<double> samples;
    try {
        samples = analyze(input->path, count, cancelled);
    } catch (...) {
        return std::nullopt;
    }
    if (cancelled())
        return std::nullopt;
    cache.store(samples, *input, *range, count);
    return EditorTimelineWaveformData(input->version, *range, std::move(samples));
}

double WaveformEnvelopeChannel::amplitude(double time) const {
    const double gain = timelineWaveformVolumeGain(time, gains);
    if (!(gain > 0))
        return 0;
    const double peak = timelineWaveformPeak(data.samples, data.sourceRange, plan, time);
    if (!std::isfinite(peak) || !(peak > .001))
        return 0;
    return std::min(peak * data.displayGain, 1.0) * gain;
}

bool WaveformEnvelopeChannel::operator==(const WaveformEnvelopeChannel &other) const {
    // Samples are a pure function of the file version and source range.
    return data.version == other.data.version && data.sourceRange == other.data.sourceRange &&
           plan == other.plan && gains == other.gains;
}

WaveformEnvelopeRequest WaveformEnvelopeRequest::merged(
    const std::optional<EditorTimelineWaveformData> &system,
    const std::optional<EditorTimelineWaveformData> &microphone,
    const std::optional<TimelineMediaPlan> &systemPlan,
    const std::optional<TimelineMediaPlan> &microphonePlan,
    const QVector<TimelineWaveformGainRange> &systemGains,
    const QVector<TimelineWaveformGainRange> &microphoneGains, double width, double outputStart,
    double outputDuration) {
    WaveformEnvelopeRequest request;
    if (system && systemPlan)
        request.channels.push_back({*system, *systemPlan, systemGains});
    if (microphone && microphonePlan)
        request.channels.push_back({*microphone, *microphonePlan, microphoneGains});
    const double cells = std::ceil(width / 2);
    const qsizetype count = std::isfinite(cells) ? qsizetype(std::clamp(cells, 2.0, 4096.0)) : 2;
    request.count = count;
    request.start = outputStart;
    request.duration = outputDuration;
    return request;
}

std::optional<QVector<double>>
WaveformEnvelopeRequest::sample(const std::function<bool()> &cancelled) const {
    if (channels.isEmpty())
        return QVector<double>{};
    QVector<double> values(count, 0);
    const double step = duration / double(count);
    for (qsizetype index = 0; index < count; ++index) {
        if (index % 128 == 0 && cancelled())
            return std::nullopt;
        // Peak across each drawing cell, not just its midpoint; both sources
        // contribute with their own timing and mute/volume before merging.
        for (const double fraction : {.2, .5, .8}) {
            const double time = start + (double(index) + fraction) * step;
            for (const auto &channel : channels)
                values[index] = std::max(values[index], channel.amplitude(time));
        }
    }
    return values;
}

std::optional<QVector<double>>
WaveformEnvelopeCache::samples(const WaveformEnvelopeRequest &request,
                               const std::function<bool()> &cancelled) {
    std::lock_guard lock(m_mutex);
    if (m_request == request)
        return m_values;
    auto sampled = request.sample(cancelled);
    if (sampled) {
        m_request = request;
        m_values = sampled;
    }
    return sampled;
}

QPainterPath waveformEnvelopePath(const QVector<double> &samples, double expansion,
                                  const QRectF &rect) {
    QPainterPath path;
    if (samples.size() <= 1)
        return path;
    const double progress = std::clamp(expansion, 0.0, 1.0);
    const auto band =
        timelineClipWaveformBand({rect.x(), rect.y(), rect.width(), rect.height()});
    const double bandMidY = band.y + band.height / 2;
    const double center = bandMidY + (rect.y() + rect.height() * .5 - bandMidY) * progress;
    const double compactAmplitude = band.height * .38;
    const double amplitude =
        compactAmplitude + (rect.height() * .30 - compactAmplitude) * progress;
    const double step = rect.width() / double(samples.size() - 1);
    const double left = rect.x();
    const auto peakHeight = [&](qsizetype index) {
        // Boosted audio stays inside the compact band; the expanded endpoint
        // keeps its envelope and display gain unchanged.
        const double compactPeak = std::min(samples[index], 1.0);
        return (compactPeak + (samples[index] - compactPeak) * progress) * amplitude;
    };
    std::optional<qsizetype> runStart;
    const auto closeRun = [&](qsizetype end) {
        if (!runStart)
            return;
        path.lineTo(left + std::min((double(end) + .5) * step, rect.width()), center);
        for (qsizetype index = end; index >= *runStart; --index)
            path.lineTo(left + double(index) * step, center + peakHeight(index));
        path.closeSubpath();
        runStart.reset();
    };
    for (qsizetype index = 0; index < samples.size(); ++index) {
        if (!(samples[index] > .0001)) {
            if (runStart)
                closeRun(std::max(index - 1, qsizetype(0)));
            continue;
        }
        const double x = double(index) * step;
        if (!runStart) {
            runStart = index;
            path.moveTo(left + std::max(x - step / 2, 0.0), center);
        }
        path.lineTo(left + x, center - peakHeight(index));
    }
    if (runStart)
        closeRun(samples.size() - 1);
    return path;
}
} // namespace dogsc
