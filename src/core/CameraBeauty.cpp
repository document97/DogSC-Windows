#include "CameraBeauty.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace dogsc {
namespace {

inline float smoothstep(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float skinWeightFloat(float rf, float gf, float bf) {
    const float cb = 0.5f - 0.168736f * rf - 0.331264f * gf + 0.5f * bf;
    const float cr = 0.5f + 0.5f * rf - 0.418688f * gf - 0.081312f * bf;
    const float luma = 0.299f * rf + 0.587f * gf + 0.114f * bf;
    const float cbMask = smoothstep(0.22f, 0.30f, cb) * (1.0f - smoothstep(0.54f, 0.62f, cb));
    const float crMask = smoothstep(0.47f, 0.525f, cr) * (1.0f - smoothstep(0.78f, 0.87f, cr));
    const float darkProtect = smoothstep(0.055f, 0.19f, luma);
    return std::clamp(cbMask * crMask * darkProtect, 0.0f, 1.0f);
}

inline float regionDistance(const CameraBeautyFaceRegion &a, const CameraBeautyFaceRegion &b) {
    const float size = std::max({a.radiusX, a.radiusY, b.radiusX, b.radiusY, 0.001f}) * 2.0f;
    const float pos = std::hypot(a.centerX - b.centerX, a.centerY - b.centerY) / size;
    const float scale =
        std::abs(std::log(std::max(b.radiusX, 0.001f) / std::max(a.radiusX, 0.001f))) * 0.3f;
    return pos + scale;
}

inline float approach(float from, float to, float alpha, float tolerance) {
    return std::abs(to - from) <= tolerance ? from : from + (to - from) * alpha;
}

CameraBeautyFaceRegion stabilizeRegion(const CameraBeautyFaceRegion &oldRegion,
                                       const CameraBeautyFaceRegion &targetRegion, double dt) {
    const float size = std::max({oldRegion.radiusX, oldRegion.radiusY, 0.001f}) * 2.0f;
    const float movement =
        std::hypot(oldRegion.centerX - targetRegion.centerX, oldRegion.centerY - targetRegion.centerY);
    const float posTau = float(0.022 / (1.0 + double(movement / size) * 45.0));
    const float posAlpha = 1.0f - std::exp(float(-dt) / std::max(posTau, 0.001f));
    const float sizeAlpha = 1.0f - std::exp(float(-dt) / 0.055f);

    CameraBeautyFaceRegion result = oldRegion;
    result.centerX = approach(oldRegion.centerX, targetRegion.centerX, posAlpha, size * 0.004f);
    result.centerY = approach(oldRegion.centerY, targetRegion.centerY, posAlpha, size * 0.004f);
    result.radiusX =
        approach(oldRegion.radiusX, targetRegion.radiusX, sizeAlpha, oldRegion.radiusX * 0.008f);
    result.radiusY =
        approach(oldRegion.radiusY, targetRegion.radiusY, sizeAlpha, oldRegion.radiusY * 0.008f);
    return result;
}

QImage gaussianBlurLowFreq(const QImage &src, float sigmaPixels) {
    const int w = src.width();
    const int h = src.height();
    const int scale = std::max(1, std::max(w, h) / 480);
    const QImage work =
        scale > 1 ? src.scaled(std::max(2, w / scale), std::max(2, h / scale),
                               Qt::IgnoreAspectRatio, Qt::FastTransformation)
                  : src;
    const int sw = work.width();
    const int sh = work.height();
    const float scaledSigma = std::max(0.8f, sigmaPixels / float(scale));
    const int radius = std::clamp(int(std::ceil(scaledSigma * 2.5f)), 1, 14);
    std::vector<float> weights(size_t(radius) * 2 + 1);
    float wSum = 0.0f;
    const float invTwoSigma2 = 1.0f / (2.0f * scaledSigma * scaledSigma);
    for (int i = -radius; i <= radius; ++i) {
        const float wt = std::exp(-float(i * i) * invTwoSigma2);
        weights[size_t(i + radius)] = wt;
        wSum += wt;
    }
    const float invWSum = wSum > 0.0f ? (1.0f / wSum) : 1.0f;
    for (float &wt : weights)
        wt *= invWSum;

    std::vector<float> tmpR(size_t(sw) * sh);
    std::vector<float> tmpG(size_t(sw) * sh);
    std::vector<float> tmpB(size_t(sw) * sh);

    // Horizontal pass (clamped edges).
    for (int y = 0; y < sh; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(work.constScanLine(y));
        const size_t rowBase = size_t(y) * sw;
        for (int x = 0; x < sw; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sx = std::clamp(x + k, 0, sw - 1);
                const QRgb c = line[sx];
                const float wt = weights[size_t(k + radius)];
                sr += float(qRed(c)) * wt;
                sg += float(qGreen(c)) * wt;
                sb += float(qBlue(c)) * wt;
            }
            tmpR[rowBase + x] = sr;
            tmpG[rowBase + x] = sg;
            tmpB[rowBase + x] = sb;
        }
    }

    // Vertical pass (clamped edges).
    QImage blurred(sw, sh, QImage::Format_ARGB32);
    for (int y = 0; y < sh; ++y) {
        QRgb *outLine = reinterpret_cast<QRgb *>(blurred.scanLine(y));
        for (int x = 0; x < sw; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sy = std::clamp(y + k, 0, sh - 1);
                const size_t idx = size_t(sy) * sw + x;
                const float wt = weights[size_t(k + radius)];
                sr += tmpR[idx] * wt;
                sg += tmpG[idx] * wt;
                sb += tmpB[idx] * wt;
            }
            outLine[x] = qRgba(std::clamp(int(std::lround(sr)), 0, 255),
                               std::clamp(int(std::lround(sg)), 0, 255),
                               std::clamp(int(std::lround(sb)), 0, 255), 255);
        }
    }
    return scale > 1 ? blurred.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     : blurred;
}

} // namespace

CameraBeautyFaceRegion CameraBeautyFaceRegion::fromNormalizedBox(float x, float y, float width,
                                                                 float height, float opacity) {
    CameraBeautyFaceRegion region;
    const float w = std::clamp(width, 0.0f, 1.0f);
    const float h = std::clamp(height, 0.0f, 1.0f);
    region.centerX = std::clamp(x + w * 0.5f, 0.0f, 1.0f);
    region.centerY = std::clamp(y + h * 0.48f, 0.0f, 1.0f);
    region.radiusX = w * 0.58f;
    region.radiusY = h * 0.66f;
    region.opacity = std::clamp(opacity, 0.0f, 1.0f);
    return region;
}

QVector<CameraBeautyFaceRegion> CameraBeautyRegionContinuity::update(
    double timeSeconds, const std::optional<QVector<CameraBeautyFaceRegion>> &detected) {
    const bool firstFrame = !m_lastTime.has_value();
    if (m_lastTime && timeSeconds < *m_lastTime - 0.5) {
        // Timeline scrubbed backwards: keep tracks but clamp dt cleanly.
        m_lastTime = timeSeconds - 1.0 / 30.0;
    }
    const double dt =
        std::clamp(m_lastTime ? (timeSeconds - *m_lastTime) : (1.0 / 30.0), 0.0, 0.25);
    m_lastTime = timeSeconds;

    if (detected) {
        std::vector<bool> matched(size_t(m_tracks.size()), false);
        for (const auto &incoming : *detected) {
            if (!incoming.isValid())
                continue;
            m_hasSeenFace = true;
            int bestIndex = -1;
            float bestDist = 0.9f;
            for (int i = 0; i < m_tracks.size(); ++i) {
                if (matched[size_t(i)])
                    continue;
                const float dist = regionDistance(m_tracks[i].target, incoming);
                if (dist < bestDist) {
                    bestDist = dist;
                    bestIndex = i;
                }
            }
            if (bestIndex >= 0) {
                matched[size_t(bestIndex)] = true;
                m_tracks[bestIndex].target = incoming;
                m_tracks[bestIndex].target.opacity = 1.0f;
                m_tracks[bestIndex].lastDetection = timeSeconds;
            } else if (m_tracks.size() < kMaxCameraBeautyFaceRegions) {
                Track track;
                track.region = incoming;
                track.target = incoming;
                track.target.opacity = 1.0f;
                // Show immediately on first frame; fade in smoothly on later reacquisition.
                track.region.opacity = firstFrame ? 1.0f : 0.0f;
                track.lastDetection = timeSeconds;
                m_tracks.push_back(track);
                matched.push_back(true);
            }
        }
    }

    constexpr double graceSeconds = 0.45;
    constexpr double fadeSeconds = 0.35;
    constexpr double rampSeconds = 0.12;
    const float maxStep = float(dt / rampSeconds);

    for (auto &track : m_tracks) {
        track.region = stabilizeRegion(track.region, track.target, dt);
        const double age = std::max(0.0, timeSeconds - track.lastDetection);
        const float targetOpacity =
            float(std::clamp(1.0 - (age - graceSeconds) / fadeSeconds, 0.0, 1.0));
        const float delta = std::clamp(targetOpacity - track.region.opacity, -maxStep, maxStep);
        track.region.opacity = std::clamp(track.region.opacity + delta, 0.0f, 1.0f);
    }

    m_tracks.erase(std::remove_if(m_tracks.begin(), m_tracks.end(),
                                  [timeSeconds](const Track &t) {
                                      return (timeSeconds - t.lastDetection) >
                                                 (graceSeconds + fadeSeconds) &&
                                             t.region.opacity <= 0.001f;
                                  }),
                   m_tracks.end());

    return activeRegions();
}

QVector<CameraBeautyFaceRegion> CameraBeautyRegionContinuity::activeRegions() const {
    QVector<CameraBeautyFaceRegion> result;
    result.reserve(std::min(int(m_tracks.size()), kMaxCameraBeautyFaceRegions));
    for (const auto &track : m_tracks) {
        if (track.region.isValid()) {
            result.push_back(track.region);
            if (result.size() >= kMaxCameraBeautyFaceRegions)
                break;
        }
    }
    return result;
}

void CameraBeautyRegionContinuity::reset() {
    m_tracks.clear();
    m_lastTime.reset();
    m_hasSeenFace = false;
}

float cameraBeautySkinWeight(int r, int g, int b) {
    return skinWeightFloat(float(std::clamp(r, 0, 255)) * (1.0f / 255.0f),
                           float(std::clamp(g, 0, 255)) * (1.0f / 255.0f),
                           float(std::clamp(b, 0, 255)) * (1.0f / 255.0f));
}

float cameraBeautyFaceMaskWeight(float u, float v, const QVector<CameraBeautyFaceRegion> &regions) {
    float weight = 0.0f;
    const int count = std::min(int(regions.size()), kMaxCameraBeautyFaceRegions);
    for (int i = 0; i < count; ++i) {
        const auto &fr = regions[i];
        if (!fr.isValid())
            continue;
        const float rx = std::max(fr.radiusX, 1e-4f);
        const float ry = std::max(fr.radiusY, 1e-4f);
        const float dx = (u - fr.centerX) / rx;
        const float dy = (v - fr.centerY) / ry;
        const float wFace = 1.0f - smoothstep(0.68f, 1.18f, std::sqrt(dx * dx + dy * dy));

        const float neckCy = fr.centerY + fr.radiusY * 1.12f;
        const float neckRx = std::max(fr.radiusX * 0.64f, 1e-4f);
        const float neckRy = std::max(fr.radiusY * 0.68f, 1e-4f);
        const float ndx = (u - fr.centerX) / neckRx;
        const float ndy = (v - neckCy) / neckRy;
        const float wNeck =
            (1.0f - smoothstep(0.60f, 1.12f, std::sqrt(ndx * ndx + ndy * ndy))) * 0.88f;

        const float op = std::clamp(fr.opacity, 0.0f, 1.0f);
        weight = std::max(weight, std::max(wFace, wNeck) * op);
    }
    return std::clamp(weight, 0.0f, 1.0f);
}

float cameraBeautyToneCurve(float x, float whitening) {
    const float t = std::clamp(x, 0.0f, 1.0f);
    const float w = std::clamp(whitening, 0.0f, 1.0f);
    const float shadowGuard = smoothstep(0.05f, 0.28f, t);
    const float lift = w * 0.175f * shadowGuard;
    return std::clamp(t + lift * (1.0f - t), 0.0f, 1.0f);
}

QImage applyCameraBeauty(const QImage &source, const CameraBeautySettings &rawSettings,
                         const QVector<CameraBeautyFaceRegion> &faceRegions) {
    const auto settings = rawSettings.clamped();
    if (!settings.isEnabled() || source.isNull() || source.width() < 2 || source.height() < 2)
        return source;

    const bool hasFaceMask = !faceRegions.isEmpty();
    QImage img = source.format() == QImage::Format_ARGB32
                     ? source.copy()
                     : source.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    const float smoothing = float(settings.smoothing);
    const float whitening = float(settings.whitening);

    const bool doSmooth = smoothing > 0.001f;
    QImage blurImg;
    if (doSmooth) {
        const float minEdge = float(std::min(w, h));
        const float blurRadius =
            std::max(1.8f, minEdge * 0.0085f * (0.45f + 0.55f * smoothing));
        blurImg = gaussianBlurLowFreq(img, blurRadius);
    }

    const float invW = 1.0f / float(w);
    const float invH = 1.0f / float(h);
    constexpr float inv255 = 1.0f / 255.0f;

    for (int y = 0; y < h; ++y) {
        const float v = (float(y) + 0.5f) * invH;
        QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(y));
        const QRgb *bl =
            doSmooth ? reinterpret_cast<const QRgb *>(blurImg.constScanLine(y)) : nullptr;
        for (int x = 0; x < w; ++x) {
            float regionMask = 1.0f;
            if (hasFaceMask) {
                const float u = (float(x) + 0.5f) * invW;
                regionMask = cameraBeautyFaceMaskWeight(u, v, faceRegions);
                if (regionMask <= 0.001f)
                    continue;
            }

            const QRgb c = dst[x];
            const int r = qRed(c), g = qGreen(c), b = qBlue(c), a = qAlpha(c);
            const float sr = float(r) * inv255;
            const float sg = float(g) * inv255;
            const float sb = float(b) * inv255;

            const float skinMask = std::clamp(regionMask * skinWeightFloat(sr, sg, sb), 0.0f, 1.0f);
            if (skinMask <= 0.001f)
                continue;

            float outR = sr, outG = sg, outB = sb;
            if (doSmooth) {
                const QRgb bc = bl[x];
                const float br = float(qRed(bc)) * inv255;
                const float bg = float(qGreen(bc)) * inv255;
                const float bb = float(qBlue(bc)) * inv255;
                const float dr = sr - br;
                const float dg = sg - bg;
                const float db = sb - bb;
                const float delta = std::sqrt(dr * dr + dg * dg + db * db);
                const float edge = smoothstep(0.055f, 0.165f, delta);
                const float blend = std::clamp(smoothing * 0.88f, 0.0f, 0.88f) * (1.0f - edge * 0.92f);
                outR = sr + (br - sr) * blend;
                outG = sg + (bg - sg) * blend;
                outB = sb + (bb - sb) * blend;
            }

            if (whitening > 0.001f) {
                const float lumaOut = 0.299f * outR + 0.587f * outG + 0.114f * outB;
                const float shadowGuard = smoothstep(0.05f, 0.28f, lumaOut);
                const float lift = whitening * 0.175f * shadowGuard;
                outR = outR + lift * (1.0f - outR) * 1.03f;
                outG = outG + lift * (1.0f - outG) * 1.005f;
                outB = outB + lift * (1.0f - outB) * 1.055f;
            }

            const float finalR = sr + (std::clamp(outR, 0.0f, 1.0f) - sr) * skinMask;
            const float finalG = sg + (std::clamp(outG, 0.0f, 1.0f) - sg) * skinMask;
            const float finalB = sb + (std::clamp(outB, 0.0f, 1.0f) - sb) * skinMask;
            dst[x] = qRgba(std::clamp(int(std::lround(finalR * 255.0f)), 0, 255),
                           std::clamp(int(std::lround(finalG * 255.0f)), 0, 255),
                           std::clamp(int(std::lround(finalB * 255.0f)), 0, 255), a);
        }
    }

    return source.format() == QImage::Format_ARGB32_Premultiplied
               ? img.convertToFormat(QImage::Format_ARGB32_Premultiplied)
               : img;
}

} // namespace dogsc
