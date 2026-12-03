#ifndef GRAYDR_ENGINE_WORKFLOWHUB_H
#define GRAYDR_ENGINE_WORKFLOWHUB_H

#include <QMap>
#include <QMutex>
#include <QObject>

#include "workflowclient.h"

class QTimer;

namespace GrayEngine {

// Process-local workflow service shared by any frontend sessions in the same
// process. Each Lua actor receives a separately bound client, so ownership can
// never drift when another script starts or becomes foreground.
//
// Presence contract (2026-08-29, per-session-thread groundwork): sessions
// PUBLISH their online state through setSessionOnline; the hub never calls
// into a session. A registration's presence resolves through its session's
// published flag; owners whose session was registered without a lifetime
// (focused tests) count as online. The hub's own maps are mutex-guarded so
// clients on different engine threads can register and query concurrently.
class WorkflowHub : public QObject {
    Q_OBJECT

public:
    explicit WorkflowHub(QObject* parent = nullptr);

    WorkflowSessionIdentity beginSession(QString characterId,
                                         QObject* lifetime = nullptr);
    void setSessionOnline(const WorkflowSessionIdentity& identity, bool online);
    WorkflowClient* createClient(const WorkflowSessionIdentity& session,
                                 qint64 scriptId, QString scriptName,
                                 QObject* owner);
    bool characterOnline(const QString& characterId) const;
    WorkflowLeaseRegistry* leases();
    WorkflowMessageRegistry* messages();

private:
    friend class WorkflowHubClient;
    struct Registration {
        WorkflowOwnerIdentity owner;
        qint64 order = 0;
    };
    struct SessionRegistration {
        WorkflowSessionIdentity identity;
        bool online = false;
    };

    static QString sessionKey(const QString& characterId, qint64 generation);
    void registerOwner(WorkflowOwnerIdentity owner);
    void unregisterOwner(const WorkflowOwnerIdentity& owner);
    WorkflowOwnerIdentity targetOwner(const QString& characterId) const;
    bool ownerSessionOnlineLocked(const WorkflowOwnerIdentity& owner) const;

    WorkflowIdentitySource identities_;
    WorkflowLeaseRegistry leases_;
    WorkflowMessageRegistry messages_;
    QMap<QString, Registration> registrations_;
    QMap<QString, SessionRegistration> sessions_;
    qint64 nextRegistrationOrder_ = 0;
    QTimer* timer_ = nullptr;
    // One coarse recursive lock serializes the hub maps AND every
    // lease/message registry entry point: clients call in from their
    // sessions' threads while the 50ms sweep runs on the hub's thread.
    // Recursive because registry signals emitted inside the sweep are
    // delivered directly to same-thread client lambdas that read the
    // registries again.
    mutable QMutex mutex_{QMutex::Recursive};
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_WORKFLOWHUB_H
