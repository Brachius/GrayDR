#include "workflowhub.h"

#include <QDateTime>
#include <QTimer>

#include <utility>

namespace GrayEngine {

class WorkflowHubClient final : public WorkflowClient {
public:
    WorkflowHubClient(WorkflowHub* hub, WorkflowOwnerIdentity owner,
                      QObject* parent)
        : WorkflowClient(parent), hub_(hub), owner_(std::move(owner)) {
        hub_->registerOwner(owner_);
        connect(hub_->leases(), &WorkflowLeaseRegistry::waitCompleted, this,
                [this](qint64 id) {
            QMutexLocker locker(&hub_->mutex_);
            WorkflowLeaseWaitResult result;
            if (hub_->leases()->completedWaitResult(id, &result)
                    && result.owner == owner_) emit waitCompleted(id);
        });
        connect(hub_->leases(), &WorkflowLeaseRegistry::handoffRequested, this,
                [this](qint64 id) {
            QMutexLocker locker(&hub_->mutex_);
            WorkflowHandoff handoff;
            if (hub_->leases()->pendingHandoff(id, &handoff)
                    && handoff.targetOwner == owner_) emit handoffRequested(id);
        });
        connect(hub_->leases(), &WorkflowLeaseRegistry::handoffCompleted, this,
                [this](qint64 id) {
            QMutexLocker locker(&hub_->mutex_);
            WorkflowHandoffResult result;
            if (hub_->leases()->completedHandoffResult(id, &result)
                    && (result.sourceOwner == owner_
                        || result.targetOwner == owner_))
                emit handoffCompleted(id);
        });
        connect(hub_->messages(), &WorkflowMessageRegistry::messageAvailable,
                this, [this](qint64 id) {
            QMutexLocker locker(&hub_->mutex_);
            WorkflowMessage message;
            if (hub_->messages()->pendingMessage(id, &message)
                    && message.targetOwner == owner_) emit messageAvailable(id);
        });
    }

    ~WorkflowHubClient() override { hub_->unregisterOwner(owner_); }

    WorkflowLeaseAcquireResult acquire(QString resource, qint64 ttlMs) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->acquire(std::move(resource), owner_, now(), ttlMs);
    }
    bool renew(qint64 token, qint64 ttlMs) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->renew(token, owner_, now(), ttlMs);
    }
    bool release(qint64 token) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->release(token, owner_, now());
    }
    qint64 waitForLease(QString resource, qint64 leaseTtlMs,
                        qint64 waitTimeoutMs, QString* error) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->waitForLease(std::move(resource), owner_, now(),
                                            leaseTtlMs, waitTimeoutMs, error);
    }
    bool cancelWait(qint64 id) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->cancelWait(id, owner_);
    }
    bool takeWaitResult(qint64 id, WorkflowLeaseWaitResult* result) override {
        QMutexLocker locker(&hub_->mutex_);
        WorkflowLeaseWaitResult retained;
        if (!hub_->leases()->completedWaitResult(id, &retained)
                || retained.owner != owner_) return false;
        return hub_->leases()->takeWaitResult(id, result);
    }
    WorkflowHandoffResult requestHandoff(
            qint64 token, QString targetCharacterId,
            qint64 requestTtlMs) override {
        QMutexLocker locker(&hub_->mutex_);
        const WorkflowOwnerIdentity target =
            hub_->targetOwner(targetCharacterId);
        if (!target.isValid()) return {};
        return hub_->leases()->requestHandoff(token, owner_, target, now(),
                                              requestTtlMs);
    }
    WorkflowHandoffResult acknowledgeHandoff(
            qint64 id, qint64 leaseTtlMs) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->acknowledgeHandoff(id, owner_, now(), leaseTtlMs);
    }
    WorkflowHandoffResult cancelHandoff(qint64 id) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->cancelHandoff(id, owner_, now());
    }
    QList<WorkflowHandoff> pendingHandoffs() override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->leases()->pendingHandoffsForTarget(owner_, now());
    }
    bool handoffResult(qint64 id, WorkflowHandoffResult* result) const override {
        QMutexLocker locker(&hub_->mutex_);
        WorkflowHandoffResult retained;
        if (!hub_->leases()->completedHandoffResult(id, &retained)
                || (retained.sourceOwner != owner_
                    && retained.targetOwner != owner_)) return false;
        if (result) *result = retained;
        return true;
    }
    WorkflowMessageSendResult sendMessage(
            QString targetCharacterId, QString text, qint64 ttlMs) override {
        QMutexLocker locker(&hub_->mutex_);
        const WorkflowOwnerIdentity target =
            hub_->targetOwner(targetCharacterId);
        if (!target.isValid()) return {};
        return hub_->messages()->sendMessage(std::move(text), owner_, target,
                                             now(), ttlMs);
    }
    bool takeNextMessage(WorkflowMessage* result) override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->messages()->takeNext(owner_, now(), result);
    }
    QList<WorkflowMessage> takeAllMessages() override {
        QMutexLocker locker(&hub_->mutex_);
        return hub_->messages()->takeAll(owner_, now());
    }
    bool characterOnline(QString characterId) const override {
        return hub_->characterOnline(characterId);
    }

private:
    static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
    WorkflowHub* hub_ = nullptr;
    WorkflowOwnerIdentity owner_;
};

WorkflowHub::WorkflowHub(QObject* parent)
    : QObject(parent), leases_(this), messages_(this) {
    timer_ = new QTimer(this);
    timer_->setInterval(50);
    connect(timer_, &QTimer::timeout, this, [this]() {
        QMutexLocker locker(&mutex_);
        const qint64 timestamp = QDateTime::currentMSecsSinceEpoch();
        leases_.evaluateWaits(timestamp);
        messages_.evaluate(timestamp);
    });
    timer_->start();
}

QString WorkflowHub::sessionKey(const QString& characterId,
                                qint64 generation) {
    return characterId.toCaseFolded() + QLatin1Char(':')
        + QString::number(generation);
}

WorkflowSessionIdentity WorkflowHub::beginSession(QString characterId,
                                                  QObject* lifetime) {
    QMutexLocker locker(&mutex_);
    const WorkflowSessionIdentity identity =
        identities_.beginSession(std::move(characterId));
    if (identity.isValid() && lifetime != nullptr) {
        const QString key =
            sessionKey(identity.characterId, identity.generation);
        SessionRegistration registration;
        registration.identity = identity;
        sessions_.insert(key, registration);
        connect(lifetime, &QObject::destroyed, this, [this, key]() {
            QMutexLocker cleanupLocker(&mutex_);
            sessions_.remove(key);
        });
    }
    return identity;
}

void WorkflowHub::setSessionOnline(const WorkflowSessionIdentity& identity,
                                   bool online) {
    if (!identity.isValid()) return;
    QMutexLocker locker(&mutex_);
    const auto it =
        sessions_.find(sessionKey(identity.characterId, identity.generation));
    if (it != sessions_.end()) it->online = online;
}

WorkflowClient* WorkflowHub::createClient(
        const WorkflowSessionIdentity& session, qint64 scriptId,
        QString scriptName, QObject* owner) {
    WorkflowOwnerIdentity identity;
    {
        QMutexLocker locker(&mutex_);
        identity = identities_.scriptOwner(session, scriptId,
                                           std::move(scriptName));
    }
    if (!identity.isValid()) return nullptr;
    return new WorkflowHubClient(this, identity, owner);
}

bool WorkflowHub::ownerSessionOnlineLocked(
        const WorkflowOwnerIdentity& owner) const {
    const auto it = sessions_.constFind(
        sessionKey(owner.characterId, owner.sessionGeneration));
    // A session registered without a lifetime never publishes presence
    // (focused tests); its owners keep the historic always-online reading.
    if (it == sessions_.constEnd()) return true;
    return it->online;
}

bool WorkflowHub::characterOnline(const QString& characterId) const {
    const QString wanted = characterId.trimmed();
    if (wanted.isEmpty()) return false;
    QMutexLocker locker(&mutex_);
    for (const SessionRegistration& session : sessions_) {
        if (session.identity.characterId.compare(
                wanted, Qt::CaseInsensitive) == 0
                && session.online) return true;
    }
    for (const Registration& registration : registrations_) {
        if (registration.owner.characterId.compare(
                wanted, Qt::CaseInsensitive) == 0
                && ownerSessionOnlineLocked(registration.owner)) return true;
    }
    return false;
}

WorkflowLeaseRegistry* WorkflowHub::leases() { return &leases_; }
WorkflowMessageRegistry* WorkflowHub::messages() { return &messages_; }

void WorkflowHub::registerOwner(WorkflowOwnerIdentity owner) {
    QMutexLocker locker(&mutex_);
    Registration registration;
    registration.owner = std::move(owner);
    registration.order = ++nextRegistrationOrder_;
    registrations_.insert(registration.owner.key(), registration);
}

void WorkflowHub::unregisterOwner(const WorkflowOwnerIdentity& owner) {
    QMutexLocker locker(&mutex_);
    registrations_.remove(owner.key());
    const qint64 timestamp = QDateTime::currentMSecsSinceEpoch();
    leases_.releaseOwner(owner, timestamp);
    messages_.ownerEnded(owner, timestamp);
}

WorkflowOwnerIdentity WorkflowHub::targetOwner(
        const QString& characterId) const {
    WorkflowOwnerIdentity result;
    qint64 bestOrder = 0;
    QMutexLocker locker(&mutex_);
    for (const Registration& registration : registrations_) {
        if (registration.owner.characterId.compare(
                characterId.trimmed(), Qt::CaseInsensitive) != 0)
            continue;
        if (!ownerSessionOnlineLocked(registration.owner)) continue;
        if (registration.order > bestOrder) {
            result = registration.owner;
            bestOrder = registration.order;
        }
    }
    return result;
}

} // namespace GrayEngine
