#include "CameraBeauty.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace dogsc {
namespace {

inline float smoothRamp(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Natural cubic / piecewise-smooth Hermite interpolation through the 5 upstream
// CIToneCurve points:
//   (0, 0), (0.25, 0.25 + 0.075*w), (0.5, 0.5 + 0.10*w), (0.75, 0.75 + 0.055*w), (1, 1)
float evaluateToneCurve(float x, float w) {
    const float t = std::clamp(x, 0.0f, 1.0f);
    const float y0 = 0.0f;
    const float y1 = 0.25f + 0.075f * w;
    const float y2 = 0.50f + 0.100f * w;
    const float y3 = 0.75f + 0.055f * w;
    const float y4 = 1.0f;
    const float ys[5] = {y0, y1, y2, y3, y4};
    // Catmull-Rom tangents clamped to stay monotonic.
    float m[5];
    m[0] = (ys[1] - ys[0]) * 4.0f;
    m[4] = (ys[4] - ys[3]) * 4.0f;
    for (int i = 1; i <= 3; ++i)
        m[i] = (ys[i + 1] - ys[i - 1]) * 2.0f;
    const float scaled = t * 4.0f;
    const int seg = std::min(int(scaled), 3);
    const float u = scaled - float(seg);
    const float u2 = u * u;
    const float u3 = u2 * u;
    const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
    const float h10 = u3 - 2.0f * u2 + u;
    const float h01 = -2.0f * u3 + 3.0f * u2;
    const float h11 = u3 - u2;
    const float v =
        h00 * ys[seg] + h10 * (m[seg] * 0.25f) + h01 * ys[seg + 1] + h11 * (m[seg + 1] * 0.25f);
    return std::clamp(v, 0.0f, 1.0f);
}

} // namespace

float cameraBeautySkinWeight(int r, int g, int b) {
    const float rf = float(r) * (1.0f / 255.0f);
    const float gf = float(g) * (1.0f / 255.0f);
    const float bf = float(b) * (1.0f / 255.0f);
    const float cb = 0.5f - 0.168736f * rf - 0.331264f * gf + 0.5f * bf;
    const float cr = 0.5f + 0.5f * rf - 0.418688f * gf - 0.081312f * bf;
    return smoothRamp(0.25f, 0.32f, cb) * (1.0f - smoothRamp(0.53f, 0.60f, cb)) *
           smoothRamp(0.50f, 0.55f, cr) * (1.0f - smoothRamp(0.78f, 0.86f, cr));
}

float cameraBeautyToneCurve(float x, float whitening) {
    return evaluateToneCurve(x, std::clamp(whitening, 0.0f, 1.0f));
}

QImage applyCameraBeauty(const QImage &source, const CameraBeautySettings &rawSettings) {
    const auto settings = rawSettings.clamped();
    if (!settings.isEnabled() || source.isNull() || source.width() < 2 || source.height() < 2)
        return source;

    QImage img = source.format() == QImage::Format_ARGB32
                     ? source.copy()
                     : source.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    const float smoothing = float(settings.smoothing);
    const float whitening = float(settings.whitening);

    // Precompute whitening LUT [0..255] -> [0..255].
    std::array<float, 256> whiteLut{};
    for (int i = 0; i < 256; ++i)
        whiteLut[size_t(i)] =
            whitening > 0.0f ? evaluateToneCurve(float(i) / 255.0f, whitening) * 255.0f : float(i);

    // Compute fast separable edge-preserving blur only when smoothing > 0.
    // Downsample to <= 480 px long edge for the smooth base layer so live 30/60fps
    // camera preview and 1080p/4K export stay super responsive on CPU while
    // preserving crisp eye/hair edges via luma-difference bilateral weighting.
    const bool doSmooth = smoothing > 0.001f;
    QImage smoothImg;
    if (doSmooth) {
        const int radius = std::clamp(int(std::lround(2.0 + smoothing * 4.0)), 2, 6);
        const int scale = std::max(1, std::max(w, h) / 480);
        const QImage work =
            scale > 1 ? img.scaled(std::max(2, w / scale), std::max(2, h / scale),
                                   Qt::IgnoreAspectRatio, Qt::FastTransformation)
                      : img;
        const int sw = work.width();
        const int sh = work.height();
        const int rangeThreshold = int(22.0f + smoothing * 34.0f);
        std::vector<float> tmpR(size_t(sw) * sh), tmpG(size_t(sw) * sh), tmpB(size_t(sw) * sh);

        // Horizontal edge-preserving pass.
        for (int y = 0; y < sh; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(work.constScanLine(y));
            const size_t rowBase = size_t(y) * sw;
            for (int x = 0; x < sw; ++x) {
                const QRgb c = line[x];
                const int cr = qRed(c), cg = qGreen(c), cb = qBlue(c);
                const int clum = (cr * 77 + cg * 150 + cb * 29) >> 8;
                float sumR = 0, sumG = 0, sumB = 0, wSum = 0;
                const int x0 = std::max(0, x - radius);
                const int x1 = std::min(sw - 1, x + radius);
                for (int kx = x0; kx <= x1; ++kx) {
                    const QRgb nc = line[kx];
                    const int nr = qRed(nc), ng = qGreen(nc), nb = qBlue(nc);
                    const int nlum = (nr * 77 + ng * 150 + nb * 29) >> 8;
                    const int diff = std::abs(nlum - clum);
                    if (diff < rangeThreshold) {
                        const float wt = 1.0f - float(diff) / float(rangeThreshold);
                        sumR += float(nr) * wt;
                        sumG += float(ng) * wt;
                        sumB += float(nb) * wt;
                        wSum += wt;
                    }
                }
                const float inv = wSum > 0.0f ? (1.0f / wSum) : 1.0f;
                tmpR[rowBase + x] = wSum > 0.0f ? sumR * inv : float(cr);
                tmpG[rowBase + x] = wSum > 0.0f ? sumG * inv : float(cg);
                tmpB[rowBase + x] = wSum > 0.0f ? sumB * inv : float(cb);
            }
        }
        // Vertical edge-preserving pass.
        QImage blurred(sw, sh, QImage::Format_ARGB32);
        for (int y = 0; y < sh; ++y) {
            QRgb *outLine = reinterpret_cast<QRgb *>(blurred.scanLine(y));
            const int y0 = std::max(0, y - radius);
            const int y1 = std::min(sh - 1, y + radius);
            for (int x = 0; x < sw; ++x) {
                const size_t ci = size_t(y) * sw + x;
                const float cr = tmpR[ci], cg = tmpG[ci], cb = tmpB[ci];
                const float clum = cr * 0.299f + cg * 0.587f + cb * 0.114f;
                float sumR = 0, sumG = 0, sumB = 0, wSum = 0;
                for (int ky = y0; ky <= y1; ++ky) {
                    const size_t ni = size_t(ky) * sw + x;
                    const float nr = tmpR[ni], ng = tmpG[ni], nb = tmpB[ni];
                    const float nlum = nr * 0.299f + ng * 0.587f + nb * 0.114f;
                    const float diff = std::abs(nlum - clum);
                    if (diff < float(rangeThreshold)) {
                        const float wt = 1.0f - diff / float(rangeThreshold);
                        sumR += nr * wt;
                        sumG += ng * wt;
                        sumB += nb * wt;
                        wSum += wt;
                    }
                }
                const float inv = wSum > 0.0f ? (1.0f / wSum) : 1.0f;
                const int rr = std::clamp(int(std::lround(wSum > 0.0f ? sumR * inv : cr)), 0, 255);
                const int gg = std::clamp(int(std::lround(wSum > 0.0f ? sumG * inv : cg)), 0, 255);
                const int bb = std::clamp(int(std::lround(wSum > 0.0f ? sumB * inv : cb)), 0, 255);
                outLine[x] = qRgba(rr, gg, bb, 255);
            }
        }
        smoothImg = scale > 1 ? blurred.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              : std::move(blurred);
    }

    const float smoothMix = smoothing * 0.85f;
    for (int y = 0; y < h; ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(y));
        const QRgb *sm = doSmooth ? reinterpret_cast<const QRgb *>(smoothImg.constScanLine(y)) : nullptr;
        for (int x = 0; x < w; ++x) {
            const QRgb c = dst[x];
            const int r = qRed(c), g = qGreen(c), b = qBlue(c), a = qAlpha(c);
            const float skin = cameraBeautySkinWeight(r, g, b);
            if (skin <= 0.004f)
                continue;
            float nr = float(r), ng = float(g), nb = float(b);
            if (doSmooth) {
                const QRgb sc = sm[x];
                nr += (float(qRed(sc)) - nr) * smoothMix;
                ng += (float(qGreen(sc)) - ng) * smoothMix;
                nb += (float(qBlue(sc)) - nb) * smoothMix;
            }
            if (whitening > 0.0f) {
                nr = whiteLut[size_t(std::clamp(int(std::lround(nr)), 0, 255))];
                ng = whiteLut[size_t(std::clamp(int(std::lround(ng)), 0, 255))];
                nb = whiteLut[size_t(std::clamp(int(std::lround(nb)), 0, 255))];
            }
            const int outR = std::clamp(int(std::lround(float(r) + (nr - float(r)) * skin)), 0, 255);
            const int outG = std::clamp(int(std::lround(float(g) + (ng - float(g)) * skin)), 0, 255);
            const int outB = std::clamp(int(std::lround(float(b) + (nb - float(b)) * skin)), 0, 255);
            dst[x] = qRgba(outR, outG, outB, a);
        }
    }
    return source.format() == QImage::Format_ARGB32_Premultiplied
               ? img.convertToFormat(QImage::Format_ARGB32_Premultiplied)
               : img;
}

} // namespace dogsc
