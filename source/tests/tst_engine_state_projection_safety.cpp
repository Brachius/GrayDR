#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTcpSocket>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "characterruntime.h"
#include "domainstate.h"
#include "enginecontrolserver.h"
#include "enginesession.h"
#include "luaengine.h"
#include "runtimeadapter.h"
#include "runtimecoordinator.h"
#include "sessionstate.h"

namespace {

constexpr int ChildTimeoutMs = 10000;

struct MemorySample {
    quint64 privateBytes = 0;
    quint64 peakWorkingSetBytes = 0;
};

MemorySample processMemory() {
    MemorySample sample;
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters;
    ZeroMemory(&counters, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters))) {
        sample.privateBytes = static_cast<quint64>(counters.PrivateUsage);
        sample.peakWorkingSetBytes =
            static_cast<quint64>(counters.PeakWorkingSetSize);
    }
#endif
    return sample;
}

quint64 nonNegativeDelta(quint64 after, quint64 before) {
    return after >= before ? after - before : 0;
}

QStringList makeItems(QString prefix, int count) {
    QStringList items;
    items.reserve(count);
    const QString suffix(56, QLatin1Char('x'));
    for (int index = 0; index < count; ++index) {
        items.append(QStringLiteral("%1-%2-%3")
                         .arg(prefix)
                         .arg(index, 7, 10, QLatin1Char('0'))
                         .arg(suffix));
    }
    return items;
}

void populateState(GrayEngine::SessionState* state, int inventoryItems,
                   int containerItems) {
    state->setRoomTitle(QStringLiteral("[Synthetic Projection Room]"));
    state->setRoomNumber(QStringLiteral("999999"));
    state->setRoomDescription(QString(4096, QLatin1Char('r')));
    state->setRoomObjects(QString(2048, QLatin1Char('o')));
    state->setInventory(makeItems(QStringLiteral("inventory"), inventoryItems));
    state->markInventoryObserved(100, QStringLiteral("synthetic"), true);
    state->setContainer(makeItems(QStringLiteral("container"), containerItems));
    state->markContainerObserved(101, QStringLiteral("synthetic"), true);
    for (int index = 0; index < 32; ++index) {
        const QString vital = QStringLiteral("vital-%1").arg(index);
        state->setVital(vital, QString::number(index));
        state->markVitalObserved(vital, 102 + index,
                                 QStringLiteral("synthetic"));
        const QString status = QStringLiteral("status-%1").arg(index);
        state->setStatus(status, index % 2 == 0 ? QStringLiteral("y")
                                                : QStringLiteral("n"));
        state->markStatusObserved(status, 200 + index,
                                  QStringLiteral("synthetic"));
    }
}

bool receiveJsonLine(QTcpSocket* socket, QJsonObject* object, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (socket->canReadLine()) break;
        if (socket->state() == QAbstractSocket::UnconnectedState) return false;
        socket->waitForReadyRead(10);
    }
    if (!socket->canReadLine()) return false;
    *object = QJsonDocument::fromJson(socket->readLine()).object();
    return !object->isEmpty();
}

int runProbe(const QString& name) {
    const bool pressure = name.endsWith(QStringLiteral("-pressure"));
    int inventoryItems = 0;
    int containerItems = 0;
    if (name.startsWith(QStringLiteral("domain-")) ||
        name.startsWith(QStringLiteral("lua-state-"))) {
        inventoryItems = pressure ? 10000 : 500;
        containerItems = inventoryItems;
    } else if (name.startsWith(QStringLiteral("lua-inventory-"))) {
        inventoryItems = pressure ? 100000 : 1000;
    } else if (name == QStringLiteral("lua-search-pressure")) {
        inventoryItems = 250000;
    } else if (name.startsWith(QStringLiteral("control-"))) {
        inventoryItems = pressure ? 5000 : 500;
        containerItems = inventoryItems;
    } else {
        return 2;
    }

    GrayEngine::SessionState directState;
    GrayEngine::RuntimeCoordinator coordinator;
    GrayEngine::RuntimeAdapter adapter(&coordinator);
    GrayEngine::CharacterRuntime* runtime = nullptr;
    GrayEngine::SessionState* state = &directState;
    if (name.startsWith(QStringLiteral("control-"))) {
        runtime = adapter.addCharacter(QStringLiteral("projection"));
        if (runtime == nullptr) return 3;
        state = runtime->state();
    }
    populateState(state, inventoryItems, containerItems);

    const MemorySample before = processMemory();
    QElapsedTimer timer;
    timer.start();
    bool success = false;
    qint64 resultCount = -1;
    qint64 jsonBytes = 0;
    qint64 socketOverflows = 0;
    quint64 luaMemoryBytes = 0;
    quint64 peakLuaMemoryBytes = 0;
    bool recovered = true;
    QString errorCode;
    QString error;

    if (name.startsWith(QStringLiteral("domain-"))) {
        const QJsonObject projected = GrayEngine::DomainStateProjection::toJson(*state);
        jsonBytes = QJsonDocument(projected).toJson(QJsonDocument::Compact).size();
        resultCount = projected.value(QStringLiteral("inventory")).toObject()
                          .value(QStringLiteral("items")).toArray().size()
                    + projected.value(QStringLiteral("container")).toObject()
                          .value(QStringLiteral("items")).toArray().size();
        success = resultCount == inventoryItems + containerItems;
    } else if (name.startsWith(QStringLiteral("lua-"))) {
        GrayEngine::LuaEngine lua(nullptr, state);
        QStringList output;
        QObject::connect(&lua, &GrayEngine::LuaEngine::scriptOutput,
                         [&](const QString& text) { output.append(text); });
        QString source;
        if (name.startsWith(QStringLiteral("lua-state-"))) {
            source = QStringLiteral(
                "local s=dr.state(); dr.log(#s.inventory.items + #s.container.items)");
        } else if (name.startsWith(QStringLiteral("lua-inventory-"))) {
            source = QStringLiteral("local s=dr.state().inventory.items; dr.log(#s)");
        } else {
            source = QStringLiteral(
                "dr.log(tostring(dr.inventory_contains('needle-never-present')))");
        }
        success = lua.run(source, &error);
        if (!output.isEmpty()) {
            resultCount = output.constLast() == QStringLiteral("false")
                ? 0 : output.constLast().toLongLong();
        }
        luaMemoryBytes = lua.luaMemoryBytes();
        peakLuaMemoryBytes = lua.peakLuaMemoryBytes();
    } else {
        GrayEngine::EngineControlServer server(
            &adapter, QStringList() << QStringLiteral("projection"), 0);
        if (!server.start(&error)) return 4;
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.port());
        if (!client.waitForConnected(1000)) return 5;
        QJsonObject response;
        if (!receiveJsonLine(&client, &response, 1000)) return 6;
        const QJsonObject request{
            {QStringLiteral("id"), QStringLiteral("state")},
            {QStringLiteral("op"), QStringLiteral("state")},
            {QStringLiteral("character"), QStringLiteral("projection")}
        };
        client.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        if (!client.waitForBytesWritten(1000)) return 7;
        const bool received = receiveJsonLine(&client, &response, 3000);
        success = received && response.value(QStringLiteral("ok")).toBool();
        if (success) {
            const QJsonObject returnedState = response.value(QStringLiteral("state")).toObject();
            resultCount = returnedState.value(QStringLiteral("inventory")).toArray().size()
                        + returnedState.value(QStringLiteral("container")).toArray().size();
            jsonBytes = QJsonDocument(response).toJson(QJsonDocument::Compact).size();
        } else if (received) {
            errorCode = response.value(QStringLiteral("error_code")).toString();
            error = response.value(QStringLiteral("error")).toString();
        }
        socketOverflows = server.outputOverflowCount();
        if (!received && socketOverflows > 0) {
            error = QStringLiteral("control output overflow");
        }
        if (pressure) {
            const QJsonObject recoveryRequest{
                {QStringLiteral("id"), QStringLiteral("recovery")},
                {QStringLiteral("op"), QStringLiteral("workflow-state")}
            };
            client.write(QJsonDocument(recoveryRequest).toJson(QJsonDocument::Compact)
                         + '\n');
            recovered = client.waitForBytesWritten(1000)
                && receiveJsonLine(&client, &response, 1000)
                && response.value(QStringLiteral("ok")).toBool();
        }
    }

    const qint64 elapsedMs = timer.elapsed();
    const MemorySample after = processMemory();
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "projection-probe|case=" << name
           << "|inventory_items=" << inventoryItems
           << "|container_items=" << containerItems
           << "|elapsed_ms=" << elapsedMs
           << "|success=" << (success ? 1 : 0)
           << "|result_count=" << resultCount
           << "|json_bytes=" << jsonBytes
           << "|socket_overflows=" << socketOverflows
           << "|error_code=" << errorCode
           << "|recovered=" << (recovered ? 1 : 0)
           << "|lua_memory_bytes=" << luaMemoryBytes
           << "|peak_lua_memory_bytes=" << peakLuaMemoryBytes
           << "|private_delta_bytes="
           << nonNegativeDelta(after.privateBytes, before.privateBytes)
           << "|peak_working_set_delta_bytes="
           << nonNegativeDelta(after.peakWorkingSetBytes,
                               before.peakWorkingSetBytes)
           << "|error=" << error << '\n';
    report.flush();

    if (!pressure && (!success || resultCount != inventoryItems + containerItems)) {
        return 8;
    }
    if (name == QStringLiteral("lua-search-pressure") &&
        (!success || resultCount != 0)) return 9;
    if (name == QStringLiteral("control-pressure") &&
        (success || errorCode != QStringLiteral("response_too_large") ||
         socketOverflows < 1 || !recovered)) return 10;
    return 0;
}

int runSerializerBenchmark(int iterations) {
    if (iterations < 1 || iterations > 100000) return 2;

    constexpr int InventoryItems = 100;
    constexpr int ContainerItems = 20;
    constexpr int SkillCount = 60;

    GrayEngine::SessionState state;
    populateState(&state, InventoryItems, ContainerItems);
    for (int index = 0; index < SkillCount; ++index) {
        GrayEngine::SkillRecord skill;
        skill.name = QStringLiteral("Synthetic Skill %1").arg(index);
        skill.rank = 100 + index;
        skill.percent = index % 100;
        skill.mindstate = index % 35;
        if (!state.upsertSkill(skill, 300 + index,
                               QStringLiteral("serializer-benchmark"))) {
            return 3;
        }
    }

    GrayEngine::LuaEngine lua(nullptr, &state);
    QStringList output;
    QObject::connect(&lua, &GrayEngine::LuaEngine::scriptOutput,
                     [&](const QString& text) { output.append(text); });

    QString error;
    const QString warmup = QStringLiteral(
        "for index=1,25 do local s=dr.state(); "
        "assert(#s.inventory.items==100 and #s.container.items==20 "
        "and #s.skills.skills==60) end collectgarbage('collect')");
    if (!lua.run(warmup, &error)) return 4;

    constexpr int BatchSize = 25;
    bool success = true;
    qint64 result = 0;
    QElapsedTimer timer;
    timer.start();
    for (int completed = 0; completed < iterations; completed += BatchSize) {
        const int count = qMin(BatchSize, iterations - completed);
        output.clear();
        const QString source = QStringLiteral(
            "local total=0; for index=1,%1 do local s=dr.state(); "
            "total=total+#s.inventory.items+#s.container.items+#s.skills.skills end "
            "dr.log(total)").arg(count);
        if (!lua.run(source, &error) || output.isEmpty()) {
            success = false;
            break;
        }
        result += output.constLast().toLongLong();
    }
    const qint64 elapsedNs = timer.nsecsElapsed();
    const qint64 expected = static_cast<qint64>(iterations)
        * (InventoryItems + ContainerItems + SkillCount);

    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "serializer-benchmark"
           << "|iterations=" << iterations
           << "|inventory_items=" << InventoryItems
           << "|container_items=" << ContainerItems
           << "|skills=" << SkillCount
           << "|elapsed_ns=" << elapsedNs
           << "|per_call_us="
           << QString::number(static_cast<double>(elapsedNs)
                                  / static_cast<double>(iterations) / 1000.0,
                              'f', 3)
           << "|success=" << (success ? 1 : 0)
           << "|result=" << result
           << "|lua_memory_bytes=" << lua.luaMemoryBytes()
           << "|peak_lua_memory_bytes=" << lua.peakLuaMemoryBytes()
           << "|error=" << error << '\n';
    report.flush();

    return success && result == expected ? 0 : 5;
}

} // namespace

class EngineStateProjectionSafetyTest : public QObject {
    Q_OBJECT

private slots:
    void measuresLargeProjectionPathsInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("domain-baseline"),
            QStringLiteral("domain-pressure"),
            QStringLiteral("lua-state-baseline"),
            QStringLiteral("lua-state-pressure"),
            QStringLiteral("lua-inventory-baseline"),
            QStringLiteral("lua-inventory-pressure"),
            QStringLiteral("lua-search-pressure"),
            QStringLiteral("control-baseline"),
            QStringLiteral("control-pressure")
        };
        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--projection-probe"), name});
            QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
            const bool finished = process.waitForFinished(ChildTimeoutMs);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
            }
            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote() << output;
            QVERIFY2(finished,
                     qPrintable(QStringLiteral("projection probe %1 exceeded %2 ms")
                                    .arg(name).arg(ChildTimeoutMs)));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("projection-probe|case=%1|").arg(name)),
                     qPrintable(output));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--projection-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probeIndex + 1));
    }
    const int benchmarkIndex =
        arguments.indexOf(QStringLiteral("--serializer-benchmark"));
    if (benchmarkIndex >= 0) {
        bool ok = true;
        int iterations = 1000;
        if (benchmarkIndex + 1 < arguments.size()) {
            iterations = arguments.at(benchmarkIndex + 1).toInt(&ok);
        }
        if (!ok) return 2;
        return runSerializerBenchmark(iterations);
    }

    EngineStateProjectionSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_state_projection_safety.moc"
