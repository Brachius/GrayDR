#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QByteArray>
#include <QHash>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QStringList>
#include <QTextStream>
#include <QThread>

#include <memory>
#include <vector>

#include "../engine/captureworkflow.h"
#include "../engine/runtimeadapter.h"
#include "../engine/runtimecoordinator.h"
#include "../engine/enginecontrolserver.h"
#include "../engine/characterruntime.h"
#include "../engine/enginesession.h"
#include "../engine/headlessconnection.h"
#include "../engine/parsersignalbridge.h"
#include "../engine/qtruntimesafety.h"
#include "../engine/sessionstate.h"
#include "../engine/userconfigurationschema.h"
#include "../engine/userconfigurationservice.h"
#include "../gamedata/packagedgamedataruntime.h"
#include "../engine/crossingprocedures.h"
#include "../engine/travelresponsecatalog.h"
#include "../travelpack/travelpackruntime.h"
#include "../gui/securecredentialstore.h"

namespace {

struct SavedProfile {
    QString id;
    QString host;
    quint16 port = 11024;
    QString key;
    QString authHost = "eaccess.play.net";
    quint16 authPort = 7910;
    QString user;
    QString password;
    QString game = "DR";
    QString character;
};

class ConsoleReader : public QThread {
    Q_OBJECT

signals:
    void lineRead(QString line);

protected:
    void run() override {
        QTextStream input(stdin);
        while (!input.atEnd()) {
            emit lineRead(input.readLine());
        }
    }
};

// profilesRoot is the directory holding the per-profile folders (the
// shared package-root profiles\ when --profile-root is passed).
QString profileSettingsPath(const QString& profilesRoot, const QString& profile) {
    QString safeProfile = profile.trimmed();
    safeProfile.replace(QRegularExpression("[^A-Za-z0-9_-]"), "_");
    if (safeProfile.isEmpty()) {
        safeProfile = "default";
    }
    return QDir(profilesRoot).filePath(safeProfile + "/client.ini");
}

QList<SavedProfile> loadProfiles(const QString& settingsPath, const QStringList& requestedIds,
                                  QString* error) {
    if (!QFileInfo::exists(settingsPath)) {
        if (error != nullptr) {
            *error = "Engine profile was not found: " + settingsPath;
        }
        return {};
    }

    QSettings settings(settingsPath, QSettings::IniFormat);
    const int count = settings.value("EngineSessions/profileCount", 0).toInt();
    QList<SavedProfile> profiles;
    for (int index = 0; index < count; ++index) {
        const QString prefix = QString("EngineSessions/profile%1/").arg(index);
        SavedProfile profile;
        profile.id = settings.value(prefix + "id").toString().trimmed();
        if (profile.id.isEmpty()) {
            continue;
        }
        if (!requestedIds.isEmpty() && !requestedIds.contains(profile.id)) {
            continue;
        }
        profile.host = settings.value(prefix + "host").toString().trimmed();
        profile.port = static_cast<quint16>(settings.value(prefix + "port", 11024).toInt());
        profile.key = settings.value(prefix + "key").toString().trimmed();
        profile.authHost = settings.value(prefix + "authHost", "eaccess.play.net")
                               .toString().trimmed();
        profile.authPort = static_cast<quint16>(
            settings.value(prefix + "authPort", 7910).toInt());
        profile.user = settings.value(prefix + "user").toString().trimmed();
        profile.password = SecureCredentialStore::unprotect(
            settings.value(prefix + "passwordProtected").toString());
        profile.game = settings.value(prefix + "game", "DR").toString().trimmed();
        profile.character = settings.value(prefix + "character").toString().trimmed();
        profiles.append(profile);
    }

    if (profiles.isEmpty() && error != nullptr) {
        *error = requestedIds.isEmpty()
            ? "No saved Engine Lab sessions were found in " + settingsPath
            : "None of the requested characters were found in " + settingsPath;
    }
    return profiles;
}

QString resolveScript(const QString& applicationDir, QString value) {
    value = value.trimmed();
    if (value.startsWith(';')) {
        value.remove(0, 1);
    }
    if (!value.endsWith(".lua", Qt::CaseInsensitive)) {
        value += ".lua";
    }
    if (QDir::isRelativePath(value)) {
        value = QDir(applicationDir).filePath(value);
    }
    return QDir::cleanPath(value);
}

void writeText(QTextStream& output, QTextStream* log, const QString& text) {
    output << text;
    output.flush();
    if (log != nullptr) {
        *log << text;
        log->flush();
    }
}

void printLine(QTextStream& output, QTextStream* log, const QString& id,
               const QString& text) {
    const QString prefix = id.isEmpty() ? QString() : QString("[%1] ").arg(id);
    QString line = prefix + text;
    if (!line.endsWith('\n')) {
        line += '\n';
    }
    writeText(output, log, line);
}

} // namespace

int main(int argc, char* argv[]) {
    GrayEngine::configureQtRuntimeSafety();
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName("EngineHost");
    QCoreApplication::setApplicationVersion("0.1.54");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "Headless GrayDR Engine Lab host. Saved sessions are loaded from the selected profile.");
    const QCommandLineOption helpOption = parser.addHelpOption();
    const QCommandLineOption versionOption = parser.addVersionOption();
    QCommandLineOption profileOption({"p", "profile"}, "Profile containing saved sessions.",
                                      "name", "default");
    QCommandLineOption characterOption({"c", "character"},
                                       "Only load this saved character; may be repeated.",
                                       "id");
    QCommandLineOption scriptOption({"s", "script"},
                                     "Run this Lua script once for every connected character.",
                                     "path");
    QCommandLineOption logOption({"l", "log"},
                                  "Append host output to this log file as well as the console.",
                                  "path");
    QCommandLineOption bridgePortOption({"b", "bridge-port"},
                                         "Local JSON bridge port.", "port", "17890");
    QCommandLineOption privateCaptureOption(
        "private-capture-after-handshake",
        "Record future private transport bytes after each character's frontend handshake.",
        "directory");
    QCommandLineOption acknowledgePrivateCaptureOption(
        "acknowledge-private-capture",
        "Acknowledge that the requested post-prompt files contain private game traffic.");
    QCommandLineOption noBridgeOption("no-bridge", "Disable the local JSON bridge.");
    QCommandLineOption listOption("list", "List saved sessions and exit.");
    QCommandLineOption profileRootOption(
        "profile-root",
        "Profiles root directory shared across package versions "
        "(default: <application dir>/profiles).",
        "directory");
    parser.addOption(profileRootOption);
    parser.addOption(profileOption);
    parser.addOption(characterOption);
    parser.addOption(scriptOption);
    parser.addOption(logOption);
    parser.addOption(bridgePortOption);
    parser.addOption(privateCaptureOption);
    parser.addOption(acknowledgePrivateCaptureOption);
    parser.addOption(noBridgeOption);
    parser.addOption(listOption);
    parser.process(application);

    QTextStream output(stdout);
    if (parser.isSet(helpOption)) {
        output << parser.helpText();
        return 0;
    }
    if (parser.isSet(versionOption)) {
        output << QCoreApplication::applicationVersion() << '\n';
        return 0;
    }
    const QString applicationDir = QCoreApplication::applicationDirPath();
    QFile logFile;
    QTextStream logOutput;
    QTextStream* log = nullptr;
    if (parser.isSet(logOption)) {
        QString logPath = parser.value(logOption).trimmed();
        if (QDir::isRelativePath(logPath)) {
            logPath = QDir(applicationDir).filePath(logPath);
        }
        logFile.setFileName(QDir::cleanPath(logPath));
        if (logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            logOutput.setDevice(&logFile);
            log = &logOutput;
            writeText(output, log,
                      QString("\n--- EngineHost started %1 ---\n")
                          .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)));
        } else {
            output << "Warning: could not open host log: " << logFile.fileName() << '\n';
            output.flush();
        }
    }
    QString profilesRootDir = parser.value(profileRootOption).trimmed();
    if (profilesRootDir.isEmpty()) {
        profilesRootDir = QDir(applicationDir).filePath("profiles");
    } else if (QDir::isRelativePath(profilesRootDir)) {
        profilesRootDir = QDir(applicationDir).filePath(profilesRootDir);
    }
    const QString settingsPath = profileSettingsPath(
        profilesRootDir, parser.value(profileOption));
    QString loadError;
    const QList<SavedProfile> profiles = loadProfiles(
        settingsPath, parser.values(characterOption), &loadError);
    if (!loadError.isEmpty()) {
        writeText(output, log, loadError + '\n');
        return 1;
    }
    if (parser.isSet(listOption)) {
        for (const SavedProfile& profile : profiles) {
            writeText(output, log, profile.id + " -> " + profile.character + '\n');
        }
        return 0;
    }

    bool bridgePortOk = false;
    const int requestedBridgePort = parser.value(bridgePortOption).toInt(&bridgePortOk);
    if (!bridgePortOk || requestedBridgePort < 0 || requestedBridgePort > 65535) {
        writeText(output, log, "Invalid bridge port.\n");
        return 1;
    }

    const bool privateCaptureRequested = parser.isSet(privateCaptureOption);
    if (privateCaptureRequested != parser.isSet(acknowledgePrivateCaptureOption)) {
        writeText(output, log,
                  "Post-handshake private capture requires both "
                  "--private-capture-after-handshake and "
                  "--acknowledge-private-capture.\n");
        return 1;
    }
    QString privateCaptureDirectory;
    if (privateCaptureRequested) {
        privateCaptureDirectory = parser.value(privateCaptureOption).trimmed();
        if (privateCaptureDirectory.isEmpty()) {
            writeText(output, log, "Private capture directory cannot be empty.\n");
            return 1;
        }
        if (QDir::isRelativePath(privateCaptureDirectory)) {
            privateCaptureDirectory = QDir(applicationDir).filePath(privateCaptureDirectory);
        }
        privateCaptureDirectory = QDir::cleanPath(privateCaptureDirectory);
        static const QRegularExpression safeId(QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
        for (const SavedProfile& profile : profiles) {
            if (!safeId.match(profile.id).hasMatch()) {
                writeText(output, log,
                          "Private capture requires filesystem-safe character IDs.\n");
                return 1;
            }
        }
        const QFileInfo captureInfo(privateCaptureDirectory);
        if ((captureInfo.exists() && !captureInfo.isDir()) ||
                !QDir().mkpath(privateCaptureDirectory)) {
            writeText(output, log, "Could not prepare private capture directory.\n");
            return 1;
        }
    }

    GrayEngine::PackagedGameDataRuntime gameData(applicationDir);
    const GrayEngine::GameDataPackInfo gameDataInfo = gameData.packInfo();
    if (!gameDataInfo.available()) {
        writeText(output, log, "Engine game data is unavailable: " +
                  gameDataInfo.diagnostic + '\n');
        return 1;
    }
    // The travel pack is optional at host startup: without it, dr.travel
    // reports unavailable instead of failing the host. GRAYDR_TRAVEL_PACK
    // overrides the packaged location for development runs.
    GrayEngine::TravelPackRuntime travelPack;
    QString travelPackPath =
            qEnvironmentVariable("GRAYDR_TRAVEL_PACK");
    if (travelPackPath.isEmpty()) {
        travelPackPath = QDir(QDir::cleanPath(applicationDir))
                .filePath(QStringLiteral("game-data/travel-map.sqlite3"));
    }
    bool travelAvailable = false;
    if (QFileInfo::exists(travelPackPath)) {
        const GrayEngine::TravelPackLoadResult travelLoad =
                travelPack.load(travelPackPath);
        if (travelLoad.ok) {
            travelAvailable = true;
            // Event-island rooms come with no number; the map names them.
            GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(
                [&travelPack](const QString& title, const QString& description) {
                    return travelPack.unnumberedRoomKey(title, description);
                });
            GrayEngine::ParserSignalBridge::setKnownRoomCheck(
                [&travelPack](qint64 room) { return travelPack.graph().containsRoom(room); });
            writeText(output, log,
                      QStringLiteral("Travel graph loaded: %1 rooms, %2 edges, %3 ms.\n")
                          .arg(travelLoad.roomCount)
                          .arg(travelLoad.edgeCount)
                          .arg(travelLoad.loadMs));
        } else {
            writeText(output, log, "Travel pack rejected: " +
                      travelLoad.diagnostic + '\n');
        }
    } else {
        writeText(output, log,
                  "Travel pack not present; dr.travel is unavailable.\n");
    }
    // engine.yaml lives beside client.ini in the shared profile so user
    // settings survive package updates; the packaged copy seeds it once
    // (same policy as the gui's Configuration Studio).
    const QString engineYamlPath = QFileInfo(settingsPath).dir()
            .filePath(QStringLiteral("engine.yaml"));
    {
        const QString packaged =
                QDir(applicationDir).filePath(QStringLiteral("engine.yaml"));
        if (!QFileInfo::exists(engineYamlPath) &&
            QFileInfo::exists(packaged)) {
            QDir().mkpath(QFileInfo(engineYamlPath).path());
            QFile::copy(packaged, engineYamlPath);
        }
    }
    GrayEngine::UserConfigurationService userConfiguration(
            engineYamlPath,
            GrayEngine::builtInUserConfigurationSchema());
    const GrayEngine::ConfigurationReloadResult configurationLoad =
            userConfiguration.reload();
    if (!configurationLoad.loaded) {
        writeText(output, log, "Engine user settings are unavailable: " +
                  configurationLoad.error + '\n');
    }
    // Editable travel response catalog: same optional/graceful contract as
    // the travel pack. GRAYDR_TRAVEL_RESPONSES overrides the packaged copy.
    static GrayEngine::TravelResponseCatalog travelResponses;
    QString travelResponsesPath =
            qEnvironmentVariable("GRAYDR_TRAVEL_RESPONSES");
    if (travelResponsesPath.isEmpty()) {
        travelResponsesPath = QDir(QDir::cleanPath(applicationDir))
                .filePath(QStringLiteral("game-data/travel-responses.yaml"));
    }
    bool travelResponsesAvailable = false;
    if (QFileInfo::exists(travelResponsesPath)) {
        const GrayEngine::TravelResponseLoadResult responsesLoad =
                travelResponses.loadFile(travelResponsesPath);
        if (responsesLoad.ok) {
            travelResponsesAvailable = true;
            writeText(output, log,
                      QStringLiteral("Travel responses loaded: %1 categories, %2 matchers.\n")
                          .arg(responsesLoad.categoryCount)
                          .arg(responsesLoad.matcherCount));
        } else {
            writeText(output, log, "Travel response catalog rejected: " +
                      responsesLoad.diagnostic + '\n');
        }
    } else {
        writeText(output, log,
                  "Travel response catalog not present; travel runs without message evidence.\n");
    }

    // Multi-step crossing instructions (gates, ferries): optional and
    // graceful like the response catalog. GRAYDR_TRAVEL_CROSSINGS
    // overrides the packaged copy.
    static GrayEngine::CrossingProcedureCatalog travelCrossings;
    QString travelCrossingsPath =
            qEnvironmentVariable("GRAYDR_TRAVEL_CROSSINGS");
    if (travelCrossingsPath.isEmpty()) {
        travelCrossingsPath = QDir(QDir::cleanPath(applicationDir))
                .filePath(QStringLiteral("game-data/travel-crossings.yaml"));
    }
    bool travelCrossingsAvailable = false;
    if (QFileInfo::exists(travelCrossingsPath)) {
        const GrayEngine::CrossingCatalogLoadResult crossingsLoad =
                travelCrossings.loadFile(travelCrossingsPath);
        if (crossingsLoad.ok) {
            travelCrossingsAvailable = true;
            writeText(output, log,
                      QStringLiteral("Travel crossings loaded: %1 procedures.\n")
                          .arg(crossingsLoad.procedureCount));
        } else {
            writeText(output, log, "Travel crossing catalog rejected: " +
                      crossingsLoad.diagnostic + '\n');
        }
    } else {
        writeText(output, log,
                  "Travel crossing catalog not present; procedure edges are refused.\n");
    }

    GrayEngine::RuntimeCoordinator coordinator(
            gameData.service(), &userConfiguration);
    if (travelAvailable)
        coordinator.setTravelGraph(&travelPack.graph());
    if (travelResponsesAvailable) {
        coordinator.setTravelResponseClassifier(
                [](const QString& line) { return travelResponses.match(line); });
    }
    if (travelCrossingsAvailable)
        coordinator.setCrossingCatalog(&travelCrossings);
    GrayEngine::RuntimeAdapter adapter(&coordinator);
    std::vector<std::unique_ptr<GrayEngine::TransportLedgerCapture>> privateCaptures;
    QSet<QString> privateCaptureCharacters;
    QString activeId = profiles.first().id;
    QString startupScript;
    if (parser.isSet(scriptOption)) {
        startupScript = resolveScript(applicationDir, parser.value(scriptOption));
        if (!QFileInfo::exists(startupScript)) {
            writeText(output, log, "Startup script was not found: " + startupScript + '\n');
            return 1;
        }
    }

    auto runScript = [&](const QString& id, const QString& path) {
        QString error;
        if (!adapter.runScript(id, path, &error)) {
            printLine(output, log, id, "Lua error: " + error);
        } else {
            printLine(output, log, id, "Lua started: " + path);
        }
    };

    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::rawText,
                     &application, [&](QString id, QByteArray text, bool) {
        printLine(output, log, id, QString::fromUtf8(text));
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::scriptOutput,
                     &application, [&](QString id, QString text) {
        printLine(output, log, id, "[Lua] " + text);
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::commandSent,
                     &application, [&](QString id, QString text) {
        printLine(output, log, id, "> " + text);
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::characterAuthenticationStarted,
                     &application, [&](QString id) {
        printLine(output, log, id, "Authenticating...");
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::characterAuthenticationFailed,
                     &application, [&](QString id, QString error) {
        printLine(output, log, id, "Authentication failed: " + error);
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::characterConnected,
                     &application, [&](QString id) {
        printLine(output, log, id, "Connected.");
        if (!startupScript.isEmpty()) {
            runScript(id, startupScript);
        }
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::characterDisconnected,
                     &application, [&](QString id) {
        printLine(output, log, id, "Disconnected.");
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::roomChanged,
                     &application, [&](QString id, QString title) {
        printLine(output, log, id, "Room: " + title);
    });
    QObject::connect(&adapter, &GrayEngine::RuntimeAdapter::scriptFinished,
                     &application, [&](QString id, bool success, QString error) {
        printLine(output, log, id, success ? "Lua finished." : "Lua failed: " + error);
    });
    const QStringList characterIds = [&profiles]() {
        QStringList ids;
        for (const SavedProfile& profile : profiles) {
            ids.append(profile.id);
        }
        return ids;
    }();
    GrayEngine::EngineControlServer controlServer(
        &adapter, characterIds, static_cast<quint16>(requestedBridgePort));
    if (!parser.isSet(noBridgeOption)) {
        QString bridgeError;
        if (controlServer.start(&bridgeError)) {
            printLine(output, log, QString(),
                      QString("Local bridge listening on 127.0.0.1:%1")
                          .arg(controlServer.port()));
        } else {
            printLine(output, log, QString(), "Local bridge unavailable: " + bridgeError);
        }
    }

    for (const SavedProfile& profile : profiles) {
        GrayEngine::CharacterRuntime* runtime = adapter.addCharacter(profile.id);
        if (runtime == nullptr) {
            printLine(output, log, profile.id, "Could not create runtime.");
            continue;
        }
        const QString id = profile.id;
        if (privateCaptureRequested) {
            QObject::connect(runtime->connection(),
                             &GrayEngine::HeadlessConnection::frontendHandshakeWritten,
                             &application, [&, id, runtime]() {
                if (privateCaptureCharacters.contains(id)) return;
                std::unique_ptr<GrayEngine::TransportLedgerCapture> capture(
                    new GrayEngine::TransportLedgerCapture());
                const QString path = QDir(privateCaptureDirectory).filePath(
                    id + QStringLiteral(".private.jsonl"));
                QString error;
                if (!capture->start(
                        runtime->session()->transportLedger(), path,
                        QStringLiteral("private live skills protocol capture for ") + id,
                        true, &error)) {
                    printLine(output, log, id,
                              "Could not arm post-handshake private capture: " + error);
                    application.exit(2);
                    return;
                }
                privateCaptureCharacters.insert(id);
                privateCaptures.push_back(std::move(capture));
                printLine(output, log, id,
                          "Post-handshake private transport capture armed.");
            });
        }
        if (!profile.user.isEmpty() && !profile.password.isEmpty()
                && !profile.character.isEmpty()) {
            adapter.authenticateCharacter(profile.id, profile.authHost, profile.authPort,
                                          profile.user, profile.password, profile.game,
                                          profile.character);
        } else if (!profile.host.isEmpty() && !profile.key.isEmpty()) {
            adapter.openCharacter(profile.id, profile.host, profile.port, profile.key);
        } else {
            printLine(output, log, profile.id,
                      "Saved session has neither complete credentials nor a keyed connection.");
        }
    }

    writeText(output, log, "EngineHost ready. Type 'help' for commands.\n");

    ConsoleReader reader;
    QObject::connect(&reader, &ConsoleReader::lineRead, &application,
                     [&](QString line) {
        line = line.trimmed();
        if (line.isEmpty()) {
            return;
        }
        if (line == "quit" || line == "exit") {
            for (const SavedProfile& profile : profiles) {
                adapter.closeCharacter(profile.id);
            }
            application.quit();
            return;
        }
        if (line == "help") {
            writeText(output, log,
                      "use <id> | list | run <script> | runall <script> | stop | stopall\n"
                      "all <game command> | ;<script> | quit\n");
            return;
        }
        if (line == "list") {
            for (const SavedProfile& profile : profiles) {
                const QString status = adapter.state(profile.id) != nullptr
                    && adapter.state(profile.id)->promptVisible() ? "ready" : "connecting";
                writeText(output, log, profile.id + " (" + status + ")\n");
            }
            return;
        }
        if (line.startsWith("use ")) {
            const QString requested = line.mid(4).trimmed();
            bool found = false;
            for (const SavedProfile& profile : profiles) {
                if (profile.id == requested) {
                    found = true;
                    break;
                }
            }
            if (found) {
                activeId = requested;
                printLine(output, log, activeId, "Selected.");
            } else {
                printLine(output, log, requested, "Unknown character.");
            }
            return;
        }
        if (line.startsWith("runall ")) {
            const QString path = resolveScript(applicationDir, line.mid(7));
            for (const SavedProfile& profile : profiles) {
                runScript(profile.id, path);
            }
            return;
        }
        if (line.startsWith("run ")) {
            runScript(activeId, resolveScript(applicationDir, line.mid(4)));
            return;
        }
        if (line == "stopall") {
            for (const SavedProfile& profile : profiles) {
                adapter.stopScript(profile.id);
            }
            return;
        }
        if (line == "stop") {
            adapter.stopScript(activeId);
            return;
        }
        if (line.startsWith("all ")) {
            const QString value = line.mid(4).trimmed();
            if (value.startsWith(';')) {
                const QString path = resolveScript(applicationDir, value);
                for (const SavedProfile& profile : profiles) {
                    runScript(profile.id, path);
                }
            } else {
                for (const SavedProfile& profile : profiles) {
                    adapter.submitCommand(profile.id, value, GrayEngine::CommandSource::Control);
                }
            }
            return;
        }
        if (line.startsWith(';')) {
            runScript(activeId, resolveScript(applicationDir, line));
            return;
        }
        adapter.submitCommand(activeId, line, GrayEngine::CommandSource::Control);
    }, Qt::QueuedConnection);
    reader.start();

    const int result = application.exec();
    if (log != nullptr) {
        writeText(output, log,
                  QString("--- EngineHost stopped %1 ---\n")
                      .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)));
    }
    reader.requestInterruption();
    reader.terminate();
    reader.wait(1000);
    return result;
}

#include "main.moc"
