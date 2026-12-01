#pragma once
#include <QObject>
#include <QVariantMap>
#include <functional>
#include <optional>
namespace dogsc {
struct AppDialog {
    enum class Layout { standard, recordingDecision, projectDecision };
    struct Action {
        enum class Role { cancel, secondary, primary, destructive };
        QString id, title;
        Role role = Role::secondary;
        bool requiresInput = false;
    };
    struct Response {
        std::optional<QString> actionID;
        QString input;
    };
    QString title, message;
    bool showsAppIcon = false;
    std::optional<QString> itemTitle, input;
    QString inputPlaceholder = QStringLiteral("预设名称");
    Layout layout = Layout::standard;
    QList<Action> actions;

    // The explicit cancel, or a lone non-destructive acknowledgement.
    std::optional<QString> cancelActionID() const;
    // Return chooses the primary action, otherwise the cancel action.
    std::optional<QString> defaultActionID() const;
    bool isEnabled(const Action &, const QString &input) const;
    // Three or more actions stack primary, destructive, secondary, cancel.
    QList<Action> stackedActions() const;
    // The card's presentation: title, message, actions with role names, etc.
    QVariantMap presentation() const;
};

// One dialog at a time; later requests wait in order. QML shows `current`
// and answers with choose(); Escape and closing the window cancel.
class AppDialogPresenter : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged)
    Q_PROPERTY(bool active READ active NOTIFY currentChanged)
  public:
    using Respond = std::function<void(const AppDialog::Response &)>;
    explicit AppDialogPresenter(QObject *parent = nullptr) : QObject(parent) {}
    void present(AppDialog, Respond);
    QVariantMap current() const {
        return m_queue.isEmpty() ? QVariantMap{} : m_queue.first().first.presentation();
    }
    bool active() const {
        return !m_queue.isEmpty();
    }
    // Ignored when the action is unknown or still needs input.
    Q_INVOKABLE bool choose(const QString &actionID, const QString &input = {});
    Q_INVOKABLE bool cancel(const QString &input = {});
    Q_INVOKABLE bool chooseDefault(const QString &input = {});
  signals:
    void currentChanged();

  private:
    void finish(const AppDialog::Response &);
    QList<std::pair<AppDialog, Respond>> m_queue;
};
} // namespace dogsc
