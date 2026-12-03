#ifndef ACCOUNT_BOARD_LOGSNAPSHOT_H
#define ACCOUNT_BOARD_LOGSNAPSHOT_H

// Read-only view of one character's newest GrayDR session, taken from the
// log files alone (engine/sessionlogger.cpp writes them):
//   <root>/debug/DR-<char>/<yyyy-MM-dd>/debug-<stamp>.log   timestamped records
//   <root>/normal/DR-<char>/<yyyy-MM-dd>/session-<stamp>.txt story text
// Rules this file obeys:
//   * Directory metadata (size, mtime) is never used: Windows reports stale
//     values for files another process holds open. The newest session is
//     chosen by the STAMP IN THE FILE NAME, and every byte count comes from
//     an opened handle.
//   * Reads are incremental. A CharacterTracker remembers how far it has
//     read and what it found; each update reads only the bytes appended
//     since. The first look reads back from the end (capped). A script that
//     has run for days costs the same per update as one started a minute ago.
//   * GrayDR opens a new log file at midnight without reconnecting. Such a
//     file has no CONNECTED record at its head, so the running activity is
//     carried over from the previous file; a real relaunch starts with
//     CONNECTED and resets.

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

namespace accountboard {

// logging.directory from engine.yaml; blank/missing means "logs" beside it
// (same rule as the engine and tools/Log-Status.ps1).
QString resolveLogRoot(const QString& engineYamlPath);
QString logRootFromYamlText(const QString& yamlText, const QString& yamlDirectory);

// Every DR-<name> folder under debug/ and normal/, sorted, de-duplicated.
QStringList discoverCharacters(const QString& logRoot);

struct SessionFiles {
    QString character;
    QString stamp;        // yyyy-MM-dd_HH-mm-ss-zzz[-N]
    QString debugPath;    // may be empty
    QString normalPath;   // may be empty
    bool found() const { return !debugPath.isEmpty() || !normalPath.isEmpty(); }
};

// The session whose file-name stamp sorts last, across the newest dated
// folder that has any files. Debug and normal files of one session share a
// stamp, so the normal file is looked up by the debug file's stamp first.
SessionFiles newestSession(const QString& logRoot, const QString& character);

// The debug file written just before `debugPath` (earlier stamp in the same
// dated folder, else the last file of the previous dated folder). Empty if
// there is none.
QString previousDebugFile(const QString& logRoot, const QString& character, const QString& debugPath);

// Stamp (and duplicate suffix) parsed from a log file name; empty if none.
QString stampOfFileName(const QString& fileName);

// Last maxBytes of a file, opened for shared reading, trimmed to whole
// lines. Empty if unreadable. fileSize receives the true length (from the
// open handle, not the directory entry).
QByteArray readTail(const QString& path, qint64 maxBytes, qint64* fileSize = nullptr);

// Bytes [from, from+maxBytes) of a file; fileSize as above.
QByteArray readRange(const QString& path, qint64 from, qint64 maxBytes, qint64* fileSize = nullptr);

// True when another process holds the file open (Windows sharing violation
// on an exclusive open). False elsewhere or when the file is free.
bool fileHeldOpen(const QString& path);

// True when the file's head carries a CONNECTED record, i.e. it began with
// a (re)connection rather than a midnight roll-over of a live session.
bool fileStartsWithConnection(const QString& path);

enum class LinkState { NoSession, Unknown, Connected, Disconnected };

// One script line worth keeping (2026-09-29): a "***WARNING***" line, a
// "***ERROR***" line, or a script death ("Engine Lua FAILED ..."). The
// activity is what master-train was running when it printed, else the
// script tag of the last command echo.
struct Notice {
    QDateTime at;
    QString level;      // "warning" | "error" | "fatal" | "reconnect"
    QString activity;   // "hunt (main)", "locksmithing (before)", "" when unknown
    QString text;       // the line as GrayDR showed it
};

// The level a story line belongs to, or an empty string for an ordinary line.
QString noticeLevel(const QString& line);
// Whether a RECONNECT record's text is a notice: the drop and why, the
// outcome, a give-up (2026-10-02). Not the per-attempt chatter, not a quit.
bool reconnectWorthNoticing(const QString& text);

// Everything the debug-log parser accumulates. Feed it bytes in file order;
// it keeps an incomplete trailing line for the next feed.
struct DebugParseState {
    QByteArray partial;
    QDateTime recordTime;
    bool inVisible = false;
    bool sawConnected = false;      // any CONNECTED record in what was fed
    QDateTime lastRecord;
    QDateTime connectedAt;
    QDateTime disconnectedAt;
    QDateTime lastInboundAt;
    QString activity;               // "hunt (main)"
    QString activityScript;         // whose activity: "master-train" or "zasele"
    QDateTime activityAt;
    QDateTime stoppedAt;            // stop/finish marker after the activity
    QString lastScript;
    QString lastCommand;
    QDateTime lastCommandAt;
    QList<Notice> notices;          // in file order, drained by the tracker
};

void feedDebugBytes(const QByteArray& bytes, DebugParseState* state);

struct SessionSnapshot {
    QString character;
    SessionFiles files;
    bool windowOpen = false;        // debug or normal file still held open
    LinkState link = LinkState::NoSession;
    QDateTime lastActivity;         // newest timestamped debug record
    QDateTime lastInboundAt;        // newest INBOUND record (game traffic)
    QDateTime linkChangedAt;        // time of the CONNECTED/DISCONNECTED marker
    qint64 debugBytesScanned = 0;   // debug bytes read for THIS update
    QString activity;               // last "[master-train] ..." status line
    QDateTime activityAt;
    bool activityRunning = false;   // no stop/finish marker after that line
    QString lastScript;             // script name of the last command echo
    QString lastCommand;            // that command's text
    QDateTime lastCommandAt;
    QStringList lastLines;          // last N non-empty story lines
    QList<Notice> newNotices;       // notices read for THIS update only
    QString problem;                // why something could not be read
};

// Copies the parse state into the snapshot and settles link/activity.
void applyDebugState(const DebugParseState& state, SessionSnapshot* snapshot);

struct SnapshotOptions {
    qint64 debugTailBytes = 512 * 1024;           // first look
    qint64 debugScanCapBytes = 16 * 1024 * 1024;  // deepest first look
    qint64 normalTailBytes = 32 * 1024;
    int storyLines = 10;
    int continuationHops = 3;                     // midnight files to walk back
};

// Parse helpers, exposed for tests.
void parseDebugTail(const QByteArray& tail, SessionSnapshot* snapshot);  // one-shot, fresh state
QStringList parseStoryTail(const QByteArray& tail, int lineCount);

// One character's memory between updates.
class CharacterTracker {
public:
    CharacterTracker() = default;
    explicit CharacterTracker(const QString& character) : character_(character) {}

    SessionSnapshot update(const QString& logRoot, const SnapshotOptions& options = SnapshotOptions());

    QString character() const { return character_; }
    QString debugPath() const { return debugPath_; }
    qint64 offset() const { return offset_; }

private:
    // Fresh look at a file: read back from its end until the activity line
    // shows up or the cap is hit. Leaves the state positioned at the end.
    void coldScan(const QString& path, const SnapshotOptions& options, qint64* bytesRead);
    // A new file appeared: carry a running activity over a midnight roll.
    void carryOver(const QString& logRoot, const DebugParseState& previous, bool hadPrevious,
                   const SnapshotOptions& options, qint64* bytesRead);

    QString character_;
    QString debugPath_;
    qint64 offset_ = 0;
    DebugParseState state_;
};

// One-shot snapshot (a fresh tracker); the window keeps trackers instead.
SessionSnapshot takeSnapshot(const QString& logRoot, const QString& character,
                             const SnapshotOptions& options = SnapshotOptions());

}  // namespace accountboard

#endif
