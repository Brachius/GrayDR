#include <QtTest/QtTest>

#include "sessionlogger.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QTemporaryDir>

namespace {

QStringList filesUnder(const QString& root, const QString& suffix) {
    QStringList result;
    QDirIterator iterator(root, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        if (path.endsWith(suffix))
            result.append(path);
    }
    result.sort();
    return result;
}

QByteArray readAll(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

GrayEngine::SessionLoggerSettings disabledSettings() {
    GrayEngine::SessionLoggerSettings settings;
    settings.normalEnabled = false;
    settings.errorEnabled = false;
    settings.debugEnabled = false;
    return settings;
}

} // namespace

class EngineSessionLoggerTest : public QObject {
    Q_OBJECT

private slots:
    void normalLogIsUnformattedVisibleTextAndRestartsCreateNewFiles() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString root = temporary.filePath(QStringLiteral("logs"));
        QDateTime current(QDate(2026, 8, 16), QTime(10, 11, 12, 13));
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        logger.setClockForTesting([&current]() { return current; });

        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.normalEnabled = true;
        settings.directory = root;
        logger.applySettings(settings);
        QVERIFY(logger.normalFileOpen());
        logger.recordVisibleText(QStringLiteral("First line\nSecond line"));
        logger.applySettings(disabledSettings());
        QVERIFY(!logger.normalFileOpen());

        QStringList normalFiles = filesUnder(root, QStringLiteral(".txt"));
        QCOMPARE(normalFiles.size(), 1);
        QCOMPARE(readAll(normalFiles.first()),
                 QByteArray("First line\nSecond line\n"));

        current = current.addMSecs(1);
        logger.applySettings(settings);
        logger.recordVisibleText(QStringLiteral("New run"));
        logger.applySettings(disabledSettings());
        normalFiles = filesUnder(root, QStringLiteral(".txt"));
        QCOMPARE(normalFiles.size(), 2);
        QVERIFY(readAll(normalFiles.at(0)).contains("New run\n")
                || readAll(normalFiles.at(1)).contains("New run\n"));
    }

    // Debug log diet (Brachius 2026-09-28): game text is in INBOUND already,
    // so VISIBLE keeps only script output, typed echoes and engine
    // notices; the CLOCK probe and the room-window parser chatter are
    // not written at all. Everything else is unchanged.
    void debugLogSkipsGameTextCopiesAndDeadInstruments() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString root = temporary.filePath(QStringLiteral("logs"));
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        logger.setClockForTesting([]() {
            return QDateTime(QDate(2026, 9, 28), QTime(1, 2, 3));
        });
        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.debugEnabled = true;
        settings.normalEnabled = true;
        settings.directory = root;
        logger.applySettings(settings);

        logger.recordVisibleText(QStringLiteral("You feel fully rested."));
        logger.recordVisibleText(QStringLiteral("[master-train] loop 2 starting (17 steps)"));
        logger.recordVisibleText(QStringLiteral(">look\nChiaof just arrived.\nEngine Lua finished: validate."));
        logger.recordVisibleText(QStringLiteral("[You're nimbly balanced and have slight advantage.]"));
        logger.recordVisibleText(QStringLiteral("[Shard Engineering Society, Workroom]"));
        logger.recordClockDebug(QStringLiteral("probe | bridge-servertime stamp=1 packet=2"));
        logger.recordClockDebug(QStringLiteral("wait | remaining=9008ms"));
        logger.recordTravelDebug(QStringLiteral("05:26:37.006 parser | component 'room players' -> updateRoomWindow (container room=1)"));
        logger.recordTravelDebug(QStringLiteral("05:26:37.006 parser | nav rm='123' (push armed)"));
        logger.recordInboundBytes(QByteArray("You feel fully rested.\n"));
        logger.applySettings(disabledSettings());

        const QStringList debugFiles = filesUnder(root, QStringLiteral(".log"));
        QCOMPARE(debugFiles.size(), 1);
        const QByteArray debug = readAll(debugFiles.first());
        QVERIFY(debug.contains("INBOUND 23 bytes\nYou feel fully rested.\n"));
        QVERIFY(!debug.contains("VISIBLE\nYou feel fully rested."));
        QVERIFY(debug.contains("VISIBLE\n[master-train] loop 2 starting (17 steps)\n"));
        QVERIFY(debug.contains("VISIBLE\n>look\nEngine Lua finished: validate.\n"));
        QVERIFY(!debug.contains("Chiaof just arrived."));
        QVERIFY(!debug.contains("nimbly balanced"));
        QVERIFY(!debug.contains("Engineering Society"));
        QVERIFY(!debug.contains("CLOCK probe"));
        QVERIFY(debug.contains("CLOCK wait | remaining=9008ms"));
        QVERIFY(!debug.contains("updateRoomWindow"));
        QVERIFY(debug.contains("nav rm='123' (push armed)"));
        // The normal log still carries every visible line, unchanged.
        const QStringList normalFiles = filesUnder(root, QStringLiteral(".txt"));
        QCOMPARE(normalFiles.size(), 1);
        QVERIFY(readAll(normalFiles.first()).contains("You feel fully rested.\n"));
        QVERIFY(readAll(normalFiles.first()).contains("Chiaof just arrived.\n"));
    }

    void errorModeBoundsAndReleasesItsOnlyMemoryBuffer() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        logger.setClockForTesting([]() {
            return QDateTime(QDate(2026, 8, 16), QTime(12, 0));
        });
        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.errorEnabled = true;
        settings.directory = temporary.filePath(QStringLiteral("logs"));
        logger.applySettings(settings);

        logger.recordVisibleText(QString(70000, QLatin1Char('a')));
        QVERIFY(logger.errorBufferBytes() <= 64 * 1024);
        QVERIFY(!logger.errorFileOpen());
        logger.recordVisibleText(QStringLiteral("*** ERROR *** exploded"));
        logger.recordVisibleText(QStringLiteral("after context"));
        QVERIFY(logger.errorFileOpen());
        logger.applySettings(disabledSettings());

        QCOMPARE(logger.errorBufferBytes(), qint64(0));
        QVERIFY(!logger.errorFileOpen());
        QVERIFY(!logger.warningFileOpen());
        const QStringList files = filesUnder(
            temporary.path(), QStringLiteral(".log"));
        QCOMPARE(files.size(), 1);
        const QByteArray snapshot = readAll(files.first());
        QVERIFY(snapshot.contains("ERROR SNAPSHOT"));
        QVERIFY(snapshot.contains("*** ERROR *** exploded"));
        QVERIFY(snapshot.contains("after context"));
    }

    void warningsAndErrorsUseSeparateFiles() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.errorEnabled = true;
        settings.directory = temporary.filePath(QStringLiteral("logs"));
        logger.applySettings(settings);
        logger.recordVisibleText(QStringLiteral("*** WARNING *** low resource"));
        logger.recordVisibleText(QStringLiteral("*** FATAL *** bad state"));
        logger.applySettings(disabledSettings());

        const QStringList files = filesUnder(
            temporary.path(), QStringLiteral(".log"));
        QCOMPARE(files.size(), 2);
        QVERIFY(files.at(0).contains(QStringLiteral("errors-"))
                || files.at(1).contains(QStringLiteral("errors-")));
        QVERIFY(files.at(0).contains(QStringLiteral("warnings-"))
                || files.at(1).contains(QStringLiteral("warnings-")));
    }

    void debugStreamsRawTransportAndRedactsAuthentication() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.debugEnabled = true;
        settings.directory = temporary.filePath(QStringLiteral("logs"));
        logger.applySettings(settings);
        QVERIFY(logger.debugFileOpen());

        logger.recordTransportConnected();
        logger.recordInboundBytes(QByteArray("<pushStream id=\"main\">hello"));
        logger.recordOutboundBytes(QByteArray("SECRET-SESSION-KEY"), 0, -1,
                                   true, QStringLiteral("session-key"), {});
        logger.recordOutboundBytes(QByteArray("look\r\n"), 42, 1, false,
                                   QStringLiteral("command"),
                                   QStringLiteral("script"));
        logger.applySettings(disabledSettings());
        QVERIFY(!logger.debugFileOpen());

        const QStringList files = filesUnder(
            temporary.path(), QStringLiteral(".log"));
        QCOMPARE(files.size(), 1);
        const QByteArray debug = readAll(files.first());
        QVERIFY(debug.contains("INBOUND"));
        QVERIFY(debug.contains("<pushStream"));
        QVERIFY(debug.contains("[REDACTED AUTHENTICATION PAYLOAD]"));
        QVERIFY(!debug.contains("SECRET-SESSION-KEY"));
        QVERIFY(debug.contains("look\r\n"));
    }

    // User law 2026-09-17: DEBUG logs are trimmed to the newest eight
    // day-folders per character; NORMAL logs are the permanent record and
    // are never trimmed. (The old code had it backwards: Tirax's Osrel
    // Meraud first cast survived only because debug was the untrimmed one.)
    void debugRetainsEightDaysAndNormalIsNeverTrimmed() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString root = temporary.filePath(QStringLiteral("logs"));
        const QString normalRoot = QDir(root).filePath(
            QStringLiteral("normal/DR-Luxur"));
        const QString debugRoot = QDir(root).filePath(
            QStringLiteral("debug/DR-Luxur"));
        for (int day = 1; day <= 9; ++day) {
            const QString folder =
                QDate(2026, 8, day).toString(QStringLiteral("yyyy-MM-dd"));
            QVERIFY(QDir().mkpath(QDir(normalRoot).filePath(folder)));
            QVERIFY(QDir().mkpath(QDir(debugRoot).filePath(folder)));
        }
        const auto dayFolders = [](const QString& characterRoot) {
            return QDir(characterRoot).entryList(
                {QStringLiteral("????" "-??" "-??")},
                QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        };

        QDateTime current(QDate(2026, 8, 10), QTime(23, 59, 59));
        GrayEngine::SessionLogger logger(
            QStringLiteral("Luxur"), temporary.path());
        logger.setClockForTesting([&current]() { return current; });
        GrayEngine::SessionLoggerSettings settings = disabledSettings();
        settings.normalEnabled = true;
        settings.debugEnabled = true;
        settings.directory = root;
        logger.applySettings(settings);
        logger.recordVisibleText(QStringLiteral("before midnight"));

        // Normal: all nine seeded days plus today survive.
        QCOMPARE(dayFolders(normalRoot).size(), 10);
        QCOMPARE(dayFolders(normalRoot).first(), QStringLiteral("2026-08-01"));
        // Debug: trimmed to the newest eight (03..10).
        QCOMPARE(dayFolders(debugRoot).size(), 8);
        QCOMPARE(dayFolders(debugRoot).first(), QStringLiteral("2026-08-03"));

        current = QDateTime(QDate(2026, 8, 11), QTime(0, 0, 1));
        logger.recordVisibleText(QStringLiteral("after midnight"));
        QCOMPARE(dayFolders(normalRoot).size(), 11);
        QCOMPARE(dayFolders(normalRoot).last(), QStringLiteral("2026-08-11"));
        QCOMPARE(dayFolders(debugRoot).size(), 8);
        QCOMPARE(dayFolders(debugRoot).last(), QStringLiteral("2026-08-11"));
    }
};

QTEST_APPLESS_MAIN(EngineSessionLoggerTest)
#include "tst_engine_session_logger.moc"
