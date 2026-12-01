#pragma once
#include "editor/AppPreferences.h"
#include <QObject>
#include <functional>
namespace dogsc {
// The first-run page that stands in for the recorder until the required
// permissions are ready and the user has entered DogSC once. Windows grants
// desktop apps screen capture, so the page usually opens already complete;
// it still shows once, and it can be replayed as a review from settings.
// Presentation state only: it never requests a permission itself.
class PermissionOnboarding : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(bool review READ review NOTIFY changed)
    Q_PROPERTY(bool screenGranted READ screenGranted NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool gate READ gate NOTIFY changed)

  public:
    static constexpr auto completedKey = "permissions.required-onboarding-completed";
    static constexpr auto introductionSeenKey = "permissions.soft-light-introduction-seen";

    // persists = false keeps smoke runs off the user's preferences: the page
    // counts as already completed and only opens as a review.
    explicit PermissionOnboarding(AppPreferences *, bool persists = true, QObject *parent = nullptr);
    std::function<bool()> screenCaptureAvailable;

    bool visible() const {
        return gate() || m_review;
    }
    bool review() const {
        return m_review;
    }
    bool screenGranted() const {
        return m_screenGranted;
    }
    bool ready() const {
        return m_screenGranted;
    }
    // The required page: in setup, until it has been completed with every
    // required permission granted.
    bool gate() const {
        return m_setup && (!m_screenGranted || !m_completed);
    }
    bool completed() const {
        return m_completed;
    }
    // Whether showing the page now opens with the introduction.
    bool playsIntroduction() const {
        return m_review || (!m_introductionSeen && !m_completed);
    }

    void setRecorderPhase(const QString &phase);
    // Launch: the required page asks to be shown in place of the recorder.
    Q_INVOKABLE void start();
    Q_INVOKABLE void refresh();
    // Settings and the tray replay the page as a review; it never resets anything.
    Q_INVOKABLE bool presentManually();
    Q_INVOKABLE void markIntroductionSeen();
    // 进入 DogSC / 完成.
    Q_INVOKABLE void complete();
    // The window's close button: a review ends, the required page only hides
    // until the recorder is asked for again.
    Q_INVOKABLE void dismiss();

  signals:
    void changed();
    void presentRequested(bool playIntroduction);
    void finished(bool wasReview);

  private:
    void update(bool wasVisible);
    void setCompleted(bool);
    void store(const char *key, bool value);
    AppPreferences *m_preferences;
    bool m_persists;
    QString m_phase = QStringLiteral("setup");
    bool m_setup = true, m_review = false, m_completed = false, m_introductionSeen = false,
         m_screenGranted = true;
};
} // namespace dogsc
