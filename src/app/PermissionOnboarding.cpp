#include "PermissionOnboarding.h"
namespace dogsc {

PermissionOnboarding::PermissionOnboarding(AppPreferences *preferences, bool persists, QObject *parent)
    : QObject(parent), m_preferences(preferences), m_persists(persists) {
    // Windows offers screen and cursor capture to every desktop app.
    screenCaptureAvailable = [] { return true; };
    if (!m_persists) {
        m_completed = m_introductionSeen = true;
    } else if (m_preferences) {
        m_completed = m_preferences->value(QString::fromLatin1(completedKey)).toBool();
        m_introductionSeen = m_preferences->value(QString::fromLatin1(introductionSeenKey)).toBool();
    }
}

void PermissionOnboarding::store(const char *key, bool value) {
    if (m_persists && m_preferences)
        m_preferences->setValue(QString::fromLatin1(key), value);
}

void PermissionOnboarding::setCompleted(bool completed) {
    if (m_completed == completed)
        return;
    m_completed = completed;
    store(completedKey, completed);
}

void PermissionOnboarding::refresh() {
    update(visible());
}

void PermissionOnboarding::update(bool wasVisible) {
    m_screenGranted = screenCaptureAvailable();
    // A permission that went away brings the page back.
    if (!m_screenGranted)
        setCompleted(false);
    emit changed();
    if (!wasVisible && visible())
        emit presentRequested(playsIntroduction());
}

void PermissionOnboarding::start() {
    m_screenGranted = screenCaptureAvailable();
    if (!m_screenGranted)
        setCompleted(false);
    emit changed();
    if (visible())
        emit presentRequested(playsIntroduction());
}

void PermissionOnboarding::setRecorderPhase(const QString &phase) {
    if (m_phase == phase)
        return;
    const bool wasVisible = visible();
    m_phase = phase;
    m_setup = phase == QLatin1String("setup");
    // Preparing and recording always dismiss a review; the editor keeps it.
    if (m_review && !m_setup && phase != QLatin1String("editor"))
        m_review = false;
    update(wasVisible);
}

bool PermissionOnboarding::presentManually() {
    if ((!m_setup && m_phase != QLatin1String("editor")) || visible())
        return false;
    m_review = true;
    emit changed();
    emit presentRequested(true);
    return true;
}

void PermissionOnboarding::markIntroductionSeen() {
    if (m_introductionSeen)
        return;
    m_introductionSeen = true;
    store(introductionSeenKey, true);
}

void PermissionOnboarding::complete() {
    if (!ready() || !visible())
        return;
    const bool wasReview = m_review;
    m_review = false;
    if (m_setup)
        setCompleted(true);
    emit changed();
    emit finished(wasReview);
}

void PermissionOnboarding::dismiss() {
    if (!m_review)
        return;
    m_review = false;
    emit changed();
    emit finished(true);
}
} // namespace dogsc
