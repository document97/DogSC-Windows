#include "AppDialog.h"
#include <QVariantList>
#include <algorithm>
namespace dogsc {
namespace {
using Role = AppDialog::Action::Role;
QString roleName(Role role) {
    switch (role) {
    case Role::cancel: return QStringLiteral("cancel");
    case Role::primary: return QStringLiteral("primary");
    case Role::destructive: return QStringLiteral("destructive");
    case Role::secondary: break;
    }
    return QStringLiteral("secondary");
}
QString layoutName(AppDialog::Layout layout) {
    switch (layout) {
    case AppDialog::Layout::recordingDecision: return QStringLiteral("recordingDecision");
    case AppDialog::Layout::projectDecision: return QStringLiteral("projectDecision");
    case AppDialog::Layout::standard: break;
    }
    return QStringLiteral("standard");
}
} // namespace

std::optional<QString> AppDialog::cancelActionID() const {
    for (const auto &action : actions)
        if (action.role == Role::cancel)
            return action.id;
    if (actions.size() == 1 && actions.first().role != Role::destructive)
        return actions.first().id;
    return std::nullopt;
}

std::optional<QString> AppDialog::defaultActionID() const {
    for (const auto &action : actions)
        if (action.role == Role::primary)
            return action.id;
    return cancelActionID();
}

bool AppDialog::isEnabled(const Action &action, const QString &text) const {
    return !action.requiresInput || !text.trimmed().isEmpty();
}

QList<AppDialog::Action> AppDialog::stackedActions() const {
    auto rank = [](Role role) {
        switch (role) {
        case Role::primary: return 0;
        case Role::destructive: return 1;
        case Role::secondary: return 2;
        case Role::cancel: break;
        }
        return 3;
    };
    auto sorted = actions;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [&](const Action &a, const Action &b) { return rank(a.role) < rank(b.role); });
    return sorted;
}

QVariantMap AppDialog::presentation() const {
    const bool compact = layout != Layout::standard;
    QList<Action> shown;
    if (compact) {
        for (const auto &action : actions)
            if (action.role != Role::cancel)
                shown << action;
    } else {
        shown = actions.size() <= 2 ? actions : stackedActions();
    }
    QVariantList list;
    for (const auto &action : shown)
        list << QVariantMap{{"id", action.id},
                            {"title", action.title},
                            {"role", roleName(action.role)},
                            {"requiresInput", action.requiresInput}};
    return {{"title", title},
            {"message", message},
            {"showsAppIcon", showsAppIcon},
            {"itemTitle", itemTitle.value_or(QString())},
            {"hasInput", input.has_value()},
            {"input", input.value_or(QString())},
            {"inputPlaceholder", inputPlaceholder},
            {"layout", layoutName(layout)},
            {"stacked", !compact && actions.size() > 2},
            {"cancelActionID", cancelActionID().value_or(QString())},
            {"defaultActionID", defaultActionID().value_or(QString())},
            {"actions", list}};
}

void AppDialogPresenter::present(AppDialog dialog, Respond respond) {
    m_queue.append({std::move(dialog), std::move(respond)});
    if (m_queue.size() == 1)
        emit currentChanged();
}

bool AppDialogPresenter::choose(const QString &actionID, const QString &input) {
    if (m_queue.isEmpty())
        return false;
    const auto &dialog = m_queue.first().first;
    const auto action = std::find_if(dialog.actions.begin(), dialog.actions.end(),
                                     [&](const auto &a) { return a.id == actionID; });
    if (action == dialog.actions.end() || !dialog.isEnabled(*action, input))
        return false;
    finish({action->id, input});
    return true;
}

bool AppDialogPresenter::cancel(const QString &input) {
    if (m_queue.isEmpty())
        return false;
    if (const auto id = m_queue.first().first.cancelActionID())
        return choose(*id, input);
    finish({std::nullopt, input});
    return true;
}

bool AppDialogPresenter::chooseDefault(const QString &input) {
    if (m_queue.isEmpty())
        return false;
    const auto id = m_queue.first().first.defaultActionID();
    return id && choose(*id, input);
}

void AppDialogPresenter::finish(const AppDialog::Response &response) {
    auto [dialog, respond] = m_queue.takeFirst();
    emit currentChanged();
    if (respond)
        respond(response);
}
} // namespace dogsc
