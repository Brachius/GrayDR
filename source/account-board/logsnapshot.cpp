#include "logsnapshot.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace accountboard {

namespace {

const qint64 kFeedChunkBytes = 4 * 1024 * 1024;
const qint64 kHeadBytes = 8 * 1024;

const QRegularExpression& stampPattern() {
    // debug-2026-09-15_19-55-22-800.log, session-2026-09-15_19-55-22-800-2.txt
    static const QRegularExpression pattern(
        QStringLiteral("(\\d{4}-\\d{2}-\\d{2}_\\d{2}-\\d{2}-\\d{2}-\\d{3})(?:-(\\d+))?\\.(?:log|txt)$"));
    return pattern;
}

// Sort key: stamp first, then the duplicate suffix as a number (a "-2" file
// was opened after the plain one on the same millisecond).
QString stampSortKey(const QString& fileName) {
    const QRegularExpressionMatch match = stampPattern().match(fileName);
    if (!match.hasMatch())
        return QString();
    const int suffix = match.captured(2).isEmpty() ? 1 : match.captured(2).toInt();
    return match.captured(1) + QStringLiteral("-%1").arg(suffix, 6, 10, QLatin1Char('0'));
}

QString newestStampedFile(const QString& directory, const QString& prefix) {
    QDir dir(directory);
    if (!dir.exists())
        return QString();
    QString bestKey;
    QString bestName;
    // entryList only reads NAMES; sizes and times are never consulted.
    const QStringList names = dir.entryList({prefix + QStringLiteral("*")}, QDir::Files);
    for (const QString& name : names) {
        const QString key = stampSortKey(name);
        if (key.isEmpty())
            continue;
        if (bestKey.isEmpty() || key > bestKey) {
            bestKey = key;
            bestName = name;
        }
    }
    return bestName.isEmpty() ? QString() : dir.filePath(bestName);
}

QStringList datedFoldersNewestFirst(const QString& characterDirectory) {
    QDir dir(characterDirectory);
    if (!dir.exists())
        return {};
    QStringList days = dir.entryList({QStringLiteral("????-??-??")},
                                     QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    std::reverse(days.begin(), days.end());
    return days;
}

QDateTime parseRecordTime(const QString& line) {
    // [2026-09-15T20:35:24.466] KIND ...
    if (line.size() < 25 || line.at(0) != QLatin1Char('['))
        return QDateTime();
    const int close = line.indexOf(QLatin1Char(']'));
    if (close < 20)
        return QDateTime();
    return QDateTime::fromString(line.mid(1, close - 1), Qt::ISODateWithMs);
}

bool isQuoted(const QString& value, QChar quote) {
    return value.size() >= 2 && value.startsWith(quote) && value.endsWith(quote);
}

void feedDebugLine(QString line, DebugParseState* state) {
    // Story text GrayDR showed for a master-train step: "[Lua] [master-train]
    // main: hunt". The label may carry spaces ("Osrel startup: om", "Osrel
    // between steps: buffs"); the activity name never does.
    static const QRegularExpression activityLine(
        QStringLiteral("^\\[Lua\\] \\[master-train\\] ([^:]+): (\\S+)\\s*$"));
    // The engine's start line arrives before the first step prints; until
    // then master-train is "starting up", not absent (Tirax, 2026-09-16).
    static const QRegularExpression startLine(
        QStringLiteral("^\\[Lua\\] \\[Engine\\] master-train(?: \\(cascade\\))?: started\\s*$"));
    // Anything that ends master-train after its last activity line: a kill,
    // a graceful stop, a quit, the connection dropping, the plan finishing,
    // or the engine reporting master-train's own end. The engine names the
    // script since 2026-09-16 ("Engine Lua finished: master-train."); the
    // older anonymous "Engine Lua finished." is printed for ANY script
    // (an hourly helper on Ratti) and is ignored. An anonymous FAILED
    // (old GrayDR) still counts: a crash is what the board is for.
    static const QRegularExpression stopLine(
        QStringLiteral("^(?:\\[Lua\\] \\[Engine\\] (?:killed \\d+ script|graceful stop: |quit|connection lost: stopped)"
                       "|Engine Lua FAILED: (?![A-Za-z0-9_.-]+: )"
                       ")"));
    static const QRegularExpression masterTrainStopLine(
        QStringLiteral("^(?:\\[Lua\\] \\[master-train\\] (?:graceful stop|plan complete)"
                       "|Engine Lua (?:finished|stopped|FAILED): (?:\\S*[/\\\\])?master-train(?:\\.lua)?(?:[.:]|$)"
                       ")"));
    // zasele (the Hollow Eve task loop) shows like master-train (Brachius
    // 2026-11-01): its own "[Lua] [zasele] making rope 2 of 5" lines are
    // what it is doing, and the engine's end line for it stops it. zasele2
    // (no repairs) prints the same [zasele] lines, so its start and end
    // count too (Braxa stayed yellow after a stop, Brachius 2026-11-02).
    static const QRegularExpression zaseleLine(
        QStringLiteral("^\\[Lua\\] \\[zasele\\] (.+?)\\s*$"));
    static const QRegularExpression zaseleStopLine(
        QStringLiteral("^Engine Lua (?:finished|stopped|FAILED): (?:\\S*[/\\\\])?zasele2?(?:\\.lua)?(?:[.:]|$)"));
    static const QRegularExpression zaseleStartLine(
        QStringLiteral("^\\[Lua\\] \\[Engine\\] zasele2?(?: \\(cascade\\))?: started\\s*$"));
    // Command echo: "[hunt]>attack"
    static const QRegularExpression echoLine(QStringLiteral("^\\[([^\\]\\s]+)\\]>(.*)$"));

    if (line.endsWith(QLatin1Char('\r')))
        line.chop(1);
    const QDateTime stamp = parseRecordTime(line);
    if (stamp.isValid()) {
        state->recordTime = stamp;
        state->lastRecord = stamp;
        const QString kind = line.mid(line.indexOf(QLatin1Char(']')) + 2).section(QLatin1Char(' '), 0, 0);
        state->inVisible = kind == QLatin1String("VISIBLE");
        if (kind == QLatin1String("CONNECTED")) {
            state->connectedAt = stamp;
            state->sawConnected = true;
        } else if (kind == QLatin1String("DISCONNECTED")) {
            state->disconnectedAt = stamp;
        } else if (kind == QLatin1String("INBOUND")) {
            state->lastInboundAt = stamp;
        } else if (kind == QLatin1String("RECONNECT")) {
            // The reconnect controller's own lines (Brachius 2026-10-02: a
            // notification on every reconnect, like warnings and deaths).
            const QString text =
                line.mid(line.indexOf(QLatin1String("RECONNECT")) + 9).trimmed();
            if (reconnectWorthNoticing(text)) {
                Notice notice;
                notice.at = stamp;
                notice.level = QStringLiteral("reconnect");
                notice.text = QStringLiteral("[Reconnect] ") + text;
                state->notices << notice;
            }
        }
        return;
    }
    if (!state->inVisible || line.isEmpty())
        return;
    const QString level = noticeLevel(line);
    if (!level.isEmpty()) {
        Notice notice;
        notice.at = state->recordTime;
        notice.level = level;
        notice.activity = state->stoppedAt.isValid() ? QString() : state->activity;
        if (notice.activity.isEmpty() && !state->lastScript.isEmpty())
            notice.activity = state->lastScript;
        notice.text = line;
        state->notices << notice;
        // A script death is also a stop line below; a warning is only a notice.
    }
    // Stops first: "graceful stop: securing hands" also has a colon. A
    // script's own end line stops only that script's activity.
    const bool zaseleActive = state->activityScript == QLatin1String("zasele");
    if (stopLine.match(line).hasMatch() ||
        (!zaseleActive && masterTrainStopLine.match(line).hasMatch()) ||
        (zaseleActive && zaseleStopLine.match(line).hasMatch())) {
        state->stoppedAt = state->recordTime;
        return;
    }
    QRegularExpressionMatch match = activityLine.match(line);
    if (match.hasMatch()) {
        state->activity = match.captured(2) + QStringLiteral(" (") + match.captured(1) + QLatin1Char(')');
        state->activityScript = QStringLiteral("master-train");
        state->activityAt = state->recordTime;
        state->stoppedAt = QDateTime();
        return;
    }
    if (startLine.match(line).hasMatch()) {
        state->activity = QStringLiteral("starting up");
        state->activityScript = QStringLiteral("master-train");
        state->activityAt = state->recordTime;
        state->stoppedAt = QDateTime();
        return;
    }
    match = zaseleLine.match(line);
    if (match.hasMatch()) {
        state->activity = QStringLiteral("zasele: ") + match.captured(1);
        state->activityScript = QStringLiteral("zasele");
        state->activityAt = state->recordTime;
        state->stoppedAt = QDateTime();
        return;
    }
    if (zaseleStartLine.match(line).hasMatch()) {
        state->activity = QStringLiteral("zasele: starting up");
        state->activityScript = QStringLiteral("zasele");
        state->activityAt = state->recordTime;
        state->stoppedAt = QDateTime();
        return;
    }
    match = echoLine.match(line);
    if (match.hasMatch()) {
        state->lastScript = match.captured(1);
        state->lastCommand = match.captured(2).trimmed();
        state->lastCommandAt = state->recordTime;
    }
}

// Read back from the end of `path` until the activity line shows up or the
// cap is hit. Returns the state of everything from the chosen start to the
// end of the file; `end` receives the file size that was read up to.
DebugParseState scanBack(const QString& path, const SnapshotOptions& options, qint64* end,
                         qint64* bytesRead, bool* readable) {
    DebugParseState state;
    qint64 span = options.debugTailBytes;
    *readable = true;
    for (;;) {
        qint64 fileSize = 0;
        const QByteArray tail = readTail(path, span, &fileSize);
        if (tail.isEmpty() && fileSize > 0) {
            *readable = false;
            *end = 0;
            return DebugParseState();
        }
        state = DebugParseState();
        feedDebugBytes(tail, &state);
        *bytesRead += tail.size();
        *end = fileSize;
        const bool wholeFile = fileSize <= span;
        if (!state.activity.isEmpty() || wholeFile || span >= options.debugScanCapBytes)
            return state;
        span = qMin(span * 4, options.debugScanCapBytes);
    }
}

}  // namespace

bool reconnectWorthNoticing(const QString& text) {
    // The drop itself (reconnecting or not, and why), the outcome, and a
    // give-up. The per-attempt chatter in between is left out, and so is a
    // drop the user caused (their own quit, GrayDR closing).
    if (text.startsWith(QLatin1String("Disconnected"))) {
        return !text.contains(QLatin1String("your own quit")) &&
               !text.contains(QLatin1String("GrayDR is closing"));
    }
    return text.contains(QLatin1String("Giving up")) ||
           text.startsWith(QLatin1String("Reconnect recovery")) ||
           text.contains(QLatin1String("could not be restarted"));
}

QString noticeLevel(const QString& line) {
    if (line.startsWith(QLatin1String("Engine Lua FAILED")))
        return QStringLiteral("fatal");
    if (line.contains(QLatin1String("***ERROR***")))
        return QStringLiteral("error");
    if (line.contains(QLatin1String("***WARNING***")))
        return QStringLiteral("warning");
    return QString();
}

QString logRootFromYamlText(const QString& yamlText, const QString& yamlDirectory) {
    // The logging block sits under each character in engine.yaml (indented,
    // often with a trailing space after the key); the first one wins, the
    // same way tools/Log-Status.ps1 reads it.
    static const QRegularExpression pattern(
        QStringLiteral("(?m)^[ \\t]*logging:[ \\t]*\\r?$(?:\\r?\\n[ \\t]+\\S[^\\r\\n]*)*?\\r?\\n[ \\t]+directory:[ \\t]*([^\\r\\n#]*)"));
    const QRegularExpressionMatch match = pattern.match(yamlText);
    QString value = match.hasMatch() ? match.captured(1).trimmed() : QString();
    if (isQuoted(value, QLatin1Char('"')) || isQuoted(value, QLatin1Char('\'')))
        value = value.mid(1, value.size() - 2).trimmed();
    if (value.isEmpty())
        return QDir(yamlDirectory).filePath(QStringLiteral("logs"));
    return QDir::cleanPath(QDir(yamlDirectory).filePath(value));
}

QString resolveLogRoot(const QString& engineYamlPath) {
    QFile file(engineYamlPath);
    const QString directory = QFileInfo(engineYamlPath).absolutePath();
    if (!file.open(QIODevice::ReadOnly))
        return QDir(directory).filePath(QStringLiteral("logs"));
    return logRootFromYamlText(QString::fromUtf8(file.readAll()), directory);
}

QStringList discoverCharacters(const QString& logRoot) {
    QStringList names;
    for (const QString& mode : {QStringLiteral("debug"), QStringLiteral("normal")}) {
        QDir dir(QDir(logRoot).filePath(mode));
        if (!dir.exists())
            continue;
        const QStringList folders = dir.entryList({QStringLiteral("DR-*")},
                                                  QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& folder : folders) {
            const QString name = folder.mid(3);
            if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive))
                names << name;
        }
    }
    std::sort(names.begin(), names.end(),
              [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return names;
}

QString stampOfFileName(const QString& fileName) {
    const QRegularExpressionMatch match = stampPattern().match(QFileInfo(fileName).fileName());
    if (!match.hasMatch())
        return QString();
    return match.captured(2).isEmpty() ? match.captured(1)
                                       : match.captured(1) + QStringLiteral("-") + match.captured(2);
}

SessionFiles newestSession(const QString& logRoot, const QString& character) {
    SessionFiles files;
    files.character = character;
    const QString debugRoot = QDir(logRoot).filePath(QStringLiteral("debug/DR-") + character);
    const QString normalRoot = QDir(logRoot).filePath(QStringLiteral("normal/DR-") + character);

    for (const QString& day : datedFoldersNewestFirst(debugRoot)) {
        const QString path = newestStampedFile(QDir(debugRoot).filePath(day), QStringLiteral("debug-"));
        if (path.isEmpty())
            continue;
        files.debugPath = path;
        files.stamp = stampOfFileName(path);
        const QString twin = QDir(QDir(normalRoot).filePath(day))
                                 .filePath(QStringLiteral("session-") + files.stamp + QStringLiteral(".txt"));
        if (QFileInfo::exists(twin))
            files.normalPath = twin;
        break;
    }
    if (files.normalPath.isEmpty()) {
        for (const QString& day : datedFoldersNewestFirst(normalRoot)) {
            const QString path = newestStampedFile(QDir(normalRoot).filePath(day), QStringLiteral("session-"));
            if (path.isEmpty())
                continue;
            const QString stamp = stampOfFileName(path);
            // Never pair a story file with an OLDER debug session.
            if (files.debugPath.isEmpty() || stamp >= files.stamp) {
                files.normalPath = path;
                if (files.debugPath.isEmpty())
                    files.stamp = stamp;
            }
            break;
        }
    }
    return files;
}

QString previousDebugFile(const QString& logRoot, const QString& character, const QString& debugPath) {
    const QString currentKey = stampSortKey(QFileInfo(debugPath).fileName());
    if (currentKey.isEmpty())
        return QString();
    const QString debugRoot = QDir(logRoot).filePath(QStringLiteral("debug/DR-") + character);
    QString bestKey;
    QString bestPath;
    for (const QString& day : datedFoldersNewestFirst(debugRoot)) {
        QDir dir(QDir(debugRoot).filePath(day));
        const QStringList names = dir.entryList({QStringLiteral("debug-*")}, QDir::Files);
        for (const QString& name : names) {
            const QString key = stampSortKey(name);
            if (key.isEmpty() || key >= currentKey)
                continue;
            if (bestKey.isEmpty() || key > bestKey) {
                bestKey = key;
                bestPath = dir.filePath(name);
            }
        }
        if (!bestPath.isEmpty())
            return bestPath;  // newer folders were scanned first
    }
    return QString();
}

QByteArray readRange(const QString& path, qint64 from, qint64 maxBytes, qint64* fileSize) {
    if (fileSize != nullptr)
        *fileSize = 0;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    // size() comes from the opened handle, which is the true length even
    // while another process is still appending.
    const qint64 size = file.size();
    if (fileSize != nullptr)
        *fileSize = size;
    if (from < 0)
        from = qMax<qint64>(0, size + from);
    if (from >= size || maxBytes <= 0)
        return QByteArray();
    if (!file.seek(from))
        return QByteArray();
    return file.read(qMin(maxBytes, size - from));
}

QByteArray readTail(const QString& path, qint64 maxBytes, qint64* fileSize) {
    qint64 size = 0;
    QByteArray bytes = readRange(path, -maxBytes, maxBytes, &size);
    if (fileSize != nullptr)
        *fileSize = size;
    if (size > maxBytes) {
        // Drop the partial first line so every kept line is whole.
        const int newline = bytes.indexOf('\n');
        if (newline >= 0)
            bytes.remove(0, newline + 1);
    }
    return bytes;
}

bool fileHeldOpen(const QString& path) {
#ifdef Q_OS_WIN
    const std::wstring wide = QDir::toNativeSeparators(path).toStdWString();
    HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        return false;
    }
    return GetLastError() == ERROR_SHARING_VIOLATION;
#else
    Q_UNUSED(path);
    return false;
#endif
}

bool fileStartsWithConnection(const QString& path) {
    DebugParseState head;
    feedDebugBytes(readRange(path, 0, kHeadBytes), &head);
    return head.sawConnected;
}

void feedDebugBytes(const QByteArray& bytes, DebugParseState* state) {
    QByteArray data = state->partial + bytes;
    int start = 0;
    for (;;) {
        const int newline = data.indexOf('\n', start);
        if (newline < 0)
            break;
        feedDebugLine(QString::fromUtf8(data.constData() + start, newline - start), state);
        start = newline + 1;
    }
    state->partial = data.mid(start);
}

void applyDebugState(const DebugParseState& state, SessionSnapshot* snapshot) {
    snapshot->lastActivity = state.lastRecord;
    snapshot->lastInboundAt = state.lastInboundAt;
    snapshot->activity = state.activity;
    snapshot->activityAt = state.activityAt;
    snapshot->lastScript = state.lastScript;
    snapshot->lastCommand = state.lastCommand;
    snapshot->lastCommandAt = state.lastCommandAt;
    snapshot->link = LinkState::Unknown;
    snapshot->linkChangedAt = QDateTime();
    if (state.stoppedAt.isValid() && !state.activity.isEmpty()) {
        snapshot->activity += QStringLiteral(" - stopped ") + state.stoppedAt.toString(QStringLiteral("HH:mm:ss"));
    }
    snapshot->activityRunning = !state.activity.isEmpty() && !state.stoppedAt.isValid();
    // Game traffic is the proof of a live link: INBOUND records only exist
    // while the socket is up. A DISCONNECTED marker with no traffic after it
    // means the link is down; the CONNECTED marker only supplies the "since"
    // time when it was inside what was read.
    const QDateTime evidence = qMax(state.lastInboundAt, state.connectedAt);
    if (state.disconnectedAt.isValid() && (!evidence.isValid() || state.disconnectedAt > evidence)) {
        snapshot->link = LinkState::Disconnected;
        snapshot->linkChangedAt = state.disconnectedAt;
    } else if (evidence.isValid()) {
        snapshot->link = LinkState::Connected;
        snapshot->linkChangedAt = state.connectedAt;
    }
}

void parseDebugTail(const QByteArray& tail, SessionSnapshot* snapshot) {
    DebugParseState state;
    feedDebugBytes(tail, &state);
    applyDebugState(state, snapshot);
}

QStringList parseStoryTail(const QByteArray& tail, int lineCount) {
    const QString text = QString::fromUtf8(tail);
    QStringList kept;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int index = lines.size() - 1; index >= 0 && kept.size() < lineCount; --index) {
        QString line = lines.at(index);
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.trimmed().isEmpty())
            continue;
        kept.prepend(line);
    }
    return kept;
}

void CharacterTracker::coldScan(const QString& path, const SnapshotOptions& options, qint64* bytesRead) {
    qint64 end = 0;
    bool readable = true;
    state_ = scanBack(path, options, &end, bytesRead, &readable);
    offset_ = end;
}

void CharacterTracker::carryOver(const QString& logRoot, const DebugParseState& previous, bool hadPrevious,
                                 const SnapshotOptions& options, qint64* bytesRead) {
    // Only a file that did NOT begin with a connection can be the
    // continuation of a running session.
    QString path = debugPath_;
    if (fileStartsWithConnection(path))
        return;
    const QDateTime stopInNewFile = state_.stoppedAt;
    auto adopt = [this, stopInNewFile](const DebugParseState& older) {
        state_.activity = older.activity;
        state_.activityAt = older.activityAt;
        state_.stoppedAt = stopInNewFile.isValid() ? stopInNewFile : older.stoppedAt;
        if (state_.lastScript.isEmpty()) {
            state_.lastScript = older.lastScript;
            state_.lastCommand = older.lastCommand;
            state_.lastCommandAt = older.lastCommandAt;
        }
    };
    // What this tracker was holding when the roll-over happened is the
    // cheapest and most complete answer.
    if (hadPrevious && !previous.activity.isEmpty()) {
        adopt(previous);
        return;
    }
    // Otherwise walk back through the files on disk, one midnight at a time.
    for (int hop = 0; hop < options.continuationHops; ++hop) {
        const QString older = previousDebugFile(logRoot, character_, path);
        if (older.isEmpty())
            return;
        qint64 end = 0;
        bool readable = true;
        const DebugParseState olderState = scanBack(older, options, &end, bytesRead, &readable);
        if (!olderState.activity.isEmpty()) {
            adopt(olderState);
            return;
        }
        if (fileStartsWithConnection(older))
            return;
        path = older;
    }
}

SessionSnapshot CharacterTracker::update(const QString& logRoot, const SnapshotOptions& options) {
    SessionSnapshot snapshot;
    snapshot.character = character_;
    snapshot.files = newestSession(logRoot, character_);
    if (!snapshot.files.found()) {
        snapshot.problem = QStringLiteral("no session logs");
        debugPath_.clear();
        offset_ = 0;
        state_ = DebugParseState();
        return snapshot;
    }
    snapshot.link = LinkState::Unknown;
    qint64 bytesRead = 0;
    if (snapshot.files.debugPath.isEmpty()) {
        snapshot.problem = QStringLiteral("no debug log (connection state unknown)");
        debugPath_.clear();
        offset_ = 0;
        state_ = DebugParseState();
    } else {
        snapshot.windowOpen = fileHeldOpen(snapshot.files.debugPath);
        if (snapshot.files.debugPath != debugPath_) {
            // Drain what the old file received after the last update before
            // leaving it: the stop and finish lines written in the seconds
            // before midnight fell into that gap and a stopped master-train
            // was carried into the new day as running (Draegoth 2026-09-17).
            if (!debugPath_.isEmpty()) {
                for (;;) {
                    qint64 oldSize = 0;
                    const QByteArray rest = readRange(debugPath_, offset_, kFeedChunkBytes, &oldSize);
                    if (rest.isEmpty())
                        break;
                    feedDebugBytes(rest, &state_);
                    offset_ += rest.size();
                    bytesRead += rest.size();
                    if (rest.size() < kFeedChunkBytes)
                        break;
                }
            }
            const DebugParseState previous = state_;
            const bool hadPrevious = !debugPath_.isEmpty();
            debugPath_ = snapshot.files.debugPath;
            coldScan(debugPath_, options, &bytesRead);
            if (state_.activity.isEmpty())
                carryOver(logRoot, previous, hadPrevious, options, &bytesRead);
        } else {
            for (;;) {
                qint64 fileSize = 0;
                const QByteArray bytes = readRange(debugPath_, offset_, kFeedChunkBytes, &fileSize);
                if (fileSize < offset_) {
                    // Shorter than last time: not the file we were reading.
                    coldScan(debugPath_, options, &bytesRead);
                    break;
                }
                if (bytes.isEmpty())
                    break;
                feedDebugBytes(bytes, &state_);
                offset_ += bytes.size();
                bytesRead += bytes.size();
                if (bytes.size() < kFeedChunkBytes)
                    break;
            }
        }
        applyDebugState(state_, &snapshot);
        snapshot.newNotices = state_.notices;
        state_.notices.clear();
        snapshot.debugBytesScanned = bytesRead;
        if (!state_.lastRecord.isValid() && offset_ == 0)
            snapshot.problem = QStringLiteral("debug log empty or unreadable");
    }
    if (!snapshot.files.normalPath.isEmpty()) {
        if (!snapshot.windowOpen)
            snapshot.windowOpen = fileHeldOpen(snapshot.files.normalPath);
        snapshot.lastLines = parseStoryTail(readTail(snapshot.files.normalPath, options.normalTailBytes),
                                            options.storyLines);
    }
    return snapshot;
}

SessionSnapshot takeSnapshot(const QString& logRoot, const QString& character,
                             const SnapshotOptions& options) {
    CharacterTracker tracker(character);
    return tracker.update(logRoot, options);
}

}  // namespace accountboard
