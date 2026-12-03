#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QStringList>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "commandrouter.h"
#include "luaengine.h"
#include "sessionstate.h"

namespace {

constexpr int ChildTimeoutMs = 10000;
constexpr qint64 Mebibyte = 1024 * 1024;

struct MemorySample {
    quint64 privateBytes = 0;
    quint64 peakWorkingSetBytes = 0;
};

struct Probe {
    QString source;
    qint64 expectedBytes = 0;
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

Probe probeFor(const QString& name) {
    qint64 outputBytes = 0;
    QString expression;
    if (name == QStringLiteral("rep-baseline")) {
        outputBytes = 8 * Mebibyte;
        expression = QStringLiteral("string.rep('x', %1)").arg(outputBytes);
    } else if (name == QStringLiteral("rep-pressure")) {
        outputBytes = 64 * Mebibyte;
        expression = QStringLiteral("string.rep('x', %1)").arg(outputBytes);
    } else if (name == QStringLiteral("gsub-baseline")) {
        outputBytes = 8 * Mebibyte;
        expression = QStringLiteral(
            "string.gsub(string.rep('x', %1), 'x', 'xxxxxxxx')")
            .arg(Mebibyte);
    } else if (name == QStringLiteral("gsub-pressure")) {
        outputBytes = 64 * Mebibyte;
        expression = QStringLiteral(
            "string.gsub(string.rep('x', %1), 'x', 'xxxxxxxx')")
            .arg(8 * Mebibyte);
    } else if (name == QStringLiteral("concat-baseline")) {
        outputBytes = 8 * Mebibyte;
        expression = QStringLiteral(
            "(function() local p=string.rep('x',65536); local t={}; "
            "for i=1,128 do t[i]=p end; return table.concat(t) end)() ");
    } else if (name == QStringLiteral("concat-pressure")) {
        outputBytes = 64 * Mebibyte;
        expression = QStringLiteral(
            "(function() local p=string.rep('x',65536); local t={}; "
            "for i=1,1024 do t[i]=p end; return table.concat(t) end)() ");
    }

    Probe probe;
    probe.expectedBytes = outputBytes;
    if (outputBytes > 0) {
        probe.source = QStringLiteral(
            "local value=%1; assert(#value==%2); dr.log(#value)")
            .arg(expression).arg(outputBytes);
    }
    return probe;
}

quint64 nonNegativeDelta(quint64 after, quint64 before) {
    return after >= before ? after - before : 0;
}

int runProbe(const QString& name) {
    const Probe probe = probeFor(name);
    if (probe.source.isEmpty()) return 2;

    GrayEngine::CommandRouter router;
    GrayEngine::SessionState state;
    GrayEngine::LuaEngine engine(&router, &state);
    QStringList output;
    QObject::connect(&engine, &GrayEngine::LuaEngine::scriptOutput,
                     [&](const QString& text) { output.append(text); });

    const MemorySample before = processMemory();
    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool success = engine.run(probe.source, &error);
    const qint64 elapsedMs = timer.elapsed();
    const MemorySample after = processMemory();
    const bool guardIntervened = error.contains(QStringLiteral("execution slice exceeded"));
    const bool pressure = name.endsWith(QStringLiteral("-pressure"));
    const QString result = output.isEmpty() ? QString() : output.constLast();
    QString recoveryError;
    const bool recovered = !pressure ||
        engine.run(QStringLiteral("dr.log('recovered')"), &recoveryError);

    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "allocation-probe|case=" << name
           << "|elapsed_ms=" << elapsedMs
           << "|success=" << (success ? 1 : 0)
           << "|guard_intervened=" << (guardIntervened ? 1 : 0)
           << "|expected_bytes=" << probe.expectedBytes
           << "|reported_bytes=" << result
           << "|private_before_bytes=" << before.privateBytes
           << "|private_after_bytes=" << after.privateBytes
           << "|private_delta_bytes="
           << nonNegativeDelta(after.privateBytes, before.privateBytes)
           << "|peak_working_set_before_bytes=" << before.peakWorkingSetBytes
           << "|peak_working_set_after_bytes=" << after.peakWorkingSetBytes
           << "|peak_working_set_delta_bytes="
           << nonNegativeDelta(after.peakWorkingSetBytes,
                               before.peakWorkingSetBytes)
           << "|lua_memory_bytes=" << engine.luaMemoryBytes()
           << "|peak_lua_memory_bytes=" << engine.peakLuaMemoryBytes()
           << "|recovered=" << (recovered ? 1 : 0)
           << "|recovery_error=" << recoveryError
           << "|error=" << error << '\n';
    report.flush();

    if (!pressure && (!success || result.toLongLong() != probe.expectedBytes)) return 3;
    if (pressure && (success || !error.contains(QStringLiteral("not enough memory")))) {
        return 4;
    }
    if (!recovered) return 5;
    if (engine.peakLuaMemoryBytes() > GrayEngine::LuaEngine::MaximumLuaMemoryBytes) {
        return 6;
    }
    return 0;
}

} // namespace

class EngineLuaNativeAllocationTest : public QObject {
    Q_OBJECT

private slots:
    void measuresRetainedNativeExpansionCallsInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("rep-baseline"),
            QStringLiteral("rep-pressure"),
            QStringLiteral("gsub-baseline"),
            QStringLiteral("gsub-pressure"),
            QStringLiteral("concat-baseline"),
            QStringLiteral("concat-pressure")
        };

        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--allocation-probe"), name});
            QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
            const bool finished = process.waitForFinished(ChildTimeoutMs);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
            }
            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote() << output;
            QVERIFY2(finished,
                     qPrintable(QStringLiteral("allocation probe %1 exceeded %2 ms")
                                    .arg(name).arg(ChildTimeoutMs)));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("allocation-probe|case=%1|").arg(name)),
                     qPrintable(output));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--allocation-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probeIndex + 1));
    }

    EngineLuaNativeAllocationTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_lua_native_allocation.moc"
