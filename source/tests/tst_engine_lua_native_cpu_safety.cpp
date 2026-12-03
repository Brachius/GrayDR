#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QStringList>
#include <QTextStream>

#include "luaengine.h"
#include "sessionstate.h"

namespace {

constexpr int BaselineTimeoutMs = 10000;
constexpr int AdversarialTimeoutMs = 2000;
constexpr int Mebibyte = 1024 * 1024;

struct Probe {
    QString source;
    QString expected;
    bool resumeAtPrompt = false;
    bool adversarial = false;
    bool shouldReject = false;
};

Probe probeFor(const QString& name) {
    Probe probe;
    if (name == QStringLiteral("plain-find")) {
        probe.source = QStringLiteral(
            "local s=string.rep('a',%1)..'b'; "
            "local first=assert(string.find(s,'ab',1,true)); dr.log(first)")
            .arg(8 * Mebibyte - 1);
        probe.expected = QString::number(8 * Mebibyte - 1);
    } else if (name.startsWith(QStringLiteral("plain-find-tail-"))) {
        const QStringList parts = name.mid(
            QStringLiteral("plain-find-tail-").size()).split(QLatin1Char('-'));
        bool inputValid = false;
        bool patternValid = false;
        const int inputBytes = parts.value(0).toInt(&inputValid);
        const int patternBytes = parts.value(1).toInt(&patternValid);
        if (!inputValid || !patternValid || inputBytes < 1 || patternBytes < 2)
            return probe;
        probe.source = QStringLiteral(
            "local s=string.rep('a',%1); "
            "local p=string.rep('a',%2)..'b'; "
            "local value=string.find(s,p,1,true); "
            "dr.log(value == nil and 'none' or value)")
            .arg(inputBytes).arg(patternBytes - 1);
        probe.expected = QStringLiteral("none");
        probe.adversarial = true;
        probe.shouldReject = patternBytes > 256;
    } else if (name == QStringLiteral("utf8-len")) {
        probe.source = QStringLiteral(
            "local s=string.rep('a',%1); dr.log(assert(utf8.len(s)))")
            .arg(8 * Mebibyte);
        probe.expected = QString::number(8 * Mebibyte);
    } else if (name == QStringLiteral("pattern-backtrack")) {
        probe.source = QStringLiteral(
            "local s=string.rep('a',256); "
            "local value=string.match(s,'^a*a*a*a*a*a*a*a*a*b$'); "
            "dr.log(value == nil and 'none' or value)");
        probe.expected = QStringLiteral("none");
        probe.adversarial = true;
        probe.shouldReject = true;
    } else if (name.startsWith(QStringLiteral("table-sort-"))) {
        bool valid = false;
        const int count = name.mid(QStringLiteral("table-sort-").size())
            .toInt(&valid);
        if (!valid || count < 1) return probe;
        probe.source = QStringLiteral(
            "local t={}; for i=1,%1 do t[i]=%1-i end; "
            "dr.wait_prompt(); table.sort(t); dr.log(t[1]..':'..t[#t])")
            .arg(count);
        probe.expected = QStringLiteral("0:%1").arg(count - 1);
        probe.resumeAtPrompt = true;
        probe.adversarial = count > 100000;
        probe.shouldReject = count > 100000;
    }
    return probe;
}

int runProbe(const QString& name) {
    const Probe probe = probeFor(name);
    if (probe.source.isEmpty()) return 2;

    GrayEngine::SessionState state;
    GrayEngine::LuaEngine engine(nullptr, &state);
    QStringList output;
    QObject::connect(&engine, &GrayEngine::LuaEngine::scriptOutput,
                     [&](const QString& text) { output.append(text); });
    bool finished = false;
    bool finalSuccess = false;
    QString finalError;
    QObject::connect(&engine, &GrayEngine::LuaEngine::scriptFinished,
                     [&](bool success, const QString& error) {
        finished = true;
        finalSuccess = success;
        finalError = error;
    });

    QElapsedTimer setupTimer;
    setupTimer.start();
    QString startError;
    const bool started = engine.run(probe.source, &startError);
    const qint64 setupElapsedMs = setupTimer.elapsed();

    qint64 nativeElapsedMs = setupElapsedMs;
    bool success = started;
    QString error = startError;
    if (probe.resumeAtPrompt && started && engine.isRunning()) {
        QElapsedTimer nativeTimer;
        nativeTimer.start();
        engine.notifyPrompt();
        nativeElapsedMs = nativeTimer.elapsed();
        success = finished && finalSuccess;
        error = finalError;
    } else if (probe.resumeAtPrompt && engine.isRunning()) {
        engine.stop();
    }

    const QString result = output.isEmpty() ? QString() : output.constLast();
    const bool guardIntervened = error.contains(
        QStringLiteral("execution slice exceeded"));
    QString recoveryError;
    const bool recovered = !engine.isRunning()
        && engine.run(QStringLiteral("dr.log('recovered')"), &recoveryError);

    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "native-cpu-probe|case=" << name
           << "|setup_elapsed_ms=" << setupElapsedMs
           << "|native_elapsed_ms=" << nativeElapsedMs
           << "|success=" << (success ? 1 : 0)
           << "|guard_intervened=" << (guardIntervened ? 1 : 0)
           << "|result=" << result
           << "|expected=" << probe.expected
           << "|lua_memory_bytes=" << engine.luaMemoryBytes()
           << "|peak_lua_memory_bytes=" << engine.peakLuaMemoryBytes()
           << "|recovered=" << (recovered ? 1 : 0)
           << "|recovery_error=" << recoveryError
           << "|error=" << error << '\n';
    report.flush();

    if (probe.shouldReject) {
        if (success || !error.contains(QStringLiteral("native CPU safety limit")))
            return 3;
    } else if (!success || result != probe.expected) {
        return 4;
    }
    if (!recovered) return 4;
    return 0;
}

} // namespace

class EngineLuaNativeCpuSafetyTest : public QObject {
    Q_OBJECT

private slots:
    void measuresLowAllocationNativeCallsInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("plain-find"),
            QStringLiteral("plain-find-tail-1048576-64"),
            QStringLiteral("plain-find-tail-1048576-256"),
            QStringLiteral("plain-find-tail-1048576-1024"),
            QStringLiteral("plain-find-tail-1048576-4096"),
            QStringLiteral("plain-find-tail-8388608-64"),
            QStringLiteral("plain-find-tail-8388608-256"),
            QStringLiteral("utf8-len"),
            QStringLiteral("pattern-backtrack"),
            QStringLiteral("table-sort-100000"),
            QStringLiteral("table-sort-250000"),
            QStringLiteral("table-sort-500000"),
            QStringLiteral("table-sort-1000000")
        };

        for (const QString& name : cases) {
            const Probe probe = probeFor(name);
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--native-cpu-probe"), name});
            QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
            const int timeout = probe.adversarial
                ? AdversarialTimeoutMs : BaselineTimeoutMs;
            const bool finished = process.waitForFinished(timeout);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
                qInfo().noquote() << QStringLiteral(
                    "native-cpu-probe|case=%1|timed_out=1").arg(name);
                QFAIL("retained native CPU call exceeded its child-process deadline");
            }

            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote() << output;
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("native-cpu-probe|case=%1|").arg(name)),
                     qPrintable(output));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--native-cpu-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probeIndex + 1));
    }

    EngineLuaNativeCpuSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_lua_native_cpu_safety.moc"
