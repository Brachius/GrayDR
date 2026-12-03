#ifndef GRAYDR_ENGINE_RUNTIMECOORDINATOR_H
#define GRAYDR_ENGINE_RUNTIMECOORDINATOR_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

#include "travelresponsecatalog.h"
#include "workflowleases.h"
#include "workflowmessages.h"

class QTimer;

namespace GrayEngine {

class CharacterRuntime;
class ConfigurationService;
class CrossingProcedureCatalog;
class GameDataService;
class TravelGraph;
class SessionAuthenticator;

class RuntimeCoordinator : public QObject {
    Q_OBJECT

public:
    explicit RuntimeCoordinator(QObject* parent = nullptr);
    RuntimeCoordinator(GameDataService* gameDataService,
                       QObject* parent = nullptr);
    RuntimeCoordinator(GameDataService* gameDataService,
                       ConfigurationService* configurationService,
                       QObject* parent = nullptr);

    CharacterRuntime* addCharacter(QString id);
    CharacterRuntime* character(QString id) const;
    QStringList characterIds() const;
    int count() const;
    // One process-shared immutable travel graph for every character; applied
    // to existing and future runtimes. Non-owning.
    void setTravelGraph(const TravelGraph* graph);
    void setTravelResponseClassifier(
        std::function<TravelResponseMatch(const QString&)> classifier);
    void setCrossingCatalog(const CrossingProcedureCatalog* catalog);
    GameDataService* gameDataService() const;
    ConfigurationService* configurationService() const;
    const WorkflowIdentitySource* workflowIdentitySource() const;
    WorkflowLeaseRegistry* workflowLeases();
    WorkflowMessageRegistry* workflowMessages();
    WorkflowOwnerIdentity workflowOwner(QString characterId,
                                        qint64 scriptId) const;
    WorkflowHandoffResult requestWorkflowHandoff(
        QString sourceCharacterId, qint64 sourceScriptId,
        qint64 fencingToken, QString targetCharacterId,
        qint64 targetScriptId, qint64 requestTtlMs);
    WorkflowHandoffResult acknowledgeWorkflowHandoff(
        QString targetCharacterId, qint64 targetScriptId,
        qint64 handoffId, qint64 leaseTtlMs);
    WorkflowHandoffResult cancelWorkflowHandoff(
        QString sourceCharacterId, qint64 sourceScriptId,
        qint64 handoffId);
    QList<WorkflowHandoff> pendingWorkflowHandoffs(
        QString targetCharacterId, qint64 targetScriptId);
    bool workflowHandoffResult(
        QString characterId, qint64 scriptId, qint64 handoffId,
        WorkflowHandoffResult* result) const;
    WorkflowMessageSendResult sendWorkflowMessage(
        QString sourceCharacterId, qint64 sourceScriptId,
        QString targetCharacterId, QString text, qint64 ttlMs);
    // To the target's running script with this base name; none = not sent.
    WorkflowMessageSendResult sendWorkflowMessageToScript(
        QString sourceCharacterId, qint64 sourceScriptId,
        QString targetCharacterId, QString targetScriptName, QString text,
        qint64 ttlMs);
    bool takeNextWorkflowMessage(
        QString targetCharacterId, qint64 targetScriptId,
        WorkflowMessage* result);
    QList<WorkflowMessage> takeAllWorkflowMessages(
        QString targetCharacterId, qint64 targetScriptId);

    void openCharacter(QString id, QString host, quint16 port);
    void openCharacter(QString id, QString host, quint16 port, QString sessionKey);
    void authenticateCharacter(QString id, QString authHost, quint16 authPort,
                               QString username, QString password, QString gameCode,
                               QString characterId);
    void closeCharacter(QString id);

    bool runScript(QString id, QString path, QString* error = nullptr);
    void stopScript(QString id);
    bool scriptRunning(QString id) const;

signals:
    void characterAdded(QString id);
    void characterConnected(QString id);
    void characterDisconnected(QString id);
    void characterAuthenticationStarted(QString id);
    void characterAuthenticationSucceeded(QString id);
    void characterAuthenticationFailed(QString id, QString error);
    void scriptStarted(QString id, QString path);
    void scriptStopped(QString id);
    void scriptError(QString id, QString error);

private:
    QHash<QString, CharacterRuntime*> characters_;
    QHash<QString, SessionAuthenticator*> authenticators_;
    GameDataService* gameDataService_ = nullptr;
    const TravelGraph* travelGraph_ = nullptr;
    std::function<TravelResponseMatch(const QString&)> travelResponseClassifier_;
    const CrossingProcedureCatalog* crossingCatalog_ = nullptr;
    ConfigurationService* configurationService_ = nullptr;
    WorkflowIdentitySource workflowIdentitySource_;
    WorkflowLeaseRegistry workflowLeases_;
    WorkflowMessageRegistry workflowMessages_;
    QTimer* workflowLeaseTimer_ = nullptr;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RUNTIMECOORDINATOR_H
