#pragma once
#include <QImage>
#include <QString>
#include <memory>
namespace dogsc {
struct VideoStatistics {
    qint64 firstHostTime = 0, lastHostTime = 0;
    quint64 frames = 0;
    double duration = 0;
};
class VideoWriter {
  public:
    VideoWriter(const QString &path, QSize size);
    ~VideoWriter();
    void append(const QImage &frame, qint64 hostTime100ns);
    VideoStatistics finish(qint64 stopTime100ns);

  private:
    struct State;
    std::unique_ptr<State> m_state;
};
qint64 hostTime100ns();
} // namespace dogsc
