#pragma once
#include <QSet>
#include <QString>
#include <QUuid>
#include <optional>
#include <variant>
namespace dogsc {
struct ScreenRecorderRunToken {
    bool operator==(const ScreenRecorderRunToken &) const = default;
    QUuid runId;
    quint64 streamGeneration = 0;
};
enum class ScreenRecorderRunLifecycle { starting, capturing, terminal, stopping };
// Stream identities are opaque per-stream values (Swift: ObjectIdentifier).
using CaptureStreamIdentity = quintptr;
struct ScreenRecorderSurfaceUpdateToken {
    bool operator==(const ScreenRecorderSurfaceUpdateToken &) const = default;
    ScreenRecorderRunToken run;
    CaptureStreamIdentity streamIdentity = 0;
    quint64 revision = 0;
};
enum class ScreenRecorderSurfaceUpdateDecision { apply, cancelled, stale };
enum class ScreenRecorderStreamRole { primary, secondary };
struct ScreenRecorderRunAlreadyActive {
    QUuid runId;
};
using ScreenRecorderRunBeginResult =
    std::variant<ScreenRecorderRunToken, ScreenRecorderRunAlreadyActive>;

class ScreenRecorderRunSafetyState {
  public:
    std::optional<QUuid> activeRunId() const {
        return m_active ? std::optional(m_active->token.runId) : std::nullopt;
    }
    ScreenRecorderRunBeginResult begin(const QUuid &runId) {
        if (m_active) return ScreenRecorderRunAlreadyActive{m_active->token.runId};
        const ScreenRecorderRunToken token{runId, ++m_nextStreamGeneration};
        m_active = ActiveRun{token};
        return token;
    }
    bool registerStreams(CaptureStreamIdentity primary,
                         std::optional<CaptureStreamIdentity> secondary,
                         const ScreenRecorderRunToken &token) {
        if (!owns(token)) return false;
        m_active->primaryStreamIdentity = primary;
        m_active->streamIdentities = {primary};
        if (secondary) m_active->streamIdentities.insert(*secondary);
        return true;
    }
    bool markCapturing(const ScreenRecorderRunToken &token) {
        if (!owns(token) || m_active->lifecycle != ScreenRecorderRunLifecycle::starting ||
            m_active->terminalError)
            return false;
        m_active->lifecycle = ScreenRecorderRunLifecycle::capturing;
        return true;
    }
    bool deferTerminalDuringStart(const QString &error, const ScreenRecorderRunToken &token) {
        if (!owns(token) || m_active->lifecycle != ScreenRecorderRunLifecycle::starting ||
            m_active->terminalError)
            return false;
        m_active->terminalError = error;
        return true;
    }
    std::optional<ScreenRecorderRunToken> tokenForDelegate(CaptureStreamIdentity stream) const {
        if (!m_active ||
            (m_active->lifecycle != ScreenRecorderRunLifecycle::starting &&
             m_active->lifecycle != ScreenRecorderRunLifecycle::capturing) ||
            !m_active->streamIdentities.contains(stream))
            return std::nullopt;
        return m_active->token;
    }
    std::optional<ScreenRecorderStreamRole> role(CaptureStreamIdentity stream,
                                                 const ScreenRecorderRunToken &token) const {
        if (!owns(token) || !m_active->streamIdentities.contains(stream)) return std::nullopt;
        return stream == m_active->primaryStreamIdentity ? ScreenRecorderStreamRole::primary
                                                         : ScreenRecorderStreamRole::secondary;
    }
    std::optional<ScreenRecorderRunLifecycle> lifecycle(const ScreenRecorderRunToken &token) const {
        return owns(token) ? std::optional(m_active->lifecycle) : std::nullopt;
    }
    bool claimTerminal(const QString &error, const ScreenRecorderRunToken &token) {
        if (!owns(token) || m_active->lifecycle != ScreenRecorderRunLifecycle::capturing)
            return false;
        m_active->lifecycle = ScreenRecorderRunLifecycle::terminal;
        m_active->terminalError = error;
        return true;
    }
    std::optional<QString> terminalError(const QUuid &runId) const {
        return m_active && m_active->token.runId == runId ? m_active->terminalError
                                                           : std::nullopt;
    }
    std::optional<ScreenRecorderRunToken> beginStopping(const QUuid &runId) {
        if (!m_active || m_active->token.runId != runId ||
            (m_active->lifecycle != ScreenRecorderRunLifecycle::capturing &&
             m_active->lifecycle != ScreenRecorderRunLifecycle::terminal))
            return std::nullopt;
        m_active->lifecycle = ScreenRecorderRunLifecycle::stopping;
        return m_active->token;
    }
    std::optional<ScreenRecorderSurfaceUpdateToken> makeSurfaceUpdate(const QUuid &runId) {
        if (!m_active || m_active->token.runId != runId ||
            m_active->lifecycle != ScreenRecorderRunLifecycle::capturing ||
            !m_active->primaryStreamIdentity)
            return std::nullopt;
        return ScreenRecorderSurfaceUpdateToken{m_active->token, *m_active->primaryStreamIdentity,
                                                ++m_active->latestSurfaceRevision};
    }
    ScreenRecorderSurfaceUpdateDecision
    surfaceUpdateDecision(const ScreenRecorderSurfaceUpdateToken &token, bool isCancelled) const {
        if (isCancelled) return ScreenRecorderSurfaceUpdateDecision::cancelled;
        if (!owns(token.run) || m_active->lifecycle != ScreenRecorderRunLifecycle::capturing ||
            m_active->primaryStreamIdentity != token.streamIdentity ||
            m_active->latestSurfaceRevision != token.revision)
            return ScreenRecorderSurfaceUpdateDecision::stale;
        return ScreenRecorderSurfaceUpdateDecision::apply;
    }
    bool end(const ScreenRecorderRunToken &token) {
        if (!owns(token)) return false;
        m_active.reset();
        return true;
    }

  private:
    struct ActiveRun {
        ScreenRecorderRunToken token;
        ScreenRecorderRunLifecycle lifecycle = ScreenRecorderRunLifecycle::starting;
        QSet<CaptureStreamIdentity> streamIdentities;
        std::optional<CaptureStreamIdentity> primaryStreamIdentity;
        quint64 latestSurfaceRevision = 0;
        std::optional<QString> terminalError;
    };
    bool owns(const ScreenRecorderRunToken &token) const {
        return m_active && m_active->token == token;
    }
    quint64 m_nextStreamGeneration = 0;
    std::optional<ActiveRun> m_active;
};

enum class CaptureOutputTerminalStage { writerStart, videoAppend, audioAppend };
inline QString captureOutputTerminalStageDescription(CaptureOutputTerminalStage stage) {
    switch (stage) {
    case CaptureOutputTerminalStage::writerStart:
        return QStringLiteral("启动视频写入器");
    case CaptureOutputTerminalStage::videoAppend:
        return QStringLiteral("写入视频帧");
    case CaptureOutputTerminalStage::audioAppend:
        return QStringLiteral("写入系统声音");
    }
    return {};
}
struct CaptureOutputTerminalFailure {
    CaptureOutputTerminalStage stage;
    QString underlyingError;
    int errorCode() const {
        return int(stage) + 1;
    }
    QString message() const {
        return QStringLiteral("%1失败：%2")
            .arg(captureOutputTerminalStageDescription(stage), underlyingError);
    }
};
// The first failing stage wins; later failures of the same run are ignored.
struct CaptureOutputTerminalState {
    std::optional<CaptureOutputTerminalStage> stage;
    bool claim(CaptureOutputTerminalStage value) {
        if (stage) return false;
        stage = value;
        return true;
    }
};
} // namespace dogsc
