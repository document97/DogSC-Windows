// Ports DogSCApp/StudioPrompterScript.swift and StudioPrompter.swift for the
// Windows Camera Studio: reading-break cue layout, centered active-line cursor,
// local speech-alignment matcher, and adjustable auto-scroll pacing.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "RecorderModel.h"
#include "RecorderSurfaces.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <memory>
#include <optional>

namespace dogsc {

class StudioPrompterSpeechEngine;

struct StudioPrompterLine {
    int offset = 0; // UTF-16 offset in source manuscript
    QString text;   // trimmed visible reading cue
    QString spoken; // normalized letters & digits for alignment
};

class StudioPrompterScript {
  public:
    StudioPrompterScript() = default;
    static StudioPrompterScript layout(const QString &text, double widthPx, double fontSizePx);
    static QString normalizeSpoken(const QString &text);

    const QString &source() const {
        return m_source;
    }
    const QVector<StudioPrompterLine> &lines() const {
        return m_lines;
    }
    int lineAtOffset(int offset) const;

  private:
    QString m_source;
    QVector<StudioPrompterLine> m_lines;
};

class StudioPrompterCursor {
  public:
    int index() const {
        return m_index;
    }
    bool offScript() const {
        return m_offScript;
    }
    // Centered active line when rowCount >= 3 (blank neighbors at start/end).
    QVector<int> visibleLineIndices(int rowCount) const;
    void newUtterance();
    void seek(int index);
    void hear(const QString &text, const StudioPrompterScript &script);

  private:
    int m_index = 0;
    bool m_offScript = false;
    int m_consumed = 0;
    QString m_lastHypothesis;
};

class StudioPrompterController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen WRITE setOpen NOTIFY changed)
    Q_PROPERTY(double horizontal READ horizontal WRITE setHorizontal NOTIFY changed)
    Q_PROPERTY(double vertical READ vertical WRITE setVertical NOTIFY changed)
    Q_PROPERTY(int lineCount READ lineCount WRITE setLineCount NOTIFY changed)
    Q_PROPERTY(bool editing READ isEditing WRITE setEditing NOTIFY changed)
    Q_PROPERTY(bool autoScrollEnabled READ autoScrollEnabled WRITE setAutoScrollEnabled NOTIFY changed)
    Q_PROPERTY(bool autoScrollRunning READ autoScrollRunning NOTIFY changed)
    Q_PROPERTY(bool voiceFollowEnabled READ voiceFollowEnabled WRITE setVoiceFollowEnabled NOTIFY changed)
    Q_PROPERTY(bool voiceFollowActive READ voiceFollowActive NOTIFY changed)
    Q_PROPERTY(QString voiceStatusText READ voiceStatusText NOTIFY changed)
    Q_PROPERTY(double speedCharsPerSec READ speedCharsPerSec WRITE setSpeedCharsPerSec NOTIFY changed)
    Q_PROPERTY(bool warnsOffScript READ warnsOffScript WRITE setWarnsOffScript NOTIFY changed)
    Q_PROPERTY(bool offScript READ offScript NOTIFY changed)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY changed)
    Q_PROPERTY(int totalLines READ totalLines NOTIFY changed)
    Q_PROPERTY(int currentOffset READ currentOffset NOTIFY changed)
    Q_PROPERTY(bool canStepPrevious READ canStepPrevious NOTIFY changed)
    Q_PROPERTY(bool canStepNext READ canStepNext NOTIFY changed)
    Q_PROPERTY(QVariantList visibleLines READ visibleLines NOTIFY changed)

  public:
    StudioPrompterController(RecorderMemoStore *memo, AppPreferences *preferences,
                             RecorderModel *recorder, QObject *parent = nullptr);
    ~StudioPrompterController() override;

    bool isOpen() const {
        return m_open;
    }
    void setOpen(bool open);
    double horizontal() const {
        return m_horizontal;
    }
    void setHorizontal(double value);
    double vertical() const {
        return m_vertical;
    }
    void setVertical(double value);
    int lineCount() const {
        return m_lineCount;
    }
    void setLineCount(int count);
    bool isEditing() const {
        return m_editing;
    }
    void setEditing(bool editing);
    bool autoScrollEnabled() const {
        return m_autoScrollEnabled;
    }
    void setAutoScrollEnabled(bool enabled);
    bool autoScrollRunning() const {
        return m_autoScrollTimer.isActive();
    }
    bool voiceFollowEnabled() const {
        return m_voiceFollowEnabled;
    }
    void setVoiceFollowEnabled(bool enabled);
    bool voiceFollowActive() const {
        return m_voiceFollowActive;
    }
    QString voiceStatusText() const {
        return m_voiceStatusText;
    }
    double speedCharsPerSec() const {
        return m_speedCharsPerSec;
    }
    void setSpeedCharsPerSec(double cps);
    bool warnsOffScript() const {
        return m_warnsOffScript;
    }
    void setWarnsOffScript(bool warn);
    bool offScript() const {
        return m_cursor.offScript();
    }
    int currentIndex() const {
        return m_cursor.index();
    }
    int totalLines() const {
        return int(m_script.lines().size());
    }
    int currentOffset() const;
    bool canStepPrevious() const {
        return m_cursor.index() > 0;
    }
    bool canStepNext() const {
        return m_cursor.index() + 1 < m_script.lines().size();
    }
    QVariantList visibleLines() const;

    Q_INVOKABLE void updateLayout(double widthPx, double fontSizePx);
    Q_INVOKABLE void stepPrevious();
    Q_INVOKABLE void stepNext();
    Q_INVOKABLE void seekToOffset(int offset);
    Q_INVOKABLE void resetToTop();
    Q_INVOKABLE void toggleAutoScrollRunning();
    Q_INVOKABLE void feedSpeechHypothesis(const QString &text);

  signals:
    void changed();

  private:
    void rebuildLayout();
    void syncAutoScrollTimer();
    void syncVoiceFollow();
    void scheduleNextAutoStep();
    void handleRecorderChanged();

    QPointer<RecorderMemoStore> m_memo;
    QPointer<AppPreferences> m_preferences;
    QPointer<RecorderModel> m_recorder;
    StudioPrompterScript m_script;
    StudioPrompterCursor m_cursor;
    std::unique_ptr<StudioPrompterSpeechEngine> m_speechEngine;
    bool m_open = false;
    double m_horizontal = 0.5;
    double m_vertical = 0.04;
    int m_lineCount = 3;
    bool m_editing = false;
    bool m_autoScrollEnabled = true;
    bool m_manualAutoScroll = false;
    bool m_voiceFollowEnabled = false;
    bool m_voiceFollowActive = false;
    QString m_voiceStatusText;
    double m_speedCharsPerSec = 4.5;
    bool m_warnsOffScript = false;
    double m_layoutWidth = 420.0;
    double m_layoutFontSize = 20.0;
    std::optional<int> m_requestedOffset;
    std::optional<int> m_takeStartOffset;
    QString m_lastPhase = QStringLiteral("setup");
    bool m_wasDiscarding = false;
    QTimer m_autoScrollTimer;
};

} // namespace dogsc
