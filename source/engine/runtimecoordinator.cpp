#include "runtimecoordinator.h"

#include "characterruntime.h"
#include "enginesession.h"
#include "headlessconnection.h"
#include "runtimeworkflowclient.h"
#include "sessionauthenticator.h"

#include <QDateTime>
#include <QFileInfo>
#include <QTimer>

#include <utility>

namespace GrayEngine {

RuntimeCoordinator::RuntimeCoordinator(QObject* parent)
    : RuntimeCoordinator(nullptr, nullptr, parent) {}

RuntimeCoordinator::RuntimeCoordinator(GameDataService* gameDataService,
                                       QObject* parent)
    : RuntimeCoordinator(gameDataService, nullptr, parent) {}

RuntimeCoordinator::RuntimeCoordinator(
        GameDataService* gameDataService,
        ConfigurationService* configurationService,
        QObject* parent)
    : QObject(parent), gameDataService_(gameDataService),
      configurationService_(configurationService) {
    workflowLeaseTimer_ = new QTimer(this);
    workflowLeaseTimer_->setInterval(50);
    connect(workflowLeaseTimer_, &QTimer::timeout, this, [this]() {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        workflowLeases_.evaluateWaits(nowMs);
        workflowMessages_.evaluate(nowMs);
    });
    workflowLeaseTimer_->start();
}

void RuntimeCoordinator::setTravelGraph(const TravelGraph* graph) {
    travelGraph_ = graph;
    for (CharacterRuntime* runtime : characters_)
        runtime->connection()->setTravelGraph(graph);
}

void RuntimeCoordinator::setTravelResponseClassifier(
    std::function<TravelResponseMatch(const QString&)> classifier) {
    travelResponseClassifier_ = std::move(classifier);
    for (CharacterRuntime* runtime : characters_)
        runtime->connection()->setTravelResponseClassifier(travelResponseClassifier_);
}

void RuntimeCoordinator::setCrossingCatalog(
    const CrossingProcedureCatalog* catalog) {
    crossingCatalog_ = catalog;
    for (CharacterRuntime* runtime : characters_)
        runtime->connection()->setCrossingCatalog(catalog);
}

CharacterRuntime* RuntimeCoordinator::addCharacter(QString id) {
    if (id.isEmpty()) {
        return nullptr;
    }

    if (characters_.contains(id)) {
        return characters_.value(id);
    }

    const WorkflowSessionIdentity workflowSession =
        workflowIdentitySource_.beginSession(id);
    CharacterRuntime* runtime = new CharacterRuntime(
        id, workflowSession, gameDataService_, configurationService_, this);
    if (travelGraph_ != nullptr)
        runtime->connection()->setTravelGraph(travelGraph_);
    if (travelResponseClassifier_)
        runtime->connection()->setTravelResponseClassifier(travelResponseClassifier_);
    if (crossingCatalog_ != nullptr)
        runtime->connection()->setCrossingCatalog(crossingCatalog_);
    characters_.insert(id, runtime);
    runtime->session()->setWorkflowClientFactory(
        [this, id](qint64 scriptId, const QString&, QObject* owner) {
            return new RuntimeWorkflowClient(this, id, scriptId, owner);
        });
    connect(runtime->connection(), &HeadlessConnection::connected, this,
            [this, id]() { emit characterConnected(id); });
    connect(runtime->connection(), &HeadlessConnection::disconnected, this,
            [this, id]() { emit characterDisconnected(id); });
    connect(runtime->session(), &EngineSession::scriptLifecycleEnded, this,
            [this, runtime](qint64 scriptId) {
        const ScriptRecord script = runtime->session()->scriptSupervisor()->record(scriptId);
        const WorkflowOwnerIdentity owner = workflowIdentitySource_.scriptOwner(
            runtime->workflowSessionIdentity(), scriptId, script.name);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        workflowLeases_.releaseOwner(owner, nowMs);
        workflowMessages_.ownerEnded(owner, nowMs);
    });
    emit characterAdded(id);
    return runtime;
}

CharacterRuntime* RuntimeCoordinator::character(QString id) const {
    return characters_.value(id, nullptr);
}

QStringList RuntimeCoordinator::characterIds() const {
    return characters_.keys();
}

int RuntimeCoordinator::count() const {
    return characters_.size();
}

GameDataService* RuntimeCoordinator::gameDataService() const {
    return gameDataService_;
}

ConfigurationService* RuntimeCoordinator::configurationService() const {
    return configurationService_;
}

const WorkflowIdentitySource* RuntimeCoordinator::workflowIdentitySource() const {
    return &workflowIdentitySource_;
}

WorkflowLeaseRegistry* RuntimeCoordinator::workflowLeases() {
    return &workflowLeases_;
}

WorkflowMessageRegistry* RuntimeCoordinator::workflowMessages() {
    return &workflowMessages_;
}

WorkflowOwnerIdentity RuntimeCoordinator::workflowOwner(
        QString characterId, qint64 scriptId) const {
    CharacterRuntime* runtime = character(std::move(characterId));
    if (runtime == nullptr) return {};
    const ScriptRecord script = runtime->session()->scriptSupervisor()->record(scriptId);
    if (script.state != ScriptLifecycleState::Running) return {};
    return workflowIdentitySource_.scriptOwner(
        runtime->workflowSessionIdentity(), scriptId, script.name);
}

WorkflowHandoffResult RuntimeCoordinator::requestWorkflowHandoff(
        QString sourceCharacterId, qint64 sourceScriptId,
        qint64 fencingToken, QString targetCharacterId,
        qint64 targetScriptId, qint64 requestTtlMs) {
    const WorkflowOwnerIdentity source = workflowOwner(
        std::move(sourceCharacterId), sourceScriptId);
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    if (!source.isValid() || !target.isValid()) return {};
    return workflowLeases_.requestHandoff(
        fencingToken, source, target, QDateTime::currentMSecsSinceEpoch(),
        requestTtlMs);
}

WorkflowHandoffResult RuntimeCoordinator::acknowledgeWorkflowHandoff(
        QString targetCharacterId, qint64 targetScriptId,
        qint64 handoffId, qint64 leaseTtlMs) {
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    if (!target.isValid()) return {};
    return workflowLeases_.acknowledgeHandoff(
        handoffId, target, QDateTime::currentMSecsSinceEpoch(), leaseTtlMs);
}

WorkflowHandoffResult RuntimeCoordinator::cancelWorkflowHandoff(
        QString sourceCharacterId, qint64 sourceScriptId,
        qint64 handoffId) {
    const WorkflowOwnerIdentity source = workflowOwner(
        std::move(sourceCharacterId), sourceScriptId);
    if (!source.isValid()) return {};
    return workflowLeases_.cancelHandoff(
        handoffId, source, QDateTime::currentMSecsSinceEpoch());
}

QList<WorkflowHandoff> RuntimeCoordinator::pendingWorkflowHandoffs(
        QString targetCharacterId, qint64 targetScriptId) {
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    if (!target.isValid()) return {};
    return workflowLeases_.pendingHandoffsForTarget(
        target, QDateTime::currentMSecsSinceEpoch());
}

bool RuntimeCoordinator::workflowHandoffResult(
        QString characterId, qint64 scriptId, qint64 handoffId,
        WorkflowHandoffResult* result) const {
    const WorkflowOwnerIdentity owner = workflowOwner(
        std::move(characterId), scriptId);
    if (!owner.isValid() || result == nullptr) return false;
    WorkflowHandoffResult retained;
    if (!workflowLeases_.completedHandoffResult(handoffId, &retained))
        return false;
    if (retained.sourceOwner != owner && retained.targetOwner != owner)
        return false;
    *result = retained;
    return true;
}

WorkflowMessageSendResult RuntimeCoordinator::sendWorkflowMessage(
        QString sourceCharacterId, qint64 sourceScriptId,
        QString targetCharacterId, QString text, qint64 ttlMs) {
    const WorkflowOwnerIdentity source = workflowOwner(
        std::move(sourceCharacterId), sourceScriptId);
    CharacterRuntime* targetRuntime = character(targetCharacterId);
    if (!source.isValid() || targetRuntime == nullptr) return {};
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId),
        targetRuntime->session()->activeScriptId());
    if (!target.isValid()) return {};
    return workflowMessages_.sendMessage(
        std::move(text), source, target,
        QDateTime::currentMSecsSinceEpoch(), ttlMs);
}

WorkflowMessageSendResult RuntimeCoordinator::sendWorkflowMessageToScript(
        QString sourceCharacterId, qint64 sourceScriptId,
        QString targetCharacterId, QString targetScriptName, QString text,
        qint64 ttlMs) {
    const WorkflowOwnerIdentity source = workflowOwner(
        std::move(sourceCharacterId), sourceScriptId);
    CharacterRuntime* targetRuntime = character(targetCharacterId);
    if (!source.isValid() || targetRuntime == nullptr) return {};
    qint64 targetScriptId = 0;
    for (const ScriptRecord& record : targetRuntime->session()->runningScripts()) {
        if (QFileInfo(record.name).completeBaseName().compare(
                targetScriptName, Qt::CaseInsensitive) == 0) {
            targetScriptId = record.id;
            break;
        }
    }
    if (targetScriptId == 0) return {};
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    if (!target.isValid()) return {};
    return workflowMessages_.sendMessage(
        std::move(text), source, target,
        QDateTime::currentMSecsSinceEpoch(), ttlMs);
}

bool RuntimeCoordinator::takeNextWorkflowMessage(
        QString targetCharacterId, qint64 targetScriptId,
        WorkflowMessage* result) {
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    return target.isValid() && workflowMessages_.takeNext(
        target, QDateTime::currentMSecsSinceEpoch(), result);
}

QList<WorkflowMessage> RuntimeCoordinator::takeAllWorkflowMessages(
        QString targetCharacterId, qint64 targetScriptId) {
    const WorkflowOwnerIdentity target = workflowOwner(
        std::move(targetCharacterId), targetScriptId);
    if (!target.isValid()) return {};
    return workflowMessages_.takeAll(
        target, QDateTime::currentMSecsSinceEpoch());
}

void RuntimeCoordinator::openCharacter(QString id, QString host, quint16 port) {
    CharacterRuntime* runtime = character(id);
    if (runtime != nullptr) {
        runtime->connection()->open(host, port);
    }
}

void RuntimeCoordinator::openCharacter(QString id, QString host, quint16 port, QString sessionKey) {
    CharacterRuntime* runtime = character(id);
    if (runtime != nullptr) {
        runtime->connection()->open(host, port, std::move(sessionKey));
    }
}

void RuntimeCoordinator::authenticateCharacter(QString id, QString authHost, quint16 authPort,
                                                QString username, QString password,
                                                QString gameCode, QString characterId) {
    if (character(id) == nullptr) {
        emit characterAuthenticationFailed(id, QString("unknown character: ") + id);
        return;
    }

    if (authenticators_.contains(id)) {
        authenticators_.value(id)->stop();
        authenticators_.value(id)->deleteLater();
    }

    SessionAuthenticator* authenticator = new SessionAuthenticator(this);
    authenticators_.insert(id, authenticator);
    connect(authenticator, &SessionAuthenticator::sessionReady, this,
            [this, id](QString host, quint16 port, QString key) {
                openCharacter(id, host, port, std::move(key));
                emit characterAuthenticationSucceeded(id);
            });
    connect(authenticator, &SessionAuthenticator::failed, this,
            [this, id](QString error) { emit characterAuthenticationFailed(id, error); });

    emit characterAuthenticationStarted(id);
    authenticator->start(std::move(authHost), authPort, std::move(username),
                         std::move(password), std::move(gameCode), std::move(characterId));
}

void RuntimeCoordinator::closeCharacter(QString id) {
    CharacterRuntime* runtime = character(id);
    if (runtime != nullptr) {
        runtime->connection()->close();
    }
}

bool RuntimeCoordinator::runScript(QString id, QString path, QString* error) {
    CharacterRuntime* runtime = character(id);
    if (runtime == nullptr) {
        const QString message = QString("unknown character: ") + id;
        if (error != nullptr) {
            *error = message;
        }
        emit scriptError(id, message);
        return false;
    }

    if (runtime->session()->runScript(path, error)) {
        emit scriptStarted(id, path);
        return true;
    }

    emit scriptError(id, error != nullptr ? *error : QString());
    return false;
}

void RuntimeCoordinator::stopScript(QString id) {
    CharacterRuntime* runtime = character(id);
    if (runtime == nullptr) {
        return;
    }

    runtime->session()->stopScript();
    emit scriptStopped(id);
}

bool RuntimeCoordinator::scriptRunning(QString id) const {
    CharacterRuntime* runtime = character(id);
    return runtime != nullptr && runtime->session()->scriptRunning();
}

} // namespace GrayEngine
