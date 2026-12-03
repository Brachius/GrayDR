// What the Data Editor knows about each data file: its pages, the fields a
// script needs, the checks made before a save, and the save itself (backup,
// change stamp, self-check, atomic write). No widgets here, so the tests
// drive it directly.
#ifndef DATAEDITOR_DATAFILES_H
#define DATAEDITOR_DATAFILES_H

#include "yamldoc.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace DataEditor {

struct FieldSpec {
    enum Type {
        Text,    // one line of text
        Number,  // a whole number
        YesNo,   // not set / yes / no
        Choice,  // text with suggestions
        Lines,   // game lines, one per row (written "- \"line\"")
        Names    // a short list written [a, b, c]
    };
    QString key;
    QString label;
    QString help;
    Type type = Text;
    bool quote = false;      // Text: always written in double quotes
    QStringList choices;     // Choice: offered besides what the file holds
};

struct SectionSpec {
    enum EntryKind {
        Fields,        // each entry is a set of named fields
        CommaNumbers,  // name: 1, 2, 3          (hunting zones)
        BlockItems,    // name: + "- item" rows
        FlowItems,     // name: [a, b, c]
        PlainText,     // name: text
        WholeList      // the section itself is one list (khri)
    };
    enum Insert { Append, Alphabetical };

    QString topKey;          // empty = the entries are the top-level lines
    QString label;           // shown in the page's "Show" box
    QString noun;            // "spell", "zone", ...
    QString itemLabel;       // heading of a list entry's rows
    QString help;
    EntryKind entryKind = Fields;
    Insert insert = Append;
    bool lowerCaseNames = false;
    QList<FieldSpec> fields;
};

struct FileSpec {
    QString fileName;        // "spell-messages.yaml"
    QString title;           // tab title
    QString blurb;           // one plain sentence under the tab
    QList<SectionSpec> sections;
};

// The five files, in tab order.
QList<FileSpec> allFileSpecs();
// A page for a top-level block the spec does not name (added by hand later).
SectionSpec genericSection(const YamlNodePtr& topNode);

struct EntryChange {
    enum Kind { Added, Changed, Removed };
    Kind kind = Changed;
    QString section;         // top key, empty for top-level entries
    QString name;
};

struct Problem {
    bool blocking = true;    // false = a warning the user may accept
    QString text;
};

class EditorDocument {
public:
    bool load(const QString& filePath);
    bool modified() const;
    QList<EntryChange> changes() const;

    QString path;
    QByteArray original;     // the bytes read from disk
    YamlDocument pristine;   // parsed from `original`, never edited
    YamlDocument doc;        // the one the pages edit
    QString loadError;       // set when the file cannot be edited safely
};

// The entries of a section: the children of its top node, or the
// top-level nodes themselves when topKey is empty.
QList<YamlNodePtr>* sectionEntries(YamlDocument* doc, const SectionSpec& section);
YamlNodePtr findEntry(YamlDocument* doc, const SectionSpec& section,
                      const QString& name);
// Makes an empty entry of the section's kind and puts it where the file's
// order suggests. Null when the name is taken or not usable (*why says).
YamlNodePtr addEntry(YamlDocument* doc, const SectionSpec& section,
                     const QString& name, QString* why);
bool removeEntry(YamlDocument* doc, const SectionSpec& section,
                 const QString& name);

// Field access used by the forms and the tests. An empty value / list
// removes the field; setting creates it in the spec's field order.
bool setFieldText(const YamlNodePtr& entry, const SectionSpec& section,
                  const FieldSpec& field, const QString& value);
bool setFieldLines(const YamlNodePtr& entry, const SectionSpec& section,
                   const FieldSpec& field, const QStringList& values);
// An entry that is itself a list (a keep family, a craft, khri): game
// lines are tidied, short names trimmed, blanks and repeats dropped.
bool setEntryItems(const YamlNodePtr& entry, const QStringList& values);
QStringList commaNumbers(const YamlNodePtr& entry);
bool setCommaNumbers(const YamlNodePtr& entry, const QStringList& rooms);

// Checks on the entries that were added or changed; older entries the
// user did not touch are never held against a save.
QList<Problem> validate(const FileSpec& spec, const EditorDocument& document);

struct SaveOptions {
    QString backupDirectory = QStringLiteral("D:/LUABackup/data-files");
    bool allowWithoutBackup = false;
    QDateTime now;           // invalid = the current time
};

struct SaveOutcome {
    bool ok = false;
    bool backupFailed = false;   // retry with allowWithoutBackup to go on
    bool nothingToSave = false;
    QString error;
    QString backupPath;
    QString stamp;               // the comment line written into the file
};

// Writes the document back to its file and reloads it. Refuses when the
// file changed on disk since it was read.
SaveOutcome saveDocument(EditorDocument* document, const SaveOptions& options);

// "changed A, B; added C; removed D" (names capped, "and N more").
QString describeChanges(const QList<EntryChange>& changes);

// Finds <something>/data holding spell-messages.yaml, walking up from start.
QString findDataDirectory(const QString& start);

} // namespace DataEditor

#endif // DATAEDITOR_DATAFILES_H
