#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

#include "characterruntime.h"
#include "commandrouter.h"
#include "enginecontrolserver.h"
#include "enginesession.h"
#include "headlessconnection.h"
#include "parsersignalbridge.h"
#include "runtimeadapter.h"
#include "runtimecoordinator.h"

class EngineControlTest : public QObject {
    Q_OBJECT

private:
    static void send(QTcpSocket* socket, const QJsonObject& request) {
        socket->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        QVERIFY(socket->waitForBytesWritten(1000));
    }

    static bool receive(QTcpSocket* socket, QJsonObject* response) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 1000) {
            QCoreApplication::processEvents();
            if (socket->bytesAvailable() == 0) {
                socket->waitForReadyRead(10);
            }
            if (socket->bytesAvailable() > 0) {
                break;
            }
        }
        if (socket->bytesAvailable() == 0) return false;
        const QByteArray line = socket->readLine().trimmed();
        if (line.isEmpty()) {
            return false;
        }
        *response = QJsonDocument::fromJson(line).object();
        return true;
    }

    static bool receiveType(QTcpSocket* socket, const QString& type, QJsonObject* response) {
        QJsonObject candidate;
        for (int attempt = 0; attempt < 16; ++attempt) {
            if (!receive(socket, &candidate)) {
                return false;
            }
            if (candidate.value("type").toString() == type) {
                *response = candidate;
                return true;
            }
        }
        return false;
    }

private slots:
    void exposesCoordinatorWorkflowStateWithoutCharacterDuplication() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::RuntimeAdapter adapter(&coordinator);
        GrayEngine::CharacterRuntime* jang = adapter.addCharacter("Jang");
        GrayEngine::CharacterRuntime* luxur = adapter.addCharacter("Luxur");
        QVERIFY(jang != nullptr);
        QVERIFY(luxur != nullptr);

        QString error;
        QVERIFY2(jang->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        QVERIFY2(luxur->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const GrayEngine::WorkflowOwnerIdentity jangOwner =
            coordinator.workflowOwner("Jang", jang->session()->activeScriptId());
        const GrayEngine::WorkflowOwnerIdentity luxurOwner =
            coordinator.workflowOwner("Luxur", luxur->session()->activeScriptId());
        const GrayEngine::WorkflowLeaseAcquireResult acquired =
            coordinator.workflowLeases()->acquire(
                "collection", jangOwner, QDateTime::currentMSecsSinceEpoch(), 10000);
        QVERIFY(acquired.acquired);
        QCOMPARE(coordinator.sendWorkflowMessage(
                     "Luxur", luxur->session()->activeScriptId(),
                     "Jang", "handoff ready", 10000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);

        GrayEngine::EngineControlServer server(
            &adapter, QStringList() << "Jang" << "Luxur", 0);
        QVERIFY2(server.start(&error), qPrintable(error));
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(1000));
        QJsonObject response;
        QVERIFY(receive(&client, &response));

        send(&client, QJsonObject{{"id", "workflow"},
                                  {"op", "workflow-state"}});
        QVERIFY(receive(&client, &response));
        QVERIFY(response.value("ok").toBool());
        const QJsonObject workflow = response.value("workflow_state").toObject();
        QCOMPARE(workflow.value("schema_version").toInt(), 1);
        QCOMPARE(workflow.value("counts").toObject()
                     .value("active_leases").toInt(), 1);
        QCOMPARE(workflow.value("counts").toObject()
                     .value("pending_messages").toInt(), 1);
        QCOMPARE(workflow.value("pending_messages").toArray().first().toObject()
                     .value("text").toString(), QString("handoff ready"));

        send(&client, QJsonObject{{"id", "character"}, {"op", "state"},
                                  {"character", "Jang"}});
        QVERIFY(receive(&client, &response));
        QVERIFY(!response.value("state").toObject().contains("workflow_state"));

        jang->session()->stopScript();
        luxur->session()->stopScript();
    }

    void listsCharactersSubscribesAndCapturesPromptBoundaries() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::RuntimeAdapter adapter(&coordinator);
        GrayEngine::CharacterRuntime* runtime = adapter.addCharacter("one");
        QVERIFY(runtime != nullptr);

        QTcpServer gameServer;
        QVERIFY(gameServer.listen(QHostAddress::LocalHost));
        runtime->connection()->open(QStringLiteral("127.0.0.1"), gameServer.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(gameServer.hasPendingConnections(), 1000);
        QTcpSocket* gamePeer = gameServer.nextPendingConnection();
        QVERIFY(gamePeer != nullptr);

        GrayEngine::EngineControlServer server(&adapter, QStringList() << "one", 0);
        QString error;
        QVERIFY2(server.start(&error), qPrintable(error));

        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(1000));
        QJsonObject response;
        QVERIFY(receive(&client, &response));
        QCOMPARE(response.value("type").toString(), QString("ready"));

        send(&client, QJsonObject{{"id", "list"}, {"op", "list"}});
        QVERIFY(receive(&client, &response));
        const QJsonObject list = response;
        QVERIFY(list.value("ok").toBool());
        QCOMPARE(list.value("characters").toArray().size(), 1);
        QCOMPARE(list.value("characters").toArray().first().toObject().value("id").toString(),
                 QString("one"));

        send(&client, QJsonObject{{"id", "state"}, {"op", "state"}, {"character", "one"}});
        QVERIFY(receive(&client, &response));
        QVERIFY(response.value("ok").toBool());
        const QJsonObject state = response.value("state").toObject();
        QVERIFY(state.contains("prompt_visible"));
        QVERIFY(state.contains("vitals"));
        QVERIFY(state.contains("statuses"));
        QVERIFY(state.contains("room_exit_directions"));
        QVERIFY(state.contains("structured_state"));
        QVERIFY(state.contains("supervision"));
        const QJsonObject structured = state.value("structured_state").toObject();
        QCOMPARE(structured.value("schema_version").toInt(), 1);
        QCOMPARE(structured.value("sequence").toDouble(), 0.0);
        QCOMPARE(structured.value("inventory").toObject().value("kind").toString(),
                 QString("inventory"));
        QCOMPARE(state.value("connected").toBool(), false);
        QCOMPARE(state.value("room_exit_directions").toArray().size(), 0);
        const QJsonObject idleSupervision = state.value("supervision").toObject();
        QCOMPARE(idleSupervision.value("schema_version").toInt(), 1);
        QCOMPARE(idleSupervision.value("active_script_id").toDouble(), 0.0);
        QCOMPARE(idleSupervision.value("scripts").toArray().size(), 0);
        QCOMPARE(idleSupervision.value("leases").toArray().size(), 0);
        QVERIFY(!idleSupervision.value("lane").toObject()
                     .value("waiting_for_completion").toBool());

        QVERIFY2(runtime->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        send(&client, QJsonObject{{"id", "supervision"}, {"op", "state"},
                                  {"character", "one"}});
        QVERIFY(receive(&client, &response));
        const QJsonObject activeSupervision = response.value("state").toObject()
                                                  .value("supervision").toObject();
        QCOMPARE(activeSupervision.value("active_script_id").toDouble(), 1.0);
        QCOMPARE(activeSupervision.value("scripts").toArray().size(), 1);
        QCOMPARE(activeSupervision.value("scripts").toArray().first().toObject()
                     .value("owner").toString(), QStringLiteral("script:1"));
        runtime->session()->stopScript();

        send(&client, QJsonObject{{"id", "sub"}, {"op", "subscribe"},
                                  {"events", QJsonArray() << "raw"},
                                  {"characters", QJsonArray() << "one"}});
        QVERIFY(receive(&client, &response));
        QVERIFY(response.value("ok").toBool());
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray("ambient")),
                                          Q_ARG(bool, false)));
        QVERIFY(receive(&client, &response));
        const QJsonObject event = response;
        QCOMPARE(event.value("type").toString(), QString("event"));
        QCOMPARE(event.value("payload").toObject().value("event").toString(), QString("raw"));
        QCOMPARE(event.value("payload").toObject().value("text").toString(), QString("ambient"));

        send(&client, QJsonObject{{"id", "cmd"}, {"op", "command"}, {"character", "one"},
                                  {"command", "look"}, {"wait", "prompt"},
                                  {"timeout_ms", 1000}});
        QCoreApplication::processEvents();
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray()),
                                          Q_ARG(bool, true)));
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()),
                 QStringLiteral("info\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray(
                                              "Name: One Guild: Commoner Circle: 1")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray()),
                                          Q_ARG(bool, true)));
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()),
                 QStringLiteral("exp all 0\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray(
                                              "Athletics: 600 12% thoughtful (4/34)")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray()),
                                          Q_ARG(bool, true)));
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()),
                 QStringLiteral("ability\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray(
                                              "You have no abilities.")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray()),
                                          Q_ARG(bool, true)));
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()),
                 QStringLiteral("exp mods\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray(
                                              "+0 Athletics")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray()),
                                          Q_ARG(bool, true)));
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()), QStringLiteral("look\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray("room output")),
                                          Q_ARG(bool, true)));
        QVERIFY(receiveType(&client, "result", &response));
        const QJsonObject result = response;
        QVERIFY(result.value("ok").toBool());
        QCOMPARE(result.value("type").toString(), QString("result"));
        QCOMPARE(result.value("reason").toString(), QString("prompt"));
        QCOMPARE(result.value("text").toString(), QString("room output\n"));
        const QJsonObject promptDetails = result.value("response").toObject();
        QVERIFY(promptDetails.value("command_id").toDouble() > 0);
        QVERIFY(promptDetails.value("dispatch_sequence").toDouble()
                > promptDetails.value("submission_sequence").toDouble());

        send(&client, QJsonObject{{"id", "text"}, {"op", "command"},
                                  {"character", "one"}, {"command", "paths"},
                                  {"wait", "text"}, {"match", "obvious paths:"},
                                  {"timeout_ms", 1000}});
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(gamePeer->bytesAvailable() > 0, 1000);
        QCOMPARE(QString::fromUtf8(gamePeer->readAll()), QStringLiteral("paths\r\n"));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray("Obvious ")),
                                          Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(runtime->connection()->parserBridge(), "onText",
                                          Qt::DirectConnection,
                                          Q_ARG(QByteArray, QByteArray("Paths:")),
                                          Q_ARG(bool, false)));
        QVERIFY(receiveType(&client, "result", &response));
        QCOMPARE(response.value("id").toString(), QString("text"));
        QCOMPARE(response.value("reason").toString(), QString("match"));
        QCOMPARE(response.value("text").toString(),
                 QString("Obvious \nPaths:\n"));
        QCOMPARE(response.value("response").toObject().value("match").toString(),
                 QString("Obvious Paths:"));
        QCOMPARE(response.value("response").toObject().value("command_source").toString(),
                 QString("control"));
        QCOMPARE(response.value("response").toObject().value("command_owner").toString(),
                 QString("control"));
    }

    void cancelsACommandThatTimesOutBeforeDispatch() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::RuntimeAdapter adapter(&coordinator);
        GrayEngine::CharacterRuntime* runtime = adapter.addCharacter("one");
        QVERIFY(runtime != nullptr);

        GrayEngine::EngineControlServer server(&adapter, QStringList() << "one", 0);
        QString error;
        QVERIFY2(server.start(&error), qPrintable(error));
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        QVERIFY(client.waitForConnected(1000));
        QJsonObject response;
        QVERIFY(receive(&client, &response));

        send(&client, QJsonObject{{"id", "timeout"}, {"op", "command"},
                                  {"character", "one"}, {"command", "look"},
                                  {"wait", "prompt"}, {"timeout_ms", 100}});
        QVERIFY(receiveType(&client, "error", &response));
        QCOMPARE(response.value("id").toString(), QString("timeout"));
        QCOMPARE(response.value("reason").toString(), QString("timeout"));
        QCOMPARE(response.value("response").toObject()
                     .value("dispatch_sequence").toDouble(), 0.0);
        QVERIFY(!runtime->router()->hasPending());
    }
};

QTEST_MAIN(EngineControlTest)
#include "tst_engine_control.moc"
