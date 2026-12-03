#ifndef SESSIONLAUNCHDIALOG_H
#define SESSIONLAUNCHDIALOG_H

#include <QDialog>
#include <QHash>
#include <QPointer>
#include <QStringList>

#include "sessionprofilestore.h"

class QTableWidget;
class MainWindow;

namespace GrayEngine {
class SessionAuthenticator;
}

// The staging launcher and the application's front door: on startup
// ONLY this window opens. It manages the saved account/character list
// (add, remove, per-account server), and Launch creates a real GrayDR
// client window per character — authenticated, connected, no prompts.
// Reopen it from any GrayDR window (Options > Window > Sessions
// Launcher) to late-join more characters.
class SessionLaunchDialog : public QDialog {
    Q_OBJECT

public:
    // Shows the shared launcher instance, creating it on first use.
    static void showInstance();
    // The shared launcher instance, or null before the first show.
    static SessionLaunchDialog* instance();

    // Remote-lab hooks (LabLink): the same launch path the buttons use,
    // by character/profile id, plus running-window lookups.
    QStringList savedCharacterIds() const;
    bool characterRunning(const QString& id) const;
    void launchCharacter(const QString& id);
    MainWindow* windowForCharacter(const QString& id) const;

    // Automatic reconnect: authenticate the window's character from the
    // saved session store exactly like Launch, but hand the game session
    // to the EXISTING window instead of creating one. Failures go to the
    // window's Session (reconnectAttemptFailed), never a message box.
    bool reconnect(MainWindow* window, QString* error);

private slots:
    void addAccount();
    void launchAll();

private:
    SessionLaunchDialog();

    void reload();
    void launchRow(int row);
    void removeRow(int row);
    // Up/Down arrows per row (Brachius 2026-09-24): the row order is the
    // Launch All login order, saved as SessionLauncher/order.
    void moveRow(int row, int delta);
    QStringList savedOrder() const;
    QString rowId(int row) const;
    void persistRowState();
    void enqueueLaunch(const QStringList& ids);
    void launchNext();
    bool isRunning(const QString& id) const;
    SessionProfile profileById(const QString& id, bool* found) const;

    // A queued login: a fresh window (target null) or a reconnect into
    // an existing window.
    struct PendingLaunch {
        QString id;
        QPointer<MainWindow> target;
        bool reconnect = false;
    };
    bool pendingContains(const QString& id) const;

    QTableWidget* table_ = nullptr;
    QList<PendingLaunch> pendingLaunches_;
    bool authenticating_ = false;
    GrayEngine::SessionAuthenticator* authenticator_ = nullptr;
    QString authenticatingId_;
    QHash<QString, QPointer<MainWindow>> windows_;
};

#endif // SESSIONLAUNCHDIALOG_H
