#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QTextStream>

#include <memory>

#include "characterruntime.h"
#include "enginecontrolserver.h"
#include "enginesession.h"
#include "runtimeadapter.h"
#include "runtimecoordinator.h"

namespace {

constexpr int ProbeBytes = 8 * 1024 * 1024;
constexpr int BurstCount = 256;
constexpr int BurstPayloadBytes = ProbeBytes / BurstCount;

bool receiveJsonLine(QTcpSocket* socket, QJsonObject* object) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 1000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (socket->canReadLine()) break;
        socket->waitForReadyRead(10);
    }
    if (!socket->canReadLine()) return false;
    *object = QJsonDocument::fromJson(socket->readLine()).object();
    return !object->isEmpty();
}

int runOutputProbe(const QString& name) {
    const bool burst = name.endsWith(QStringLiteral("-burst"));
    const bool fileSink = name.startsWith(QStringLiteral("file-"));
    const bool socketSink = name.startsWith(QStringLiteral("socket-"));
    if (!name.startsWith(QStringLiteral("direct-")) && !fileSink && !socketSink) {
        return 2;
    }

    GrayEngine::RuntimeCoordinator coordinator;
    GrayEngine::RuntimeAdapter adapter(&coordinator);
    GrayEngine::CharacterRuntime* runtime = adapter.addCharacter(QStringLiteral("probe"));
    if (!runtime) return 3;

    int signalCount = 0;
    qint64 signalCharacters = 0;
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::scriptOutput,
                     [&](const QString&, const QString& text) {
        ++signalCount;
        signalCharacters += text.size();
    });

    QTemporaryFile outputFile;
    QTextStream outputStream;
    if (fileSink) {
        if (!outputFile.open()) return 4;
        outputStream.setDevice(&outputFile);
        QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::scriptOutput,
                         [&](const QString&, const QString& text) {
            outputStream << "[probe] [Lua] " << text << '\n';
            outputStream.flush();
        });
    }

    std::unique_ptr<GrayEngine::EngineControlServer> controlServer;
    QTcpSocket controlClient;
    if (socketSink) {
        controlServer.reset(new GrayEngine::EngineControlServer(
            &adapter, QStringList() << QStringLiteral("probe"), 0));
        QString error;
        if (!controlServer->start(&error)) return 5;
        controlClient.connectToHost(QHostAddress::LocalHost, controlServer->port());
        if (!controlClient.waitForConnected(1000)) return 6;
        QJsonObject response;
        if (!receiveJsonLine(&controlClient, &response)) return 7;
        const QJsonObject subscription{
            {QStringLiteral("id"), QStringLiteral("sub")},
            {QStringLiteral("op"), QStringLiteral("subscribe")},
            {QStringLiteral("events"), QJsonArray() << QStringLiteral("script")},
            {QStringLiteral("characters"), QJsonArray() << QStringLiteral("probe")}
        };
        controlClient.write(
            QJsonDocument(subscription).toJson(QJsonDocument::Compact) + '\n');
        if (!controlClient.waitForBytesWritten(1000)) return 8;
        if (!receiveJsonLine(&controlClient, &response) || !response.value("ok").toBool()) {
            return 9;
        }
        // Deliberately stop reading here. The server-side queue is the measured
        // backpressure signal.
    }

    const int expectedCharacters = ProbeBytes;
    const QString script = burst
        ? QStringLiteral(
              "local p=string.rep('x',%1); for i=1,%2 do dr.log(p) end")
              .arg(BurstPayloadBytes).arg(BurstCount)
        : QStringLiteral("dr.log(string.rep('x',%1))").arg(expectedCharacters);
    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool success = runtime->session()->run(script, &error);
    const qint64 elapsedMs = timer.elapsed();

    const qint64 queuedSocketBytes = controlServer
        ? controlServer->queuedClientOutputBytes() : 0;
    const qint64 socketOverflows = controlServer
        ? controlServer->outputOverflowCount() : 0;
    const qint64 maximumSocketQueueBytes = controlServer
        ? controlServer->maximumObservedClientOutputQueueBytes() : 0;
    const qint64 clientAvailableBytes = controlClient.bytesAvailable();
    const qint64 fileBytes = fileSink ? outputFile.size() : 0;
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "output-probe|case=" << name
           << "|elapsed_ms=" << elapsedMs
           << "|success=" << (success ? 1 : 0)
           << "|signals=" << signalCount
           << "|signal_characters=" << signalCharacters
           << "|file_bytes=" << fileBytes
           << "|queued_socket_bytes=" << queuedSocketBytes
           << "|socket_overflows=" << socketOverflows
           << "|maximum_socket_queue_bytes=" << maximumSocketQueueBytes
           << "|client_available_bytes=" << clientAvailableBytes
           << "|error=" << error << '\n';
    report.flush();

    if (!burst) {
        if (success || signalCount != 0 || signalCharacters != 0 ||
            !error.contains(QStringLiteral("dr.log output exceeds"))) return 10;
        return 0;
    }
    if (!success || signalCount != BurstCount ||
        signalCharacters != expectedCharacters) return 11;
    if (fileSink && fileBytes < expectedCharacters) return 12;
    if (socketSink && (socketOverflows < 1 ||
        maximumSocketQueueBytes >
            GrayEngine::EngineControlServer::MaximumClientOutputQueueBytes)) return 13;
    return 0;
}

} // namespace

class EngineLuaOutputSafetyTest : public QObject {
    Q_OBJECT

private slots:
    void measuresLargeOutputPathsInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("direct-single"),
            QStringLiteral("direct-burst"),
            QStringLiteral("file-single"),
            QStringLiteral("file-burst"),
            QStringLiteral("socket-single"),
            QStringLiteral("socket-burst")
        };
        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--output-probe"), name});
            QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
            const bool finished = process.waitForFinished(10000);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
            }
            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote() << output;
            QVERIFY2(finished,
                     qPrintable(QStringLiteral("output probe %1 exceeded 10 seconds")
                                    .arg(name)));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("output-probe|case=%1|").arg(name)),
                     qPrintable(output));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--output-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runOutputProbe(arguments.at(probeIndex + 1));
    }

    EngineLuaOutputSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_lua_output_safety.moc"
