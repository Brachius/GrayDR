#ifndef GRAYDR_ENGINE_RUNTIMEADAPTER_H
#define GRAYDR_ENGINE_RUNTIMEADAPTER_H

#include <QByteArray>
#include <QSet>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include "commandrouter.h"
#include "responsejournal.h"
#include "transportledger.h"

namespace GrayEngine {

class CharacterRuntime;
class EngineSession;
class HeadlessConnection;
class RuntimeCoordinator;
class SessionState;

class RuntimeAdapter : public QObject {
    Q_OBJECT

public:
    explicit RuntimeAdapter(RuntimeCoordinator* coordinator, QObject* parent = nullptr);

    CharacterRuntime* addCharacter(QString id);
    SessionState* state(QString id) const;
    const ResponseJournal* responseJournal(QString id) const;
    EngineSession* session(QString id) const;
    HeadlessConnection* connection(QString id) const;
    const TransportLedger* transportLedger(QString id) const;
    QJsonObject supervisionState(QString id) const;
    QJsonObject workflowState() const;
    bool submitCommand(QString id, QString text,
                       CommandSource source = CommandSource::Manual);
    qint64 submitCommandResponse(QString id, QString text,
                                 QList<ResponsePattern> patterns,
                                 ResponseTransactionOptions options,
                                 QString* error = nullptr,
                                 CommandSource source = CommandSource::Manual);
    bool takeResponseTransactionResult(QString id, qint64 transactionId,
                                       ResponseTransactionResult* result);
    bool cancelResponseTransaction(QString id, qint64 transactionId);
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
    void scriptOutput(QString id, QString text);
    void rawText(QString id, QByteArray text, bool prompt);
    void promptReceived(QString id);
    void vitalChanged(QString id, QString vital, QString value);
    void roundtimeChanged(QString id, int milliseconds);
    void roomChanged(QString id, QString title);
    void roomUpdated(QString id);
    void statusChanged(QString id, QString status, QString value);
    void combatChanged(QString id, QString text);
    void inventoryChanged(QString id, QStringList items);
    void containerChanged(QString id, QStringList items);
    void commandSent(QString id, QString text);
    void responseTransactionFinished(QString id, qint64 transactionId);
    void characterAdded(QString id);
    void characterConnected(QString id);
    void characterDisconnected(QString id);
    void characterAuthenticationStarted(QString id);
    void characterAuthenticationSucceeded(QString id);
    void characterAuthenticationFailed(QString id, QString error);
    void scriptStarted(QString id, QString path);
    void scriptFinished(QString id, bool success, QString error);
    void scriptStopped(QString id);
    void scriptError(QString id, QString error);

private slots:
    void attachCharacter(QString id);

private:
    bool attachCharacter(CharacterRuntime* runtime);

    RuntimeCoordinator* coordinator_ = nullptr;
    QSet<QString> attached_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RUNTIMEADAPTER_H
