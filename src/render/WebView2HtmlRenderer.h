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
    static WebView2HtmlRenderer &shared();

    // Registry & filesystem probe for Microsoft Edge WebView2 Runtime.
    static bool isRuntimeAvailable();
    static QString runtimeVersion();
    static QString runtimeDllPath();
    static QString missingRuntimeHint();
    static QString downloadUrl();
    static QString defaultSampleHtml(const QString &title = QStringLiteral("自定义 HTML 动效"),
                                     const QString &subtitle = QStringLiteral("支持 CSS / SVG / JS 时间驱动"));

    // Renders `html` into a transparent ARGB32_Premultiplied QImage at
    // (width x height) and drives optional JS hook:
    //   window.__dogscSetTime?.(localTime, progress, duration)
    // Returns null QImage if WebView2 Runtime is missing or rendering fails.
    QImage render(const QString &html, int width, int height, double localTime,
                  double progress, double duration, int timeoutMs = 4500);

    QString lastError() const;
    void shutdown();

  private:
    WebView2HtmlRenderer();
    ~WebView2HtmlRenderer();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dogsc
