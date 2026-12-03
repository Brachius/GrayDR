#include <QtTest>

#include <QElapsedTimer>
#include <QThread>

#include "../engine/luaexecutionguard.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

using namespace GrayEngine;

namespace {

struct RunResult {
    int status = LUA_ERRRUN;
    bool preempted = false;
    bool warned = false;
    qint64 elapsedMs = 0;
    qint64 preemptedAtMs = 0;
    QString error;
};

// A native call that waits without working: wall time passes, the
// thread's busy time does not.
int nap(lua_State*) {
    QThread::msleep(40);
    return 0;
}

RunResult runGuarded(const char* source, bool protectHook = true,
                     int limitMs = 25) {
    RunResult result;
    lua_State* mainState = luaL_newstate();
    luaL_openlibs(mainState);
    lua_register(mainState, "nap", &nap);
    LuaExecutionGuard guard(limitMs, 1000);
    guard.bind(mainState);
    guard.resetStrikes();
    if (protectHook) guard.protectHook(mainState);

    lua_State* coroutine = lua_newthread(mainState);
    const int reference = luaL_ref(mainState, LUA_REGISTRYINDEX);
    const int loaded = luaL_loadstring(coroutine, source);
    if (loaded != LUA_OK) {
        result.status = loaded;
        result.error = QString::fromUtf8(lua_tostring(coroutine, -1));
    } else {
        QElapsedTimer elapsed;
        elapsed.start();
        guard.beginSlice(coroutine);
        int resultCount = 0;
        result.status = lua_resume(coroutine, nullptr, 0, &resultCount);
        result.elapsedMs = elapsed.elapsed();
        result.preempted = guard.preempted();
        result.warned = guard.warningPending();
        result.preemptedAtMs = guard.preemptedAtMs();
        if (result.status != LUA_OK && result.status != LUA_YIELD)
            result.error = QString::fromUtf8(lua_tostring(coroutine, -1));
        guard.clear(coroutine);
    }

    luaL_unref(mainState, LUA_REGISTRYINDEX, reference);
    lua_close(mainState);
    return result;
}

} // namespace

class EngineLuaGuardTest : public QObject {
    Q_OBJECT

private slots:
    void infiniteLoopForceYieldsWithinDeadline();
    void ordinaryYieldIsNotPreemption();
    void finiteComputationCompletesNormally();
    void protectedHookCannotBeDisabledFromLua();
    void nestedCoroutineCannotEscapeTheGuard();
    void protectedCallCannotCatchTheForcedYield();
    void firstSlowSliceWarnsAndContinues();
    void waitingIsNotWork();
};

void EngineLuaGuardTest::infiniteLoopForceYieldsWithinDeadline() {
    const RunResult result = runGuarded("while true do end");
    QCOMPARE(result.status, LUA_YIELD);
    QVERIFY(result.preempted);
    // Stopped on the second strike; the first one warned.
    QVERIFY(result.warned);
    QVERIFY2(result.preemptedAtMs >= 25, qPrintable(QString::number(result.preemptedAtMs)));
    QVERIFY2(result.elapsedMs < 1000, qPrintable(QString::number(result.elapsedMs)));
}

void EngineLuaGuardTest::ordinaryYieldIsNotPreemption() {
    const RunResult result = runGuarded("coroutine.yield('fixture')");
    QCOMPARE(result.status, LUA_YIELD);
    QVERIFY(!result.preempted);
}

void EngineLuaGuardTest::finiteComputationCompletesNormally() {
    const RunResult result = runGuarded(
        "local total=0; for i=1,100000 do total=total+i end; assert(total>0)");
    QCOMPARE(result.status, LUA_OK);
    QVERIFY(!result.preempted);
}

void EngineLuaGuardTest::protectedHookCannotBeDisabledFromLua() {
    const RunResult result = runGuarded(
        "assert(debug.sethook==nil); while true do end");
    QCOMPARE(result.status, LUA_YIELD);
    QVERIFY(result.preempted);
}

void EngineLuaGuardTest::nestedCoroutineCannotEscapeTheGuard() {
    const RunResult result = runGuarded(
        "local child=coroutine.create(function() while true do end end); "
        "local ok=coroutine.resume(child); assert(ok)");
    QVERIFY(result.status == LUA_OK || result.status == LUA_YIELD);
    QVERIFY(result.preempted);
    QVERIFY(result.elapsedMs < 1000);
}

void EngineLuaGuardTest::protectedCallCannotCatchTheForcedYield() {
    const RunResult result = runGuarded(
        "pcall(function() while true do end end); error('unreachable')");
    QCOMPARE(result.status, LUA_YIELD);
    QVERIFY(result.preempted);
    QVERIFY(result.elapsedMs < 1000);
}

void EngineLuaGuardTest::firstSlowSliceWarnsAndContinues() {
    // About 1.5 limits of real work: one strike (a warning), then the
    // fresh budget lets the script finish.
    const RunResult result = runGuarded(
        "local t=os.clock(); while os.clock()-t < 0.15 do end", true, 100);
    QCOMPARE(result.status, LUA_OK);
    QVERIFY(!result.preempted);
    QVERIFY(result.warned);
}

void EngineLuaGuardTest::waitingIsNotWork() {
    // 200 ms of wall clock spent waiting, far past the 25 ms limit, with
    // almost no work: neither a warning nor a stop.
    const RunResult result = runGuarded("for i=1,5 do nap() end");
    QCOMPARE(result.status, LUA_OK);
    QVERIFY(!result.preempted);
    QVERIFY(!result.warned);
    QVERIFY2(result.elapsedMs >= 150, qPrintable(QString::number(result.elapsedMs)));
}

QTEST_MAIN(EngineLuaGuardTest)
#include "tst_engine_lua_guard.moc"
