// The Map page's model (Brachius 2026-10-10: "something I can run myself to
// fix map issues"). No widgets here, so the tests drive it directly.
//
// Three things are read:
//   * the package's travel map (game-data/travel-map.sqlite3), read-only,
//     for room names and the links the walker knows;
//   * the engine's failure capture (logs/map-issues.jsonl): one line per
//     walk that hard-failed, grouped here into problems per link;
//   * the hand-edited map files under <project>/data.
// Three files are written, through the same backup rule as the yaml files:
//   * data/travel-edge-overrides.json   hand fixes and benches (win over all)
//   * data/travel-map-supplement.json   rooms and links the map never had
//   * data/travel-map-decisions.json    what was decided about each problem
// The pack builder (engine_lab_tool.rb map-rebuild) turns them into the
// travel map; the engine never reads these files.
#ifndef DATAEDITOR_MAPDATA_H
#define DATAEDITOR_MAPDATA_H

#include "datafiles.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace DataEditor {

struct MapPaths {
    QString dataDirectory;   // <project>/data
    QString packPath;        // game-data/travel-map.sqlite3
    QString issuesPath;      // logs/map-issues.jsonl
    QString automapPath;     // logs/map-automap.jsonl (".automap" walks)
    QString toolPath;        // engine_lab_tool.rb (for Apply)
};

// One move recorded by ".automap": the commands sent between two rooms.
struct WalkRow {
    QString id;              // ts|from|to, the key a decision remembers
    QString when;            // ISO stamp
    QString character;
    qint64 from = -1;
    qint64 to = -1;
    QString title;           // the room arrived in, as the game named it
    QStringList exits;
    QStringList commands;
    int darkSteps = 0;       // darkness answers on the way
};
// The recorded walks not yet applied or dropped (`walksDone` holds the
// rows already handled, by id). Newest walk last.
QList<WalkRow> readWalks(const QString& automapPath, const QJsonArray& walksDone,
                         QString* why);
// A row with darkness on the way and a last command that is not a move
// (a lantern lit after stepping in) is most likely the dark room itself.
bool walkLooksLikeDarkRoom(const WalkRow& row);
// Everything typed between the two rooms, joined with "; ".
QString walkCommand(const WalkRow& row);
// The way in alone (Brachius 2026-10-10: no hand trimming after a walk): the
// commands up to the last move, minus the light going off at the start
// when `previous` was a dark room. Empty when the row has no move or
// something other than a move or a way-opener (search, open...) is left:
// that row needs a look. The pack builder makes a compound link of
// several commands ("search; go hidden entrance").
QString walkMoveCommand(const WalkRow& row, const WalkRow* previous = nullptr);
// For a dark room: the word the light was lit with after stepping in
// ("rub my orb" -> "orb"), so the next row's light-off can be recognised.
QString walkLightWord(const WalkRow& row);
// Finds the files from where the editor runs (a package folder) and the
// data folder; any of them may come back empty when not found.
MapPaths locateMapPaths(const QString& applicationDirectory,
                        const QString& dataDirectory);

// One way out of a room as the travel map holds it.
struct RoomExit {
    qint64 to = -1;
    QString command;         // in game words; "" for a benched link
    QString kind;            // direction, go, climb, procedure, compound, ...
    bool benched = false;
    QStringList requires;    // "athletics at least 150", "guild is Thief"
};

struct RoomInfo {
    qint64 key = -1;
    QString title;
    QStringList tags;
    QList<RoomExit> exits;
};

// The travel map, opened read-only. Every call is safe when not open.
class RoomBook {
public:
    RoomBook();
    ~RoomBook();
    bool open(const QString& packPath, QString* why);
    void close();
    bool isOpen() const { return open_; }
    bool hasRoom(qint64 key) const;
    QString title(qint64 key) const;     // "" when unknown
    RoomInfo room(qint64 key) const;
    bool hasLink(qint64 from, qint64 to) const;
    // Rooms whose number starts with, or whose title contains, the text.
    QList<RoomInfo> search(const QString& text, int limit = 40) const;

private:
    QString connection_;
    bool open_ = false;
};

// The command a pack link runs, in game words.
QString commandWords(const QString& kind, const QJsonObject& payload);
// "[[Mistwood Forest]]" -> "Mistwood Forest" (the pack keeps the brackets).
QString plainTitle(const QString& title);
// A requirement in words: {kind:"at_least", key:"athletics", value:"150"}
// -> "athletics at least 150".
QString requirementWords(const QJsonObject& condition);
// The way back for a compass move ("north" -> "south"); "" when the
// command is not a plain direction.
QString reverseCommand(const QString& command);

// One link that failed in play, with every failure since the last
// decision about it added up.
struct MapProblem {
    qint64 from = -1;
    qint64 to = -1;
    QString command;         // what the walker sent
    int count = 0;
    QString firstSeen;       // ISO stamps
    QString lastSeen;
    int reason = 0;          // the engine's reason code of the last failure
    QString matchedText;     // the game's answer, when one was matched
    QString diagnostic;
    QStringList characters;  // who hit it (when the capture names them)
};
// What a reason code means for the map, in words.
QString reasonWords(int reason, const QString& matchedText);
// Reads the capture; failures at or before the pair's decision time are
// left out. *why says what went wrong when the file is unreadable.
QList<MapProblem> readProblems(const QString& issuesPath,
                               const QJsonArray& decisions, QString* why);

struct LinkRequirement {
    QString kind;            // "at_least" or "equals"
    QString key;             // "athletics", "guild", "citizenship"
    QString value;           // "150", "Thief", "Ilithi"
};
QJsonArray requirementsToJson(const QList<LinkRequirement>& requirements);
QList<LinkRequirement> requirementsFromJson(const QJsonArray& conditions);
// "athletics at least 150" / "guild is Thief" -> a requirement; false
// when the words are not one of those two shapes.
bool parseRequirementWords(const QString& text, LinkRequirement* requirement);
QString requirementToWords(const LinkRequirement& requirement);

// A crossing made from a template (ferry, searched entrance, gate, timed
// passage): the form's answers, rendered into a block for
// data/travel-crossings.yaml in the exact shape the engine's loader reads.
struct CrossingField {
    QString key;
    QString label;
    QString help;
    QString fallback;        // default value
    bool required = false;
};
struct CrossingDraft {
    QString templateName;    // "ferry", "search", "gate", "timed"
    QString name;            // the procedure name, e.g. "shard-ferry-north"
    qint64 from = -1;
    qint64 to = -1;
    QHash<QString, QString> values;   // by CrossingField::key
};
QStringList crossingTemplateNames();                    // in menu order
QString crossingTemplateLabel(const QString& templateName);
QList<CrossingField> crossingFields(const QString& templateName);
// Empty when the draft is complete; else what is missing, in words.
QString crossingDraftProblem(const CrossingDraft& draft);
// The YAML block (two-space list item under procedures:), LF line ends.
QString renderCrossing(const CrossingDraft& draft, const QString& when);
// "shard ferry north" -> "shard-ferry-north"; "" when nothing usable.
QString crossingNameFromWords(const QString& words);

// The three hand-edited map files in memory, plus the crossings file.
class MapEdits {
public:
    bool load(const QString& dataDirectory, QString* why);
    bool modified() const;
    QStringList changes() const;      // one line per pending change

    // ---- problems
    QJsonArray decisions() const { return decisions_; }
    // kind: "fix", "bench", "ignore" (or "retry": the pair gets another
    // chance, every bench on it is removed).
    void decide(qint64 from, qint64 to, const QString& kind,
                const QString& command, const QString& when = QString());
    QString decisionFor(qint64 from, qint64 to) const;  // "" when none
    // The whole list, after the caller amended an entry (a walk's id).
    void replaceDecisions(const QJsonArray& decisions);

    // ---- links (all write the hand overrides file unless noted)
    // Replace the command of a link. packHasLink false = the travel map
    // itself has no such link (it exists only in the hand files), so the
    // entry is written as an "add", which the builder accepts.
    void fixLink(qint64 from, qint64 to, const QString& command,
                 const QList<LinkRequirement>& requirements,
                 const QString& note = QString(), bool packHasLink = true);
    // A link that runs a crossing from data/travel-crossings.yaml.
    void fixLinkWithProcedure(qint64 from, qint64 to, const QString& procedure,
                              const QList<LinkRequirement>& requirements,
                              const QString& note = QString());
    // A link the map does not have. Both rooms known: a hand "add"
    // entry. A room the map lacks: the room and the link go to the
    // supplement (title may be empty).
    void addLink(qint64 from, qint64 to, const QString& command,
                 const QList<LinkRequirement>& requirements,
                 bool fromKnown, bool toKnown,
                 const QString& fromTitle, const QString& toTitle,
                 const QString& note = QString());
    // packHasLink false = the map has no such link: benching means
    // dropping the hand or supplement entry that would have added it.
    void benchLink(qint64 from, qint64 to, const QString& note,
                   bool packHasLink = true);
    // ---- walks: applied or dropped rows are remembered by id
    void markWalk(const QString& id, const QString& kind);
    QJsonArray walksDone() const;
    // Removes every hand entry and every machine bench for the pair.
    void giveAnotherChance(qint64 from, qint64 to);
    // Only the requirements change; the command stays what the map has.
    // False when the link has no hand entry and `currentCommand` is empty.
    bool setRequirements(qint64 from, qint64 to,
                         const QList<LinkRequirement>& requirements,
                         const QString& currentCommand);
    // A room's "dark" mark (needs a light). A room the map knows gets a
    // hand "rooms" entry (tags / remove_tags); a supplement room carries
    // the tag itself.
    void setRoomDark(qint64 key, bool dark);
    // What the hand files say: 1 dark, 0 lit by hand, -1 nothing said.
    int roomDarkOverride(qint64 key) const;

    // What the hand file and the supplement say about a pair; empty when
    // nothing. The object carries "source": "hand" | "supplement" | "bench".
    QJsonObject entryFor(qint64 from, qint64 to) const;
    QList<QJsonObject> entriesFrom(qint64 from) const;
    bool isBenchedByMachine(qint64 from, qint64 to) const;

    // ---- crossings (data/travel-crossings.yaml, appended as text)
    QStringList crossingNames() const;
    bool crossingExists(const QString& name) const;
    // Appends the block and points the link at it (a hand override with
    // the procedure; "add" when the map has no such link yet).
    bool addCrossing(const CrossingDraft& draft, const QString& when,
                     bool linkExists, QString* why);

    SaveOutcome save(const SaveOptions& options);

    QString handPath, supplementPath, decisionsPath, issuesBenchPath, crossingsPath;

private:
    struct JsonFile {
        QString path;
        QByteArray original;
        QJsonObject doc;
        bool changed = false;
    };
    bool loadFile(JsonFile* file, const QString& path, QString* why,
                  const QJsonObject& fresh);
    static SaveOutcome saveFile(JsonFile* file, const SaveOptions& options,
                                const QDateTime& now);
    void removeHandEntries(qint64 from, qint64 to);
    void putHandEntry(const QJsonObject& entry);

    JsonFile hand_, supplement_, decisionsFile_, issuesBench_;
    QJsonArray decisions_;
    QStringList changes_;
    // The crossings file is kept as text: only new blocks are appended.
    QByteArray crossingsOriginal_;
    QByteArray crossingsText_;
    bool crossingsChanged_ = false;
    SaveOutcome saveCrossings(const SaveOptions& options, const QDateTime& now);
};

} // namespace DataEditor

#endif // DATAEDITOR_MAPDATA_H
