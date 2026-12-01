#pragma once
#include "VideoWriter.h"
#include <QImage>
#include <QString>
#include <QVariantList>
#include <memory>

namespace dogsc {
struct CaptureFrame {
    QImage image;
    qint64 hostTime100ns = 0;
    quint64 sequence = 0;
};
class CaptureEngine {
  public:
    CaptureEngine();
    ~CaptureEngine();
    CaptureEngine(const CaptureEngine &) = delete;
    CaptureEngine &operator=(const CaptureEngine &) = delete;
    static QVariantList sources(bool windows);
    bool start(const QString &id, const QString &recordingFile = {});
    void stop();
    VideoStatistics statistics() const;
    CaptureFrame latest() const;
    QString error() const;

  private:
    struct State;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
