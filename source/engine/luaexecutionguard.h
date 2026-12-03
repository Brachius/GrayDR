#ifndef GRAYDR_ENGINE_LUAEXECUTIONGUARD_H
#define GRAYDR_ENGINE_LUAEXECUTIONGUARD_H

#include <QElapsedTimer>
#include <QString>

struct lua_Debug;
struct lua_State;

namespace GrayEngine {

class LuaExecutionGuard {
public:
    static int defaultMaximumSliceMs() { return 250; }
    static int defaultHookInstructionInterval() { return 10000; }

    // Process-wide slice multiplier for measurement sessions (2026-09-01):
    // deep allocation tracing slows every heap operation ~3x, which made
    // the ordinary combat loot scan (278 ms observed) trip the 250 ms
    // guard and killed the user's hunt. When the tracer arms, the GUI
    // sets this factor so legitimate code is judged under measurement
    // conditions; genuinely runaway code still trips the scaled limit.
    // Normal sessions stay at factor 1 = the exact historical 250 ms.
    static void setProcessSlowdownFactor(int factor);
    static int processSlowdownFactor();

    explicit LuaExecutionGuard(
        int maximumSliceMs = defaultMaximumSliceMs(),
        int hookInstructionInterval = defaultHookInstructionInterval());

    void bind(lua_State* mainState);
    void protectHook(lua_State* state) const;
    void beginSlice(lua_State* state);
    void clear(lua_State* state);

    // Strikes (Brachius 2026-10-14): the FIRST slice that works past the limit
    // only warns and the script keeps going with a fresh budget; the second
    // in the same script run is preempted. A run starts with resetStrikes().
    void resetStrikes();
    // A warning raised during the last resume; takeWarning clears it.
    bool warningPending() const;
    qint64 warningAtMs() const;
    QString warningTraceback() const;
    void takeWarning();

    // Busy milliseconds of THIS thread (CPU time), the clock the guard
    // judges by: time the OS spends elsewhere, or a wait on the disk,
    // is not the script's work (Dehaka 2026-10-14: an idle hunt was killed
    // at "1066 ms" of wall clock while the PC stalled).
    static qint64 threadBusyMs();

    bool preempted() const;
    qint64 preemptedAtMs() const;
    // Lua traceback captured at the moment of forced preemption; empty
    // when no preemption occurred or the capture itself was impossible.
    QString preemptedTraceback() const;
    int maximumSliceMs() const;
    int hookInstructionInterval() const;

private:
    static void instructionHook(lua_State* state, lua_Debug* debug);
    static LuaExecutionGuard* guard(lua_State* state);

    QElapsedTimer elapsed_;
    qint64 busyStartMs_ = 0;
    int maximumSliceMs_ = 0;
    int hookInstructionInterval_ = 0;
    int strikes_ = 0;
    bool warningPending_ = false;
    qint64 warningAtMs_ = 0;
    QString warningTraceback_;
    bool preempted_ = false;
    qint64 preemptedAtMs_ = 0;
    QString preemptedTraceback_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUAEXECUTIONGUARD_H
