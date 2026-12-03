// Account Board: log discovery and parsing against files written the way
// engine/sessionlogger.cpp writes them. No GrayDR process is involved.
#include "boardwindow.h"
#include "logsnapshot.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace accountboard;

namespace {

void writeFile(const QString& path, const QByteArray& bytes) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
}

QByteArray record(const char* stamp, const char* kind, const QByteArray& payload = QByteArray()) {
    QByteArray bytes = QByteArray("[") + stamp + "] " + kind + "\n";
    if (!payload.isEmpty())
        bytes += payload + "\n";
    return bytes + "\n";
}

}  // namespace

class EngineAccountBoardTest : public QObject {
    Q_OBJECT

private slots:
    void logRootBlankMeansLogsBesideTheYaml() {
        QCOMPARE(logRootFromYamlText("logging:\n  normal: true\n  directory:\n", "C:/p/default"),
                 QString("C:/p/default/logs"));
        QCOMPARE(logRootFromYamlText("other:\n  directory: X\n", "C:/p/default"),
                 QString("C:/p/default/logs"));
    }

    void logRootReadsTheLoggingSectionOnly() {
        const QString yaml = "snapshots:\n  directory: C:/wrong\nlogging:\n  normal: true\n"
                             "  directory: \"D:/GrayDR logs\"\n  debug: true\n";
        QCOMPARE(logRootFromYamlText(yaml, "C:/p/default"), QString("D:/GrayDR logs"));
        QCOMPARE(logRootFromYamlText("logging:\r\n  directory: 'logs/here'\r\n", "C:/p/default"),
                 QString("C:/p/default/logs/here"));
        // The live file nests the block under each character, key followed
        // by a trailing space, Windows path unquoted.
        const QString nested = "characters:\n  Alaint:\n    hunting_room_min_mana: 0\n    logging: \n"
                               "      debug_enabled: true\n      directory: D:\\GrayDR logs\n"
                               "      normal_enabled: true\n    loot_additions: \n      - iron marble\n";
        QCOMPARE(logRootFromYamlText(nested, "C:/p/default"), QString("D:/GrayDR logs"));
    }

    void newestSessionIsChosenByFileNameStampNotByMetadata() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString debug = root.filePath("debug/DR-Test");
        const QString normal = root.filePath("normal/DR-Test");
        writeFile(debug + "/2026-09-14/debug-2026-09-14_23-00-00-000.log", "old\n");
        writeFile(debug + "/2026-09-15/debug-2026-09-15_08-00-00-000.log", "morning\n");
        writeFile(debug + "/2026-09-15/debug-2026-09-15_09-00-00-000.log", "later\n");
        writeFile(debug + "/2026-09-15/debug-2026-09-15_09-00-00-000-2.log", "later twin\n");
        writeFile(normal + "/2026-09-15/session-2026-09-15_08-00-00-000.txt", "morning story\n");
        writeFile(normal + "/2026-09-15/session-2026-09-15_09-00-00-000-2.txt", "later story\n");
        // Make the OLD file the most recently modified one; it must not win.
        writeFile(debug + "/2026-09-14/debug-2026-09-14_23-00-00-000.log", "old but touched\n");

        const SessionFiles files = newestSession(root.path(), "Test");
        QCOMPARE(files.stamp, QString("2026-09-15_09-00-00-000-2"));
        QVERIFY(files.debugPath.endsWith("debug-2026-09-15_09-00-00-000-2.log"));
        QVERIFY(files.normalPath.endsWith("session-2026-09-15_09-00-00-000-2.txt"));

        QCOMPARE(discoverCharacters(root.path()), QStringList{"Test"});
        QVERIFY(!newestSession(root.path(), "Nobody").found());
    }

    void readTailKeepsWholeLinesOnly() {
        QTemporaryDir root;
        QByteArray content;
        for (int line = 1; line <= 200; ++line)
            content += QByteArray("line ") + QByteArray::number(line) + "\n";
        const QString path = root.filePath("big.log");
        writeFile(path, content);
        const QByteArray tail = readTail(path, 64);
        QVERIFY(tail.startsWith("line "));
        QVERIFY(tail.endsWith("line 200\n"));
        QVERIFY(tail.size() < 64);
        QCOMPARE(readTail(path, 1 << 20), content);
    }

    void debugTailYieldsLinkActivityAndLastCommand() {
        QByteArray tail;
        tail += record("2026-09-15T19:55:23.126", "CONNECTED");
        tail += record("2026-09-15T19:55:30.000", "VISIBLE", "[Lua] [master-train] 3: hunt");
        tail += record("2026-09-15T19:55:31.000", "OUTBOUND 12 bytes; command=1", "<c>attack");
        tail += record("2026-09-15T19:55:31.001", "VISIBLE", "[hunt]>attack");
        tail += record("2026-09-15T19:55:32.500", "INBOUND 40 bytes", "<prompt time=\"1\">&gt;</prompt>");
        SessionSnapshot snapshot;
        parseDebugTail(tail, &snapshot);
        QCOMPARE(snapshot.link, LinkState::Connected);
        QCOMPARE(snapshot.linkChangedAt.toString(Qt::ISODate), QString("2026-09-15T19:55:23"));
        QCOMPARE(snapshot.lastActivity.toString(Qt::ISODateWithMs), QString("2026-09-15T19:55:32.500"));
        QCOMPARE(snapshot.activity, QString("hunt (3)"));
        QCOMPARE(snapshot.activityAt.toString(Qt::ISODate), QString("2026-09-15T19:55:30"));
        QCOMPARE(snapshot.lastScript, QString("hunt"));
        QCOMPARE(snapshot.lastCommand, QString("attack"));
    }

    void debugTailSeesDisconnectsAndStops() {
        QByteArray tail;
        tail += record("2026-09-15T19:55:23.126", "CONNECTED");
        tail += record("2026-09-15T19:56:00.000", "VISIBLE", "[Lua] [master-train] before: burgle");
        tail += record("2026-09-15T19:57:00.000", "VISIBLE", "[Lua] [Engine] killed 1 script(s)");
        tail += record("2026-09-15T19:58:00.000", "DISCONNECTED");
        SessionSnapshot snapshot;
        parseDebugTail(tail, &snapshot);
        QCOMPARE(snapshot.link, LinkState::Disconnected);
        QCOMPARE(snapshot.activity, QString("burgle (before) - stopped 19:57:00"));
        QVERIFY(!snapshot.activityRunning);

        // A reconnect after the drop wins again, and a fresh activity line
        // clears the stop.
        tail += record("2026-09-15T19:59:00.000", "CONNECTED");
        tail += record("2026-09-15T19:59:30.000", "VISIBLE", "[Lua] [master-train] main: hunt");
        SessionSnapshot again;
        parseDebugTail(tail, &again);
        QCOMPARE(again.link, LinkState::Connected);
        QCOMPARE(again.activity, QString("hunt (main)"));
        QVERIFY(again.activityRunning);

        // Every way master-train can end after that line: a graceful stop,
        // the script finishing or failing BY NAME, an anonymous failure
        // from an older GrayDR, or the connection dropping.
        const QList<QByteArray> endings{
            "[Lua] [master-train] graceful stop: at safe room 2032019",
            "Engine Lua finished: master-train.",
            "Engine Lua FAILED: master-train: C:/x/master-train.lua:12: attempt to index nil",
            "Engine Lua FAILED: profit tracker response watcher failed",
            "Engine Lua FAILED: C:/x/master-train.lua:12: attempt to index nil",
            "Engine Lua stopped: C:/x/master-train.lua.",
            "Engine Lua stopped: master-train.",
            "[Lua] [Engine] connection lost: stopped 1 script(s)",
            "[Lua] [master-train] plan complete"};
        for (const QByteArray& ending : endings) {
            SessionSnapshot ended;
            parseDebugTail(tail + record("2026-09-15T20:00:00.000", "VISIBLE", ending), &ended);
            QVERIFY2(!ended.activityRunning, ending.constData());
            QCOMPARE(ended.activity, QString("hunt (main) - stopped 20:00:00"));
        }
        // Other scripts ending must NOT stop master-train: the anonymous
        // "finished." (an hourly helper on Ratti, 2026-09-15) and any
        // named script that is not master-train.
        const QList<QByteArray> others{
            "Engine Lua finished.",
            "Engine Lua finished: afk.",
            "Engine Lua FAILED: afk: C:/x/afk.lua:3: boom",
            "Engine Lua stopped: C:/x/afk.lua.",
            "[Lua] [master-train] resolved room 'safe_room' to 2032019 (safe_room)"};
        for (const QByteArray& other : others) {
            SessionSnapshot still;
            parseDebugTail(tail + record("2026-09-15T20:00:00.000", "VISIBLE", other), &still);
            QVERIFY2(still.activityRunning, other.constData());
            QCOMPARE(still.activity, QString("hunt (main)"));
        }
    }

    void startupAndOsrelStepsCountAsRunning() {
        // Tirax 2026-09-16 00:23: master-train started, ran its Osrel
        // startup steps (labels with spaces), and printed no one-word step
        // for 14 s. The board showed "no activity" in red.
        QByteArray tail = record("2026-09-16T00:22:40.000", "CONNECTED");
        tail += record("2026-09-16T00:22:45.000", "VISIBLE", "Engine Lua finished: wrayth-prime.");
        SessionSnapshot before;
        parseDebugTail(tail, &before);
        QVERIFY(before.activity.isEmpty());

        tail += record("2026-09-16T00:23:01.000", "VISIBLE", "[Lua] [Engine] master-train (cascade): started");
        SessionSnapshot started;
        parseDebugTail(tail, &started);
        QCOMPARE(started.activity, QString("starting up"));
        QVERIFY(started.activityRunning);

        tail += record("2026-09-16T00:23:02.000", "VISIBLE", "[Lua] [master-train] Osrel startup: om");
        SessionSnapshot osrel;
        parseDebugTail(tail, &osrel);
        QCOMPARE(osrel.activity, QString("om (Osrel startup)"));
        QVERIFY(osrel.activityRunning);

        tail += record("2026-09-16T00:23:10.000", "VISIBLE",
                       "[Lua] [master-train] normal buffs after Osrel startup: buffs");
        tail += record("2026-09-16T00:23:15.000", "VISIBLE", "[Lua] [master-train] before: pouch-appraisal");
        tail += record("2026-09-16T00:40:00.000", "VISIBLE", "[Lua] [master-train] Osrel between steps: buffs");
        SessionSnapshot between;
        parseDebugTail(tail, &between);
        QCOMPARE(between.activity, QString("buffs (Osrel between steps)"));
        QVERIFY(between.activityRunning);

        // A graceful stop line has a colon too and must still read as a stop.
        tail += record("2026-09-16T00:41:00.000", "VISIBLE", "[Lua] [master-train] graceful stop: securing hands");
        SessionSnapshot stopped;
        parseDebugTail(tail, &stopped);
        QVERIFY(!stopped.activityRunning);
        QCOMPARE(stopped.activity, QString("buffs (Osrel between steps) - stopped 00:41:00"));

        // A plain (non-cascade) start reads the same way.
        SessionSnapshot plain;
        parseDebugTail(record("2026-09-16T01:00:00.000", "VISIBLE", "[Lua] [Engine] master-train: started"), &plain);
        QCOMPARE(plain.activity, QString("starting up"));
    }

    void fiveQuietMinutesTurnTheLinkRed() {
        SessionSnapshot snapshot;
        snapshot.files.debugPath = "x";  // found()
        snapshot.windowOpen = true;
        snapshot.link = LinkState::Connected;
        snapshot.lastInboundAt = QDateTime::fromString("2026-09-15T20:00:00", Qt::ISODate);
        snapshot.activity = "hunt (main)";
        snapshot.activityRunning = true;
        const QList<Probe> probes = defaultProbes();

        const QDateTime fresh = snapshot.lastInboundAt.addSecs(4 * 60);
        QVERIFY(linkHealthy(snapshot, fresh));
        QVERIFY(connectionText(snapshot, fresh).startsWith("Connected"));
        QVERIFY(probes.first().healthy(snapshot, fresh));

        const QDateTime stale = snapshot.lastInboundAt.addSecs(6 * 60);
        QVERIFY(!linkHealthy(snapshot, stale));
        QCOMPARE(connectionText(snapshot, stale),
                 QString("NO TRAFFIC for 6 min - window open - last game traffic 20:00:00 (frozen or dropped?)"));
        QVERIFY(!probes.first().healthy(snapshot, stale));

        // A stopped script on a live link is red too.
        snapshot.activityRunning = false;
        QVERIFY(!probes.first().healthy(snapshot, fresh));
        QVERIFY(!probes.at(1).healthy);  // Last command has no health check
    }

    void gameTrafficProvesTheLinkWithoutAConnectMarker() {
        QByteArray tail;
        tail += record("2026-09-15T20:30:00.000", "INBOUND 40 bytes", "<prompt time=\"1\">&gt;</prompt>");
        SessionSnapshot snapshot;
        parseDebugTail(tail, &snapshot);
        QCOMPARE(snapshot.link, LinkState::Connected);
        QVERIFY(!snapshot.linkChangedAt.isValid());
        QCOMPARE(snapshot.lastInboundAt.toString(Qt::ISODate), QString("2026-09-15T20:30:00"));

        tail += record("2026-09-15T20:31:00.000", "DISCONNECTED");
        SessionSnapshot dropped;
        parseDebugTail(tail, &dropped);
        QCOMPARE(dropped.link, LinkState::Disconnected);

        tail += record("2026-09-15T20:32:00.000", "INBOUND 40 bytes", "<prompt time=\"2\">&gt;</prompt>");
        SessionSnapshot back;
        parseDebugTail(tail, &back);
        QCOMPARE(back.link, LinkState::Connected);

        SessionSnapshot quiet;
        parseDebugTail(record("2026-09-15T20:33:00.000", "VISIBLE", "[hunt]>look"), &quiet);
        QCOMPARE(quiet.link, LinkState::Unknown);
    }

    void activityLineIsFoundBehindAMegabyteOfTraffic() {
        QTemporaryDir root;
        const QString stamp = "2026-09-15_19-55-22-800";
        QByteArray debug = record("2026-09-15T19:55:23.126", "CONNECTED");
        debug += record("2026-09-15T19:56:00.000", "VISIBLE", "[Lua] [master-train] 2: hunt");
        const QByteArray filler = record("2026-09-15T19:57:00.000", "INBOUND 64 bytes",
                                         QByteArray(64, 'x'));
        while (debug.size() < 1200 * 1024)
            debug += filler;
        writeFile(root.filePath("debug/DR-Test/2026-09-15/debug-" + stamp + ".log"), debug);

        SnapshotOptions options;
        options.debugTailBytes = 64 * 1024;
        const SessionSnapshot snapshot = takeSnapshot(root.path(), "Test", options);
        QCOMPARE(snapshot.activity, QString("hunt (2)"));
        QCOMPARE(snapshot.link, LinkState::Connected);
        QVERIFY(snapshot.debugBytesScanned > 1024 * 1024);

        // Capped: a session with no activity line stops looking at the cap.
        options.debugScanCapBytes = 256 * 1024;
        QByteArray plain;
        while (plain.size() < 600 * 1024)
            plain += filler;
        writeFile(root.filePath("debug/DR-Plain/2026-09-15/debug-" + stamp + ".log"), plain);
        const SessionSnapshot capped = takeSnapshot(root.path(), "Plain", options);
        QVERIFY(capped.activity.isEmpty());
        // Each deeper look is a fresh tail read: 64 KB then the 256 KB cap.
        QVERIFY(capped.debugBytesScanned <= (64 + 256) * 1024);
        QCOMPARE(capped.link, LinkState::Connected);
    }

    void trackerReadsOnlyTheNewBytesOnLaterUpdates() {
        QTemporaryDir root;
        const QString stamp = "2026-09-15_19-55-22-800";
        const QString path = root.filePath("debug/DR-Test/2026-09-15/debug-" + stamp + ".log");
        QByteArray debug = record("2026-09-15T19:55:23.126", "CONNECTED");
        debug += record("2026-09-15T19:56:00.000", "VISIBLE", "[Lua] [master-train] main: hunt");
        const QByteArray filler = record("2026-09-15T19:57:00.000", "INBOUND 64 bytes", QByteArray(64, 'x'));
        while (debug.size() < 900 * 1024)
            debug += filler;
        writeFile(path, debug);

        SnapshotOptions options;
        options.debugTailBytes = 64 * 1024;
        CharacterTracker tracker("Test");
        SessionSnapshot first = tracker.update(root.path(), options);
        QCOMPARE(first.activity, QString("hunt (main)"));
        QVERIFY(first.activityRunning);
        QVERIFY(first.debugBytesScanned > 900 * 1024);  // the first look walked back
        QCOMPARE(tracker.offset(), qint64(debug.size()));

        // Nothing new: nothing read.
        SessionSnapshot idle = tracker.update(root.path(), options);
        QCOMPARE(idle.debugBytesScanned, qint64(0));
        QCOMPARE(idle.activity, QString("hunt (main)"));

        // A partial line at the end is held until the rest arrives.
        const QByteArray stop = record("2026-09-15T21:00:00.000", "VISIBLE", "Engine Lua FAILED: boom");
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::Append));
            file.write(stop.left(20));
        }
        SessionSnapshot half = tracker.update(root.path(), options);
        QCOMPARE(half.debugBytesScanned, qint64(20));
        QVERIFY(half.activityRunning);
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::Append));
            file.write(stop.mid(20));
        }
        SessionSnapshot stopped = tracker.update(root.path(), options);
        QCOMPARE(stopped.debugBytesScanned, qint64(stop.size() - 20));
        QVERIFY(!stopped.activityRunning);
        QCOMPARE(stopped.activity, QString("hunt (main) - stopped 21:00:00"));
        QCOMPARE(stopped.lastActivity.toString(Qt::ISODate), QString("2026-09-15T21:00:00"));
    }

    void midnightFileCarriesTheRunningActivity() {
        QTemporaryDir root;
        const QString dayOne = root.filePath("debug/DR-Test/2026-09-15/debug-2026-09-15_20-00-00-000.log");
        const QString dayTwo = root.filePath("debug/DR-Test/2026-09-16/debug-2026-09-16_00-00-00-000.log");
        const QString relaunch = root.filePath("debug/DR-Test/2026-09-16/debug-2026-09-16_08-00-00-000.log");
        QByteArray one = record("2026-09-15T20:00:01.000", "CONNECTED");
        one += record("2026-09-15T20:05:00.000", "VISIBLE", "[Lua] [master-train] main: hunt");
        one += record("2026-09-15T23:59:00.000", "INBOUND 5 bytes", "xxxxx");
        writeFile(dayOne, one);

        // A tracker that watched day one and sees the roll-over.
        CharacterTracker watching("Test");
        QCOMPARE(watching.update(root.path()).activity, QString("hunt (main)"));
        // Midnight: a new file, header only, no CONNECTED record.
        QByteArray two = "GrayDR debug transport log\nCharacter: Test\nStarted: 2026-09-16T00:00:00.000\n\n";
        two += record("2026-09-16T00:00:30.000", "INBOUND 5 bytes", "xxxxx");
        writeFile(dayTwo, two);
        SessionSnapshot rolled = watching.update(root.path());
        QCOMPARE(rolled.files.stamp, QString("2026-09-16_00-00-00-000"));
        QCOMPARE(rolled.activity, QString("hunt (main)"));
        QVERIFY(rolled.activityRunning);
        QCOMPARE(rolled.link, LinkState::Connected);

        // Draegoth 2026-09-17: the stop and finish lines land in the old
        // file AFTER the tracker's last look and BEFORE the roll-over. The
        // tracker must drain the old file before switching, or a finished
        // master-train is carried into the new day as running.
        QDir(root.path()).rmdir("debug/DR-Test/2026-09-16");
        QVERIFY(QFile::remove(dayTwo));
        CharacterTracker lateStop("Test");
        QCOMPARE(lateStop.update(root.path()).activity, QString("hunt (main)"));
        {
            QFile old(dayOne);
            QVERIFY(old.open(QIODevice::Append));
            old.write(record("2026-09-15T23:59:50.000", "VISIBLE",
                             "[Lua] [master-train] graceful stop: at safe room 2032019"));
            old.write(record("2026-09-15T23:59:51.000", "VISIBLE", "Engine Lua finished: master-train."));
        }
        writeFile(dayTwo, two);
        SessionSnapshot drained = lateStop.update(root.path());
        QCOMPARE(drained.files.stamp, QString("2026-09-16_00-00-00-000"));
        QVERIFY2(!drained.activityRunning, qPrintable(drained.activity));
        QCOMPARE(drained.activity, QString("hunt (main) - stopped 23:59:51"));
        // Restore day one for the cold-start checks below.
        writeFile(dayOne, one);

        // A tracker that starts cold after midnight walks back to day one.
        QCOMPARE(previousDebugFile(root.path(), "Test", dayTwo), dayOne);
        CharacterTracker cold("Test");
        SessionSnapshot late = cold.update(root.path());
        QCOMPARE(late.activity, QString("hunt (main)"));
        QVERIFY(late.activityRunning);

        // A stop written into the new file wins over the carried activity.
        writeFile(dayTwo, two + record("2026-09-16T01:00:00.000", "VISIBLE", "[Lua] [Engine] killed 1 script(s)"));
        QCOMPARE(CharacterTracker("Test").update(root.path()).activity,
                 QString("hunt (main) - stopped 01:00:00"));

        // A relaunch begins with CONNECTED: nothing is carried.
        writeFile(relaunch, record("2026-09-16T08:00:00.000", "CONNECTED")
                                + record("2026-09-16T08:00:05.000", "INBOUND 5 bytes", "xxxxx"));
        QVERIFY(fileStartsWithConnection(relaunch));
        QVERIFY(!fileStartsWithConnection(dayTwo));
        SessionSnapshot fresh = watching.update(root.path());
        QCOMPARE(fresh.files.stamp, QString("2026-09-16_08-00-00-000"));
        QVERIFY(fresh.activity.isEmpty());
        QVERIFY(!fresh.activityRunning);
        QVERIFY(CharacterTracker("Test").update(root.path()).activity.isEmpty());
    }

    void storyTailIsTheLastNonEmptyLines() {
        QByteArray tail;
        for (int line = 1; line <= 15; ++line)
            tail += QByteArray("story ") + QByteArray::number(line) + "\r\n\r\n";
        const QStringList lines = parseStoryTail(tail, 10);
        QCOMPARE(lines.size(), 10);
        QCOMPARE(lines.first(), QString("story 6"));
        QCOMPARE(lines.last(), QString("story 15"));
    }

    void snapshotOfAWholeSessionOnDisk() {
        QTemporaryDir root;
        const QString stamp = "2026-09-15_19-55-22-800";
        QByteArray debug = "GrayDR debug transport log\nCharacter: Test\n\n";
        debug += record("2026-09-15T19:55:23.126", "CONNECTED");
        debug += record("2026-09-15T20:00:00.000", "VISIBLE", "[Lua] [master-train] 1: hunt");
        writeFile(root.filePath("debug/DR-Test/2026-09-15/debug-" + stamp + ".log"), debug);
        writeFile(root.filePath("normal/DR-Test/2026-09-15/session-" + stamp + ".txt"),
                  "[hunt]>attack\nYou attack.\n");

        const SessionSnapshot snapshot = takeSnapshot(root.path(), "Test");
        QCOMPARE(snapshot.files.stamp, stamp);
        QVERIFY(!snapshot.windowOpen);  // nobody holds the files open
        QCOMPARE(snapshot.link, LinkState::Connected);
        QCOMPARE(snapshot.activity, QString("hunt (1)"));
        QCOMPARE(snapshot.lastLines, (QStringList{"[hunt]>attack", "You attack."}));
        QVERIFY(snapshot.problem.isEmpty());

        const QDateTime now = QDateTime::fromString("2026-09-15T20:00:30", Qt::ISODate);
        QVERIFY2(connectionText(snapshot, now).startsWith("DISCONNECTED - window closed - last session 2026-09-15 19:55"),
                 qPrintable(connectionText(snapshot, now)));
        SessionSnapshot open = snapshot;
        open.windowOpen = true;
        QVERIFY(connectionText(open, now).startsWith("Connected since 19:55:23"));
        open.link = LinkState::Disconnected;
        open.linkChangedAt = snapshot.activityAt;
        QCOMPARE(connectionText(open, now), QString("DISCONNECTED - window open - dropped at 20:00:00"));
        open.link = LinkState::Unknown;
        QVERIFY(connectionText(open, now).startsWith("DISCONNECTED - window open - no game traffic"));
        QCOMPARE(ageText(snapshot.activityAt, now), QString("30 s ago"));
        const QList<Probe> probes = defaultProbes();
        QCOMPARE(probes.size(), 2);
        QCOMPARE(probes.first().value(snapshot, now), QString("hunt (1) - since 20:00:00 (30 s ago)"));
    }

    void hiddenCharactersPersistInTheIni() {
        QTemporaryDir root;
        const QString ini = root.filePath("profile/account-board.ini");
        {
            BoardSettings settings(ini);
            QVERIFY(settings.hiddenCharacters().isEmpty());
            settings.setHidden("Luxur", true);
            settings.setHidden("Alaint", true);
            QCOMPARE(settings.hiddenCharacters(), (QStringList{"Alaint", "Luxur"}));
            QVERIFY(settings.isHidden("luxur"));
            settings.setHidden("ALAINT", false);
            QCOMPARE(settings.hiddenCharacters(), QStringList{"Luxur"});
        }
        BoardSettings reloaded(ini);
        QCOMPARE(reloaded.hiddenCharacters(), QStringList{"Luxur"});
        QVERIFY(QFileInfo::exists(ini));
        QVERIFY(!reloaded.autoUpdate());
        QCOMPARE(reloaded.autoUpdateSeconds(), 30);
        reloaded.setAutoUpdate(true, 15);
        BoardSettings third(ini);
        QVERIFY(third.autoUpdate());
        QCOMPARE(third.autoUpdateSeconds(), 15);
        QCOMPARE(third.hiddenCharacters(), QStringList{"Luxur"});
        QVERIFY(!BoardSettings(QString()).isHidden("Luxur"));  // no file: nothing hidden, no crash
    }

    // Notifications (2026-09-29): warnings, errors and script deaths are
    // kept with the activity running at the time; a plain status line and
    // a normal script line are not.
    // Disconnects and reconnects are notices too (Brachius 2026-10-02). The
    // engine logs them as one-line RECONNECT records; the drop, the outcome
    // and a give-up count, the per-attempt chatter and a user's quit do not.
    void reconnectRecordsBecomeNotices() {
        QByteArray tail;
        tail += record("2026-10-02T15:00:00.000",
                       "RECONNECT Disconnected unexpectedly (master-train was running); reconnecting automatically.");
        tail += record("2026-10-02T15:00:00.001", "RECONNECT Reconnect attempt 1 of 5 in 45 seconds.");
        tail += record("2026-10-02T15:00:45.000", "RECONNECT Reconnect attempt 1 of 5: logging in.");
        tail += record("2026-10-02T15:01:10.000",
                       "RECONNECT Reconnect recovery finished; restarting master-train.");
        tail += record("2026-10-02T16:00:00.000",
                       "RECONNECT Disconnected while master-train was not running; not reconnecting.");
        tail += record("2026-10-02T17:00:00.000",
                       "RECONNECT Disconnected by your own quit; not reconnecting.");
        DebugParseState state;
        feedDebugBytes(tail, &state);
        QCOMPARE(state.notices.size(), 3);
        for (const Notice& notice : state.notices)
            QCOMPARE(notice.level, QString("reconnect"));
        QCOMPARE(state.notices.at(0).text,
                 QString("[Reconnect] Disconnected unexpectedly (master-train was running); "
                         "reconnecting automatically."));
        QCOMPARE(state.notices.at(0).at.toString(Qt::ISODate), QString("2026-10-02T15:00:00"));
        QVERIFY(state.notices.at(1).text.contains("recovery finished"));
        QVERIFY(state.notices.at(2).text.contains("not running"));
    }

    // zasele shows like master-train (Brachius 2026-11-01): its own lines are
    // the activity (running), its failure is a fatal notice and stops it,
    // and another script ending does not.
    void zaseleShowsRunningAndItsFailuresAreNotices() {
        QByteArray tail;
        tail += record("2026-11-01T19:20:00.000", "CONNECTED");
        tail += record("2026-11-01T19:20:05.000", "VISIBLE",
                       "[Lua] [zasele] keep list: 51 materials, trash list: 238 materials, from C:/x/data/zasele.yaml");
        tail += record("2026-11-01T19:24:00.000", "VISIBLE", "[Lua] [zasele] making netting 2 of 6");
        tail += record("2026-11-01T19:24:10.000", "VISIBLE", "[zasele]>push my netting with my needles");
        SessionSnapshot running;
        parseDebugTail(tail, &running);
        QCOMPARE(running.activity, QString("zasele: making netting 2 of 6"));
        QVERIFY(running.activityRunning);

        for (const QByteArray& other : QList<QByteArray>{
                 "Engine Lua finished: afk.", "Engine Lua finished: master-train.",
                 "[Lua] [master-train] plan complete"}) {
            SessionSnapshot still;
            parseDebugTail(tail + record("2026-11-01T19:25:00.000", "VISIBLE", other), &still);
            QVERIFY2(still.activityRunning, other.constData());
        }

        tail += record("2026-11-01T19:30:00.000", "VISIBLE",
                       "Engine Lua FAILED: zasele: zasele: didn't buy enough cloth (taskz* BUYCLOTH: the buying step is wrong, fix the script)");
        SessionSnapshot stopped;
        parseDebugTail(tail, &stopped);
        QVERIFY(!stopped.activityRunning);
        QCOMPARE(stopped.activity, QString("zasele: making netting 2 of 6 - stopped 19:30:00"));
        DebugParseState state;
        feedDebugBytes(tail, &state);
        QCOMPARE(state.notices.size(), 1);
        QCOMPARE(state.notices.at(0).level, QString("fatal"));
        QCOMPARE(state.notices.at(0).activity, QString("zasele: making netting 2 of 6"));
    }

    // zasele2 prints [zasele] lines but ends as "zasele2"; that end stops it
    // (Braxa stayed yellow after a graceful stop, Brachius 2026-11-02).
    void zasele2EndStopsTheZaseleActivity() {
        QByteArray tail;
        tail += record("2026-11-02T04:00:00.000", "CONNECTED");
        tail += record("2026-11-02T04:00:01.000", "VISIBLE", "[Lua] [Engine] zasele2: started");
        SessionSnapshot starting;
        parseDebugTail(tail, &starting);
        QCOMPARE(starting.activity, QString("zasele: starting up"));
        QVERIFY(starting.activityRunning);

        tail += record("2026-11-02T04:14:29.000", "VISIBLE", "[Lua] [zasele] graceful stop after a finished outfit");
        tail += record("2026-11-02T04:14:30.000", "VISIBLE", "Engine Lua finished: zasele2.");
        SessionSnapshot stopped;
        parseDebugTail(tail, &stopped);
        QVERIFY(!stopped.activityRunning);
        QCOMPARE(stopped.activity,
                 QString("zasele: graceful stop after a finished outfit - stopped 04:14:30"));
    }

    void debugTailYieldsNotices() {
        QByteArray tail;
        tail += record("2026-09-29T19:55:23.126", "CONNECTED");
        tail += record("2026-09-29T19:55:30.000", "VISIBLE", "[Lua] [master-train] main: hunt");
        tail += record("2026-09-29T19:56:00.000", "VISIBLE", "[Lua] ***STATUS*** 14 minutes of hunting remaining");
        tail += record("2026-09-29T19:56:10.000", "VISIBLE",
                       "[Lua] ***WARNING*** First Aid gained only 1 mind state: time to move up");
        tail += record("2026-09-29T19:56:20.000", "VISIBLE", "[Lua] ***ERROR*** Locksmithing needs a usable lockpick.");
        tail += record("2026-09-29T19:56:30.000", "VISIBLE", "[hunt]>attack");
        tail += record("2026-09-29T19:57:00.000", "VISIBLE",
                       "Engine Lua FAILED: master-train: hunt did not complete successfully: FATAL: no route");
        tail += record("2026-09-29T19:58:00.000", "VISIBLE", "[Lua] ***WARNING*** after the stop");
        DebugParseState state;
        feedDebugBytes(tail, &state);
        QCOMPARE(state.notices.size(), 4);
        QCOMPARE(state.notices.at(0).level, QString("warning"));
        QCOMPARE(state.notices.at(0).activity, QString("hunt (main)"));
        QCOMPARE(state.notices.at(0).at.toString(Qt::ISODate), QString("2026-09-29T19:56:10"));
        QCOMPARE(state.notices.at(0).text,
                 QString("[Lua] ***WARNING*** First Aid gained only 1 mind state: time to move up"));
        QCOMPARE(state.notices.at(1).level, QString("error"));
        QCOMPARE(state.notices.at(2).level, QString("fatal"));
        QCOMPARE(state.notices.at(2).activity, QString("hunt (main)"));
        // After master-train stopped, the last command's script stands in.
        QCOMPARE(state.notices.at(3).activity, QString("hunt"));
        QVERIFY(!state.notices.at(3).activity.contains("stopped"));

        // The tracker hands each update's notices over once.
        QTemporaryDir root;
        const QString path = root.filePath("debug/DR-Test/2026-09-29/debug-2026-09-29_19-55-23-126.log");
        writeFile(path, tail);
        CharacterTracker tracker("Test");
        SessionSnapshot first = tracker.update(root.path());
        QCOMPARE(first.newNotices.size(), 4);
        SessionSnapshot second = tracker.update(root.path());
        QCOMPARE(second.newNotices.size(), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::Append));
        file.write(record("2026-09-29T19:59:00.000", "VISIBLE", "[Lua] ***WARNING*** one more"));
        file.close();
        SessionSnapshot third = tracker.update(root.path());
        QCOMPARE(third.newNotices.size(), 1);
        QCOMPARE(third.newNotices.at(0).text, QString("[Lua] ***WARNING*** one more"));
    }

    void noticesAreKeptOnceBoundedAndPersisted() {
        QTemporaryDir root;
        const QString ini = root.filePath("profile/account-board.ini");
        Notice warning;
        warning.at = QDateTime::fromString("2026-09-29T19:56:10.000", Qt::ISODateWithMs);
        warning.level = "warning";
        warning.activity = "hunt (main)";
        warning.text = "[Lua] ***WARNING*** First Aid gained only 1 mind state";
        Notice fatal = warning;
        fatal.at = warning.at.addSecs(60);
        fatal.level = "fatal";
        fatal.text = "Engine Lua FAILED: master-train: boom";
        qint64 fatalId = 0;
        {
            BoardSettings settings(ini);
            QCOMPARE(settings.addNotices("Braxa", {warning, fatal}), 2);
            // A board restart reads the same lines again: nothing doubles.
            QCOMPARE(settings.addNotices("braxa", {warning, fatal}), 0);
            QCOMPARE(settings.notices("Braxa").size(), 2);
            QCOMPARE(settings.unreadCount("Braxa"), 2);
            QCOMPARE(settings.unreadCount("Tirax"), 0);
            fatalId = settings.notices("Braxa").at(1).id;
            QCOMPARE(noticeLine(settings.notices("Braxa").at(0)),
                     QString("2026-09-29 19:56:10  [hunt (main)]  [Lua] ***WARNING*** First Aid gained only 1 mind state"));
        }
        {
            BoardSettings reloaded(ini);
            QCOMPARE(reloaded.notices("Braxa").size(), 2);
            QCOMPARE(reloaded.unreadCount("Braxa"), 2);
            reloaded.markRead("Braxa");
            QCOMPARE(reloaded.unreadCount("Braxa"), 0);
            reloaded.removeNotice("Braxa", reloaded.notices("Braxa").at(1).id);
            QCOMPARE(reloaded.notices("Braxa").size(), 1);
            QCOMPARE(reloaded.notices("Braxa").at(0).notice.level, QString("warning"));
            Q_UNUSED(fatalId);
        }
        {
            BoardSettings again(ini);
            QCOMPARE(again.notices("Braxa").size(), 1);
            QVERIFY(again.notices("Braxa").at(0).read);
            // The cap: the newest stay, the oldest are dropped and counted.
            QList<Notice> many;
            for (int index = 0; index < kMaxNoticesPerCharacter + 20; ++index) {
                Notice notice = warning;
                notice.at = warning.at.addSecs(120 + index);
                notice.text = QStringLiteral("[Lua] ***WARNING*** number %1").arg(index);
                many << notice;
            }
            QCOMPARE(again.addNotices("Braxa", many), many.size());
            QCOMPARE(again.notices("Braxa").size(), kMaxNoticesPerCharacter);
            QCOMPARE(again.droppedCount("Braxa"), 21);
            QCOMPARE(again.notices("Braxa").last().notice.text,
                     QString("[Lua] ***WARNING*** number %1").arg(kMaxNoticesPerCharacter + 19));
            again.clearNotices("Braxa");
            QCOMPARE(again.notices("Braxa").size(), 0);
            again.addNotices("Tirax", {warning});
            again.clearAllNotices();
            QCOMPARE(again.notices("Tirax").size(), 0);
        }
        QCOMPARE(BoardSettings(ini).notices("Tirax").size(), 0);
    }

    void heldOpenFileIsDetected() {
        QTemporaryDir root;
        const QString path = root.filePath("held.log");
        writeFile(path, "x\n");
        QVERIFY(!fileHeldOpen(path));
#ifdef Q_OS_WIN
        QFile holder(path);
        QVERIFY(holder.open(QIODevice::Append));
        // QFile opens with read/write sharing, like the engine's log file,
        // so an exclusive open is refused while it stays open.
        QVERIFY(fileHeldOpen(path));
        holder.close();
        QVERIFY(!fileHeldOpen(path));
#endif
    }
};

QTEST_MAIN(EngineAccountBoardTest)

#include "tst_engine_account_board.moc"
