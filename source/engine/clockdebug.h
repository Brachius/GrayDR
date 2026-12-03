#ifndef GRAYENGINE_CLOCKDEBUG_H
#define GRAYENGINE_CLOCKDEBUG_H

#include <QString>
#include <QThread>
#include <QtGlobal>

#include <utility>

#include "journalsink.h"

// Roundtime clock journal (2026-09-17, appraisal-train "...wait 1 seconds"
// on every assess): one line per server-clock decision, written as CLOCK
// records in the character's debug log next to the game traffic. No switch.
// Events:
//   prompt   a prompt's server second moved the clock offset
//   rt-end   a roundTime tag set the endpoint
//   wait     a script began waiting on roundtime (dr.wait_roundtime)
//   resume   that wait's timer fired and the script resumed
//   gate     the send layer held a command for roundtime
// Every line carries est=<estimated server time, seconds.mmm> and
// offset=<server minus local, ms>, so the endpoint the engine believed can
// be compared with the prompt the game stamped on its reply.
//
// Routing is PER THREAD, same as TravelDebug (fixed 2026-09-21) - see
// journalsink.h. Each Session registers its own logger for the threads it
// owns; a line from an unregistered thread is dropped rather than written
// under another character's name. Without a registration every call is a
// cheap no-op.
namespace GrayEngine {
namespace ClockDebug {

using Sink = JournalSinkRegistry::Sink;
using ScopedSink = ScopedJournalSink;

inline JournalSinkRegistry& registry()
{
    static JournalSinkRegistry instance;
    return instance;
}

// Route one Session-owned thread's clock lines at that Session's logger.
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

inline QString serverStamp(qint64 serverMs)
{
    return QStringLiteral("%1.%2").arg(serverMs / 1000)
        .arg(serverMs % 1000, 3, 10, QLatin1Char('0'));
}

inline void log(const char* event, const QString& message)
{
    registry().deliver(QLatin1String(event) + QLatin1String(" | ") + message);
}

} // namespace ClockDebug
} // namespace GrayEngine

#endif
