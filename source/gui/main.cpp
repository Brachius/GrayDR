#include <guiapplication.h>
#include "mainwindow.h"
#include "clientsettings.h"
#include "configurationstudio.h"
#include "configurationstudiomanager.h"
#include "enginelabwindow.h"
#include "gearstudiopage.h"
#include "luaconfigurationvalidator.h"
#include "mastertrainstudiopage.h"
#include "sessionlaunchdialog.h"
#include "sharedtravelpack.h"
#include "../engine/geardetector.h"
#include "../travelpack/travelpackruntime.h"
#include "../engine/qtruntimesafety.h"
#include "../engine/userconfigurationservice.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef __linux__
#include <stdio.h>
#include <execinfo.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#endif

bool MainWindow::DEBUG = false;

#ifdef __linux__
void handler(int sig) {
    void* array[50];
    size_t size;

    // get void*'s for all entries on the stack
    size = backtrace(array, 50);

    // print out all the frames to stderr
    fprintf(stderr, "Error: signal %d:\n", sig);
    backtrace_symbols_fd(array, size, STDERR_FILENO);
    exit(1);
}
#endif

// A new profile starts from the starter look shipped next to the exe in
// profile-defaults\ (colors, fonts, highlights, docked layout; the release
// zip has no launcher script to copy them any more). Only files the profile
// does not have yet are copied, so a player's own settings are never
// overwritten.
static void seedProfileFromDefaults() {
    const QDir defaults(QCoreApplication::applicationDirPath()
                        + "/profile-defaults");
    if (!defaults.exists()) return;
    const QDir profile(ClientSettings::settingsDirectory());
    const QStringList names =
        defaults.entryList(QStringList() << "*.ini", QDir::Files);
    for (const QString& name : names) {
        const QString target = profile.filePath(name);
        if (!QFileInfo::exists(target)) {
            QFile::copy(defaults.filePath(name), target);
        }
    }
}

int main(int argc, char* argv[]) {
    GrayEngine::configureQtRuntimeSafety();
    QCoreApplication::setApplicationVersion(QString(RELEASE_VERSION));
    QCoreApplication::setApplicationName("GrayDR");

    static const char ENV_VAR_QT_DEVICE_PIXEL_RATIO[] = "QT_DEVICE_PIXEL_RATIO";
    if (!qEnvironmentVariableIsSet(ENV_VAR_QT_DEVICE_PIXEL_RATIO)
        && !qEnvironmentVariableIsSet("QT_AUTO_SCREEN_SCALE_FACTOR")
        && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")
        && !qEnvironmentVariableIsSet("QT_SCREEN_SCALE_FACTORS")) {
        QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
        QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    }

#ifdef __linux__
    signal(SIGSEGV, handler);
#endif

    GuiApplication a(argc, argv);

    QString profileName = "default";
    QString profilesRoot;
    const QStringList startupArgs = QCoreApplication::arguments();
    for (int i = 1; i < startupArgs.count(); ++i) {
        const QString arg = startupArgs.at(i);
        if (arg == "--profile" && i + 1 < startupArgs.count()) {
            profileName = startupArgs.at(++i);
        } else if (arg.startsWith("--profile=")) {
            profileName = arg.mid(QString("--profile=").length());
        } else if (arg == "--profile-root" && i + 1 < startupArgs.count()) {
            profilesRoot = startupArgs.at(++i);
        } else if (arg.startsWith("--profile-root=")) {
            profilesRoot = arg.mid(QString("--profile-root=").length());
        }
    }
    if (!profilesRoot.isEmpty()) {
        ClientSettings::configureProfilesRoot(profilesRoot);
    }
    ClientSettings::configureInstance(profileName);
    seedProfileFromDefaults();

    QApplication::addLibraryPath(QApplication::applicationDirPath());

    if (startupArgs.contains("--engine-lab")) {
        EngineLabWindow engineLab;
        engineLab.show();
        return a.exec();
    }

    // Standalone Configuration Studio (user request 2026-08-23): the full
    // Studio without any game session. Gear autodetect stays disabled
    // (needs a session); guilds come from persisted detections, with a
    // required dropdown for characters never seen live.
    if (startupArgs.contains("--configuration-studio")) {
        auto* manager = new ConfigurationStudioManager(&a);
        // Save check (2026-09-28): the same Lua configuration checks and
        // the same map as the in-game Studio.
        {
            bool graphAvailable = false;
            GrayEngine::TravelPackRuntime& pack = sharedTravelPack(&graphAvailable);
            manager->setSaveValidator(makeLuaConfigurationValidator(
                manager->service()->fields(),
                QDir(QCoreApplication::applicationDirPath())
                    .filePath(QStringLiteral("scripts/lib")),
                graphAvailable ? &pack.graph() : nullptr));
        }
        manager->setGearPageBuilder(
            [](GrayEngine::UserConfigurationService* service,
               const QString& characterId,
               GrayEngine::EngineSession*) -> ConfigurationStudioPage* {
                return new GearStudioPage(
                    service, characterId, nullptr,
                    []() { return GrayEngine::GearDetector::HandState(); },
                    [](const QString&) {}, nullptr);
            });
        manager->setMasterTrainPageBuilder(
            [](GrayEngine::UserConfigurationService* service,
               const QString& characterId) -> ConfigurationStudioPage* {
                return new MasterTrainStudioPage(service, characterId,
                                                nullptr);
            });
        QString first = manager->service()
            ? manager->service()->characterIds().value(0) : QString();
        if (first.isEmpty()) first = QStringLiteral("Default");
        ConfigurationStudio* studio = manager->open(first);
        if (studio == nullptr) return 1;
        studio->setGuildSelectionMode(true);
        return a.exec();
    }

    // Legacy direct launches (--port= and .sal files) open a classic
    // window immediately; the everyday path opens ONLY the staging
    // launcher, which spawns a GrayDR window per launched character.
    MainWindow* legacyWindow = nullptr;
    auto legacy = [&legacyWindow]() -> MainWindow* {
        if (!legacyWindow) {
            legacyWindow = new MainWindow();
            legacyWindow->setAttribute(Qt::WA_DeleteOnClose);
            legacyWindow->show();
        }
        return legacyWindow;
    };

    bool openedFromArguments = false;
    for (int i = 1; i < startupArgs.count(); ++i) {
        const QString arg = startupArgs.at(i);
        if (arg == "--profile" || arg == "--profile-root") {
            ++i;
        } else if (arg.startsWith("--profile=") ||
                   arg.startsWith("--profile-root=")) {
            continue;
        } else if (arg.startsWith("--port=")) {
            legacy()->openLocalConnection(arg.mid(7).trimmed());
            openedFromArguments = true;
        } else if (QFile(arg).exists()) {
            QSettings settings(arg, QSettings::IniFormat);
            if (settings.contains("GAMEHOST") && settings.contains("GAMEPORT")
                && settings.contains("KEY")) {
                legacy()->openConnection(settings.value("GAMEHOST").toString(),
                                         settings.value("GAMEPORT").toString(),
                                         settings.value("KEY").toString());
                openedFromArguments = true;
            }
        }
    }

    if (MainWindow::DEBUG && !openedFromArguments) {
        legacy();
    } else if (!openedFromArguments) {
        SessionLaunchDialog::showInstance();
    }
    return a.exec();
}
