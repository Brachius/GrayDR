#include "enginecontrolserver.h"

#include "domainstate.h"
#include "enginesession.h"
#include "geardetector.h"
#include "runtimeadapter.h"
#include "sessionstate.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPointer>
#include <QRegularExpression>

namespace GrayEngine {

namespace {

QString stringValue(const QJsonObject& object, const QString& key) {
    return object.value(key).toString().trimmed();
}

QString commandSourceName(int source) {
    switch (static_cast<CommandSource>(source)) {
    case CommandSource::Manual: return QStringLiteral("manual");
    case CommandSource::Script: return QStringLiteral("script");
    case CommandSource::Control: return QStringLiteral("control");
    }
    return QStringLiteral("unknown");
}

} // namespace

EngineControlServer::EngineControlServer(RuntimeAdapter* adapter, QStringList characterIds,
                                         quint16 port, QObject* parent)
    : QObject(parent), adapter_(adapter), characterIds_(std::move(characterIds)), port_(port) {
    server_ = new QTcpServer(this);

    connect(server_, &QTcpServer::newConnection, this, &EngineControlServer::acceptConnections);
    connect(adapter_, &RuntimeAdapter::rawText, this,
            [this](QString id, QByteArray text, bool prompt) {
        QJsonObject payload;
        payload.insert("text", QString::fromUtf8(text));
        payload.insert("prompt", prompt);
        const ResponseJournal* journal = adapter_->responseJournal(id);
        if (journal != nullptr) payload.insert("sequence", journal->sequence());
        sendEvent("raw", id, payload);
    });
    connect(adapter_, &RuntimeAdapter::promptReceived, this,
            [this](QString id) { sendEvent("prompt", id); });
    connect(adapter_, &RuntimeAdapter::roomChanged, this,
            [this](QString id, QString title) {
        QJsonObject payload;
        payload.insert("title", title);
        payload.insert("state", stateObject(id));
        sendEvent("room", id, payload);
    });
    connect(adapter_, &RuntimeAdapter::commandSent, this,
            [this](QString id, QString command) {
        QJsonObject payload;
        payload.insert("command", command);
        sendEvent("command", id, payload);
    });
    connect(adapter_, &RuntimeAdapter::scriptOutput, this,
            [this](QString id, QString text) {
        QJsonObject payload;
        payload.insert("text", text);
        sendEvent("script", id, payload);
    });
    connect(adapter_, &RuntimeAdapter::characterConnected, this,
            [this](QString id) { sendEvent("connected", id, stateObject(id)); });
    connect(adapter_, &RuntimeAdapter::characterDisconnected, this,
            [this](QString id) { sendEvent("disconnected", id); });
    connect(adapter_, &RuntimeAdapter::scriptFinished, this,
            [this](QString id, bool success, QString error) {
        QJsonObject payload;
        payload.insert("success", success);
        if (!error.isEmpty()) {
            payload.insert("error", error);
        }
        sendEvent("script_finished", id, payload);
    });
    connect(adapter_, &RuntimeAdapter::scriptStopped, this,
            [this](QString id) { sendEvent("script_stopped", id); });
    connect(adapter_, &RuntimeAdapter::responseTransactionFinished, this,
            &EngineControlServer::finishResponseTransaction);
}

bool EngineControlServer::start(QString* error) {
    if (!server_->listen(QHostAddress::LocalHost, port_)) {
        if (error != nullptr) {
            *error = server_->errorString();
        }
        return false;
    }
    port_ = server_->serverPort();
    return true;
}

quint16 EngineControlServer::port() const {
    return port_;
}

qint64 EngineControlServer::queuedClientOutputBytes() const {
    qint64 total = 0;
    for (QTcpSocket* socket : inputBuffers_.keys()) {
        if (socket != nullptr) total += socket->bytesToWrite();
    }
    return total;
}

qint64 EngineControlServer::outputOverflowCount() const {
    return outputOverflowCount_;
}

qint64 EngineControlServer::maximumObservedClientOutputQueueBytes() const {
    return maximumObservedClientOutputQueueBytes_;
}

void EngineControlServer::acceptConnections() {
    while (server_->hasPendingConnections()) {
        QTcpSocket* socket = server_->nextPendingConnection();
        inputBuffers_.insert(socket, QByteArray());
        subscriptions_.insert(socket, QSet<QString>());
        subscriptionCharacters_.insert(socket, QSet<QString>());
        connect(socket, &QTcpSocket::readyRead, this, &EngineControlServer::readClient);
        connect(socket, &QTcpSocket::disconnected, this,
                &EngineControlServer::clientDisconnected);
        QJsonObject payload;
        payload.insert("port", static_cast<int>(port_));
        send(socket, QJsonObject{{"type", "ready"}, {"ok", true}, {"payload", payload}});
    }
}

void EngineControlServer::readClient() {
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    if (socket == nullptr) {
        return;
    }
    QByteArray& buffer = inputBuffers_[socket];
    buffer.append(socket->readAll());
    int newline = -1;
    while ((newline = buffer.indexOf('\n')) >= 0) {
        const QByteArray line = buffer.left(newline).trimmed();
        buffer.remove(0, newline + 1);
        if (!line.isEmpty()) {
            handleLine(socket, line);
        }
    }
}

void EngineControlServer::clientDisconnected() {
    removeClient(qobject_cast<QTcpSocket*>(sender()));
}

void EngineControlServer::handleLine(QTcpSocket* socket, const QByteArray& line) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        sendError(socket, QString(), "Invalid JSON request: " + parseError.errorString());
        return;
    }
    handleRequest(socket, document.object());
}

void EngineControlServer::handleRequest(QTcpSocket* socket, const QJsonObject& request) {
    const QString requestId = stringValue(request, "id");
    const QString operation = stringValue(request, "op").toLower();

    if (operation == "list") {
        QJsonArray characters;
        for (const QString& id : characterIds_) {
            QJsonObject character;
            character.insert("id", id);
            character.insert("state", stateObject(id));
            characters.append(character);
        }
        send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "result"},
                                 {"characters", characters}});
        return;
    }

    if (operation == "state") {
        const QString character = stringValue(request, "character");
        if (!characterIds_.contains(character)) {
            sendError(socket, requestId, "Unknown character: " + character);
            return;
        }
        send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "result"},
                                 {"character", character}, {"state", stateObject(character)}});
        return;
    }

    if (operation == "workflow-state") {
        send(socket, QJsonObject{{"id", requestId}, {"ok", true},
                                 {"type", "result"},
                                 {"workflow_state", adapter_->workflowState()}});
        return;
    }

    if (operation == "subscribe") {
        QSet<QString> events;
        const QJsonArray requested = request.value("events").toArray();
        for (const QJsonValue& value : requested) {
            events.insert(value.toString().trimmed().toLower());
        }
        subscriptions_[socket] = events;
        QSet<QString> characters;
        for (const QJsonValue& value : request.value("characters").toArray()) {
            characters.insert(value.toString().trimmed());
        }
        subscriptionCharacters_[socket] = characters;
        send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "result"},
                                 {"subscribed", QJsonArray::fromStringList(events.values())},
                                 {"characters", QJsonArray::fromStringList(characters.values())}});
        return;
    }

    if (operation == "command") {
        const QString character = stringValue(request, "character");
        const QString command = stringValue(request, "command");
        if (!characterIds_.contains(character)) {
            sendError(socket, requestId, "Unknown character: " + character);
            return;
        }
        if (command.isEmpty()) {
            sendError(socket, requestId, "Command cannot be empty.");
            return;
        }
        const QString waitKind = stringValue(request, "wait").toLower();
        if (waitKind != QString() && waitKind != "none" && waitKind != "prompt"
                && waitKind != "text" && waitKind != "room") {
            sendError(socket, requestId, "Unsupported wait type: " + waitKind);
            return;
        }
        if (waitKind == "text" && stringValue(request, "match").isEmpty()) {
            sendError(socket, requestId, "Text wait requires a non-empty match.");
            return;
        }
        if (waitKind.isEmpty() || waitKind == "none") {
            if (!adapter_->submitCommand(character, command, CommandSource::Control)) {
                sendError(socket, requestId, "Command could not be queued.");
                return;
            }
            send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "accepted"},
                                     {"character", character}});
            return;
        }

        QList<ResponsePattern> patterns;
        ResponseTransactionOptions options;
        options.timeoutMs = qBound(100, request.value("timeout_ms").toInt(10000), 3600000);
        options.dispatchTimeoutMs = options.timeoutMs;
        if (waitKind == "prompt") {
            options.completeOnPrompt = true;
        } else if (waitKind == "room") {
            options.completeOnRoom = true;
        } else {
            options.scope = ResponseMatchScope::Buffer;
            ResponsePattern pattern;
            pattern.pattern = QRegularExpression::escape(stringValue(request, "match"));
            pattern.options.caseInsensitive = true;
            patterns.append(pattern);
        }

        QString error;
        const qint64 transactionId = adapter_->submitCommandResponse(
            character, command, patterns, options, &error, CommandSource::Control);
        if (transactionId == 0) {
            sendError(socket, requestId,
                      error.isEmpty() ? QStringLiteral("Command could not be queued.") : error);
            return;
        }
        ResponseWaiter waiter;
        waiter.requestId = requestId;
        waiter.socket = socket;
        waiter.character = character;
        waiter.kind = waitKind;
        responseWaiters_[character].insert(transactionId, waiter);
        return;
    }

    if (operation == "run") {
        const QString character = stringValue(request, "character");
        const QString path = stringValue(request, "script");
        if (!characterIds_.contains(character)) {
            sendError(socket, requestId, "Unknown character: " + character);
            return;
        }
        QString error;
        if (!adapter_->runScript(character, path, &error)) {
            sendError(socket, requestId, error);
            return;
        }
        send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "accepted"},
                                 {"character", character}});
        return;
    }

    if (operation == "gear-detect") {
        const QString character = stringValue(request, "character");
        if (!characterIds_.contains(character)) {
            sendError(socket, requestId, "Unknown character: " + character);
            return;
        }
        EngineSession* session = adapter_->session(character);
        if (session == nullptr) {
            sendError(socket, requestId, "No session for: " + character);
            return;
        }

        // Parentless: the detector lives on the session's thread
        // (threaded engines, 2026-08-31); configured before the move,
        // signals back to this server are queued automatically.
        auto* detector = new GearDetector(session);
        QStringList storageNouns;
        for (const QJsonValue& value : request.value("storage_nouns").toArray()) {
            storageNouns.append(value.toString());
        }
        QStringList ammoNouns;
        for (const QJsonValue& value : request.value("ammo_nouns").toArray()) {
            ammoNouns.append(value.toString());
        }
        detector->setExclusions(storageNouns, ammoNouns);
        QStringList craftingToolNouns;
        for (const QJsonValue& value :
             request.value("crafting_tool_nouns").toArray()) {
            craftingToolNouns.append(value.toString());
        }
        detector->setCraftingToolNouns(std::move(craftingToolNouns));
        detector->setVerificationEnabled(request.value("verify").toBool(false));

        // Hand ground truth comes from this character's authoritative
        // SessionState, the same source native scripts read.
        SessionState* sessionState = adapter_->state(character);
        if (sessionState != nullptr) {
            detector->setHandStateProvider([sessionState]() {
                GearDetector::HandState state;
                const auto right = sessionState->hand(QStringLiteral("right"));
                const auto left = sessionState->hand(QStringLiteral("left"));
                state.rightText = right.text;
                state.rightId = right.existId;
                state.leftText = left.text;
                state.leftId = left.existId;
                if (right.empty()) {
                    state.rightId.clear();
                }
                if (left.empty()) {
                    state.leftId.clear();
                }
                return state;
            });
        }

        QPointer<QTcpSocket> client(socket);
        connect(detector, &GearDetector::progress, this,
                [this, client, character](QString message) {
            if (client) {
                send(client, QJsonObject{{"type", "gear_progress"},
                                         {"character", character},
                                         {"message", message}});
            }
        });
        connect(detector, &GearDetector::finished, this,
                [this, client, requestId, character, detector](
                        GearConfiguration configuration, QStringList notes) {
            QJsonArray items;
            for (const GearConfigurationItem& item : configuration.items) {
                items.append(QJsonObject{{"description", item.description},
                                         {"adjective", item.adjective},
                                         {"noun", item.noun},
                                         {"category", item.category},
                                         {"belt", item.belt},
                                         {"container", item.containerDescription},
                                         {"exist_id", item.existId}});
            }
            QJsonArray belts;
            for (const GearConfigurationBelt& belt : configuration.belts) {
                belts.append(QJsonObject{{"name", belt.name},
                                         {"description", belt.description}});
            }
            if (client) {
                send(client, QJsonObject{{"id", requestId}, {"ok", true},
                                         {"type", "result"},
                                         {"character", character},
                                         {"items", items}, {"belts", belts},
                                         {"notes", QJsonArray::fromStringList(notes)}});
            }
            detector->deleteLater();
        });
        connect(detector, &GearDetector::failed, this,
                [this, client, requestId, detector](QString error) {
            if (client) sendError(client, requestId, error);
            detector->deleteLater();
        });

        detector->moveToThread(session->thread());
        // Queued start on the session's thread; a refusal arrives
        // through the failed() connection above.
        QMetaObject::invokeMethod(detector, "startAsync",
                                  Qt::QueuedConnection);
        return;
    }

    if (operation == "stop") {
        const QString character = stringValue(request, "character");
        if (!characterIds_.contains(character)) {
            sendError(socket, requestId, "Unknown character: " + character);
            return;
        }
        adapter_->stopScript(character);
        send(socket, QJsonObject{{"id", requestId}, {"ok", true}, {"type", "accepted"},
                                 {"character", character}});
        return;
    }

    sendError(socket, requestId, "Unknown operation: " + operation);
}

void EngineControlServer::send(QTcpSocket* socket, QJsonObject response) {
    if (socket == nullptr || socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    QByteArray encoded =
        QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n';
    if (encoded.size() > MaximumClientOutputQueueBytes) {
        ++outputOverflowCount_;
        if (!response.contains(QStringLiteral("id"))) {
            socket->abort();
            return;
        }
        const QJsonObject tooLarge{
            {QStringLiteral("id"), response.value(QStringLiteral("id"))},
            {QStringLiteral("ok"), false},
            {QStringLiteral("error_code"), QStringLiteral("response_too_large")},
            {QStringLiteral("error"),
             QStringLiteral("response exceeds client output limit")},
            {QStringLiteral("encoded_bytes"), static_cast<double>(encoded.size())},
            {QStringLiteral("maximum_bytes"), MaximumClientOutputQueueBytes}
        };
        encoded = QJsonDocument(tooLarge).toJson(QJsonDocument::Compact) + '\n';
    }
    const qint64 queued = socket->bytesToWrite();
    maximumObservedClientOutputQueueBytes_ = qMax(
        maximumObservedClientOutputQueueBytes_, queued);
    if (queued > MaximumClientOutputQueueBytes - encoded.size()) {
        ++outputOverflowCount_;
        socket->abort();
        return;
    }
    const qint64 accepted = socket->write(encoded);
    if (accepted != encoded.size()) {
        ++outputOverflowCount_;
        socket->abort();
        return;
    }
    socket->flush();
    maximumObservedClientOutputQueueBytes_ = qMax(
        maximumObservedClientOutputQueueBytes_, socket->bytesToWrite());
}

void EngineControlServer::sendError(QTcpSocket* socket, const QString& requestId,
                                    const QString& message) {
    send(socket, QJsonObject{{"id", requestId}, {"ok", false}, {"type", "error"},
                             {"error", message}});
}

void EngineControlServer::sendEvent(const QString& event, const QString& character,
                                    QJsonObject payload) {
    payload.insert("event", event);
    payload.insert("character", character);
    const QJsonObject message{{"type", "event"}, {"ok", true}, {"payload", payload}};
    for (QTcpSocket* socket : subscriptions_.keys()) {
        if (subscribed(socket, event, character)) {
            send(socket, message);
        }
    }
}

bool EngineControlServer::subscribed(QTcpSocket* socket, const QString& event,
                                     const QString& character) const {
    if (socket == nullptr) {
        return false;
    }
    const QSet<QString> events = subscriptions_.value(socket);
    const QSet<QString> characters = subscriptionCharacters_.value(socket);
    const bool characterMatches = characters.isEmpty() || characters.contains("*")
        || characters.contains(character);
    return characterMatches && (events.contains("*") || events.contains(event));
}

QJsonObject EngineControlServer::stateObject(const QString& character) const {
    QJsonObject result;
    const SessionState* state = adapter_->state(character);
    if (state == nullptr) {
        return result;
    }
    result.insert("connected", state->promptVisible());
    result.insert("prompt_visible", state->promptVisible());
    result.insert("script_running", adapter_->scriptRunning(character));
    result.insert("roundtime", state->roundtime());
    QJsonObject vitals;
    const QHash<QString, QString> vitalValues = state->vitals();
    for (auto iterator = vitalValues.constBegin(); iterator != vitalValues.constEnd();
         ++iterator) {
        vitals.insert(iterator.key(), iterator.value());
    }
    result.insert("vitals", vitals);
    QJsonObject statuses;
    const QHash<QString, QString> statusValues = state->statuses();
    for (auto iterator = statusValues.constBegin(); iterator != statusValues.constEnd();
         ++iterator) {
        statuses.insert(iterator.key(), iterator.value());
    }
    result.insert("statuses", statuses);
    result.insert("room_title", state->roomTitle());
    result.insert("room_number", state->roomNumber());
    result.insert("room_description", state->roomDescription());
    result.insert("room_objects", state->roomObjects());
    result.insert("room_players", state->roomPlayers());
    result.insert("room_exits", state->roomExits());
    result.insert("room_exit_directions",
                  QJsonArray::fromStringList(state->roomExitDirections()));
    result.insert("room_extra", state->roomExtra());
    result.insert("combat", state->combatText());
    result.insert("inventory", QJsonArray::fromStringList(state->inventory()));
    result.insert("container", QJsonArray::fromStringList(state->container()));
    result.insert("structured_state", DomainStateProjection::toJson(*state));
    result.insert("supervision", adapter_->supervisionState(character));
    return result;
}

QJsonObject EngineControlServer::responseObject(
        const ResponseTransactionResult& result) const {
    QString reason = QStringLiteral("pending");
    switch (result.reason) {
    case ResponseReason::Set: reason = QStringLiteral("set"); break;
    case ResponseReason::Match: reason = QStringLiteral("match"); break;
    case ResponseReason::Prompt: reason = QStringLiteral("prompt"); break;
    case ResponseReason::Room: reason = QStringLiteral("room"); break;
    case ResponseReason::Disconnected: reason = QStringLiteral("disconnected"); break;
    case ResponseReason::DataLoss: reason = QStringLiteral("data_loss"); break;
    case ResponseReason::Blocked: reason = QStringLiteral("blocked"); break;
    case ResponseReason::Timeout: reason = QStringLiteral("timeout"); break;
    case ResponseReason::RegexError: reason = QStringLiteral("regex_error"); break;
    case ResponseReason::InvalidPattern: reason = QStringLiteral("invalid_pattern"); break;
    case ResponseReason::Pending: break;
    }

    QJsonArray captures;
    for (int index = 0; index < result.captures.size(); ++index) {
        captures.append(result.captureMatched.value(index)
                        ? QJsonValue(result.captures.at(index)) : QJsonValue());
    }
    QJsonObject named;
    for (auto iterator = result.namedCaptures.constBegin();
         iterator != result.namedCaptures.constEnd(); ++iterator) {
        named.insert(iterator.key(), iterator.value());
    }

    QJsonObject response{
        {"reason", reason},
        {"transaction_id", result.transactionId},
        {"command_id", result.commandId},
        {"submission_sequence", result.submissionSequence},
        {"dispatch_sequence", result.dispatchSequence},
        {"ingress_fence_sequence", result.ingressFenceSequence},
        {"command_text", result.commandText},
        {"command_source", commandSourceName(result.commandSource)},
        {"command_source_id", result.commandSource},
        {"command_owner", result.commandOwner},
        {"start_sequence", result.startSequence},
        {"end_sequence", result.endSequence},
        {"pattern_index", result.patternIndex >= 0 ? result.patternIndex : -1},
        {"match", result.matchedText},
        {"captures", captures},
        {"named", named},
        {"lines", QJsonArray::fromStringList(result.diagnosticLines)},
        {"diagnostics_truncated", result.diagnosticsTruncated}
    };
    response.insert("regex_failure", nativeMatchFailureName(result.regexFailure));
    if (!result.error.isEmpty()) response.insert("error", result.error);
    return response;
}

void EngineControlServer::finishResponseTransaction(const QString& character,
                                                    qint64 transactionId) {
    // Only claim transactions this server started. Taking the result is
    // destructive — grabbing one that belongs to another consumer (the
    // gear detector, travel) starves that consumer forever.
    auto characterIterator = responseWaiters_.find(character);
    if (characterIterator == responseWaiters_.end()) return;
    auto waiterIterator = characterIterator.value().find(transactionId);
    if (waiterIterator == characterIterator.value().end()) return;

    ResponseTransactionResult result;
    if (!adapter_->takeResponseTransactionResult(character, transactionId, &result)) return;

    const ResponseWaiter waiter = waiterIterator.value();
    characterIterator.value().erase(waiterIterator);
    if (characterIterator.value().isEmpty()) responseWaiters_.erase(characterIterator);

    const ResponseJournal* journal = adapter_->responseJournal(character);
    const QString text = journal != nullptr
        ? journal->renderedTextBetween(result.startSequence, result.endSequence)
        : QString();
    const QJsonObject details = responseObject(result);
    const bool success = result.reason == ResponseReason::Match
        || result.reason == ResponseReason::Prompt || result.reason == ResponseReason::Room;
    QJsonObject response{
        {"id", waiter.requestId},
        {"ok", success},
        {"type", success ? QStringLiteral("result") : QStringLiteral("error")},
        {"wait", waiter.kind},
        {"reason", details.value("reason")},
        {"character", character},
        {"text", text},
        {"state", stateObject(character)},
        {"response", details}
    };
    if (!success) {
        QString error = result.error;
        if (error.isEmpty() && result.reason == ResponseReason::Timeout) {
            error = QStringLiteral("Timed out waiting for ") + waiter.kind + QLatin1Char('.');
        } else if (error.isEmpty() && result.reason == ResponseReason::Disconnected) {
            error = QStringLiteral("Disconnected while waiting for ") + waiter.kind + QLatin1Char('.');
        } else if (error.isEmpty()) {
            error = QStringLiteral("Command response failed while waiting for ")
                + waiter.kind + QLatin1Char('.');
        }
        response.insert("error", error);
    }
    send(waiter.socket, response);
}

void EngineControlServer::removeClient(QTcpSocket* socket) {
    if (socket == nullptr) {
        return;
    }
    inputBuffers_.remove(socket);
    subscriptions_.remove(socket);
    subscriptionCharacters_.remove(socket);
    for (auto characterIterator = responseWaiters_.begin();
         characterIterator != responseWaiters_.end();) {
        auto& waits = characterIterator.value();
        for (auto waiterIterator = waits.begin(); waiterIterator != waits.end();) {
            if (waiterIterator.value().socket == socket) {
                adapter_->cancelResponseTransaction(characterIterator.key(), waiterIterator.key());
                waiterIterator = waits.erase(waiterIterator);
            } else {
                ++waiterIterator;
            }
        }
        if (waits.isEmpty()) characterIterator = responseWaiters_.erase(characterIterator);
        else ++characterIterator;
    }
    socket->deleteLater();
}

} // namespace GrayEngine
