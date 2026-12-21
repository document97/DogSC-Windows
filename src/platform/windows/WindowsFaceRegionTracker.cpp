#include "WindowsFaceRegionTracker.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <windows.h>
#include <MemoryBuffer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.FaceAnalysis.h>
#include <winrt/base.h>

namespace dogsc {
namespace {
constexpr double kMinDetectionIntervalSeconds = 0.085; // ~11.8 Hz
constexpr int kMaxAnalysisLongEdge = 320;
} // namespace

struct WindowsFaceRegionTracker::State {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread worker;
    bool workerStarted = false;
    bool stopping = false;
    bool busy = false;
    bool hasPending = false;
    QImage pendingFrame;
    bool hasLastSubmit = false;
    double lastSubmitTime = 0.0;

    bool hasNewDetection = false;
    QVector<CameraBeautyFaceRegion> latestDetected;
    CameraBeautyRegionContinuity continuity;
    std::atomic<bool> supported{true};

    void ensureWorkerLocked() {
        if (workerStarted || stopping)
            return;
        workerStarted = true;
        worker = std::thread([this] { runWorker(); });
    }

    void runWorker() {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already initialized on this thread.
        }

        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Media::FaceAnalysis;

        FaceDetector detector{nullptr};
        try {
            if (!FaceDetector::IsSupported()) {
                supported.store(false, std::memory_order_relaxed);
                return;
            }
            detector = FaceDetector::CreateAsync().get();
            if (!detector) {
                supported.store(false, std::memory_order_relaxed);
                return;
            }
            detector.MinDetectableFaceSize(BitmapSize{24u, 24u});
        } catch (...) {
            supported.store(false, std::memory_order_relaxed);
            return;
        }

        for (;;) {
            QImage frame;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [this] { return stopping || hasPending; });
                if (stopping)
                    break;
                frame = std::move(pendingFrame);
                pendingFrame = QImage();
                hasPending = false;
                busy = true;
            }

            QVector<CameraBeautyFaceRegion> detected;
            try {
                if (!frame.isNull() && frame.width() >= 16 && frame.height() >= 16) {
                    const int w = frame.width();
                    const int h = frame.height();
                    const int longEdge = std::max(w, h);
                    QImage scaled = frame;
                    if (longEdge > kMaxAnalysisLongEdge) {
                        const double ratio = double(kMaxAnalysisLongEdge) / double(longEdge);
                        const int sw = std::max(16, int(std::lround(w * ratio)));
                        const int sh = std::max(16, int(std::lround(h * ratio)));
                        scaled =
                            frame.scaled(sw, sh, Qt::IgnoreAspectRatio, Qt::FastTransformation);
                    }
                    const QImage gray = scaled.format() == QImage::Format_Grayscale8
                                            ? scaled
                                            : scaled.convertToFormat(QImage::Format_Grayscale8);
                    const int sw = gray.width();
                    const int sh = gray.height();

                    SoftwareBitmap bitmap(BitmapPixelFormat::Gray8, sw, sh);
                    {
                        auto buffer = bitmap.LockBuffer(BitmapBufferAccessMode::Write);
                        auto reference = buffer.CreateReference();
                        auto byteAccess =
                            reference.as<::Windows::Foundation::IMemoryBufferByteAccess>();
                        uint8_t *dstData = nullptr;
                        uint32_t capacity = 0;
                        winrt::check_hresult(byteAccess->GetBuffer(&dstData, &capacity));
                        const auto desc = buffer.GetPlaneDescription(0);
                        const int copyW = std::min(sw, int(desc.Width));
                        const int copyH = std::min(sh, int(desc.Height));
                        const int stride = int(desc.Stride);
                        const int startIndex = int(desc.StartIndex);
                        if (dstData && copyW > 0 && copyH > 0 && stride >= copyW &&
                            startIndex >= 0 &&
                            startIndex + (copyH - 1) * stride + copyW <= int(capacity)) {
                            for (int y = 0; y < copyH; ++y) {
                                std::memcpy(dstData + startIndex + y * stride,
                                            gray.constScanLine(y), size_t(copyW));
                            }
                        }
                    }

                    const auto faces = detector.DetectFacesAsync(bitmap).get();
                    bitmap.Close();

                    const float invW = 1.0f / float(sw);
                    const float invH = 1.0f / float(sh);
                    for (const auto &face : faces) {
                        const auto box = face.FaceBox();
                        if (box.Width < 4 || box.Height < 4)
                            continue;
                        const auto region = CameraBeautyFaceRegion::fromNormalizedBox(
                            float(box.X) * invW, float(box.Y) * invH, float(box.Width) * invW,
                            float(box.Height) * invH);
                        if (region.isValid()) {
                            detected.push_back(region);
                            if (detected.size() >= kMaxCameraBeautyFaceRegions)
                                break;
                        }
                    }
                }
            } catch (...) {
                // Transient WinRT detection failure: silently keep previous tracks.
            }

            {
                std::lock_guard lock(mutex);
                latestDetected = std::move(detected);
                hasNewDetection = true;
                busy = false;
            }
        }

        // Release WinRT objects explicitly before worker thread exit; do not call
        // winrt::uninit_apartment() so Qt's WinRT caches stay intact.
        detector = nullptr;
    }
};

WindowsFaceRegionTracker::WindowsFaceRegionTracker() : m_state(std::make_unique<State>()) {}

WindowsFaceRegionTracker::~WindowsFaceRegionTracker() {
    if (!m_state)
        return;
    {
        std::lock_guard lock(m_state->mutex);
        m_state->stopping = true;
        m_state->hasPending = false;
        m_state->pendingFrame = QImage();
    }
    m_state->cv.notify_all();
    if (m_state->worker.joinable())
        m_state->worker.join();
}

void WindowsFaceRegionTracker::submitFrame(const QImage &frame, double timeSeconds) {
    if (!m_state || frame.isNull() || frame.width() < 16 || frame.height() < 16)
        return;
    if (!m_state->supported.load(std::memory_order_relaxed))
        return;
    std::lock_guard lock(m_state->mutex);
    if (m_state->stopping || m_state->busy || m_state->hasPending)
        return;
    if (m_state->hasLastSubmit &&
        std::abs(timeSeconds - m_state->lastSubmitTime) < kMinDetectionIntervalSeconds)
        return;
    m_state->ensureWorkerLocked();
    m_state->pendingFrame = frame;
    m_state->hasPending = true;
    m_state->hasLastSubmit = true;
    m_state->lastSubmitTime = timeSeconds;
    m_state->cv.notify_one();
}

QVector<CameraBeautyFaceRegion> WindowsFaceRegionTracker::regionsAt(double timeSeconds) {
    if (!m_state || !m_state->supported.load(std::memory_order_relaxed))
        return {};
    std::optional<QVector<CameraBeautyFaceRegion>> fresh;
    {
        std::lock_guard lock(m_state->mutex);
        if (m_state->hasNewDetection) {
            fresh = std::move(m_state->latestDetected);
            m_state->latestDetected.clear();
            m_state->hasNewDetection = false;
        }
        return m_state->continuity.update(timeSeconds, fresh);
    }
}

void WindowsFaceRegionTracker::reset() {
    if (!m_state)
        return;
    std::lock_guard lock(m_state->mutex);
    m_state->hasPending = false;
    m_state->pendingFrame = QImage();
    m_state->hasLastSubmit = false;
    m_state->hasNewDetection = false;
    m_state->latestDetected.clear();
    m_state->continuity.reset();
}

bool WindowsFaceRegionTracker::isSupported() const {
    return m_state && m_state->supported.load(std::memory_order_relaxed);
}

} // namespace dogsc
