// Data Editor (Brachius 2026-10-05): one window for the hand-edited data files
// the scripts read - spells, hunting zones, command answers, the Zasele
// keep list and crafting tools. It never talks to GrayDR or the game; it
// edits the files under <project>/data, which the scripts read the next
// time they start.
//
//   DataEditor.exe [--data <dir>] [--backup-dir <dir>]
//   DataEditor.exe --check            read every file, report, no window
//   DataEditor.exe --dump <file>      print one file's meaning as JSON
//   DataEditor.exe --screenshot <png> [--page N] [--section S] [--entry E]

#include "datafiles.h"
#include "editorwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPixmap>
#include <QTextStream>
#include <QTimer>

namespace {

int countOpaque(const DataEditor::YamlNodePtr& node, QStringList* where) {
    int count = 0;
    if (node->kind == DataEditor::YamlNode::Opaque) {
        ++count;
        where->append(QStringLiteral("line %1 (%2)").arg(node->line).arg(node->key));
    }
    for (const DataEditor::YamlNodePtr& child : node->children)
        count += countOpaque(child, where);
    return count;
}

int runCheck(const QString& dataDirectory) {
    QTextStream out(stdout);
    int failures = 0;
    for (const DataEditor::FileSpec& spec : DataEditor::allFileSpecs()) {
        DataEditor::EditorDocument document;
        const bool ok = document.load(QDir(dataDirectory).filePath(spec.fileName));
        if (!ok) {
            ++failures;
            out << "data-editor-check|" << spec.fileName << "|FAILED|"
                << document.loadError << "\n";
            continue;
        }
        int entries = 0;
        QStringList opaque;
        for (const DataEditor::YamlNodePtr& top : document.doc.top) {
            entries += top->kind == DataEditor::YamlNode::Map
                ? top->children.size() : 1;
            countOpaque(top, &opaque);
        }
        out << "data-editor-check|" << spec.fileName << "|top="
            << document.doc.top.size() << "|entries=" << entries
            << "|kept_as_written=" << opaque.size() << "|roundtrip=ok\n";
        for (const QString& line : opaque)
            out << "  kept as written: " << line << "\n";
    }
    out.flush();
    return failures == 0 ? 0 : 1;
}

int runDump(const QString& dataDirectory, const QString& fileName) {
    DataEditor::EditorDocument document;
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    if (!document.load(QDir(dataDirectory).filePath(fileName))) {
        out << document.loadError << "\n";
        return 1;
    }
    out << QString::fromUtf8(QJsonDocument(document.doc.toJson().toObject())
                                 .toJson(QJsonDocument::Indented));
    out.flush();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("DataEditor"));

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption dataOption(
        QStringLiteral("data"), QStringLiteral("Folder holding the data files."),
        QStringLiteral("dir"));
    const QCommandLineOption backupOption(
        QStringLiteral("backup-dir"), QStringLiteral("Folder for the copies made before a save."),
        QStringLiteral("dir"), QStringLiteral("D:/LUABackup/data-files"));
    const QCommandLineOption checkOption(
        QStringLiteral("check"), QStringLiteral("Read every file, report, and exit."));
    const QCommandLineOption dumpOption(
        QStringLiteral("dump"), QStringLiteral("Print one file's meaning as JSON and exit."),
        QStringLiteral("file"));
    const QCommandLineOption screenshotOption(
        QStringLiteral("screenshot"), QStringLiteral("Save a picture of the window and exit."),
        QStringLiteral("png"));
    const QCommandLineOption pageOption(
        QStringLiteral("page"), QStringLiteral("Tab to show (0 = first)."),
        QStringLiteral("n"), QStringLiteral("0"));
    const QCommandLineOption sectionOption(
        QStringLiteral("section"), QStringLiteral("Section to show on that tab."),
        QStringLiteral("name"));
    const QCommandLineOption entryOption(
        QStringLiteral("entry"), QStringLiteral("Entry to select on that tab."),
        QStringLiteral("name"));
    parser.addOption(dataOption);
    parser.addOption(backupOption);
    parser.addOption(checkOption);
    parser.addOption(dumpOption);
    parser.addOption(screenshotOption);
    parser.addOption(pageOption);
    parser.addOption(sectionOption);
    parser.addOption(entryOption);
    parser.process(application);

    QString dataDirectory = parser.value(dataOption);
    if (dataDirectory.isEmpty())
        dataDirectory = DataEditor::findDataDirectory(
            QCoreApplication::applicationDirPath());
    const bool headless = parser.isSet(checkOption) || parser.isSet(dumpOption);
    if (dataDirectory.isEmpty() || !QDir(dataDirectory).exists()) {
        const QString message = QStringLiteral(
            "The game-data folder was not found next to DataEditor.exe. "
            "Unzip the whole GrayDR folder again, or give the folder with --data <dir>.");
        if (headless) {
            QTextStream(stdout) << message << "\n";
        } else {
            QMessageBox::critical(nullptr, QStringLiteral("GrayDR Data Editor"), message);
        }
        return 1;
    }
    if (parser.isSet(checkOption)) return runCheck(dataDirectory);
    if (parser.isSet(dumpOption)) return runDump(dataDirectory, parser.value(dumpOption));

    // Backups are a developer-machine feature: the default folder is used only
    // when D:/LUABackup already exists. Elsewhere (a player's PC) saves go
    // straight through with no backup and no new folder.
    QString backupDirectory = parser.value(backupOption);
    if (!parser.isSet(backupOption) && !QDir(QStringLiteral("D:/LUABackup")).exists())
        backupDirectory.clear();
    DataEditor::EditorWindow window(dataDirectory, backupDirectory, nullptr,
                                    QCoreApplication::applicationDirPath());
    // The last index is the Map tab ("--page map" works too).
    const QString pageText = parser.value(pageOption);
    const int page = pageText.compare(QStringLiteral("map"), Qt::CaseInsensitive) == 0
        ? window.pageCount()
        : qBound(0, pageText.toInt(), window.pageCount());
    window.showPage(page);
    if (page < window.pageCount()) {
        if (parser.isSet(sectionOption))
            window.page(page)->selectSection(parser.value(sectionOption));
        if (parser.isSet(entryOption))
            window.page(page)->selectEntry(parser.value(entryOption));
    } else {
        if (parser.isSet(sectionOption))
            window.mapPage()->selectSection(parser.value(sectionOption));
        if (parser.isSet(entryOption))
            window.mapPage()->setRoomSearch(parser.value(entryOption));
    }
    window.show();
    if (parser.isSet(screenshotOption)) {
        window.setQuiet(true);
        const QString target = parser.value(screenshotOption);
        QTimer::singleShot(600, &window, [&window, target]() {
            window.grab().save(target);
            QCoreApplication::quit();
        });
    }
    return application.exec();
}
