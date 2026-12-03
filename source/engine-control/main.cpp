#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QProcess>
#include <QTcpSocket>
#include <QHostAddress>
#include <QTextStream>
#include <QThread>

namespace {

bool connectToHost(QTcpSocket* socket, quint16 port, const QString& applicationDir,
                   bool autoStart, QString* error) {
    auto tryConnect = [&]() {
        socket->abort();
        socket->connectToHost(QHostAddress::LocalHost, port);
        return socket->waitForConnected(250);
    };

    for (int attempt = 0; attempt < 4; ++attempt) {
        if (tryConnect()) {
            return true;
        }
    }

    if (autoStart) {
        const QString hostPath = QDir(applicationDir).filePath("EngineHost.exe");
        const QString logPath = QDir(applicationDir).filePath("EngineHost.log");
        const QStringList arguments{
            "--profile", "default",
            "--bridge-port", QString::number(port),
            "--log", logPath
        };
        if (!QProcess::startDetached(hostPath, arguments, applicationDir)) {
            if (error != nullptr) {
                *error = "Could not auto-start EngineHost: " + hostPath;
            }
            return false;
        }
        for (int attempt = 0; attempt < 40; ++attempt) {
            if (tryConnect()) {
                return true;
            }
            QThread::msleep(250);
        }
    }

    if (error != nullptr) {
        *error = "Could not connect to EngineHost on 127.0.0.1:" + QString::number(port);
    }
    return false;
}

bool readResponse(QTcpSocket* socket, const QString& requestId, int timeoutMilliseconds,
                  QByteArray* buffer, QList<QJsonObject>* events, QJsonObject* response,
                  QString* error) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMilliseconds) {
        if (!socket->waitForReadyRead(qMax(1, timeoutMilliseconds - static_cast<int>(timer.elapsed())))) {
            continue;
        }
        buffer->append(socket->readAll());
        int newline = -1;
        while ((newline = buffer->indexOf('\n')) >= 0) {
            const QByteArray line = buffer->left(newline).trimmed();
            buffer->remove(0, newline + 1);
            if (line.isEmpty()) {
                continue;
            }
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
                continue;
            }
            const QJsonObject object = document.object();
            if (object.value("type").toString() == "event") {
                if (events != nullptr) {
                    events->append(object);
                }
                continue;
            }
            if (object.value("type").toString() == "ready") {
                continue;
            }
            if (object.value("id").toString() != requestId) {
                continue;
            }
            *response = object;
            return true;
        }
    }
    if (error != nullptr) {
        *error = "Timed out waiting for EngineHost response.";
    }
    return false;
}

bool request(QTcpSocket* socket, QJsonObject object, int timeoutMilliseconds,
             QByteArray* buffer, QList<QJsonObject>* events, QJsonObject* response,
             QString* error) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    if (socket->write(line) != line.size() || !socket->waitForBytesWritten(1000)) {
        if (error != nullptr) {
            *error = "Could not send request to EngineHost.";
        }
        return false;
    }
    return readResponse(socket, object.value("id").toString(), timeoutMilliseconds,
                        buffer, events, response, error);
}

void printResponse(QTextStream& output, const QJsonObject& response) {
    if (!response.value("ok").toBool()) {
        output << "ERROR: " << response.value("error").toString() << '\n';
        return;
    }
    const QString character = response.value("character").toString();
    const QString text = response.value("text").toString();
    if (!character.isEmpty()) {
        output << '[' << character << "]\n";
    }
    if (!text.isEmpty()) {
        output << text;
        if (!text.endsWith('\n')) {
            output << '\n';
        }
    }
    const QJsonObject state = response.value("state").toObject();
    if (!state.value("room_title").toString().isEmpty()) {
        output << "Room: " << state.value("room_title").toString() << '\n';
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName("EngineCtl");
    QCoreApplication::setApplicationVersion("0.1.54");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "Small local client for the persistent GrayDR EngineHost bridge.");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption characterOption({"c", "character"}, "Character ID.", "id");
    QCommandLineOption allOption("all", "Run the command once for every saved character.");
    QCommandLineOption waitOption("wait", "Wait for prompt, room, text, or none.",
                                  "kind", "prompt");
    QCommandLineOption matchOption("match", "Text required when --wait text is used.",
                                   "text");
    QCommandLineOption timeoutOption({"t", "timeout"}, "Response timeout in milliseconds.",
                                      "milliseconds", "10000");
    QCommandLineOption portOption({"p", "port"}, "Local EngineHost bridge port.",
                                   "port", "17890");
    QCommandLineOption noStartOption("no-start", "Do not auto-start EngineHost if unavailable.");
    QCommandLineOption listOption("list", "List connected engine characters.");
    QCommandLineOption stateOption("state", "Show state for one character.");
    QCommandLineOption workflowStateOption(
        "workflow-state", "Show coordinator-global workflow diagnostics.");
    QCommandLineOption runOption({"r", "run"},
                                  "Run this Lua script on the selected character(s).",
                                  "path");
    QCommandLineOption stopOption("stop",
                                  "Stop the Lua script on the selected character(s).");
    parser.addOption(characterOption);
    parser.addOption(allOption);
    parser.addOption(waitOption);
    parser.addOption(matchOption);
    parser.addOption(timeoutOption);
    parser.addOption(portOption);
    parser.addOption(noStartOption);
    parser.addOption(listOption);
    parser.addOption(stateOption);
    parser.addOption(workflowStateOption);
    parser.addOption(runOption);
    parser.addOption(stopOption);
    parser.addPositionalArgument("command", "Game command to send.");
    parser.process(application);

    bool portOk = false;
    const int portValue = parser.value(portOption).toInt(&portOk);
    bool timeoutOk = false;
    const int timeout = parser.value(timeoutOption).toInt(&timeoutOk);
    if (!portOk || portValue < 1 || portValue > 65535 || !timeoutOk || timeout < 100) {
        QTextStream(stderr) << "Invalid port or timeout.\n";
        return 1;
    }

    QTcpSocket socket;
    QString connectionError;
    if (!connectToHost(&socket, static_cast<quint16>(portValue),
                       QCoreApplication::applicationDirPath(),
                       !parser.isSet(noStartOption), &connectionError)) {
        QTextStream(stderr) << connectionError << '\n';
        return 1;
    }

    QTextStream output(stdout);
    QByteArray bridgeBuffer;
    QList<QJsonObject> pendingEvents;
    int requestNumber = 1;
    auto nextId = [&]() { return QString::number(requestNumber++); };
    auto sendRequest = [&](QJsonObject object, QJsonObject* response) {
        object.insert("id", nextId());
        QString error;
        if (!request(&socket, object, timeout, &bridgeBuffer, &pendingEvents,
                     response, &error)) {
            output << "ERROR: " << error << '\n';
            return false;
        }
        if (!response->value("ok").toBool()) {
            printResponse(output, *response);
            return false;
        }
        return true;
    };

    if (parser.isSet(listOption)) {
        QJsonObject response;
        if (!sendRequest(QJsonObject{{"op", "list"}}, &response)) return 1;
        for (const QJsonValue& value : response.value("characters").toArray()) {
            const QJsonObject character = value.toObject();
            const QJsonObject state = character.value("state").toObject();
            output << character.value("id").toString() << " - "
                   << state.value("room_title").toString() << '\n';
        }
        return 0;
    }

    if (parser.isSet(stateOption)) {
        const QString character = parser.value(characterOption).trimmed();
        if (character.isEmpty()) {
            output << "--state requires --character.\n";
            return 1;
        }
        QJsonObject response;
        if (!sendRequest(QJsonObject{{"op", "state"}, {"character", character}}, &response)) {
            return 1;
        }
        output << QJsonDocument(response.value("state").toObject()).toJson(QJsonDocument::Indented);
        return 0;
    }

    if (parser.isSet(workflowStateOption)) {
        QJsonObject response;
        if (!sendRequest(QJsonObject{{"op", "workflow-state"}}, &response)) {
            return 1;
        }
        output << QJsonDocument(response.value("workflow_state").toObject())
                      .toJson(QJsonDocument::Indented);
        return 0;
    }

    auto selectedCharacters = [&]() {
        QStringList characters;
        if (parser.isSet(allOption)) {
            QJsonObject response;
            if (!sendRequest(QJsonObject{{"op", "list"}}, &response)) {
                return characters;
            }
            for (const QJsonValue& value : response.value("characters").toArray()) {
                characters.append(value.toObject().value("id").toString());
            }
            return characters;
        }
        const QString character = parser.value(characterOption).trimmed();
        if (!character.isEmpty()) {
            characters.append(character);
        }
        return characters;
    };

    if (parser.isSet(runOption) && parser.isSet(stopOption)) {
        output << "--run and --stop cannot be combined.\n";
        return 1;
    }

    if (parser.isSet(runOption)) {
        const QString scriptPath = parser.value(runOption).trimmed();
        if (scriptPath.isEmpty()) {
            output << "--run requires a Lua script path.\n";
            return 1;
        }
        if (!parser.positionalArguments().isEmpty()) {
            output << "--run cannot be combined with a game command.\n";
            return 1;
        }
        const QStringList characters = selectedCharacters();
        if (characters.isEmpty()) {
            output << "A character is required; use --character <id> or --all.\n";
            return 1;
        }
        QJsonArray events;
        events.append("script");
        events.append("script_finished");
        events.append("script_stopped");
        QJsonArray subscribedCharacters;
        for (const QString& character : characters) {
            subscribedCharacters.append(character);
        }
        QJsonObject response;
        if (!sendRequest(QJsonObject{{"op", "subscribe"}, {"events", events},
                                     {"characters", subscribedCharacters}}, &response)) {
            return 1;
        }
        for (const QString& character : characters) {
            if (!sendRequest(QJsonObject{{"op", "run"}, {"character", character},
                                         {"script", scriptPath}}, &response)) {
                return 1;
            }
        }

        QStringList waiting = characters;
        auto printScriptEvents = [&]() {
            const QList<QJsonObject> eventsToPrint = pendingEvents;
            pendingEvents.clear();
            for (const QJsonObject& event : eventsToPrint) {
                const QJsonObject payload = event.value("payload").toObject();
                const QString character = payload.value("character").toString(
                    event.value("character").toString());
                const QString eventName = payload.value("event").toString();
                if (eventName == "script") {
                    output << '[' << character << "] "
                           << payload.value("text").toString() << '\n';
                } else if (eventName == "script_finished") {
                    if (payload.value("success").toBool()) {
                        output << '[' << character << "] Lua finished.\n";
                    } else {
                        output << '[' << character << "] Lua failed: "
                               << payload.value("error").toString() << '\n';
                    }
                    waiting.removeAll(character);
                } else if (eventName == "script_stopped") {
                    output << '[' << character << "] Lua stopped.\n";
                    waiting.removeAll(character);
                }
            }
        };

        QElapsedTimer scriptTimer;
        scriptTimer.start();
        while (!waiting.isEmpty() && scriptTimer.elapsed() < timeout) {
            printScriptEvents();
            if (waiting.isEmpty()) {
                break;
            }
            const int remaining = timeout - static_cast<int>(scriptTimer.elapsed());
            if (!socket.waitForReadyRead(qMax(1, remaining))) {
                continue;
            }
            bridgeBuffer.append(socket.readAll());
            int newline = -1;
            while ((newline = bridgeBuffer.indexOf('\n')) >= 0) {
                const QByteArray line = bridgeBuffer.left(newline).trimmed();
                bridgeBuffer.remove(0, newline + 1);
                if (line.isEmpty()) {
                    continue;
                }
                QJsonParseError parseError;
                const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
                if (parseError.error == QJsonParseError::NoError
                        && document.isObject()
                        && document.object().value("type").toString() == "event") {
                    pendingEvents.append(document.object());
                }
            }
        }
        printScriptEvents();
        if (!waiting.isEmpty()) {
            output << "Timed out waiting for Lua completion: "
                   << waiting.join(", ") << '\n';
            return 1;
        }
        return 0;
    }

    if (parser.isSet(stopOption)) {
        if (!parser.positionalArguments().isEmpty()) {
            output << "--stop cannot be combined with a game command.\n";
            return 1;
        }
        const QStringList characters = selectedCharacters();
        if (characters.isEmpty()) {
            output << "A character is required; use --character <id> or --all.\n";
            return 1;
        }
        QJsonObject response;
        for (const QString& character : characters) {
            if (!sendRequest(QJsonObject{{"op", "stop"}, {"character", character}},
                             &response)) {
                return 1;
            }
            output << '[' << character << "] Lua stop requested.\n";
        }
        return 0;
    }

    const QString command = parser.positionalArguments().join(' ').trimmed();
    if (command.isEmpty()) {
        output << "Provide a game command, --list, --state --character <id>, "
                  "or --workflow-state.\n";
        return 1;
    }

    const QStringList characters = selectedCharacters();
    if (characters.isEmpty()) {
        output << "A character is required; use --character <id> or --all.\n";
        return 1;
    }

    const QString waitKind = parser.value(waitOption).trimmed().toLower();
    const QString match = parser.value(matchOption);
    if (waitKind == "text" && match.isEmpty()) {
        output << "--wait text requires --match.\n";
        return 1;
    }
    for (const QString& character : characters) {
        QJsonObject requestObject{{"op", "command"}, {"character", character},
                                  {"command", command}, {"wait", waitKind},
                                  {"timeout_ms", timeout}};
        if (!match.isEmpty()) {
            requestObject.insert("match", match);
        }
        QJsonObject response;
        if (!sendRequest(requestObject, &response)) {
            return 1;
        }
        printResponse(output, response);
    }
    return 0;
}
