// Data Editor (Brachius 2026-10-05). The scripts read the data files with their
// own small readers and the files carry long comment headers, so the rule
// under test everywhere is: a line the user did not change is written back
// byte for byte, and what is written still means what the form shows.
#include "../data-editor/datafiles.h"
#include "../data-editor/editorwindow.h"
#include "../data-editor/mapdata.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabBar>
#include <QWheelEvent>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

using namespace DataEditor;

namespace {

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QByteArray();
    return file.readAll();
}

FileSpec specFor(const QString& fileName) {
    for (const FileSpec& spec : allFileSpecs()) {
        if (spec.fileName == fileName) return spec;
    }
    return FileSpec();
}

SectionSpec sectionOf(const FileSpec& spec, const QString& topKey) {
    for (const SectionSpec& section : spec.sections) {
        if (section.topKey == topKey) return section;
    }
    return SectionSpec();
}

FieldSpec fieldOf(const SectionSpec& section, const QString& key) {
    for (const FieldSpec& field : section.fields) {
        if (field.key == key) return field;
    }
    return FieldSpec();
}

QByteArray crlf(const char* text) {
    return QByteArray(text).replace("\n", "\r\n");
}

const char* const kSpells =
    "# GrayDR spell registry - sample\n"
    "# second header line\n"
    "\n"
    "spells:\n"
    "  # Ranger\n"
    "  Cheetah Swiftness:\n"
    "    guild: Ranger\n"
    "    skill: Augmentation\n"
    "    abbrev: \"CS\"\n"
    "    success:\n"
    "      - \"You feel lighter on your feet.\"   # first cast\n"
    "\n"
    "  Senses of the Tiger:\n"
    "    guild: Ranger\n"
    "    skill: Augmentation\n"
    "    abbrev: \"SOTT\"\n"
    "    mana: 5\n"
    "    cast_by: [Brachius (buffs)]\n"
    "    success:\n"
    "      - \"Dark stripes form upon your skin.\"\n"
    "      # the recast wording\n"
    "      - \"The feral power surges within you.\"\n"
    "    note: >-\n"
    "      Folded text that runs\n"
    "      over two lines: kept.\n"
    "\n"
    "abilities:\n"
    "  Python:\n"
    "    kind: form\n"
    "    start: \"form python\"\n"
    "    activated: \"cunning ways of the python\"\n"
    "\n"
    "khri: [Hasten, Avoidance]\n";

const char* const kZones =
    "# Hunting zones sample\n"
    "# second line\n"
    "\n"
    "adanf_warriors: 2212207, 2212208\n"
    "frost_trolls: 4217112, 4217113,4217111\n"
    "empty_zone: \n"
    "listed_zone:\n"
    "  - 100\n"
    "  - 200\n"
    "zombies: 5, 6\n";

const char* const kCommands =
    "# commands sample\n"
    "commands:\n"
    "  bob:\n"
    "    success:\n"
    "      - \"Roundtime\"\n"
    "\n"
    "  # ---- D\n"
    "  dissect:\n"
    "    success:\n"
    "      - \"You succeed in dissecting the corpse\"\n"
    "    note: \"a note: with a colon\"\n"
    "\n"
    "  whisper:\n"
    "    success:\n"
    "      - \"You whisper to\"\n";

} // namespace

class EngineDataEditorTest : public QObject {
    Q_OBJECT

private:
    QTemporaryDir directory_;

    QString put(const QString& name, const QByteArray& bytes) {
        const QString path = directory_.filePath(name);
        writeFile(path, bytes);
        return path;
    }

private slots:
    void initTestCase() { QVERIFY(directory_.isValid()); }

    // Brachius's real files: read, and written back without one byte moved.
    void realFilesComeBackByteForByte() {
        const QString spells = QFINDTESTDATA("../../../../data/spell-messages.yaml");
        if (spells.isEmpty()) QSKIP("the project data folder is not beside this checkout");
        const QDir data = QFileInfo(spells).dir();
        for (const FileSpec& spec : allFileSpecs()) {
            EditorDocument document;
            QVERIFY2(document.load(data.filePath(spec.fileName)),
                     qPrintable(spec.fileName + QStringLiteral(": ") + document.loadError));
            QCOMPARE(document.doc.render(), document.original);
            QVERIFY(!document.modified());
            QVERIFY(document.changes().isEmpty());
            QVERIFY(!document.doc.top.isEmpty());
        }
    }

    // One real edit per real file: everything outside the edited entry is
    // the same bytes, and the new text reads back to what the form holds.
    // With GRAYDR_DATA_EDITOR_OUT set the edited copies are written there
    // (never over the real files) so other readers can be run on them.
    void editsToTheRealFilesStayInsideOneEntry() {
        const QString spells = QFINDTESTDATA("../../../../data/spell-messages.yaml");
        if (spells.isEmpty()) QSKIP("the project data folder is not beside this checkout");
        const QDir data = QFileInfo(spells).dir();
        const QString outDirectory = QString::fromLocal8Bit(qgetenv("GRAYDR_DATA_EDITOR_OUT"));
        for (const FileSpec& spec : allFileSpecs()) {
            EditorDocument document;
            QVERIFY2(document.load(data.filePath(spec.fileName)), qPrintable(document.loadError));
            const SectionSpec section = spec.sections.first();
            QList<YamlNodePtr>* entries = sectionEntries(&document.doc, section);
            QVERIFY2(entries && !entries->isEmpty(), qPrintable(spec.fileName));
            const YamlNodePtr entry = entries->first();
            const int before = YamlDocument::renderNode(entry, document.doc.crlf, false).size();
            bool edited = false;
            if (section.entryKind == SectionSpec::CommaNumbers) {
                edited = setCommaNumbers(entry, commaNumbers(entry) << QStringLiteral("999999"));
            } else if (section.entryKind == SectionSpec::Fields) {
                const FieldSpec lines = fieldOf(section,
                    spec.fileName == QStringLiteral("spell-messages.yaml")
                        ? QStringLiteral("success") : QStringLiteral("failure"));
                QStringList values = entry->child(lines.key)
                    ? entry->child(lines.key)->listValues() : QStringList();
                values << QStringLiteral("Data Editor \"test\" line: it's here.");
                edited = setFieldLines(entry, section, lines, values);
            } else {
                edited = setEntryItems(entry, entry->listValues() << QStringLiteral("test thing"));
            }
            QVERIFY2(edited, qPrintable(spec.fileName));
            const QByteArray now = document.doc.render();
            int prefix = 0;
            while (prefix < now.size() && prefix < document.original.size()
                   && now.at(prefix) == document.original.at(prefix))
                ++prefix;
            int suffix = 0;
            while (suffix < now.size() - prefix && suffix < document.original.size() - prefix
                   && now.at(now.size() - 1 - suffix)
                          == document.original.at(document.original.size() - 1 - suffix))
                ++suffix;
            QVERIFY2(document.original.size() - prefix - suffix <= before,
                     qPrintable(spec.fileName + QStringLiteral(": the edit reached outside its entry")));
            QCOMPARE(document.changes().size(), 1);
            QCOMPARE(document.changes().first().name, entry->key);
            YamlDocument again;
            QString why;
            QVERIFY2(again.parse(now, &why), qPrintable(spec.fileName + QStringLiteral(": ") + why));
            QCOMPARE(again.toJson(), document.doc.toJson());
            QCOMPARE(again.render(), now);
            if (!outDirectory.isEmpty()) {
                QVERIFY(QDir().mkpath(outDirectory));
                writeFile(QDir(outDirectory).filePath(spec.fileName), now);
            }
        }
    }

    void addingALineChangesOnlyThatLine() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("a-spells.yaml"), crlf(kSpells))));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        const YamlNodePtr entry = findEntry(&document.doc, spells,
                                            QStringLiteral("Cheetah Swiftness"));
        QVERIFY(entry);
        // A paste with doubled spaces and a quote in it.
        QVERIFY(setFieldLines(entry, spells, fieldOf(spells, QStringLiteral("success")),
            QStringList() << QStringLiteral("You feel lighter on your feet.")
                          << QStringLiteral("The \"spirit\"  of the cheetah surges!")));
        QByteArray expected = crlf(kSpells);
        const QByteArray after = "      - \"You feel lighter on your feet.\"   # first cast\r\n";
        const int at = expected.indexOf(after);
        QVERIFY(at > 0);
        expected.insert(at + after.size(),
            "      - \"The \\\"spirit\\\" of the cheetah surges!\"\r\n");
        QCOMPARE(document.doc.render(), expected);

        const QList<EntryChange> changes = document.changes();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().name, QStringLiteral("Cheetah Swiftness"));
        QVERIFY(changes.first().kind == EntryChange::Changed);
        // The same list again is no change at all.
        QVERIFY(!setFieldLines(entry, spells, fieldOf(spells, QStringLiteral("success")),
            QStringList() << QStringLiteral("You feel lighter on your feet.")
                          << QStringLiteral("The \"spirit\" of the cheetah surges!")));
    }

    // Two rows of the real spell file hold doubled spaces inside the
    // quotes. Adding a neighbour must not rewrite such a row.
    void aRowWithDoubledSpacesKeepsItsLineWhenAnotherIsAdded() {
        const QByteArray text =
            "spells:\n"
            "  Swirling Winds:\n"
            "    guild: Warrior Mage\n"
            "    success:\n"
            "      - \"You harness the currents.  They mold to your body.\"   # live\n";
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("f-spells.yaml"), text)));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        const YamlNodePtr entry = findEntry(&document.doc, spells, QStringLiteral("Swirling Winds"));
        const FieldSpec success = fieldOf(spells, QStringLiteral("success"));
        QVERIFY(setFieldLines(entry, spells, success,
            entry->child(QStringLiteral("success"))->listValues()
                << QStringLiteral("A  new   line.")));
        QCOMPARE(document.doc.render(), text + "      - \"A new line.\"\n");
    }

    void untouchedItemsAndCommentsSurviveAListEdit() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("b-spells.yaml"), QByteArray(kSpells))));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        const YamlNodePtr entry = findEntry(&document.doc, spells,
                                            QStringLiteral("Senses of the Tiger"));
        const FieldSpec success = fieldOf(spells, QStringLiteral("success"));
        // Swap the two rows: both original lines move whole, comment included.
        QVERIFY(setFieldLines(entry, spells, success,
            QStringList() << QStringLiteral("The feral power surges within you.")
                          << QStringLiteral("Dark stripes form upon your skin.")));
        const QByteArray text = document.doc.render();
        QVERIFY(text.contains(
            "    success:\n"
            "      # the recast wording\n"
            "      - \"The feral power surges within you.\"\n"
            "      - \"Dark stripes form upon your skin.\"\n"
            "    note: >-\n"));
        // Emptying the list removes the field, nothing else.
        QVERIFY(setFieldLines(entry, spells, success, QStringList()));
        QVERIFY(!document.doc.render().contains("Dark stripes"));
        QVERIFY(document.doc.render().contains(
            "    cast_by: [Brachius (buffs)]\n    note: >-\n      Folded text that runs\n"));
    }

    void valuesAreWrittenTheWayTheScriptsReadThem() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("c-spells.yaml"), QByteArray(kSpells))));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        const YamlNodePtr entry = findEntry(&document.doc, spells,
                                            QStringLiteral("Cheetah Swiftness"));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("abbrev")),
                             QStringLiteral("20")));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("mana")),
                             QStringLiteral("15")));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("guild")),
                             QStringLiteral("Moon Mage")));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("release_word")),
                             QStringLiteral("true")));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("source")),
                             QStringLiteral("Brachius: live #2")));
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("cyclic")),
                             QStringLiteral("true")));
        QVERIFY(setFieldLines(entry, spells, fieldOf(spells, QStringLiteral("cast_by")),
            QStringList() << QStringLiteral("Brachius (buffs)")
                          << QStringLiteral("Alaint, the healer")));
        const QByteArray text = document.doc.render();
        QVERIFY2(text.contains("    abbrev: \"20\"\n"), text.constData());
        QVERIFY2(text.contains("    mana: 15\n"), text.constData());
        QVERIFY2(text.contains("    guild: Moon Mage\n"), text.constData());
        QVERIFY2(text.contains("    release_word: \"true\"\n"), text.constData());
        QVERIFY2(text.contains("    source: \"Brachius: live #2\"\n"), text.constData());
        QVERIFY2(text.contains("    cyclic: true\n"), text.constData());
        QVERIFY2(text.contains(
            "    cast_by: [Brachius (buffs), \"Alaint, the healer\"]\n"), text.constData());
        // New fields land in the page's order: mana after abbrev, the
        // lines before the yes/no switches.
        QVERIFY(text.indexOf("    abbrev:") < text.indexOf("    mana: 15"));
        QVERIFY(text.indexOf("    mana: 15") < text.indexOf("    success:"));
        // And the text reads back to exactly these values.
        YamlDocument again;
        QString why;
        QVERIFY2(again.parse(text, &why), qPrintable(why));
        QCOMPARE(again.toJson(), document.doc.toJson());
        QCOMPARE(again.render(), text);
        // Clearing a field takes its line out.
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("mana")),
                             QString()));
        QVERIFY(!document.doc.render().contains("mana: 15"));
    }

    void foldedTextIsKeptAndTheRestStaysEditable() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("d-spells.yaml"), QByteArray(kSpells))));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        const YamlNodePtr entry = findEntry(&document.doc, spells,
                                            QStringLiteral("Senses of the Tiger"));
        QVERIFY(entry->child(QStringLiteral("note"))->kind == YamlNode::Opaque);
        QVERIFY(setFieldText(entry, spells, fieldOf(spells, QStringLiteral("mana")),
                             QStringLiteral("34")));
        QByteArray expected(kSpells);
        expected.replace("    mana: 5\n", "    mana: 34\n");
        QCOMPARE(document.doc.render(), expected);
        // The khri list is one flow list edited whole.
        const SectionSpec khri = sectionOf(spec, QStringLiteral("khri"));
        const YamlNodePtr list = findEntry(&document.doc, khri, QString());
        QVERIFY(list);
        QVERIFY(setEntryItems(list, QStringList() << QStringLiteral("Hasten")
            << QStringLiteral("Avoidance") << QStringLiteral(" Terrify ")
            << QStringLiteral("Hasten")));
        QVERIFY(document.doc.render().endsWith("khri: [Hasten, Avoidance, Terrify]\n"));
    }

    void zoneRoomsKeepTheirOrderAndNewZonesSortIn() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("hunting-zones.yaml"), crlf(kZones))));
        const FileSpec spec = specFor(QStringLiteral("hunting-zones.yaml"));
        const SectionSpec zones = spec.sections.first();
        const YamlNodePtr trolls = findEntry(&document.doc, zones, QStringLiteral("frost_trolls"));
        QCOMPARE(commaNumbers(trolls), QStringList() << QStringLiteral("4217112")
                 << QStringLiteral("4217113") << QStringLiteral("4217111"));
        // The same rooms, however they were spaced, is no change.
        QVERIFY(!setCommaNumbers(trolls, commaNumbers(trolls)));
        QVERIFY(!document.modified());
        QVERIFY(setCommaNumbers(trolls, QStringList() << QStringLiteral("4217111")
            << QStringLiteral("4217112") << QStringLiteral("4217113")
            << QStringLiteral("4217115")));
        // A zone written one room per row stays that way.
        const YamlNodePtr listed = findEntry(&document.doc, zones, QStringLiteral("listed_zone"));
        QVERIFY(setCommaNumbers(listed, QStringList() << QStringLiteral("200")
            << QStringLiteral("100") << QStringLiteral("300")));
        QString why;
        const YamlNodePtr added = addEntry(&document.doc, zones, QStringLiteral("frost_giants"), &why);
        QVERIFY2(added, qPrintable(why));
        QVERIFY(setCommaNumbers(added, QStringList() << QStringLiteral("9") << QStringLiteral("8")));
        // Before the first zone: the header comment stays on top.
        const YamlNodePtr first = addEntry(&document.doc, zones, QStringLiteral("aardvarks"), &why);
        QVERIFY2(first, qPrintable(why));
        QVERIFY(setCommaNumbers(first, QStringList() << QStringLiteral("1")));
        QVERIFY(!addEntry(&document.doc, zones, QStringLiteral("Frost_Trolls"), &why));
        QCOMPARE(document.doc.render(), crlf(
            "# Hunting zones sample\n"
            "# second line\n"
            "\n"
            "aardvarks: 1\n"
            "adanf_warriors: 2212207, 2212208\n"
            "frost_giants: 9, 8\n"
            "frost_trolls: 4217111, 4217112, 4217113, 4217115\n"
            "empty_zone: \n"
            "listed_zone:\n"
            "  - 200\n"
            "  - 100\n"
            "  - 300\n"
            "zombies: 5, 6\n"));
        QVERIFY(validate(spec, document).isEmpty());

        // A room that is not a number stops the save; a zone with no rooms
        // only warns (the hunt ignores it).
        QVERIFY(setCommaNumbers(first, QStringList() << QStringLiteral("1") << QStringLiteral("12a")));
        const YamlNodePtr none = addEntry(&document.doc, zones, QStringLiteral("no rooms yet"), &why);
        QVERIFY(none);
        bool badRoom = false, badName = false, noRooms = false;
        for (const Problem& problem : validate(spec, document)) {
            if (problem.blocking && problem.text.contains(QStringLiteral("12a"))) badRoom = true;
            if (problem.blocking && problem.text.contains(QStringLiteral("letters, digits")))
                badName = true;
            if (!problem.blocking && problem.text.contains(QStringLiteral("no rooms")))
                noRooms = true;
        }
        QVERIFY(badRoom);
        QVERIFY(badName);
        QVERIFY(noRooms);
    }

    void deletingKeepsCommentsAndRenamingRewritesOneLine() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("command-messages.yaml"), QByteArray(kCommands))));
        const FileSpec spec = specFor(QStringLiteral("command-messages.yaml"));
        const SectionSpec commands = spec.sections.first();
        // "dissect" carries the "# ---- D" divider: it stays for the next entry.
        QVERIFY(removeEntry(&document.doc, commands, QStringLiteral("dissect")));
        const YamlNodePtr whisper = findEntry(&document.doc, commands, QStringLiteral("whisper"));
        QVERIFY(renameNode(whisper, QStringLiteral("whisper softly")));
        QCOMPARE(document.doc.render(), QByteArray(
            "# commands sample\n"
            "commands:\n"
            "  bob:\n"
            "    success:\n"
            "      - \"Roundtime\"\n"
            "\n"
            "  # ---- D\n"
            "\n"
            "  whisper softly:\n"
            "    success:\n"
            "      - \"You whisper to\"\n"));
        QStringList seen;
        for (const EntryChange& change : document.changes())
            seen << QStringLiteral("%1:%2").arg(int(change.kind)).arg(change.name);
        QCOMPARE(seen, QStringList()
                 << QStringLiteral("%1:whisper softly").arg(int(EntryChange::Added))
                 << QStringLiteral("%1:dissect").arg(int(EntryChange::Removed))
                 << QStringLiteral("%1:whisper").arg(int(EntryChange::Removed)));
        QCOMPARE(describeChanges(document.changes()),
                 QStringLiteral("added whisper softly; removed dissect, whisper"));
    }

    // "Smart": a spell is not saved without what the scripts need.
    void aNewSpellMustCarryWhatTheScriptsNeed() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("spell-messages.yaml"), QByteArray(kSpells))));
        const FileSpec spec = specFor(QStringLiteral("spell-messages.yaml"));
        const SectionSpec spells = sectionOf(spec, QStringLiteral("spells"));
        QString why;
        QVERIFY(!addEntry(&document.doc, spells, QStringLiteral("cheetah swiftness"), &why));
        QVERIFY(!addEntry(&document.doc, spells, QStringLiteral("Bad: name"), &why));
        const YamlNodePtr spell = addEntry(&document.doc, spells, QStringLiteral("Frost Howl"), &why);
        QVERIFY2(spell, qPrintable(why));
        auto blocking = [&]() -> QString {
            QStringList out;
            for (const Problem& problem : validate(spec, document)) {
                if (problem.blocking) out << problem.text;
            }
            return out.join(QStringLiteral(" | "));
        };
        auto warnings = [&]() -> QString {
            QStringList out;
            for (const Problem& problem : validate(spec, document)) {
                if (!problem.blocking) out << problem.text;
            }
            return out.join(QStringLiteral(" | "));
        };
        QVERIFY(blocking().contains(QStringLiteral("nothing filled in")));
        QVERIFY(setFieldText(spell, spells, fieldOf(spells, QStringLiteral("guild")),
                             QStringLiteral("Ranger")));
        QVERIFY(blocking().contains(QStringLiteral("skill it trains")));
        QVERIFY(blocking().contains(QStringLiteral("abbreviation")));
        QVERIFY(setFieldText(spell, spells, fieldOf(spells, QStringLiteral("skill")),
                             QStringLiteral("Targeted Magic")));
        QVERIFY(setFieldText(spell, spells, fieldOf(spells, QStringLiteral("abbrev")),
                             QStringLiteral("sott")));
        QVERIFY2(blocking().isEmpty(), qPrintable(blocking()));
        // Saveable, with two things said first: no line to recognise the
        // cast by, and an abbreviation another spell already has.
        QVERIFY(warnings().contains(QStringLiteral("no \"cast worked\" line")));
        QVERIFY(warnings().contains(QStringLiteral("same abbreviation")));
        QVERIFY(setFieldText(spell, spells, fieldOf(spells, QStringLiteral("abbrev")),
                             QStringLiteral("FH")));
        QVERIFY(setFieldLines(spell, spells, fieldOf(spells, QStringLiteral("success")),
                              QStringList() << QStringLiteral("A howl of frost leaves your lips.")));
        QVERIFY2(warnings().isEmpty(), qPrintable(warnings()));
        QVERIFY(setFieldText(spell, spells,
                             fieldOf(spells, QStringLiteral("release_after_training")),
                             QStringLiteral("true")));
        QVERIFY(blocking().contains(QStringLiteral("wear-off line")));
        QVERIFY(setFieldText(spell, spells, fieldOf(spells, QStringLiteral("mana")),
                             QStringLiteral("lots")));
        QVERIFY(blocking().contains(QStringLiteral("whole number")));
        // The new spell sits at the end of the spells block, a blank line
        // before it like its neighbours, and nothing above it moved.
        const QByteArray text = document.doc.render();
        QVERIFY(text.startsWith(QByteArray(kSpells).left(QByteArray(kSpells).indexOf("abilities:"))
                                    .trimmed()));
        QVERIFY(text.contains("      over two lines: kept.\n\n  Frost Howl:\n    guild: Ranger\n"));
        QVERIFY(text.contains("\n\nabilities:\n"));
        // An untouched older spell with no lines is never held against a save.
        for (const Problem& problem : validate(spec, document))
            QVERIFY(!problem.text.contains(QStringLiteral("Cheetah")));

        const SectionSpec abilities = sectionOf(spec, QStringLiteral("abilities"));
        const YamlNodePtr form = addEntry(&document.doc, abilities, QStringLiteral("Wolverine"), &why);
        QVERIFY(form);
        QVERIFY(setFieldText(form, abilities, fieldOf(abilities, QStringLiteral("kind")),
                             QStringLiteral("form")));
        QVERIFY(blocking().contains(QStringLiteral("command that starts it")));
    }

    void commandsNeedSmallLettersAndAnAnswer() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("e-commands.yaml"), QByteArray(kCommands))));
        const FileSpec spec = specFor(QStringLiteral("command-messages.yaml"));
        const SectionSpec commands = spec.sections.first();
        QString why;
        QVERIFY(!addEntry(&document.doc, commands, QStringLiteral("Dance"), &why));
        QVERIFY(why.contains(QStringLiteral("small letters")));
        const YamlNodePtr dance = addEntry(&document.doc, commands, QStringLiteral("dance"), &why);
        QVERIFY2(dance, qPrintable(why));
        // Sorted in after "bob", before the divider that belongs to "dissect".
        QVERIFY(document.doc.render().contains(
            "      - \"Roundtime\"\n\n  dance:\n\n  # ---- D\n  dissect:\n"));
        QVERIFY(setFieldText(dance, commands, fieldOf(commands, QStringLiteral("note")),
                             QStringLiteral("seen once")));
        bool noAnswer = false;
        for (const Problem& problem : validate(spec, document)) {
            if (problem.blocking && problem.text.contains(QStringLiteral("no answer line")))
                noAnswer = true;
        }
        QVERIFY(noAnswer);
        QVERIFY(setFieldLines(dance, commands, fieldOf(commands, QStringLiteral("failure")),
                              QStringList() << QStringLiteral("You are too tired to dance")));
        QVERIFY(validate(spec, document).isEmpty());
        QVERIFY(document.doc.render().contains(
            "  dance:\n    failure:\n      - \"You are too tired to dance\"\n"
            "    note: \"seen once\"\n"));
    }

    // Brachius 2026-11-01: a material on both zasele lists refuses the save.
    void zaseleRefusesAMaterialOnBothLists() {
        EditorDocument document;
        QVERIFY(document.load(put(QStringLiteral("e-zasele.yaml"), QByteArray(
            "keep:\n  metal:\n    - lumium\n    - tomiek\n  bone: []\n"
            "trash: [electrum, Lumium]\nkeepers:\n  metal: Brachius\n"))));
        const FileSpec spec = specFor(QStringLiteral("zasele.yaml"));
        QStringList blocking;
        for (const Problem& problem : validate(spec, document)) {
            if (problem.blocking) blocking << problem.text;
        }
        QCOMPARE(blocking, QStringList() << QStringLiteral(
            "\"lumium\" is on both the keep list and the trash list. Take it off one."));
        QVERIFY(setEntryItems(document.doc.topNode(QStringLiteral("trash")),
                              QStringList() << QStringLiteral("electrum")));
        QVERIFY(validate(spec, document).isEmpty());
    }

    void saveStampsBacksUpAndRefusesAForeignChange() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        const QString path = work.filePath(QStringLiteral("hunting-zones.yaml"));
        writeFile(path, crlf(kZones));
        EditorDocument document;
        QVERIFY(document.load(path));
        const FileSpec spec = specFor(QStringLiteral("hunting-zones.yaml"));
        const SectionSpec zones = spec.sections.first();

        SaveOptions options;
        options.backupDirectory = work.filePath(QStringLiteral("backups"));
        options.now = QDateTime(QDate(2026, 10, 5), QTime(17, 45, 9));
        SaveOutcome outcome = saveDocument(&document, options);
        QVERIFY(outcome.ok && outcome.nothingToSave);
        QCOMPARE(readFile(path), crlf(kZones));

        QVERIFY(setCommaNumbers(findEntry(&document.doc, zones, QStringLiteral("zombies")),
                                QStringList() << QStringLiteral("5") << QStringLiteral("7")));
        outcome = saveDocument(&document, options);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        // One comment line says the editor made the change (Brachius: "so you
        // can tell that the tool made a change"), under the header lines.
        QCOMPARE(outcome.stamp, QStringLiteral("# Data Editor 2026-10-05 17:45: changed zombies"));
        QByteArray expected = crlf(kZones);
        expected.replace("# second line\r\n",
                         "# second line\r\n# Data Editor 2026-10-05 17:45: changed zombies\r\n");
        expected.replace("zombies: 5, 6", "zombies: 5, 7");
        QCOMPARE(readFile(path), expected);
        QCOMPARE(readFile(outcome.backupPath), crlf(kZones));
        QVERIFY(QFileInfo(outcome.backupPath).fileName()
                    == QStringLiteral("hunting-zones-20261005-174509.yaml"));
        QVERIFY(!document.modified());
        QVERIFY(document.changes().isEmpty());

        // The next save replaces that line instead of adding another.
        QString why;
        QVERIFY(addEntry(&document.doc, zones, QStringLiteral("yeti"), &why));
        QVERIFY(setCommaNumbers(findEntry(&document.doc, zones, QStringLiteral("yeti")),
                                QStringList() << QStringLiteral("77")));
        options.now = options.now.addSecs(120);
        outcome = saveDocument(&document, options);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        const QByteArray second = readFile(path);
        QCOMPARE(second.count("# Data Editor "), 1);
        QVERIFY(second.contains("# Data Editor 2026-10-05 17:47: added yeti\r\n"));
        QVERIFY(second.contains("listed_zone:\r\n  - 100\r\n  - 200\r\nyeti: 77\r\nzombies: 5, 7\r\n"));

        // Someone else (a hand edit, another tool) changed the file since
        // it was read: nothing is written over it.
        QVERIFY(setCommaNumbers(findEntry(&document.doc, zones, QStringLiteral("yeti")),
                                QStringList() << QStringLiteral("78")));
        writeFile(path, second + "handmade: 1\r\n");
        outcome = saveDocument(&document, options);
        QVERIFY(!outcome.ok);
        QVERIFY(outcome.error.contains(QStringLiteral("changed by something else")));
        QCOMPARE(readFile(path), second + "handmade: 1\r\n");

        // No backup, no write - unless that is accepted on purpose.
        QVERIFY(document.load(path));
        QVERIFY(setCommaNumbers(findEntry(&document.doc, zones, QStringLiteral("handmade")),
                                QStringList() << QStringLiteral("2")));
        writeFile(work.filePath(QStringLiteral("not-a-folder")), "x");
        options.backupDirectory = work.filePath(QStringLiteral("not-a-folder/backups"));
        outcome = saveDocument(&document, options);
        QVERIFY(!outcome.ok && outcome.backupFailed);
        QCOMPARE(readFile(path), second + "handmade: 1\r\n");
        options.allowWithoutBackup = true;
        outcome = saveDocument(&document, options);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        QVERIFY(readFile(path).contains("handmade: 2\r\n"));
    }

    void textOutsideTheKnownShapesIsRefusedOrKept() {
        YamlDocument document;
        QString why;
        QVERIFY(!document.parse("spells:\n\tguild: Ranger\n", &why));
        QVERIFY(why.contains(QStringLiteral("line 2")));
        QVERIFY(!document.parse("- loose item\n", &why));
        // Shapes it does not rewrite are carried whole.
        const QByteArray odd =
            "block:\n"
            "  mapping: { kind: prefix, text: \"You pass\" }\n"
            "  steps:\n"
            "    - send: \"go gate\"\n"
            "    - expect: more\n"
            "  after: plain\n";
        QVERIFY2(document.parse(odd, &why), qPrintable(why));
        QCOMPARE(document.render(), odd);
        const YamlNodePtr block = document.topNode(QStringLiteral("block"));
        QVERIFY(block->child(QStringLiteral("mapping"))->kind == YamlNode::Opaque);
        QVERIFY(block->child(QStringLiteral("steps"))->kind == YamlNode::Opaque);
        QVERIFY(block->child(QStringLiteral("after"))->kind == YamlNode::Scalar);
        QVERIFY(setScalar(block->child(QStringLiteral("after")), QStringLiteral("changed"), false));
        QByteArray expected = odd;
        expected.replace("after: plain", "after: changed");
        QCOMPARE(document.render(), expected);
    }

    // The window: every file gets a tab, the search finds a room number,
    // and a line added on the form reaches the file through Save.
    void windowShowsEveryFileAndWritesEditsThrough() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeFile(data.filePath(QStringLiteral("spell-messages.yaml")), crlf(kSpells));
        writeFile(data.filePath(QStringLiteral("hunting-zones.yaml")), crlf(kZones));
        writeFile(data.filePath(QStringLiteral("command-messages.yaml")), crlf(kCommands));
        writeFile(data.filePath(QStringLiteral("zasele.yaml")),
                  "keep:\n  metal:\n    - agonite\n    - icesteel\nkeepers:\n  metal: Brachius\n");
        writeFile(data.filePath(QStringLiteral("crafting-tools.yaml")),
                  "disciplines:\n  tailoring: [scissors, yardstick]\n");

        EditorWindow window(data.path(), data.filePath(QStringLiteral("backups")));
        window.setQuiet(true);
        window.show();
        QCOMPARE(window.pageCount(), 5);
        for (int i = 0; i < window.pageCount(); ++i)
            QVERIFY2(window.document(i)->loadError.isEmpty(),
                     qPrintable(window.document(i)->loadError));
        QTabWidget* tabs = window.findChild<QTabWidget*>(QStringLiteral("dataTabs"));
        QVERIFY(tabs);
        QCOMPARE(tabs->tabText(0), QStringLiteral("Spells"));

        EntryPage* spells = window.page(0);
        QCOMPARE(spells->listedEntries(), QStringList()
                 << QStringLiteral("Cheetah Swiftness") << QStringLiteral("Senses of the Tiger"));
        spells->setFilter(QStringLiteral("feral power"));
        QCOMPARE(spells->listedEntries(), QStringList() << QStringLiteral("Senses of the Tiger"));
        QVERIFY(spells->selectEntry(QStringLiteral("Cheetah Swiftness")));
        QCOMPARE(spells->currentEntry(), QStringLiteral("Cheetah Swiftness"));
        LinesEditor* success = spells->findChild<LinesEditor*>(QStringLiteral("field.success"));
        QVERIFY(success);
        QCOMPARE(success->values(), QStringList() << QStringLiteral("You feel lighter on your feet."));
        success->addText(QStringLiteral("The spirit  of the cheetah surges through your veins!\n\n"));
        QVERIFY(window.anyModified());
        QCOMPARE(tabs->tabText(0), QStringLiteral("Spells *"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("Hunting zones"));

        EntryPage* zones = window.page(1);
        zones->setFilter(QStringLiteral("4217113"));
        QCOMPARE(zones->listedEntries(), QStringList() << QStringLiteral("frost_trolls"));
        LinesEditor* rooms = zones->findChild<LinesEditor*>(QStringLiteral("entryItems"));
        QVERIFY(rooms);
        rooms->addText(QStringLiteral("4217120, 4217121\n4217122"));
        QCOMPARE(tabs->tabText(1), QStringLiteral("Hunting zones *"));

        QVERIFY2(window.saveAll(), qPrintable(window.lastMessages().join(QStringLiteral(" | "))));
        QVERIFY(!window.anyModified());
        QCOMPARE(tabs->tabText(0), QStringLiteral("Spells"));
        const QByteArray savedSpells = readFile(data.filePath(QStringLiteral("spell-messages.yaml")));
        QVERIFY(savedSpells.contains(
            "      - \"You feel lighter on your feet.\"   # first cast\r\n"
            "      - \"The spirit of the cheetah surges through your veins!\"\r\n"));
        QVERIFY(savedSpells.contains(": changed Cheetah Swiftness\r\n"));
        QVERIFY(readFile(data.filePath(QStringLiteral("hunting-zones.yaml"))).contains(
            "frost_trolls: 4217112, 4217113, 4217111, 4217120, 4217121, 4217122\r\n"));
        // The page was rebuilt on the saved file and kept its place.
        QCOMPARE(spells->currentEntry(), QStringLiteral("Cheetah Swiftness"));
        success = spells->findChild<LinesEditor*>(QStringLiteral("field.success"));
        QVERIFY(success);
        QCOMPARE(success->values().size(), 2);

        // The Save button is always there and says when something waits.
        QPushButton* save = window.findChild<QPushButton*>(QStringLiteral("saveButton"));
        QVERIFY(save && save->isVisible());
        QVERIFY(!save->isEnabled());
        QCOMPARE(save->text(), QStringLiteral("Save (nothing changed)"));

        // Brachius 2026-10-05: "the scroll wheel can inadvertently change
        // settings". A wheel turn over a dropdown or a row list changes
        // nothing; it scrolls the page instead.
        window.resize(1000, 420);
        QCoreApplication::processEvents();
        QComboBox* skillBox = spells->findChild<QComboBox*>(QStringLiteral("field.skill"));
        QVERIFY(skillBox);
        QScrollArea* pageScroll = spells->findChild<QScrollArea*>();
        QVERIFY(pageScroll && pageScroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(pageScroll->verticalScrollBar()->value(), 0);
        const QString skillBefore = skillBox->currentText();
        skillBox->setFocus();
        success = spells->findChild<LinesEditor*>(QStringLiteral("field.success"));
        QVERIFY(success);
        QListWidget* successRows = success->findChild<QListWidget*>(QStringLiteral("rows"));
        QVERIFY(successRows);
        QVERIFY(tabs->tabBar());
        QList<QWidget*> targets;
        targets << skillBox << successRows->viewport() << tabs->tabBar();
        for (QWidget* target : targets) {
            QWheelEvent wheel(QPointF(5, 5), target->mapToGlobal(QPoint(5, 5)), QPoint(),
                              QPoint(0, -120), -120, Qt::Vertical, Qt::NoButton,
                              Qt::NoModifier);
            QApplication::sendEvent(target, &wheel);
        }
        QCOMPARE(skillBox->currentText(), skillBefore);
        QCOMPARE(tabs->currentIndex(), 0);
        QVERIFY(!window.anyModified());
        QVERIFY(pageScroll->verticalScrollBar()->value() > 0);
        // The list of names on the left still scrolls itself.
        QListWidget* names = spells->findChild<QListWidget*>(QStringLiteral("entryList"));
        QVERIFY(names);
        const int pageAt = pageScroll->verticalScrollBar()->value();
        QWheelEvent overNames(QPointF(5, 5), names->viewport()->mapToGlobal(QPoint(5, 5)),
                              QPoint(), QPoint(0, -120), -120, Qt::Vertical, Qt::NoButton,
                              Qt::NoModifier);
        QApplication::sendEvent(names->viewport(), &overNames);
        QCOMPARE(pageScroll->verticalScrollBar()->value(), pageAt);

        // A change that would break the scripts is not saved.
        QComboBox* guildBox = spells->findChild<QComboBox*>(QStringLiteral("field.guild"));
        QVERIFY(guildBox);
        guildBox->setCurrentText(QString());
        QVERIFY(window.anyModified());
        QVERIFY(save->isEnabled());
        QCOMPARE(save->text(), QStringLiteral("SAVE CHANGES"));
        QVERIFY(!window.saveAll());
        QVERIFY(window.lastMessages().join(QLatin1Char(' ')).contains(QStringLiteral("needs a guild")));
        QCOMPARE(readFile(data.filePath(QStringLiteral("spell-messages.yaml"))), savedSpells);
    }

    // ---- The Map page (Brachius 2026-10-10): fix map issues without GrayDR.

    void mapWordsAreGameWords() {
        QJsonObject direction;
        direction.insert(QStringLiteral("direction"), QStringLiteral("north"));
        QCOMPARE(commandWords(QStringLiteral("direction"), direction), QStringLiteral("north"));
        QJsonObject go;
        go.insert(QStringLiteral("text"), QStringLiteral("gate"));
        QCOMPARE(commandWords(QStringLiteral("go"), go), QStringLiteral("go gate"));
        QJsonObject climb;
        climb.insert(QStringLiteral("text"), QStringLiteral("climb"));
        QCOMPARE(commandWords(QStringLiteral("climb"), climb), QStringLiteral("climb"));
        climb.insert(QStringLiteral("text"), QStringLiteral("wall"));
        QCOMPARE(commandWords(QStringLiteral("climb"), climb), QStringLiteral("climb wall"));
        QCOMPARE(plainTitle(QStringLiteral("[[Mistwood Forest]]")), QStringLiteral("Mistwood Forest"));
        QCOMPARE(plainTitle(QStringLiteral("[Shard, Gate]")), QStringLiteral("Shard, Gate"));
        QJsonObject compound;
        QJsonArray steps;
        QJsonObject search;
        search.insert(QStringLiteral("kind"), QStringLiteral("interact"));
        search.insert(QStringLiteral("text"), QStringLiteral("search"));
        QJsonObject entrance;
        entrance.insert(QStringLiteral("kind"), QStringLiteral("go"));
        entrance.insert(QStringLiteral("text"), QStringLiteral("hidden entrance"));
        steps << search << entrance;
        compound.insert(QStringLiteral("steps"), steps);
        QCOMPARE(commandWords(QStringLiteral("compound"), compound),
                 QStringLiteral("search; go hidden entrance"));
        QJsonObject procedure;
        procedure.insert(QStringLiteral("text"), QStringLiteral("shard-gate"));
        QCOMPARE(commandWords(QStringLiteral("procedure"), procedure),
                 QStringLiteral("crossing: shard-gate"));

        QCOMPARE(reverseCommand(QStringLiteral("north")), QStringLiteral("south"));
        QCOMPARE(reverseCommand(QStringLiteral("Southwest ")), QStringLiteral("northeast"));
        QCOMPARE(reverseCommand(QStringLiteral("go gate")), QString());

        LinkRequirement requirement;
        QVERIFY(parseRequirementWords(QStringLiteral("Athletics at least 150"), &requirement));
        QCOMPARE(requirement.kind, QStringLiteral("at_least"));
        QCOMPARE(requirement.key, QStringLiteral("athletics"));
        QCOMPARE(requirement.value, QStringLiteral("150"));
        QVERIFY(parseRequirementWords(QStringLiteral("guild is Thief"), &requirement));
        QCOMPARE(requirement.kind, QStringLiteral("equals"));
        QCOMPARE(requirement.value, QStringLiteral("Thief"));
        QVERIFY(!parseRequirementWords(QStringLiteral("needs a light"), &requirement));
        QCOMPARE(requirementToWords(requirement), QStringLiteral("guild is Thief"));
        QCOMPARE(requirementsToJson(QList<LinkRequirement>() << requirement).first()
                     .toObject().value(QStringLiteral("key")).toString(),
                 QStringLiteral("guild"));

        QVERIFY(reasonWords(6, QStringLiteral("I could not find what you were referring to."))
                    .contains(QStringLiteral("the map's command is wrong")));
        QVERIFY(reasonWords(7, QString()).contains(QStringLiteral("15 seconds")));
        QVERIFY(reasonWords(8, QString()).contains(QStringLiteral("different room")));
    }

    void mapProblemsAddUpAndHideDecidedOnes() {
        QTemporaryDir temp;
        const QString issues = temp.filePath(QStringLiteral("map-issues.jsonl"));
        writeFile(issues,
            "{\"command\":\"go path\",\"diagnostic\":\"hard_failure\",\"from\":2031132,"
            "\"matched_text\":\"I could not find what you were referring to.\","
            "\"observed_room\":2031132,\"reason\":6,\"to\":2031131,\"ts\":\"2026-10-09T10:00:00\"}\n"
            "{\"command\":\"go path\",\"diagnostic\":\"hard_failure\",\"from\":2031132,"
            "\"matched_text\":\"I could not find what you were referring to.\","
            "\"observed_room\":2031132,\"reason\":6,\"to\":2031131,\"ts\":\"2026-10-10T12:00:00\"}\n"
            "{\"command\":\"climb wall\",\"diagnostic\":\"step 3 exceeded its 15000 ms budget\","
            "\"from\":1400020,\"matched_text\":\"\",\"observed_room\":1400020,\"reason\":7,"
            "\"to\":1400021,\"ts\":\"2026-10-10T11:00:00\"}\n"
            "not json at all\n");
        QString why;
        QList<MapProblem> problems = readProblems(issues, QJsonArray(), &why);
        QCOMPARE(problems.size(), 2);
        QCOMPARE(problems.first().count, 2);
        QCOMPARE(problems.first().from, qint64(2031132));
        QCOMPARE(problems.first().command, QStringLiteral("go path"));
        QCOMPARE(problems.first().firstSeen, QStringLiteral("2026-10-09T10:00:00"));
        QCOMPARE(problems.first().lastSeen, QStringLiteral("2026-10-10T12:00:00"));
        QCOMPARE(problems.at(1).reason, 7);

        // A decision at 11:00 hides the 10:00 failure, not the noon one.
        QJsonObject decision;
        decision.insert(QStringLiteral("from"), 2031132);
        decision.insert(QStringLiteral("to"), 2031131);
        decision.insert(QStringLiteral("kind"), QStringLiteral("fix"));
        decision.insert(QStringLiteral("at"), QStringLiteral("2026-10-10T11:00:00"));
        problems = readProblems(issues, QJsonArray() << decision, &why);
        QCOMPARE(problems.size(), 2);
        int remaining = 0;
        for (const MapProblem& problem : problems)
            if (problem.from == 2031132) remaining = problem.count;
        QCOMPARE(remaining, 1);

        problems = readProblems(temp.filePath(QStringLiteral("missing.jsonl")), QJsonArray(), &why);
        QVERIFY(problems.isEmpty());
        QVERIFY(why.contains(QStringLiteral("not found")));
    }

    void walksComeFromTheAutomapFile() {
        QTemporaryDir temp;
        const QString path = temp.filePath(QStringLiteral("map-automap.jsonl"));
        writeFile(path,
            "{\"kind\":\"start\",\"room\":1,\"ts\":\"2026-10-10T20:00:00\",\"character\":\"Tirax\"}\n"
            "{\"kind\":\"move\",\"from\":1,\"to\":2,\"commands\":[\"north\"],\"dark_steps\":0,"
            "\"title\":\"[Forest]\",\"exits\":[\"south\",\"east\"],\"ts\":\"2026-10-10T20:00:05\",\"character\":\"Tirax\"}\n"
            "{\"kind\":\"move\",\"from\":2,\"to\":3,\"commands\":[\"search\",\"go hidden entrance\"],"
            "\"dark_steps\":0,\"title\":\"[Cave]\",\"exits\":[\"out\"],\"ts\":\"2026-10-10T20:00:20\",\"character\":\"Tirax\"}\n"
            "{\"kind\":\"move\",\"from\":3,\"to\":4,\"commands\":[\"east\",\"light my lantern\"],"
            "\"dark_steps\":1,\"title\":\"[Dark Cave]\",\"exits\":[\"west\"],\"ts\":\"2026-10-10T20:00:40\",\"character\":\"Tirax\"}\n"
            "{\"kind\":\"move\",\"from\":4,\"to\":5,\"commands\":[\"north\",\"north\"],"
            "\"dark_steps\":1,\"title\":\"[Lit Field]\",\"exits\":[\"south\"],\"ts\":\"2026-10-10T20:01:00\",\"character\":\"Tirax\"}\n"
            "{\"kind\":\"stop\",\"moves\":4,\"dark_rooms\":2,\"ts\":\"2026-10-10T20:01:10\"}\n");
        QString why;
        QList<WalkRow> walks = readWalks(path, QJsonArray(), &why);
        QCOMPARE(walks.size(), 4);
        QCOMPARE(walks.at(1).commands, QStringList() << QStringLiteral("search") << QStringLiteral("go hidden entrance"));
        QCOMPARE(walkCommand(walks.at(1)), QStringLiteral("search; go hidden entrance"));
        QCOMPARE(walkCommand(walks.at(0)), QStringLiteral("north"));
        QVERIFY(!walkLooksLikeDarkRoom(walks.at(0)));
        QVERIFY(walkLooksLikeDarkRoom(walks.at(2)));    // lantern lit after stepping in
        QVERIFY(!walkLooksLikeDarkRoom(walks.at(3)));   // walked on through the dark
        QCOMPARE(walks.at(2).exits, QStringList() << QStringLiteral("west"));
        // The way in alone: a way-opener stays, the light going on after
        // arriving is dropped, and a plain move is itself.
        QCOMPARE(walkMoveCommand(walks.at(1)), QStringLiteral("search; go hidden entrance"));
        QCOMPARE(walkMoveCommand(walks.at(2)), QStringLiteral("east"));
        QCOMPARE(walkLightWord(walks.at(2)), QStringLiteral("lantern"));
        QCOMPARE(walkMoveCommand(walks.at(3), &walks.at(2)), QStringLiteral("north; north"));
        // A handled walk (by id) is hidden.
        QJsonObject done;
        done.insert(QStringLiteral("kind"), QStringLiteral("added"));
        done.insert(QStringLiteral("walk"), walks.at(0).id);
        walks = readWalks(path, QJsonArray() << done, &why);
        QCOMPARE(walks.size(), 3);
        QCOMPARE(walks.first().to, qint64(3));
        QVERIFY(readWalks(temp.filePath(QStringLiteral("none.jsonl")), QJsonArray(), &why).isEmpty());
        QVERIFY(why.contains(QStringLiteral("automap")));
    }

    // Brachius's dark-room procedure (2026-10-10): walk in dark, light up by
    // whatever means, "l", light off, next exit. The editor keeps only
    // the way in and knows the light going off by the word it was lit with.
    void walkMoveCommandKeepsOnlyTheWayIn() {
        const auto row = [](qint64 from, qint64 to, const QStringList& commands, int dark) {
            WalkRow walk;
            walk.from = from;
            walk.to = to;
            walk.commands = commands;
            walk.darkSteps = dark;
            return walk;
        };
        const WalkRow intoDark = row(1, 2, {QStringLiteral("north"), QStringLiteral("rub my orb"),
                                            QStringLiteral("l")}, 1);
        QVERIFY(walkLooksLikeDarkRoom(intoDark));
        QCOMPARE(walkLightWord(intoDark), QStringLiteral("orb"));
        QCOMPARE(walkMoveCommand(intoDark), QStringLiteral("north"));

        const WalkRow outOfDark = row(2, 3, {QStringLiteral("rub my orb"), QStringLiteral("east")}, 0);
        QCOMPARE(walkMoveCommand(outOfDark, &intoDark), QStringLiteral("east"));
        // Without the dark room before it, "rub my orb" is not understood:
        // the row needs a look.
        QCOMPARE(walkMoveCommand(outOfDark), QString());

        const WalkRow lantern = row(3, 4, {QStringLiteral("go hole"), QStringLiteral("light my lantern"),
                                           QStringLiteral("look")}, 1);
        QCOMPARE(walkLightWord(lantern), QStringLiteral("lantern"));
        QCOMPARE(walkMoveCommand(lantern), QStringLiteral("go hole"));
        const WalkRow snuffed = row(4, 5, {QStringLiteral("snuff my lantern"), QStringLiteral("climb ladder")}, 0);
        QCOMPARE(walkMoveCommand(snuffed, &lantern), QStringLiteral("climb ladder"));

        // A way-opener stays part of the way in; a stray script command does not.
        QCOMPARE(walkMoveCommand(row(5, 6, {QStringLiteral("search"), QStringLiteral("go hidden entrance")}, 0)),
                 QStringLiteral("search; go hidden entrance"));
        QCOMPARE(walkMoveCommand(row(6, 7, {QStringLiteral("prep cs"), QStringLiteral("cast"),
                                            QStringLiteral("west")}, 0)), QString());
        QCOMPARE(walkMoveCommand(row(7, 8, {QStringLiteral("look")}, 0)), QString());
        // Short direction words count as moves too.
        QCOMPARE(walkMoveCommand(row(8, 9, {QStringLiteral("sw"), QStringLiteral("rub my orb"),
                                            QStringLiteral("l")}, 1)), QStringLiteral("sw"));
    }

    void crossingTemplatesWriteTheLoaderShapes() {
        CrossingDraft ferry;
        ferry.templateName = QStringLiteral("ferry");
        ferry.name = crossingNameFromWords(QStringLiteral("Shard ferry north"));
        QCOMPARE(ferry.name, QStringLiteral("shard-ferry-north"));
        ferry.from = 241002;
        ferry.to = 241003;
        QVERIFY(crossingDraftProblem(ferry).contains(QStringLiteral("Board command")));
        ferry.values.insert(QStringLiteral("board"), QStringLiteral("go ferry"));
        ferry.values.insert(QStringLiteral("boarded"), QStringLiteral("The Captain gives you a little nod\nYou hand him"));
        ferry.values.insert(QStringLiteral("missed"), QStringLiteral("ferry has just pulled away"));
        ferry.values.insert(QStringLiteral("coming"), QStringLiteral("pulls into the dock"));
        ferry.values.insert(QStringLiteral("docked"), QStringLiteral("crew ties the ferry off"));
        ferry.values.insert(QStringLiteral("exit"), QStringLiteral("go dock"));
        ferry.values.insert(QStringLiteral("auto"), QStringLiteral("no"));
        ferry.values.insert(QStringLiteral("wait"), QStringLiteral("5"));
        QVERIFY(crossingDraftProblem(ferry).isEmpty());
        const QString block = renderCrossing(ferry, QStringLiteral("2026-10-10"));
        QCOMPARE(block,
            QStringLiteral(
                "  # Made in the Data Editor 2026-10-10: room 241002 -> 241003 (Ferry or barge (board, wait for the ride, get off)).\n"
                "  - name: shard-ferry-north\n"
                "    maximum_restarts: 5\n"
                "    steps:\n"
                "      - send: \"go ferry\"\n"
                "      - expect:\n"
                "          - { kind: fragment, text: \"The Captain gives you a little nod\", outcome: branch, branch: ride }\n"
                "          - { kind: fragment, text: \"You hand him\", outcome: branch, branch: ride }\n"
                "          - { kind: fragment, text: \"ferry has just pulled away\", outcome: branch, branch: await }\n"
                "    branches:\n"
                "      await:\n"
                "        steps:\n"
                "          - wait_for:\n"
                "              any:\n"
                "                - { kind: fragment, text: \"pulls into the dock\" }\n"
                "              timeout_ms: 300000\n"
                "          - restart: true\n"
                "      ride:\n"
                "        steps:\n"
                "          - wait_for:\n"
                "              any:\n"
                "                - { kind: fragment, text: \"crew ties the ferry off\" }\n"
                "              timeout_ms: 300000\n"
                "          - arrive: { timeout_ms: 15000, fresh: true, auto_disembark: false, manual_exit: \"go dock\" }\n"));

        CrossingDraft search;
        search.templateName = QStringLiteral("search");
        search.name = QStringLiteral("hidden-cave");
        search.from = 10;
        search.to = 11;
        search.values.insert(QStringLiteral("first"), QStringLiteral("search"));
        search.values.insert(QStringLiteral("go"), QStringLiteral("go hidden entrance"));
        const QString searchBlock = renderCrossing(search, QStringLiteral("2026-10-10"));
        QVERIFY(searchBlock.contains(QStringLiteral("      - send: \"search\"\n      - send: \"go hidden entrance\"\n      - arrive: { timeout_ms: 30000 }\n")));

        CrossingDraft gate;
        gate.templateName = QStringLiteral("gate");
        gate.name = QStringLiteral("east-gate");
        gate.from = 1;
        gate.to = 2;
        gate.values.insert(QStringLiteral("command"), QStringLiteral("go gate"));
        gate.values.insert(QStringLiteral("pass"), QStringLiteral("You pass"));
        gate.values.insert(QStringLiteral("refused"), QStringLiteral("not a citizen"));
        gate.values.insert(QStringLiteral("reason"), QStringLiteral("citizenship"));
        gate.values.insert(QStringLiteral("second"), QStringLiteral("knock gate"));
        gate.values.insert(QStringLiteral("second_when"), QStringLiteral("KNOCK"));
        const QString gateBlock = renderCrossing(gate, QStringLiteral("2026-10-10"));
        QVERIFY(gateBlock.contains(QStringLiteral("outcome: unavailable, reason: citizenship }")));
        QVERIFY(gateBlock.contains(QStringLiteral("outcome: branch, branch: second }")));
        QVERIFY(gateBlock.contains(QStringLiteral("            on_room_change: proceed\n")));

        // The file: appended after the last procedure, CRLF kept, name unique,
        // and the link points at it.
        QTemporaryDir temp;
        QDir data(temp.path());
        QVERIFY(data.mkdir(QStringLiteral("data")));
        QVERIFY(data.mkdir(QStringLiteral("backups")));
        const QString dataDir = temp.filePath(QStringLiteral("data"));
        writeFile(QDir(dataDir).filePath(QStringLiteral("travel-crossings.yaml")),
                  crlf("# crossings\nschema_version: 1\nprocedures:\n  - name: shard-gate\n    steps:\n      - send: \"go gate\"\n      - arrive: {}\n"));
        MapEdits edits;
        QString why;
        QVERIFY2(edits.load(dataDir, &why), qPrintable(why));
        QCOMPARE(edits.crossingNames(), QStringList() << QStringLiteral("shard-gate"));
        CrossingDraft dup = gate;
        dup.name = QStringLiteral("shard-gate");
        QVERIFY(!edits.addCrossing(dup, QStringLiteral("2026-10-10"), true, &why));
        QVERIFY(why.contains(QStringLiteral("already exists")));
        QVERIFY2(edits.addCrossing(ferry, QStringLiteral("2026-10-10"), false, &why), qPrintable(why));
        QVERIFY(edits.crossingExists(QStringLiteral("shard-ferry-north")));
        QVERIFY(edits.modified());
        const QJsonObject link = edits.entryFor(241002, 241003);
        QCOMPARE(link.value(QStringLiteral("procedure")).toString(), QStringLiteral("shard-ferry-north"));
        QVERIFY(link.value(QStringLiteral("add")).toBool());
        SaveOptions options;
        options.backupDirectory = temp.filePath(QStringLiteral("backups"));
        options.now = QDateTime(QDate(2026, 10, 10), QTime(21, 0));
        const SaveOutcome outcome = edits.save(options);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        const QByteArray saved = readFile(QDir(dataDir).filePath(QStringLiteral("travel-crossings.yaml")));
        QVERIFY(saved.startsWith(crlf("# crossings\nschema_version: 1\nprocedures:\n  - name: shard-gate\n")));
        QVERIFY(saved.contains("\r\n  - name: shard-ferry-north\r\n"));
        QVERIFY(!saved.contains("\n\n\n"));
        QVERIFY(QFile::exists(temp.filePath(QStringLiteral("backups/travel-crossings-20261010-210000.yaml"))));
    }

    void mapEditsWriteTheHandFiles() {
        QTemporaryDir temp;
        QDir data(temp.path());
        QVERIFY(data.mkdir(QStringLiteral("data")));
        QVERIFY(data.mkdir(QStringLiteral("backups")));
        const QString dataDir = temp.filePath(QStringLiteral("data"));
        writeFile(QDir(dataDir).filePath(QStringLiteral("travel-edge-overrides.json")),
            "{\n  \"_readme\": [\"hand fixes\"],\n  \"edges\": [\n"
            "    { \"from\": 1265100, \"to\": 1265048, \"action\": \"jump swamp\", \"cost_ms\": 3000 }\n"
            "  ]\n}\n");
        writeFile(QDir(dataDir).filePath(QStringLiteral("travel-edge-overrides-issues.json")),
            "{\n  \"edges\": [ { \"from\": 19918, \"to\": 521201, \"benched\": true, \"optional\": true } ]\n}\n");

        MapEdits edits;
        QString why;
        QVERIFY2(edits.load(dataDir, &why), qPrintable(why));
        QVERIFY(!edits.modified());
        QVERIFY(edits.isBenchedByMachine(19918, 521201));
        QCOMPARE(edits.entryFor(1265100, 1265048).value(QStringLiteral("action")).toString(),
                 QStringLiteral("jump swamp"));

        // Fix: replaces the hand entry for the same link.
        LinkRequirement athletics;
        athletics.kind = QStringLiteral("at_least");
        athletics.key = QStringLiteral("athletics");
        athletics.value = QStringLiteral("150");
        edits.fixLink(1265100, 1265048, QStringLiteral("climb bank"),
                      QList<LinkRequirement>() << athletics, QStringLiteral("test"));
        QJsonObject fixed = edits.entryFor(1265100, 1265048);
        QCOMPARE(fixed.value(QStringLiteral("action")).toString(), QStringLiteral("climb bank"));
        QCOMPARE(fixed.value(QStringLiteral("conditions")).toArray().size(), 1);
        QCOMPARE(fixed.value(QStringLiteral("source")).toString(), QStringLiteral("hand"));
        // Add between two known rooms: a hand "add" entry.
        edits.addLink(2031132, 2031131, QStringLiteral("go trail"), {}, true, true,
                      QStringLiteral("[A]"), QStringLiteral("[B]"));
        QVERIFY(edits.entryFor(2031132, 2031131).value(QStringLiteral("add")).toBool());
        // Add to a room the map lacks: supplement room + link.
        edits.addLink(2031131, 9990001, QStringLiteral("go cave"), {}, true, false,
                      QStringLiteral("[B]"), QStringLiteral("[New Cave]"));
        QCOMPARE(edits.entryFor(2031131, 9990001).value(QStringLiteral("source")).toString(),
                 QStringLiteral("supplement"));
        edits.benchLink(19918, 521201, QStringLiteral("test bench"));
        edits.decide(2031132, 2031131, QStringLiteral("fix"), QStringLiteral("go trail"),
                     QStringLiteral("2026-10-10T12:00:00"));
        QCOMPARE(edits.decisionFor(2031132, 2031131), QStringLiteral("fix"));
        // Dark marks: a known room gets a hand "rooms" entry, a supplement
        // room carries the tag itself.
        QCOMPARE(edits.roomDarkOverride(2031132), -1);
        edits.setRoomDark(2031132, true);
        QCOMPARE(edits.roomDarkOverride(2031132), 1);
        edits.setRoomDark(2031132, false);
        QCOMPARE(edits.roomDarkOverride(2031132), 0);
        edits.setRoomDark(2031132, true);
        edits.setRoomDark(9990001, true);
        QCOMPARE(edits.roomDarkOverride(9990001), 1);
        // A fix on a link the map lacks is written as an "add" and takes
        // the supplement row's place; a bench on such a link drops it.
        edits.fixLink(2031131, 9990001, QStringLiteral("go cavern"), {}, QStringLiteral("t"), false);
        QJsonObject added = edits.entryFor(2031131, 9990001);
        QCOMPARE(added.value(QStringLiteral("source")).toString(), QStringLiteral("hand"));
        QVERIFY(added.value(QStringLiteral("add")).toBool());
        QCOMPARE(added.value(QStringLiteral("action")).toString(), QStringLiteral("go cavern"));
        edits.benchLink(2031131, 9990001, QStringLiteral("t"), false);
        QVERIFY(edits.entryFor(2031131, 9990001).isEmpty());
        edits.addLink(2031131, 9990001, QStringLiteral("go cave"), {}, true, false,
                      QStringLiteral("[B]"), QStringLiteral("[New Cave]"));
        edits.markWalk(QStringLiteral("2026-10-10T20:00:05|1|2"), QStringLiteral("added"));
        QCOMPARE(edits.walksDone().size(), 1);
        QVERIFY(edits.modified());
        QCOMPARE(edits.changes().size(), 13);

        SaveOptions options;
        options.backupDirectory = temp.filePath(QStringLiteral("backups"));
        options.now = QDateTime(QDate(2026, 10, 10), QTime(12, 30));
        const SaveOutcome outcome = edits.save(options);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        QVERIFY(!edits.modified());
        QVERIFY(QFile::exists(temp.filePath(
            QStringLiteral("backups/travel-edge-overrides-20261010-123000.json"))));

        const QJsonObject hand = QJsonDocument::fromJson(readFile(
            QDir(dataDir).filePath(QStringLiteral("travel-edge-overrides.json")))).object();
        QCOMPARE(hand.value(QStringLiteral("_readme")).toArray().size(), 1);
        const QJsonArray edges = hand.value(QStringLiteral("edges")).toArray();
        QCOMPARE(edges.size(), 3);
        QCOMPARE(edges.first().toObject().value(QStringLiteral("action")).toString(),
                 QStringLiteral("climb bank"));
        const QJsonArray taggedRooms = hand.value(QStringLiteral("rooms")).toArray();
        QCOMPARE(taggedRooms.size(), 1);
        QCOMPARE(taggedRooms.first().toObject().value(QStringLiteral("tags")).toArray().first()
                     .toString(), QStringLiteral("dark"));
        const QJsonObject supplement = QJsonDocument::fromJson(readFile(
            QDir(dataDir).filePath(QStringLiteral("travel-map-supplement.json")))).object();
        QCOMPARE(supplement.value(QStringLiteral("rooms")).toArray().size(), 1);
        QCOMPARE(supplement.value(QStringLiteral("rooms")).toArray().first().toObject()
                     .value(QStringLiteral("title")).toString(), QStringLiteral("[New Cave]"));
        QCOMPARE(supplement.value(QStringLiteral("rooms")).toArray().first().toObject()
                     .value(QStringLiteral("tags")).toArray().first().toString(),
                 QStringLiteral("dark"));
        QCOMPARE(supplement.value(QStringLiteral("edges")).toArray().size(), 1);
        const QJsonObject decisions = QJsonDocument::fromJson(readFile(
            QDir(dataDir).filePath(QStringLiteral("travel-map-decisions.json")))).object();
        QCOMPARE(decisions.value(QStringLiteral("decisions")).toArray().size(), 1);
        QCOMPARE(decisions.value(QStringLiteral("walks")).toArray().size(), 1);

        // Another chance: the hand bench and the machine bench both go.
        MapEdits again;
        QVERIFY(again.load(dataDir, &why));
        again.giveAnotherChance(19918, 521201);
        QVERIFY(again.entryFor(19918, 521201).isEmpty());
        QVERIFY(again.modified());
        QVERIFY(again.save(options).ok);
        QVERIFY(!QJsonDocument::fromJson(readFile(QDir(dataDir).filePath(
            QStringLiteral("travel-edge-overrides-issues.json")))).object()
                .value(QStringLiteral("edges")).toArray().size());
    }

    void roomBookReadsTheTravelMap() {
        QTemporaryDir temp;
        const QString pack = temp.filePath(QStringLiteral("travel-map.sqlite3"));
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                              QStringLiteral("make-pack"));
            database.setDatabaseName(pack);
            QVERIFY(database.open());
            QSqlQuery query(database);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE rooms(room_key INTEGER PRIMARY KEY NOT NULL,legacy_id INTEGER NOT NULL,"
                "title TEXT,is_synthetic_key INTEGER NOT NULL)")));
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE room_tags(room_key INTEGER NOT NULL,ordinal INTEGER NOT NULL,tag TEXT NOT NULL)")));
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE edges(from_key INTEGER NOT NULL,to_key INTEGER NOT NULL,"
                "action_kind TEXT NOT NULL,action_payload TEXT NOT NULL,cost_ms INTEGER NOT NULL,"
                "cost_provenance TEXT NOT NULL,conditions TEXT NOT NULL DEFAULT '')")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO rooms VALUES(2026406,1,'[Tower of Enchantment, Society Master''s Office]',0)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO rooms VALUES(2026400,2,'[Tower of Enchantment, Atrium]',0)")));
            QVERIFY(query.exec(QStringLiteral("INSERT INTO room_tags VALUES(2026400,0,'dark')")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO edges VALUES(2026400,2026406,'go','{\"text\":\"crystalline archway\"}',"
                "400,'estimated','[{\"kind\":\"at_least\",\"key\":\"athletics\",\"value\":\"10\"}]')")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO edges VALUES(2026406,2026400,'unsupported','{\"text\":\"override-benched\"}',"
                "400,'estimated','')")));
            database.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("make-pack"));

        RoomBook book;
        QString why;
        QVERIFY2(book.open(pack, &why), qPrintable(why));
        QVERIFY(book.hasRoom(2026406));
        QVERIFY(!book.hasRoom(5));
        QCOMPARE(book.title(2026406), QStringLiteral("[Tower of Enchantment, Society Master's Office]"));
        QVERIFY(book.hasLink(2026400, 2026406));
        QVERIFY(!book.hasLink(2026406, 1));
        const RoomInfo atrium = book.room(2026400);
        QCOMPARE(atrium.tags, QStringList() << QStringLiteral("dark"));
        QCOMPARE(atrium.exits.size(), 1);
        QCOMPARE(atrium.exits.first().command, QStringLiteral("go crystalline archway"));
        QCOMPARE(atrium.exits.first().requires, QStringList() << QStringLiteral("athletics at least 10"));
        const RoomInfo office = book.room(2026406);
        QVERIFY(office.exits.first().benched);
        QCOMPARE(book.search(QStringLiteral("Atrium")).size(), 1);
        QCOMPARE(book.search(QStringLiteral("20264")).size(), 2);
        QVERIFY(book.search(QStringLiteral("nowhere")).isEmpty());
        book.close();
        QVERIFY(!book.isOpen());
        QVERIFY(book.search(QStringLiteral("Atrium")).isEmpty());
        QVERIFY(!RoomBook().hasRoom(1));
    }

    void mapTabLivesInTheWindow() {
        QTemporaryDir temp;
        QDir data(temp.path());
        writeFile(data.filePath(QStringLiteral("spell-messages.yaml")), crlf(kSpells));
        writeFile(data.filePath(QStringLiteral("hunting-zones.yaml")), crlf(kZones));
        writeFile(data.filePath(QStringLiteral("command-messages.yaml")), crlf(kCommands));
        writeFile(data.filePath(QStringLiteral("zasele.yaml")),
                  "keep:\n  metal:\n    - agonite\n    - icesteel\nkeepers:\n  metal: Brachius\n");
        writeFile(data.filePath(QStringLiteral("crafting-tools.yaml")),
                  "disciplines:\n  tailoring: [scissors, yardstick]\n");
        EditorWindow window(temp.path(), temp.filePath(QStringLiteral("backups")), nullptr,
                            temp.filePath(QStringLiteral("nowhere")));
        window.setQuiet(true);
        QTabWidget* tabs = window.findChild<QTabWidget*>(QStringLiteral("dataTabs"));
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), window.pageCount() + 1);
        QCOMPARE(tabs->tabText(window.pageCount()), QStringLiteral("Map"));
        MapPage* map = window.mapPage();
        QVERIFY(map);
        // No travel map and no capture here: the page says so and stays usable.
        QLabel* notice = map->findChild<QLabel*>(QStringLiteral("mapNotice"));
        QVERIFY(notice && notice->isVisibleTo(map));
        QVERIFY(notice->text().contains(QStringLiteral("travel map")));
        QVERIFY(map->listedProblems().isEmpty());
        QVERIFY(!window.anyModified());

        // A bench made on the page marks the tab and saves through the window.
        map->edits()->benchLink(1, 2, QStringLiteral("test"));
        emit map->changed();
        QVERIFY(window.anyModified());
        QCOMPARE(tabs->tabText(window.pageCount()), QStringLiteral("Map *"));
        QVERIFY2(window.saveAll(), qPrintable(window.lastMessages().join(QStringLiteral(" | "))));
        QVERIFY(!window.anyModified());
        QCOMPARE(tabs->tabText(window.pageCount()), QStringLiteral("Map"));
        const QJsonObject hand = QJsonDocument::fromJson(readFile(
            data.filePath(QStringLiteral("travel-edge-overrides.json")))).object();
        QCOMPARE(hand.value(QStringLiteral("edges")).toArray().size(), 1);
        QVERIFY(hand.value(QStringLiteral("edges")).toArray().first().toObject()
                    .value(QStringLiteral("benched")).toBool());
    }
};

QTEST_MAIN(EngineDataEditorTest)
#include "tst_engine_data_editor.moc"
