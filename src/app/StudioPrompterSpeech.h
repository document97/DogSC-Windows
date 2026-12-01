// Windows native SAPI 5 dictation voice-following engine for Camera Studio teleprompter.
// Runs on a dedicated COM STA worker thread so UI & recording threads never block.
// Ports DogSCApp/StudioPrompterSpeech.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QObject>
#include <QString>
#include <atomic>
#include <memory>
#include <thread>

namespace dogsc {

class StudioPrompterSpeechEngine : public QObject {
    Q_OBJECT
  public:
    explicit StudioPrompterSpeechEngine(QObject *parent = nullptr);
    ~StudioPrompterSpeechEngine() override;

    bool isRunning() const {
        return m_running.load();
    }
    void start();
    void stop();

  signals:
    void listeningStarted();
    void hypothesisRecognized(const QString &text, bool isFinal);
    void unavailable(const QString &reason);

  private:
    void runWorker();

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopRequested{false};
    void *m_stopEvent = nullptr;
    std::thread m_thread;
};

} // namespace dogsc
