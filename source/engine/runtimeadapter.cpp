#include "runtimeadapter.h"

#include "characterruntime.h"
#include "enginesession.h"
#include "headlessconnection.h"
#include "parsersignalbridge.h"
#include "runtimecoordinator.h"
#include "workflowstateprojection.h"

#include <QDateTime>
#include <utility>

namespace GrayEngine {

RuntimeAdapter::RuntimeAdapter(RuntimeCoordinator* coordinator, QObject* parent)
    : QObject(parent), coordinator_(coordinator) {
    Q_ASSERT(coordinator_ != nullptr);

    connect(coordinator_, &RuntimeCoordinator::characterAdded,
            this, [this](QString id) { attachCharacter(std::move(id)); });
    connect(coordinator_, &RuntimeCoordinator::characterConnected,
            this, &RuntimeAdapter::characterConnected);
    connect(coordinator_, &RuntimeCoordinator::characterDisconnected,
            this, &RuntimeAdapter::characterDisconnected);
    connect(coordinator_, &RuntimeCoordinator::characterAuthenticationStarted,
            this, &RuntimeAdapter::characterAuthenticationStarted);
    connect(coordinator_, &RuntimeCoordinator::characterAuthenticationSucceeded,
            this, &RuntimeAdapter::characterAuthenticationSucceeded);
    connect(coordinator_, &RuntimeCoordinator::characterAuthenticationFailed,
            this, &RuntimeAdapter::characterAuthenticationFailed);
    connect(coordinator_, &RuntimeCoordinator::scriptStarted,
            this, &RuntimeAdapter::scriptStarted);
    connect(coordinator_, &RuntimeCoordinator::scriptStopped,
            this, &RuntimeAdapter::scriptStopped);
    connect(coordinator_, &RuntimeCoordinator::scriptError,
            this, &RuntimeAdapter::scriptError);

    const QStringList ids = coordinator_->characterIds();
    for (const QString& id : ids) {
        attachCharacter(id);
    }
}

CharacterRuntime* RuntimeAdapter::addCharacter(QString id) {
    return coordinator_->addCharacter(std::move(id));
}

SessionState* RuntimeAdapter::state(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->state() : nullptr;
}

const ResponseJournal* RuntimeAdapter::responseJournal(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->session()->responseJournal() : nullptr;
}

EngineSession* RuntimeAdapter::session(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->session() : nullptr;
}

HeadlessConnection* RuntimeAdapter::connection(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->connection() : nullptr;
}

const TransportLedger* RuntimeAdapter::transportLedger(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->session()->transportLedger() : nullptr;
}

QJsonObject RuntimeAdapter::supervisionState(QString id) const {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr ? runtime->session()->supervisionState() : QJsonObject();
}

QJsonObject RuntimeAdapter::workflowState() const {
    return WorkflowStateProjection::toJson(
        *coordinator_->workflowLeases(), *coordinator_->workflowMessages(),
        QDateTime::currentMSecsSinceEpoch());
}

bool RuntimeAdapter::submitCommand(QString id, QString text, CommandSource source) {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    if (runtime == nullptr) {
        return false;
    }

    return runtime->session()->submitCommand(std::move(text), source);
}

qint64 RuntimeAdapter::submitCommandResponse(QString id, QString text,
                                             QList<ResponsePattern> patterns,
                                             ResponseTransactionOptions options,
                                             QString* error, CommandSource source) {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    if (runtime == nullptr) {
        if (error) *error = QStringLiteral("unknown character");
        return 0;
    }
    return runtime->session()->submitCommandResponse(
        std::move(text), std::move(patterns), options, error, source);
}

bool RuntimeAdapter::takeResponseTransactionResult(QString id, qint64 transactionId,
                                                   ResponseTransactionResult* result) {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr
        && runtime->session()->takeResponseTransactionResult(transactionId, result);
}

bool RuntimeAdapter::cancelResponseTransaction(QString id, qint64 transactionId) {
    CharacterRuntime* runtime = coordinator_->character(std::move(id));
    return runtime != nullptr && runtime->session()->cancelResponseTransaction(transactionId);
}

void RuntimeAdapter::openCharacter(QString id, QString host, quint16 port) {
    coordinator_->openCharacter(std::move(id), std::move(host), port);
}

void RuntimeAdapter::openCharacter(QString id, QString host, quint16 port, QString sessionKey) {
    coordinator_->openCharacter(std::move(id), std::move(host), port, std::move(sessionKey));
}

void RuntimeAdapter::authenticateCharacter(QString id, QString authHost, quint16 authPort,
                                            QString username, QString password,
                                            QString gameCode, QString characterId) {
    coordinator_->authenticateCharacter(std::move(id), std::move(authHost), authPort,
                                        std::move(username), std::move(password),
                                        std::move(gameCode), std::move(characterId));
}

void RuntimeAdapter::closeCharacter(QString id) {
    coordinator_->closeCharacter(std::move(id));
}

bool RuntimeAdapter::runScript(QString id, QString path, QString* error) {
    return coordinator_->runScript(std::move(id), std::move(path), error);
}

void RuntimeAdapter::stopScript(QString id) {
    coordinator_->stopScript(std::move(id));
}

bool RuntimeAdapter::scriptRunning(QString id) const {
    return coordinator_->scriptRunning(std::move(id));
}

void RuntimeAdapter::attachCharacter(QString id) {
    attachCharacter(coordinator_->character(std::move(id)));
}

bool RuntimeAdapter::attachCharacter(CharacterRuntime* runtime) {
    if (runtime == nullptr || attached_.contains(runtime->id())) {
        return false;
    }

    const QString id = runtime->id();
    attached_.insert(id);
    ParserSignalBridge* bridge = runtime->connection()->parserBridge();
    connect(runtime->session(), &EngineSession::scriptOutput, this,
            [this, id](QString text) { emit scriptOutput(id, text); });
    connect(runtime->session(), &EngineSession::scriptFinished, this,
            [this, id](bool success, QString error) {
        emit scriptFinished(id, success, error);
    });
    connect(runtime->session(), &EngineSession::responseTransactionFinished, this,
            [this, id](qint64 transactionId) {
        emit responseTransactionFinished(id, transactionId);
    });
    connect(bridge, &ParserSignalBridge::rawText, this,
            [this, id](QByteArray text, bool prompt) { emit rawText(id, text, prompt); });
    connect(bridge, &ParserSignalBridge::promptReceived, this,
            [this, id]() { emit promptReceived(id); });
    connect(bridge, &ParserSignalBridge::vitalChanged, this,
            [this, id](QString vital, QString value) { emit vitalChanged(id, vital, value); });
    connect(bridge, &ParserSignalBridge::roundtimeChanged, this,
            [this, id](int milliseconds) { emit roundtimeChanged(id, milliseconds); });
    connect(bridge, &ParserSignalBridge::roomChanged, this,
            [this, id](QString title) { emit roomChanged(id, title); });
    connect(bridge, &ParserSignalBridge::roomUpdated, this,
            [this, id]() { emit roomUpdated(id); });
    connect(bridge, &ParserSignalBridge::statusChanged, this,
            [this, id](QString status, QString value) { emit statusChanged(id, status, value); });
    connect(bridge, &ParserSignalBridge::combatChanged, this,
            [this, id](QString text) { emit combatChanged(id, text); });
    connect(bridge, &ParserSignalBridge::inventoryChanged, this,
            [this, id](QStringList items) { emit inventoryChanged(id, items); });
    connect(bridge, &ParserSignalBridge::containerChanged, this,
            [this, id](QStringList items) { emit containerChanged(id, items); });
    connect(runtime->connection(), &HeadlessConnection::commandSent, this,
            [this, id](QString text) { emit commandSent(id, text); });
    emit characterAdded(id);
    return true;
}

} // namespace GrayEngine
