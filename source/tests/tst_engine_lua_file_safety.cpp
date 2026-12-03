#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "luaengine.h"
#include "sessionstate.h"

namespace {

constexpr int ChildTimeoutMs = 10000;
constexpr int BlockingProbeTimeoutMs = 1500;
constexpr int FixtureBytes = 8 * 1024 * 1024;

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

QString luaLongString(const QString& value) {
    return QStringLiteral("[=[%1]=]").arg(value);
}

bool writeFixture(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

#ifdef Q_OS_WIN
struct PipeFixture {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE event = nullptr;
    OVERLAPPED overlapped;
    QString path;
};

bool startBlockingPipe(PipeFixture* fixture) {
    ZeroMemory(&fixture->overlapped, sizeof(fixture->overlapped));
    fixture->path = QStringLiteral("\\\\.\\pipe\\graydr-lua-file-probe-%1")
                        .arg(GetCurrentProcessId());
    fixture->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (fixture->event == nullptr) return false;
    fixture->overlapped.hEvent = fixture->event;
    fixture->pipe = CreateNamedPipeW(
        reinterpret_cast<LPCWSTR>(fixture->path.utf16()),
        PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1, 4096, 4096, 0, nullptr);
    if (fixture->pipe == INVALID_HANDLE_VALUE) return false;
    const BOOL connected = ConnectNamedPipe(fixture->pipe, &fixture->overlapped);
    if (connected) return true;
    const DWORD error = GetLastError();
    if (error == ERROR_IO_PENDING) return true;
    if (error == ERROR_PIPE_CONNECTED) {
        SetEvent(fixture->event);
        return true;
    }
    return false;
}

void closeBlockingPipe(PipeFixture* fixture) {
    if (fixture->pipe != INVALID_HANDLE_VALUE) {
        CancelIo(fixture->pipe);
        DisconnectNamedPipe(fixture->pipe);
        CloseHandle(fixture->pipe);
        fixture->pipe = INVALID_HANDLE_VALUE;
    }
    if (fixture->event != nullptr) {
        CloseHandle(fixture->event);
        fixture->event = nullptr;
    }
}
#endif

int runProbe(const QString& name) {
    QTemporaryDir temporary;
    if (!temporary.isValid()) return 2;

    const QString readPath = temporary.filePath(QStringLiteral("read.bin"));
    const QString writePath = temporary.filePath(QStringLiteral("write.bin"));
    const QString scriptPath = temporary.filePath(QStringLiteral("fixture.lua"));
    if (!writeFixture(readPath, QByteArray(FixtureBytes, 'x'))) return 3;
    QByteArray module("--");
    module.append(QByteArray(1024 * 1024, 'x'));
    module.append("\nreturn 42\n");
    if (!writeFixture(scriptPath, module)) return 4;

#ifdef Q_OS_WIN
    PipeFixture pipe;
#endif
    QString source;
    qint64 expected = -1;
    if (name == QStringLiteral("local-read")) {
        source = QStringLiteral(
            "local f=assert(io.open(%1,'rb')); local d=f:read('*a'); "
            "f:close(); dr.log(#d)")
            .arg(luaLongString(readPath));
        expected = FixtureBytes;
    } else if (name == QStringLiteral("local-write")) {
        source = QStringLiteral(
            "local f=assert(io.open(%1,'wb')); "
            "assert(f:write(string.rep('x',%2))); f:close(); dr.log(%2)")
            .arg(luaLongString(writePath)).arg(FixtureBytes);
        expected = FixtureBytes;
    } else if (name == QStringLiteral("loadfile-local")) {
        source = QStringLiteral("local f=assert(loadfile(%1)); dr.log(f())")
            .arg(luaLongString(scriptPath));
        expected = 42;
    } else if (name == QStringLiteral("dofile-local")) {
        source = QStringLiteral("dr.log(dofile(%1))")
            .arg(luaLongString(scriptPath));
        expected = 42;
    } else if (name.endsWith(QStringLiteral("-pipe")) ||
               name == QStringLiteral("named-pipe-read")) {
#ifdef Q_OS_WIN
        if (!startBlockingPipe(&pipe)) return 5;
        if (name == QStringLiteral("named-pipe-read")) {
            source = QStringLiteral(
                "local f=assert(io.open(%1,'rb')); local d=f:read('*a'); "
                "f:close(); dr.log(#d)")
                .arg(luaLongString(pipe.path));
        } else if (name == QStringLiteral("loadfile-pipe")) {
            source = QStringLiteral("assert(loadfile(%1))")
                .arg(luaLongString(pipe.path));
        } else if (name == QStringLiteral("dofile-pipe")) {
            source = QStringLiteral("dofile(%1)").arg(luaLongString(pipe.path));
        } else if (name == QStringLiteral("require-pipe")) {
            source = QStringLiteral("package.path=%1; require('fixture')")
                .arg(luaLongString(pipe.path));
        }
#else
        return 0;
#endif
    } else {
        return 6;
    }

    GrayEngine::SessionState state;
    GrayEngine::LuaEngine lua(nullptr, &state);
    QStringList output;
    QObject::connect(&lua, &GrayEngine::LuaEngine::scriptOutput,
                     [&](const QString& text) { output.append(text); });
    const MemorySample before = processMemory();
    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool success = lua.run(source, &error);
    const qint64 elapsedMs = timer.elapsed();
    const MemorySample after = processMemory();
    const qint64 result = output.isEmpty() ? -1 : output.constLast().toLongLong();
    QString recoveryError;
    const bool recovered = lua.run(QStringLiteral("dr.log('recovered')"),
                                   &recoveryError);
#ifdef Q_OS_WIN
    closeBlockingPipe(&pipe);
#endif

    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "file-probe|case=" << name
           << "|elapsed_ms=" << elapsedMs
           << "|success=" << (success ? 1 : 0)
           << "|expected=" << expected
           << "|result=" << result
           << "|written_bytes=" << QFileInfo(writePath).size()
           << "|lua_memory_bytes=" << lua.luaMemoryBytes()
           << "|peak_lua_memory_bytes=" << lua.peakLuaMemoryBytes()
           << "|private_delta_bytes="
           << nonNegativeDelta(after.privateBytes, before.privateBytes)
           << "|peak_working_set_delta_bytes="
           << nonNegativeDelta(after.peakWorkingSetBytes,
                               before.peakWorkingSetBytes)
           << "|recovered=" << (recovered ? 1 : 0)
           << "|recovery_error=" << recoveryError
           << "|error=" << error << '\n';
    report.flush();

    if (!name.contains(QStringLiteral("pipe")) &&
        (!success || result != expected || !recovered)) return 7;
    if (name == QStringLiteral("local-write") &&
        QFileInfo(writePath).size() != FixtureBytes) return 8;
    return 0;
}

} // namespace

class EngineLuaFileSafetyTest : public QObject {
    Q_OBJECT

private slots:
    void rejectsWindowsDevicePathsAcrossRetainedEntryPoints() {
#ifdef Q_OS_WIN
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine lua(nullptr, &state);
        QString error;
        const QString source = QStringLiteral(R"lua(
local marker = 'local regular file'
local function rejected_values(call)
    local value, detail = call()
    assert(value == nil and type(detail) == 'string' and
           detail:find(marker, 1, true), tostring(detail))
end
local function rejected_error(call)
    local ok, detail = pcall(call)
    assert(not ok and tostring(detail):find(marker, 1, true), tostring(detail))
end
rejected_values(function() return io.open('NUL', 'rb') end)
rejected_values(function() return loadfile('NUL') end)
rejected_values(function() return loadfile() end)
rejected_error(function() return dofile('NUL') end)
rejected_error(function() return dofile() end)
rejected_error(function() return io.output('NUL') end)
rejected_values(function() return os.remove('NUL') end)
rejected_values(function() return os.rename('NUL', 'safe-name') end)
rejected_values(function()
    return package.searchpath('fixture', [[\\.\pipe\graydr-file-safety-?]])
end)
)lua");

        QVERIFY2(lua.run(source, &error), qPrintable(error));
#endif
    }

    void measuresRetainedFileCallsInChildProcesses() {
        const QStringList cases = {
            QStringLiteral("local-read"),
            QStringLiteral("local-write"),
            QStringLiteral("loadfile-local"),
            QStringLiteral("dofile-local"),
            QStringLiteral("named-pipe-read"),
            QStringLiteral("loadfile-pipe"),
            QStringLiteral("dofile-pipe"),
            QStringLiteral("require-pipe")
        };
        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--file-probe"), name});
            QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
            const int timeout = name.contains(QStringLiteral("pipe"))
                ? BlockingProbeTimeoutMs : ChildTimeoutMs;
            const bool finished = process.waitForFinished(timeout);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
            }
            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            if (!finished) {
                qInfo().noquote()
                    << QStringLiteral("file-probe|case=%1|timed_out=1").arg(name);
                QFAIL("retained Lua file operation blocked past its child-process deadline");
                continue;
            }
            qInfo().noquote() << output;
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("file-probe|case=%1|").arg(name)),
                     qPrintable(output));
            if (name.contains(QStringLiteral("pipe"))) {
                QVERIFY2(output.contains(QStringLiteral("|success=0|")),
                         qPrintable(output));
                QVERIFY2(output.contains(QStringLiteral("|recovered=1|")),
                         qPrintable(output));
                QVERIFY2(output.contains(QStringLiteral("local regular file")),
                         qPrintable(output));
            }
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probeIndex = arguments.indexOf(QStringLiteral("--file-probe"));
    if (probeIndex >= 0) {
        if (probeIndex + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probeIndex + 1));
    }

    EngineLuaFileSafetyTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_lua_file_safety.moc"
