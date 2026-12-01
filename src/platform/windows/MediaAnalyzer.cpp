#include "MediaAnalyzer.h"
#include "core/IsoMediaTracks.h"
#include <QFileInfo>
#include <cmath>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::com_ptr;
namespace {
constexpr DWORD firstVideo = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD firstAudio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
constexpr DWORD allStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr DWORD mediaSource = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE);
QString systemMessage(HRESULT result) {
    return QString::fromStdWString(std::wstring(winrt::hresult_error(result).message()));
}
// Callers may already own an STA (the Qt GUI thread); only balance what we start.
struct Runtime {
    bool uninitialize = false;
    bool started = false;
    Runtime() {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        uninitialize = SUCCEEDED(com);
        started = SUCCEEDED(MFStartup(MF_VERSION));
    }
    ~Runtime() {
        if (started)
            MFShutdown();
        if (uninitialize)
            CoUninitialize();
    }
};
com_ptr<IMFSourceReader> openReader(const QString &path, HRESULT *failure = nullptr) {
    com_ptr<IMFSourceReader> reader;
    const auto native = QFileInfo(path).absoluteFilePath().toStdWString();
    const HRESULT result = MFCreateSourceReaderFromURL(native.c_str(), nullptr, reader.put());
    if (failure)
        *failure = result;
    return SUCCEEDED(result) ? reader : nullptr;
}
com_ptr<IMFMediaType> nativeType(IMFSourceReader *reader, DWORD stream) {
    com_ptr<IMFMediaType> type;
    if (FAILED(reader->GetNativeMediaType(stream, 0, type.put())))
        return nullptr;
    return type;
}
double presentationDuration(IMFSourceReader *reader) {
    PROPVARIANT value{};
    if (FAILED(reader->GetPresentationAttribute(mediaSource, MF_PD_DURATION, &value)))
        return 0;
    const double seconds = value.vt == VT_UI8 ? double(value.uhVal.QuadPart) / 1e7 : 0;
    PropVariantClear(&value);
    return std::isfinite(seconds) && seconds > 0 ? seconds : 0;
}
const IsoMediaTrack *firstTrack(const std::optional<QVector<IsoMediaTrack>> &tracks,
                                IsoMediaTrack::Kind kind) {
    if (!tracks)
        return nullptr;
    for (const auto &track : *tracks)
        if (track.kind == kind)
            return &track;
    return nullptr;
}
// Non-ISO containers (WAV) have no edit lists; their streams span the whole
// presentation exactly as AVFoundation reports for such files.
std::optional<MediaTimeRange> streamRange(const IsoMediaTrack *iso, bool isoContainer,
                                          double presentation) {
    if (iso) {
        if (iso->timeRange)
            return iso->timeRange;
        if (iso->isFragmented && presentation > 0)
            return MediaTimeRange::create(0, presentation);
        return std::nullopt;
    }
    if (isoContainer)
        return std::nullopt;
    return MediaTimeRange::create(0, presentation);
}
} // namespace

MediaFileProbe MediaAnalyzer::probe(const QString &path) {
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return {};
    Runtime runtime;
    if (!runtime.started)
        return {};
    const auto reader = openReader(path);
    if (!reader)
        return {};
    const auto iso = readIsoMovieTracks(path);
    MediaFileProbe result;
    result.assetDuration = presentationDuration(reader.get());
    if (const auto video = nativeType(reader.get(), firstVideo)) {
        const auto *isoVideo = firstTrack(iso, IsoMediaTrack::Kind::video);
        MediaTrackProbe track;
        track.timeRange = streamRange(isoVideo, iso.has_value(), result.assetDuration);
        if (isoVideo)
            track.transform = isoVideo->transform;
        if (isoVideo && isoVideo->displayedWidth) {
            track.displaySize = QSizeF(*isoVideo->displayedWidth, *isoVideo->displayedHeight);
        } else {
            UINT32 width = 0, height = 0;
            if (SUCCEEDED(MFGetAttributeSize(video.get(), MF_MT_FRAME_SIZE, &width, &height)) &&
                width > 0 && height > 0) {
                const UINT32 rotation = MFGetAttributeUINT32(video.get(), MF_MT_VIDEO_ROTATION, 0);
                const bool quarter = rotation == 90 || rotation == 270;
                if (!isoVideo && rotation == 90)
                    track.transform = {0, 1, -1, 0};
                else if (!isoVideo && rotation == 180)
                    track.transform = {-1, 0, 0, -1};
                else if (!isoVideo && rotation == 270)
                    track.transform = {0, -1, 1, 0};
                track.displaySize = QSizeF(quarter ? height : width, quarter ? width : height);
            }
        }
        if (isoVideo && isoVideo->nominalFrameRate) {
            track.nominalFrameRate = isoVideo->nominalFrameRate;
        } else {
            UINT32 numerator = 0, denominator = 0;
            if (SUCCEEDED(MFGetAttributeRatio(video.get(), MF_MT_FRAME_RATE, &numerator,
                                              &denominator)) &&
                numerator > 0 && denominator > 0)
                track.nominalFrameRate = double(numerator) / denominator;
        }
        result.video = track;
    }
    if (nativeType(reader.get(), firstAudio)) {
        MediaTrackProbe track;
        track.timeRange = streamRange(firstTrack(iso, IsoMediaTrack::Kind::audio), iso.has_value(),
                                      result.assetDuration);
        result.audio = track;
    }
    return result;
}

MediaAssetInventory MediaAnalyzer::inspect(const QString &path) {
    const auto probed = probe(path);
    MediaAssetInventory inventory;
    // Availability comes from a numeric track range, as in MediaAnalysis.swift.
    if (probed.video && probed.video->timeRange) {
        inventory.videoTimeRange = probed.video->timeRange;
        if (const auto size = probed.video->displaySize) {
            inventory.videoWidth = std::round(size->width());
            inventory.videoHeight = std::round(size->height());
        }
        inventory.videoFrameRate = probed.video->nominalFrameRate;
    }
    if (probed.audio)
        inventory.audioTimeRange = probed.audio->timeRange;
    inventory.duration = probed.assetDuration;
    for (const auto &range : {inventory.videoTimeRange, inventory.audioTimeRange})
        if (range)
            inventory.duration = std::max(inventory.duration, std::max(range->end(), 0.0));
    return inventory;
}
QVector<double> MediaAnalyzer::waveform(const QString &path, qsizetype sampleCount,
                                        const std::function<bool()> &cancelled) {
    const qsizetype count = std::max(sampleCount, qsizetype(1));
    if (path.isEmpty() || !QFileInfo(path).isFile())
        throw MediaAnalysisError(MediaAnalysisErrorKind::missingAudioTrack);
    Runtime runtime;
    if (!runtime.started)
        throw MediaAnalysisError(MediaAnalysisErrorKind::cannotReadAudio);
    HRESULT openFailure = S_OK;
    const auto reader = openReader(path, &openFailure);
    if (!reader)
        throw MediaAnalysisError(MediaAnalysisErrorKind::readerFailed, systemMessage(openFailure));
    if (!nativeType(reader.get(), firstAudio))
        throw MediaAnalysisError(MediaAnalysisErrorKind::missingAudioTrack);
    const auto iso = readIsoMovieTracks(path);
    const auto *isoAudio = firstTrack(iso, IsoMediaTrack::Kind::audio);
    const auto range =
        streamRange(isoAudio, iso.has_value(), presentationDuration(reader.get()));
    // The MPEG-4 source reports media-timeline timestamps; AVAssetReader
    // reports movie-timeline ones. Shift so buckets match the track range.
    const double timelineOffset = isoAudio ? isoAudio->mediaToMovieOffset : 0;
    if (!range)
        throw MediaAnalysisError(MediaAnalysisErrorKind::invalidAudioTimeRange);

    // AVAssetReaderTrackOutput settings: 16-bit signed little-endian interleaved
    // PCM at the track's own sample rate and channel count.
    com_ptr<IMFMediaType> request;
    winrt::check_hresult(MFCreateMediaType(request.put()));
    request->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    request->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    request->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (FAILED(reader->SetStreamSelection(allStreams, FALSE)) ||
        FAILED(reader->SetStreamSelection(firstAudio, TRUE)) ||
        FAILED(reader->SetCurrentMediaType(firstAudio, nullptr, request.get())))
        throw MediaAnalysisError(MediaAnalysisErrorKind::unsupportedAudioFormat);
    com_ptr<IMFMediaType> actual;
    if (FAILED(reader->GetCurrentMediaType(firstAudio, actual.put())))
        throw MediaAnalysisError(MediaAnalysisErrorKind::unsupportedAudioFormat);
    const UINT32 bits = MFGetAttributeUINT32(actual.get(), MF_MT_AUDIO_BITS_PER_SAMPLE, 0);
    const UINT32 rate = MFGetAttributeUINT32(actual.get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
    const UINT32 channels = MFGetAttributeUINT32(actual.get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
    if (bits != 16 || rate == 0 || channels == 0)
        throw MediaAnalysisError(MediaAnalysisErrorKind::unsupportedAudioFormat);

    TimestampedWaveformAccumulator accumulator(*range, count);
    for (;;) {
        if (cancelled())
            throw MediaAnalysisCancelled();
        DWORD stream = 0, flags = 0;
        LONGLONG timestamp = 0;
        com_ptr<IMFSample> sample;
        const HRESULT read =
            reader->ReadSample(firstAudio, 0, &stream, &flags, &timestamp, sample.put());
        if (FAILED(read))
            throw MediaAnalysisError(MediaAnalysisErrorKind::readerFailed, systemMessage(read));
        if (flags & MF_SOURCE_READERF_ERROR)
            throw MediaAnalysisError(MediaAnalysisErrorKind::readerFailed, "解码器报告错误");
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
            throw MediaAnalysisError(MediaAnalysisErrorKind::unsupportedAudioFormat);
        if (sample) {
            com_ptr<IMFMediaBuffer> buffer;
            if (FAILED(sample->ConvertToContiguousBuffer(buffer.put())))
                continue;
            BYTE *bytes = nullptr;
            DWORD length = 0;
            if (FAILED(buffer->Lock(&bytes, nullptr, &length)))
                continue;
            struct Unlock {
                IMFMediaBuffer *b;
                ~Unlock() {
                    b->Unlock();
                }
            } unlock{buffer.get()};
            if (length >= sizeof(qint16))
                accumulator.record(
                    std::span(reinterpret_cast<const qint16 *>(bytes), length / sizeof(qint16)),
                    qsizetype(channels), double(rate), double(timestamp) / 1e7 + timelineOffset,
                    cancelled);
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
    }
    return accumulator.normalizedSamples();
}
} // namespace dogsc
