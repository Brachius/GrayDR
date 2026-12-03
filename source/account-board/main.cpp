// Account Board: one window, one Update button, a tile per character.
// Reads GrayDR's session logs; never connects to GrayDR or the game.
//
//   AccountBoard.exe [--profile-root <dir>] [--profile <name>] [--log-root <dir>]
//
// The log root comes from <profile-root>/<profile>/engine.yaml (logging:
// directory), exactly as the engine reads it; --log-root overrides that.

#include "boardwindow.h"
#include "logsnapshot.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("AccountBoard"));

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption profileRoot(QStringLiteral("profile-root"),
                                         QStringLiteral("Folder holding the profiles."),
                                         QStringLiteral("dir"));
    const QCommandLineOption profile(QStringLiteral("profile"),
                                     QStringLiteral("Profile name (default: default)."),
                                     QStringLiteral("name"), QStringLiteral("default"));
    const QCommandLineOption logRootOption(QStringLiteral("log-root"),
                                           QStringLiteral("Log folder; skips engine.yaml."),
                                           QStringLiteral("dir"));
    const QCommandLineOption dump(QStringLiteral("dump"),
                                  QStringLiteral("Print one snapshot as text and exit (no window)."));
    parser.addOption(profileRoot);
    parser.addOption(profile);
    parser.addOption(logRootOption);
    parser.addOption(dump);
    parser.process(application);

    QString logRoot = parser.value(logRootOption);
    QString settingsPath;
    QStringList roots;
    if (parser.isSet(profileRoot))
        roots << parser.value(profileRoot);
    roots << QDir::current().filePath(QStringLiteral("profiles"))
          << QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("profiles"))
          << QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../profiles"));
    for (const QString& root : roots) {
        const QDir profileDir(QDir(root).filePath(parser.value(profile)));
        const QString yaml = profileDir.filePath(QStringLiteral("engine.yaml"));
        if (QFileInfo::exists(yaml)) {
            if (logRoot.isEmpty())
                logRoot = accountboard::resolveLogRoot(yaml);
            // The board's own settings (hidden characters) live beside the
            // profile, so they outlive packages.
            settingsPath = profileDir.filePath(QStringLiteral("account-board.ini"));
            break;
        }
    }
    if (logRoot.isEmpty())
        logRoot = QDir::current().filePath(QStringLiteral("logs"));
    if (settingsPath.isEmpty())
        settingsPath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("account-board.ini"));

    if (parser.isSet(dump)) {
        QTextStream out(stdout);
        const QDateTime now = QDateTime::currentDateTime();
        out << "log root: " << QDir::toNativeSeparators(logRoot) << '\n';
        const QList<accountboard::Probe> probes = accountboard::defaultProbes();
        for (const QString& character : accountboard::discoverCharacters(logRoot)) {
            const accountboard::SessionSnapshot snapshot = accountboard::takeSnapshot(logRoot, character);
            out << "\n== " << character << " ==\n"
                << accountboard::connectionText(snapshot, now)
                << (snapshot.problem.isEmpty() ? QString() : QStringLiteral(" [") + snapshot.problem + ']')
                << '\n';
            for (const accountboard::Probe& probe : probes)
                out << probe.title << ": " << probe.value(snapshot, now) << '\n';
            for (const QString& line : snapshot.lastLines)
                out << "  | " << line << '\n';
        }
        out.flush();
        return 0;
    }

    accountboard::BoardWindow window(logRoot, settingsPath);
    window.showMaximized();
    window.refresh();
    return application.exec();
}
