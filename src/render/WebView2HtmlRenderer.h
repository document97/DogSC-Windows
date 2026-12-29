// Off-screen transparent HTML/CSS/SVG/JS motion graphics renderer powered by
// the system Microsoft Edge WebView2 Runtime (loaded dynamically from
// EmbeddedBrowserWebView.dll with zero external SDK DLLs required).
// Gracefully reports unavailability with an install hint when WebView2 Runtime
// is not present on the machine.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QImage>
#include <QString>
#include <memory>

namespace dogsc {

class WebView2HtmlRenderer {
  public:
    struct CacheStats {
        size_t entries = 0;
        size_t bytes = 0;
        size_t maxBytes = 96 * 1024 * 1024;
        quint64 hits = 0;
        quint64 misses = 0;
        quint64 evictions = 0;
    };

    static WebView2HtmlRenderer &shared();

    // Registry & filesystem probe for Microsoft Edge WebView2 Runtime.
    static bool isRuntimeAvailable();
    static QString runtimeVersion();
    static QString runtimeDllPath();
    static QString missingRuntimeHint();
    static QString downloadUrl();
    static QString defaultSampleHtml(const QString &title = QStringLiteral("自定义 HTML 动效"),
                                     const QString &subtitle = QStringLiteral("支持 CSS / SVG / JS 时间驱动"));

    // Loads resources/agent/DogSCMotion.js (with safe fallback) and injects it
    // before page scripts so both window.DogSCMotion and window.__dogscSetTime work.
    static QString loadMotionRuntimeScript();
    static QString injectMotionRuntime(const QString &html);
    static QString makeCacheKey(const QString &html, int width, int height, double localTime,
                                double fpsBucket = 60.0, double playbackRate = 1.0);

    // Renders `html` into a transparent ARGB32_Premultiplied QImage at
    // (width x height) and drives optional JS hooks:
    //   window.DogSCMotion / window.__dogscSetTime(localTime, progress, duration, reentered)
    // Uses a thread-safe LRU frame cache + optional disk cache keyed strictly by
    // (htmlSource, width, height, quantizedLocalTime, playbackRate) — completely
    // independent of subtitles, audio, or unrelated timeline edits.
    QImage render(const QString &html, int width, int height, double localTime,
                  double progress, double duration, int timeoutMs = 4500,
                  double playbackRate = 1.0);
    // Non-blocking lookup in RAM + disk cache. Returns a null QImage on miss.
    QImage tryGetCached(const QString &html, int width, int height, double localTime,
                        double playbackRate = 1.0);
    // Enqueues an asynchronous off-thread render without blocking the caller
    // (coalesces duplicate keys and bounds queue depth).
    void warmAsync(const QString &html, int width, int height, double localTime,
                   double progress, double duration, double playbackRate = 1.0);

    void setDiskCacheDirectory(const QString &cacheRootDir,
                               const QString &projectTag = QString());
    QString diskCacheDirectory() const;

    QImage getCachedFrame(const QString &key);
    void putCachedFrame(const QString &key, const QImage &image);
    void clearCache();
    void setMaxCacheBytes(size_t maxBytes);
    CacheStats cacheStats() const;

    QString lastError() const;
    void shutdown();

  private:
    WebView2HtmlRenderer();
    ~WebView2HtmlRenderer();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dogsc
