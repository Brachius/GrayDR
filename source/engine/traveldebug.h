#ifndef GRAYENGINE_TRAVELDEBUG_H
#define GRAYENGINE_TRAVELDEBUG_H

#include <QDateTime>
#include <QString>
#include <QThread>
#include <QtGlobal>

#include <utility>

#include "journalsink.h"

// Travel debug journal: one line per travel decision (plan chosen, edge
// benched and why, bench lifted, burst pacing, crossing steps). The lines
// land in the character's own debug log as TRAVEL records, next to the game
// traffic they explain. There is no switch (user law 2026-09-17: the old
// environment-variable file sink meant the bench that explained a wrong go2
// was never written anywhere).
//
// Routing is PER THREAD, not per process (fixed 2026-09-21) - see
// journalsink.h for why. Each Session registers its own logger for the
// threads it owns; a line from an unregistered thread is dropped rather
// than written under another character's name. Without a registration every
// call is a cheap no-op.
namespace GrayEngine {
namespace TravelDebug {

using Sink = JournalSinkRegistry::Sink;
using ScopedSink = ScopedJournalSink;

inline JournalSinkRegistry& registry()
{
    static JournalSinkRegistry instance;
    return instance;
}

// Route one Session-owned thread's travel lines at that Session's logger.
inline void registerSink(QThread* thread, Sink next)
{
    registry().registerThread(thread, std::move(next));
}

inline void unregisterSink(QThread* thread)
{
    registry().unregisterThread(thread);
}

// Install for the CALLING thread. Kept for single-threaded callers (tests,
// harnesses); a Session registers its owned threads explicitly instead.
inline void setSink(Sink next)
{
    registry().registerThread(QThread::currentThread(), std::move(next));
}

inline bool enabled()
{
    return registry().enabled();
}

inline void log(const char* source, const QString& message)
{
    registry().deliver(
        QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))
        + QLatin1Char(' ') + QLatin1String(source) + QLatin1String(" | ")
        + message);
}

} // namespace TravelDebug
} // namespace GrayEngine

#endif // GRAYENGINE_TRAVELDEBUG_H
