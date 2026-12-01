// Ports DogSCApp/FirstUseTour.swift & FirstUseTourHighlight.swift: guided
// first-use spotlight tour for Recorder and Editor windows with QSettings
// completion persistence and non-overlapping 4-direction card placement.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QObject>
#include <QRectF>
#include <QSettings>
#include <QSizeF>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace dogsc {

struct FirstUseTourStep {
    enum class Side { below, above, left, right };
    QString target;
    QString title;
    QString detail;
    QString symbol;
    Side side = Side::below;
};

class FirstUseTourController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ isActive NOTIFY stateChanged)
    Q_PROPERTY(bool completed READ isCompleted NOTIFY stateChanged)
    Q_PROPERTY(int stepIndex READ stepIndex NOTIFY stateChanged)
    Q_PROPERTY(int stepCount READ stepCount NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap currentStep READ currentStep NOTIFY stateChanged)

  public:
    enum class Kind { recorder, editor };

    explicit FirstUseTourController(Kind kind, QSettings *settings = nullptr,
                                    QObject *parent = nullptr);

    static QVector<FirstUseTourStep> stepsFor(Kind kind);
    static QString preferenceKeyFor(Kind kind);

    // Exact port of FirstUseTourController.cardFrame(target:size:visible:side:)
    // using top-left (Qt) screen/window coordinates.
    static QRectF cardFrame(QRectF target, QSizeF size, QRectF visible,
                            FirstUseTourStep::Side side);

    bool isActive() const;
    bool isCompleted() const {
        return m_completed;
    }
    int stepIndex() const {
        return m_stepIndex;
    }
    int stepCount() const {
        return int(m_steps.size());
    }
    QVariantMap currentStep() const;

    Q_INVOKABLE void setHostReady(bool ready);
    Q_INVOKABLE void suspend();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void skip();
    Q_INVOKABLE void replay();
    Q_INVOKABLE QVariantMap computeCardFrame(double tx, double ty, double tw, double th,
                                             double cardW, double cardH, double viewW,
                                             double viewH) const;

  signals:
    void stateChanged();

  private:
    void finish();

    Kind m_kind;
    QSettings *m_settings = nullptr;
    QVector<FirstUseTourStep> m_steps;
    int m_stepIndex = 0;
    bool m_completed = false;
    bool m_hostReady = false;
    bool m_suspended = false;
};

} // namespace dogsc
