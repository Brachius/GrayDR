#ifndef GRAYDR_ENGINE_CHARACTERRUNTIME_H
#define GRAYDR_ENGINE_CHARACTERRUNTIME_H

#include <QObject>

#include "sessionstate.h"
#include "workflowleases.h"

namespace GrayEngine {

class CommandDispatcher;
class CommandRouter;
class ConfigurationService;
class EngineSession;
class GameDataService;
class HeadlessConnection;
class LuaEngine;

class CharacterRuntime : public QObject {
    Q_OBJECT

public:
    explicit CharacterRuntime(QString id, QObject* parent = nullptr);
    CharacterRuntime(QString id, WorkflowSessionIdentity workflowSession,
                     QObject* parent = nullptr);
    CharacterRuntime(QString id, WorkflowSessionIdentity workflowSession,
                     GameDataService* gameDataService,
                     QObject* parent = nullptr);
    CharacterRuntime(QString id, WorkflowSessionIdentity workflowSession,
                     GameDataService* gameDataService,
                     ConfigurationService* configurationService,
                     QObject* parent = nullptr);

    QString id() const;
    WorkflowSessionIdentity workflowSessionIdentity() const;
    GameDataService* gameDataService() const;
    ConfigurationService* configurationService() const;
    SessionState* state();
    EngineSession* session();
    CommandRouter* router();
    LuaEngine* lua();
    CommandDispatcher* dispatcher();
    HeadlessConnection* connection();

private:
    QString id_;
    WorkflowSessionIdentity workflowSession_;
    GameDataService* gameDataService_ = nullptr;
    ConfigurationService* configurationService_ = nullptr;
    HeadlessConnection* connection_ = nullptr;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CHARACTERRUNTIME_H
