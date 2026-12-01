#pragma once
#include <QString>
#include <memory>
namespace dogsc {
struct AudioStatistics {
    qint64 hostStart = 0, frames = 0;
    int sampleRate = 0, channels = 0;
};
class AudioRecorder {
  public:
    AudioRecorder();
    ~AudioRecorder();
    bool start(const QString &path, bool systemLoopback);
    void stop();
    QString error() const;
    AudioStatistics statistics() const;

  private:
    struct State;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
