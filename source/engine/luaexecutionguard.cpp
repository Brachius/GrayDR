#include "luaexecutionguard.h"

extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

#include <QtGlobal>

#include <atomic>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace GrayEngine {

static_assert(LUA_EXTRASPACE >= sizeof(LuaExecutionGuard*),
              "Lua extra space must hold an execution-guard pointer");

// Read on every instruction-hook firing across all engine threads;
// written once when deep tracing arms. Relaxed atomic int is exactly
// right: no ordering dependency, just an eventually-visible scalar.
static std::atomic<int> processSlowdownFactor_{1};

void LuaExecutionGuard::setProcessSlowdownFactor(int factor) {
    processSlowdownFactor_.store(qBound(1, factor, 10),
                                 std::memory_order_relaxed);
}

int LuaExecutionGuard::processSlowdownFactor() {
    return processSlowdownFactor_.load(std::memory_order_relaxed);
}

LuaExecutionGuard::LuaExecutionGuard(int maximumSliceMs,
                                     int hookInstructionInterval)
    : maximumSliceMs_(qMax(1, maximumSliceMs)),
      hookInstructionInterval_(qMax(1, hookInstructionInterval)) {}

void LuaExecutionGuard::bind(lua_State* mainState) {
    if (mainState == nullptr) return;
    *static_cast<LuaExecutionGuard**>(lua_getextraspace(mainState)) = this;
}

void LuaExecutionGuard::protectHook(lua_State* state) const {
    if (state == nullptr) return;
    lua_getglobal(state, "debug");
    if (lua_istable(state, -1)) {
        lua_pushnil(state);
        lua_setfield(state, -2, "sethook");
    }
    lua_pop(state, 1);
}

qint64 LuaExecutionGuard::threadBusyMs() {
#ifdef Q_OS_WIN
    FILETIME creation, exit, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user))
        return 0;
    const auto ticks = [](const FILETIME& time) {
        return (static_cast<quint64>(time.dwHighDateTime) << 32)
            | time.dwLowDateTime;
    };
    // 100-nanosecond units.
    return static_cast<qint64>((ticks(kernel) + ticks(user)) / 10000);
#else
    timespec now{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now) != 0) return 0;
    return static_cast<qint64>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
#endif
}

void LuaExecutionGuard::beginSlice(lua_State* state) {
    if (state == nullptr) return;
    preempted_ = false;
    preemptedAtMs_ = 0;
    preemptedTraceback_.clear();
    elapsed_.restart();
    busyStartMs_ = threadBusyMs();
    lua_sethook(state, &LuaExecutionGuard::instructionHook,
                LUA_MASKCOUNT, hookInstructionInterval_);
}

void LuaExecutionGuard::resetStrikes() {
    strikes_ = 0;
    takeWarning();
}

bool LuaExecutionGuard::warningPending() const {
    return warningPending_;
}

qint64 LuaExecutionGuard::warningAtMs() const {
    return warningAtMs_;
}

QString LuaExecutionGuard::warningTraceback() const {
    return warningTraceback_;
}

void LuaExecutionGuard::takeWarning() {
    warningPending_ = false;
    warningAtMs_ = 0;
    warningTraceback_.clear();
}

void LuaExecutionGuard::clear(lua_State* state) {
    if (state != nullptr) lua_sethook(state, nullptr, 0, 0);
    preempted_ = false;
    preemptedAtMs_ = 0;
    preemptedTraceback_.clear();
}

bool LuaExecutionGuard::preempted() const {
    return preempted_;
}

qint64 LuaExecutionGuard::preemptedAtMs() const {
    return preemptedAtMs_;
}

QString LuaExecutionGuard::preemptedTraceback() const {
    return preemptedTraceback_;
}

int LuaExecutionGuard::maximumSliceMs() const {
    // Effective limit: base budget scaled by the process-wide measurement
    // factor (1 outside tracing sessions).
    return maximumSliceMs_ * processSlowdownFactor();
}

int LuaExecutionGuard::hookInstructionInterval() const {
    return hookInstructionInterval_;
}

void LuaExecutionGuard::instructionHook(lua_State* state, lua_Debug*) {
    LuaExecutionGuard* executionGuard = guard(state);
    const int limit = executionGuard == nullptr
        ? 0 : executionGuard->maximumSliceMs();
    // Wall clock first: busy time never exceeds it, so this cheap check
    // keeps the CPU-time query off every ordinary hook firing.
    if (executionGuard == nullptr || executionGuard->preempted_
            || !executionGuard->elapsed_.hasExpired(limit)) {
        return;
    }
    const qint64 busyNow = threadBusyMs();
    const qint64 busyMs = busyNow - executionGuard->busyStartMs_;
    if (busyMs < limit) return;

    // Name the code at fault. The count hook runs on Lua VM instructions,
    // so the running function and its callers are intact here; without
    // this capture the diagnostic has no location at all. Skipped (empty
    // traceback) if the stack cannot take LUA_MINSTACK.
    QString tracebackText;
    if (lua_checkstack(state, LUA_MINSTACK)) {
        luaL_traceback(state, state, nullptr, 0);
        size_t length = 0;
        const char* traceback = lua_tolstring(state, -1, &length);
        if (traceback != nullptr)
            tracebackText = QString::fromUtf8(traceback, static_cast<int>(length));
        lua_pop(state, 1);
    }

    if (executionGuard->strikes_ == 0) {
        // First strike: warn, and give the script a fresh budget.
        executionGuard->strikes_ = 1;
        executionGuard->warningPending_ = true;
        executionGuard->warningAtMs_ = busyMs;
        executionGuard->warningTraceback_ = tracebackText;
        executionGuard->busyStartMs_ = busyNow;
        executionGuard->elapsed_.restart();
        return;
    }

    executionGuard->preempted_ = true;
    executionGuard->preemptedAtMs_ = busyMs;
    executionGuard->preemptedTraceback_ = tracebackText;
    lua_yield(state, 0);
}

LuaExecutionGuard* LuaExecutionGuard::guard(lua_State* state) {
    if (state == nullptr) return nullptr;
    return *static_cast<LuaExecutionGuard**>(lua_getextraspace(state));
}

} // namespace GrayEngine
