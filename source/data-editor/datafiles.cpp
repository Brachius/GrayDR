#include "datafiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace DataEditor {

namespace {

FieldSpec field(const QString& key, const QString& label, FieldSpec::Type type,
                const QString& help) {
    FieldSpec spec;
    spec.key = key;
    spec.label = label;
    spec.type = type;
    spec.help = help;
    return spec;
}

FieldSpec quotedText(const QString& key, const QString& label,
                     const QString& help) {
    FieldSpec spec = field(key, label, FieldSpec::Text, help);
    spec.quote = true;
    return spec;
}

FieldSpec choice(const QString& key, const QString& label,
                 const QStringList& choices, const QString& help) {
    FieldSpec spec = field(key, label, FieldSpec::Choice, help);
    spec.choices = choices;
    return spec;
}

FileSpec spellFile() {
    FileSpec file;
    file.fileName = QStringLiteral("spell-messages.yaml");
    file.title = QStringLiteral("Spells");
    file.blurb = QStringLiteral(
        "Every spell a script may cast, with the game lines that mean the "
        "cast worked. A spell that is not listed here stops the script.");

    SectionSpec spells;
    spells.topKey = QStringLiteral("spells");
    spells.label = QStringLiteral("Spells");
    spells.noun = QStringLiteral("spell");
    spells.help = QStringLiteral(
        "Guild, skill and abbreviation are needed for every spell. Without "
        "a \"cast worked\" line a script that casts the spell stops after "
        "the cast, because it has nothing to recognise.");
    spells.fields
        << choice(QStringLiteral("guild"), QStringLiteral("Guild"),
                  QStringList{QStringLiteral("Bard"), QStringLiteral("Cleric"),
                              QStringLiteral("Empath"), QStringLiteral("Moon Mage"),
                              QStringLiteral("Necromancer"), QStringLiteral("Paladin"),
                              QStringLiteral("Ranger"), QStringLiteral("Trader"),
                              QStringLiteral("Warrior Mage"),
                              QStringLiteral("Analogous Patterns")},
                  QStringLiteral("The guild whose spellbook holds the spell."))
        << choice(QStringLiteral("skill"), QStringLiteral("Skill it trains"),
                  QStringList{QStringLiteral("Augmentation"), QStringLiteral("Debilitation"),
                              QStringLiteral("Targeted Magic"), QStringLiteral("Utility"),
                              QStringLiteral("Warding")},
                  QStringLiteral("The magic skill the spell teaches."))
        << quotedText(QStringLiteral("abbrev"), QStringLiteral("Abbreviation"),
                      QStringLiteral("The word PREPARE takes, for example CS for Cheetah Swiftness."))
        << field(QStringLiteral("mana"), QStringLiteral("Default mana"), FieldSpec::Number,
                 QStringLiteral("Prepare mana used when a character's settings give none."))
        << choice(QStringLiteral("mana_type"), QStringLiteral("Mana type"),
                  QStringList{QStringLiteral("life"), QStringLiteral("holy"),
                              QStringLiteral("elemental"), QStringLiteral("lunar"),
                              QStringLiteral("arcane"), QStringLiteral("ap")},
                  QStringLiteral("life, holy, elemental, lunar, arcane, or ap for Analogous Patterns."))
        << choice(QStringLiteral("prep"), QStringLiteral("Prepared with"),
                  QStringList{QStringLiteral("prepare"), QStringLiteral("target")},
                  QStringLiteral("prepare for most spells; target for Targeted Magic."))
        << field(QStringLiteral("recast"), QStringLiteral("Recast at minutes left"), FieldSpec::Number,
                 QStringLiteral("A buff is cast again when it has this many minutes left or fewer. "
                                "A negative number means never recast while it is up."))
        << field(QStringLiteral("success"), QStringLiteral("Lines that mean the cast worked"),
                 FieldSpec::Lines,
                 QStringLiteral("Paste the line the game prints when the spell lands. If part of "
                                "it varies (a creature or item name), keep only the part that "
                                "stays the same."))
        << field(QStringLiteral("refresh"), QStringLiteral("Lines seen when recast while still up"),
                 FieldSpec::Lines,
                 QStringLiteral("Lines printed only when the spell is cast again while active. "
                                "The single word same means the game prints the normal line."))
        << field(QStringLiteral("failure"), QStringLiteral("Failure lines of this spell only"),
                 FieldSpec::Lines,
                 QStringLiteral("Only lines special to this spell. Backfires, no spell prepared "
                                "and the like are known already."))
        << field(QStringLiteral("hunt_suppress"),
                 QStringLiteral("Lines meaning it cannot work in this hunting area"),
                 FieldSpec::Lines,
                 QStringLiteral("The hunt drops the spell for the rest of that hunt when it "
                                "sees one of these."))
        << field(QStringLiteral("wear_off"), QStringLiteral("Wear-off line"), FieldSpec::Lines,
                 QStringLiteral("The line printed when the spell ends."))
        << field(QStringLiteral("targeted"), QStringLiteral("Cast at a creature"), FieldSpec::YesNo,
                 QStringLiteral("Yes for Targeted Magic and Debilitation spells cast at a creature."))
        << field(QStringLiteral("cyclic"), QStringLiteral("Cyclic"), FieldSpec::YesNo,
                 QStringLiteral("Yes for a cyclic spell: other cyclics are released first."))
        << field(QStringLiteral("ritual"), QStringLiteral("Ritual"), FieldSpec::YesNo,
                 QStringLiteral("Yes for a ritual spell (needs a focus)."))
        << field(QStringLiteral("harmless"), QStringLiteral("Harmless"), FieldSpec::YesNo,
                 QStringLiteral("Yes when the hunt may cast it while offense is not allowed."))
        << field(QStringLiteral("metaspell"), QStringLiteral("Metaspell"), FieldSpec::YesNo,
                 QStringLiteral("Yes for a metaspell: it changes another spell and is never cast "
                                "by a script, so it needs no skill or abbreviation."))
        << field(QStringLiteral("autocast"), QStringLiteral("Game fires it by itself"), FieldSpec::YesNo,
                 QStringLiteral("Leave unset for a normal spell. No only for a spell the game "
                                "does not fire even with AUTOCAST on."))
        << field(QStringLiteral("release_after_training"), QStringLiteral("Release after training"),
                 FieldSpec::YesNo,
                 QStringLiteral("Yes when the magic trainers should release it at the end. "
                                "It then needs a wear-off line and a \"cast worked\" line."))
        << field(QStringLiteral("release_word"), QStringLiteral("Release word"), FieldSpec::Text,
                 QStringLiteral("The word RELEASE takes when the spell's name does not work, "
                                "for example botf for Blessing of the Fae."))
        << field(QStringLiteral("cast_by"), QStringLiteral("Cast by"), FieldSpec::Names,
                 QStringLiteral("Which characters or scripts cast it. For your own reference."))
        << quotedText(QStringLiteral("note"), QStringLiteral("Note"),
                      QStringLiteral("Anything worth remembering about this spell."))
        << field(QStringLiteral("source"), QStringLiteral("Where the lines came from"),
                 FieldSpec::Text, QStringLiteral("For your own reference."));
    file.sections << spells;

    SectionSpec abilities;
    abilities.topKey = QStringLiteral("abilities");
    abilities.label = QStringLiteral("Abilities (Barbarian)");
    abilities.noun = QStringLiteral("ability");
    abilities.help = QStringLiteral(
        "Forms, berserks and meditations: started with their own command, "
        "no prepare or cast. Kind, start command and the line that shows it "
        "is active are needed.");
    abilities.fields
        << choice(QStringLiteral("kind"), QStringLiteral("Kind"),
                  QStringList{QStringLiteral("form"), QStringLiteral("berserk"),
                              QStringLiteral("meditation")},
                  QStringLiteral("form, berserk or meditation."))
        << quotedText(QStringLiteral("start"), QStringLiteral("Command that starts it"),
                      QStringLiteral("For example: form python"))
        << quotedText(QStringLiteral("activated"), QStringLiteral("Line that shows it started"),
                      QStringLiteral("The part of the game line that stays the same."))
        << quotedText(QStringLiteral("expired"), QStringLiteral("Line that shows it ended"),
                      QStringLiteral("The part of the game line that stays the same."));
    file.sections << abilities;

    SectionSpec khri;
    khri.topKey = QStringLiteral("khri");
    khri.label = QStringLiteral("Khri names (Thief)");
    khri.noun = QStringLiteral("khri");
    khri.itemLabel = QStringLiteral("Khri names");
    khri.entryKind = SectionSpec::WholeList;
    khri.help = QStringLiteral(
        "The khri names a Thief's settings may use. Add a new khri here "
        "when the game gets one.");
    file.sections << khri;

    SectionSpec modifiers;
    modifiers.topKey = QStringLiteral("modifiers");
    modifiers.label = QStringLiteral("Add-on lines (symbiosis, orb link)");
    modifiers.noun = QStringLiteral("add-on");
    modifiers.itemLabel = QStringLiteral("Lines");
    modifiers.help = QStringLiteral(
        "Lines printed beside a cast by a symbiosis or an orb link. They "
        "are not \"cast worked\" lines. <SPELL> stands for the spell's name.");
    file.sections << modifiers;
    return file;
}

FileSpec zoneFile() {
    FileSpec file;
    file.fileName = QStringLiteral("hunting-zones.yaml");
    file.title = QStringLiteral("Hunting zones");
    file.blurb = QStringLiteral(
        "Each zone and its rooms, in the order the hunt tries them. Use the "
        "zone name in a character's hunting settings exactly as written.");
    SectionSpec zones;
    zones.label = QStringLiteral("Zones");
    zones.noun = QStringLiteral("zone");
    zones.itemLabel = QStringLiteral("Rooms, in the order the hunt tries them");
    zones.entryKind = SectionSpec::CommaNumbers;
    zones.insert = SectionSpec::Alphabetical;
    zones.help = QStringLiteral(
        "Room numbers are the game room numbers GrayDR shows. A zone name "
        "may hold letters, digits, _ and - only.");
    file.sections << zones;
    return file;
}

FileSpec commandFile() {
    FileSpec file;
    file.fileName = QStringLiteral("command-messages.yaml");
    file.title = QStringLiteral("Command answers");
    file.blurb = QStringLiteral(
        "The lines the game may answer a plain command with. When a script "
        "stops with \"no answer to\" a command, add the game's line here.");
    SectionSpec commands;
    commands.topKey = QStringLiteral("commands");
    commands.label = QStringLiteral("Commands");
    commands.noun = QStringLiteral("command");
    commands.insert = SectionSpec::Alphabetical;
    commands.lowerCaseNames = true;
    commands.help = QStringLiteral(
        "The name is the start of the command in small letters; the longest "
        "matching name is used (\"put my thread on loom\" beats \"put my\"). "
        "Write only the part of a line that stays the same.");
    commands.fields
        << field(QStringLiteral("success"), QStringLiteral("Lines that mean it worked"),
                 FieldSpec::Lines, QStringLiteral("The command did what it says."))
        << field(QStringLiteral("failure"), QStringLiteral("Lines that mean the game refused"),
                 FieldSpec::Lines,
                 QStringLiteral("The game said no. The script recognises the line and does "
                                "not stop on it."))
        << field(QStringLiteral("confirm"),
                 QStringLiteral("Lines asking to send it again to confirm"), FieldSpec::Lines,
                 QStringLiteral("The first answer of a command that must be sent twice."))
        << field(QStringLiteral("silent"), QStringLiteral("May answer with nothing"),
                 FieldSpec::YesNo,
                 QStringLiteral("Yes only where silence is a real answer (stop play)."))
        << field(QStringLiteral("unverified"), QStringLiteral("No lines recorded yet"),
                 FieldSpec::YesNo,
                 QStringLiteral("Yes marks a command nobody has recorded lines for; a shorter "
                                "matching name answers it until then."))
        << quotedText(QStringLiteral("note"), QStringLiteral("Note"),
                      QStringLiteral("Anything worth remembering about this command."));
    file.sections << commands;
    return file;
}

FileSpec zaseleFile() {
    FileSpec file;
    file.fileName = QStringLiteral("zasele.yaml");
    file.title = QStringLiteral("Zasele keep list");
    file.blurb = QStringLiteral(
        "Hollow Eve sacks: which materials are kept, who holds each family "
        "of deeds, and the words used to hand deeds out.");
    SectionSpec keep;
    keep.topKey = QStringLiteral("keep");
    keep.label = QStringLiteral("Materials to keep");
    keep.noun = QStringLiteral("family");
    keep.itemLabel = QStringLiteral("Materials kept");
    keep.entryKind = SectionSpec::BlockItems;
    keep.help = QStringLiteral(
        "A sack whose material holds one of these words is opened and the "
        "material deeded. Any other sack goes in the barrel unopened.");
    file.sections << keep;
    SectionSpec keepers;
    keepers.topKey = QStringLiteral("keepers");
    keepers.label = QStringLiteral("Who holds each family");
    keepers.noun = QStringLiteral("family");
    keepers.itemLabel = QStringLiteral("Character");
    keepers.entryKind = SectionSpec::PlainText;
    keepers.help = QStringLiteral(
        "The sorting party hands every deed of a family to this character.");
    file.sections << keepers;
    SectionSpec deeds;
    deeds.topKey = QStringLiteral("deeds");
    deeds.label = QStringLiteral("Deed words");
    deeds.noun = QStringLiteral("family");
    deeds.itemLabel = QStringLiteral("Words asked for, one at a time");
    deeds.entryKind = SectionSpec::BlockItems;
    deeds.help = QStringLiteral(
        "The giver sends \"get <word> deed from my duffel bag\" for each "
        "word until none is left.");
    file.sections << deeds;
    return file;
}

FileSpec craftingFile() {
    FileSpec file;
    file.fileName = QStringLiteral("crafting-tools.yaml");
    file.title = QStringLiteral("Crafting tools");
    file.blurb = QStringLiteral(
        "Which tools each craft fetches during a work order. The names are "
        "matched to the tools on a character's Gear page.");
    SectionSpec disciplines;
    disciplines.topKey = QStringLiteral("disciplines");
    disciplines.label = QStringLiteral("Tools each craft needs");
    disciplines.noun = QStringLiteral("craft");
    disciplines.itemLabel = QStringLiteral("Tools");
    disciplines.entryKind = SectionSpec::FlowItems;
    disciplines.help = QStringLiteral(
        "\"hammer or mallet\" means either one will do.");
    file.sections << disciplines;
    SectionSpec optional;
    optional.topKey = QStringLiteral("optional");
    optional.label = QStringLiteral("Tools used only if owned");
    optional.noun = QStringLiteral("craft");
    optional.itemLabel = QStringLiteral("Tools");
    optional.entryKind = SectionSpec::FlowItems;
    optional.help = QStringLiteral(
        "Fetched when the character has them; never a reason to stop.");
    file.sections << optional;
    SectionSpec notes;
    notes.topKey = QStringLiteral("notes");
    notes.label = QStringLiteral("Notes");
    notes.noun = QStringLiteral("note");
    notes.itemLabel = QStringLiteral("Note");
    notes.entryKind = SectionSpec::PlainText;
    notes.help = QStringLiteral("For your own reference; no script reads these.");
    file.sections << notes;
    return file;
}

QByteArray blankLine(bool crlf) { return crlf ? QByteArray("\r") : QByteArray(); }

bool isBlankRaw(const QByteArray& raw) { return raw.trimmed().isEmpty(); }

bool isCommentRaw(const QByteArray& raw) { return raw.trimmed().startsWith('#'); }

int specIndex(const SectionSpec& section, const QString& key) {
    for (int i = 0; i < section.fields.size(); ++i) {
        if (section.fields.at(i).key == key) return i;
    }
    return -1;
}

int childIndent(const YamlNodePtr& entry) {
    return entry->children.isEmpty() ? entry->indent + 2
                                     : entry->children.first()->indent;
}

YamlNodePtr ensureField(const YamlNodePtr& entry, const SectionSpec& section,
                        const QString& key) {
    YamlNodePtr child = entry->child(key);
    if (child) return child;
    child = makeNode(YamlNode::Scalar, key, childIndent(entry));
    const int mine = specIndex(section, key);
    int at = mine < 0 ? entry->children.size() : 0;
    if (mine >= 0) {
        for (int i = 0; i < entry->children.size(); ++i) {
            const int other = specIndex(section, entry->children.at(i)->key);
            if (other >= 0 && other <= mine) at = i + 1;
        }
    }
    entry->children.insert(at, child);
    return child;
}

bool removeField(const YamlNodePtr& entry, const QString& key) {
    const int index = entry->childIndex(key);
    if (index < 0) return false;
    removeNodeAt(&entry->children, index, &entry->trailing);
    return true;
}

// A row that is already in the file is taken as it stands (two rows of the
// spell file hold doubled spaces; tidying them would rewrite their lines
// when a neighbour is added). Only new text is tidied.
QStringList cleanList(const QStringList& values, bool gameLines,
                      const QStringList& existing) {
    QStringList out;
    for (const QString& raw : values) {
        const QString value = existing.contains(raw) ? raw
            : gameLines ? normalizeSpaces(raw) : raw.trimmed();
        if (!value.isEmpty() && !out.contains(value)) out << value;
    }
    return out;
}

QHash<QString, QByteArray> entrySignatures(const YamlDocument& doc) {
    QHash<QString, QByteArray> out;
    for (const YamlNodePtr& top : doc.top) {
        if (top->kind == YamlNode::Map) {
            for (const YamlNodePtr& child : top->children)
                out.insert(top->key + QLatin1Char('\n') + child->key,
                           YamlDocument::renderNode(child, doc.crlf, false));
            // A renamed or emptied block still shows as a change.
            out.insert(top->key + QLatin1Char('\n'), QByteArray());
        } else {
            out.insert(QLatin1Char('\n') + top->key,
                       YamlDocument::renderNode(top, doc.crlf, false));
        }
    }
    return out;
}

EntryChange makeChange(EntryChange::Kind kind, const QString& signatureKey) {
    EntryChange change;
    change.kind = kind;
    const int split = signatureKey.indexOf(QLatin1Char('\n'));
    change.section = signatureKey.left(split);
    change.name = signatureKey.mid(split + 1);
    return change;
}

const SectionSpec* sectionFor(const FileSpec& spec, const EntryChange& change) {
    for (const SectionSpec& section : spec.sections) {
        if (section.entryKind == SectionSpec::WholeList) {
            if (change.section.isEmpty() && change.name == section.topKey)
                return &section;
        } else if (section.topKey == change.section) {
            return &section;
        }
    }
    return nullptr;
}

YamlNodePtr nodeFor(const YamlDocument& doc, const EntryChange& change) {
    if (change.section.isEmpty()) return doc.topNode(change.name);
    const YamlNodePtr top = doc.topNode(change.section);
    return top ? top->child(change.name) : YamlNodePtr();
}

void addProblem(QList<Problem>* problems, bool blocking, const QString& text) {
    Problem problem;
    problem.blocking = blocking;
    problem.text = text;
    problems->append(problem);
}

bool isWholeNumber(const QString& text) {
    static const QRegularExpression number(QStringLiteral("^-?\\d+$"));
    return number.match(text).hasMatch();
}

QString fieldText(const YamlNodePtr& entry, const QString& key) {
    const YamlNodePtr child = entry->child(key);
    if (!child) return QString();
    if (child->kind == YamlNode::Scalar) return child->scalar;
    return child->listValues().join(QStringLiteral(", "));
}

bool fieldYes(const YamlNodePtr& entry, const QString& key) {
    return fieldText(entry, key).compare(QStringLiteral("true"),
                                         Qt::CaseInsensitive) == 0;
}

QStringList fieldLines(const YamlNodePtr& entry, const QString& key) {
    const YamlNodePtr child = entry->child(key);
    return child ? child->listValues() : QStringList();
}

void validateSpell(const YamlNodePtr& entry, const YamlDocument& doc,
                   QList<Problem>* problems) {
    const QString name = QStringLiteral("Spell \"%1\"").arg(entry->key);
    const bool metaspell = fieldYes(entry, QStringLiteral("metaspell"));
    if (fieldText(entry, QStringLiteral("guild")).isEmpty())
        addProblem(problems, true, name + QStringLiteral(" needs a guild."));
    if (!metaspell) {
        if (fieldText(entry, QStringLiteral("skill")).isEmpty())
            addProblem(problems, true, name + QStringLiteral(" needs the skill it trains."));
        if (fieldText(entry, QStringLiteral("abbrev")).isEmpty())
            addProblem(problems, true, name + QStringLiteral(
                " needs its abbreviation (the word PREPARE takes)."));
    }
    for (const QString& key : {QStringLiteral("mana"), QStringLiteral("recast")}) {
        const QString value = fieldText(entry, key);
        if (!value.isEmpty() && !isWholeNumber(value))
            addProblem(problems, true, name + QStringLiteral(": %1 must be a whole number, not \"%2\".")
                       .arg(key, value));
    }
    const QStringList success = fieldLines(entry, QStringLiteral("success"));
    if (fieldYes(entry, QStringLiteral("release_after_training"))) {
        if (fieldLines(entry, QStringLiteral("wear_off")).isEmpty())
            addProblem(problems, true, name + QStringLiteral(
                " is released after training, so it needs a wear-off line "
                "(the RELEASE is answered by it)."));
        if (success.isEmpty())
            addProblem(problems, true, name + QStringLiteral(
                " is released after training, so it needs a \"cast worked\" line."));
    } else if (!metaspell && success.isEmpty()) {
        addProblem(problems, false, name + QStringLiteral(
            " has no \"cast worked\" line. A script that casts it will stop "
            "after the cast, because it has nothing to recognise."));
    }
    const QString abbrev = fieldText(entry, QStringLiteral("abbrev"));
    const YamlNodePtr spells = doc.topNode(QStringLiteral("spells"));
    if (!abbrev.isEmpty() && spells) {
        for (const YamlNodePtr& other : spells->children) {
            if (other != entry && other->kind == YamlNode::Map
                && fieldText(other, QStringLiteral("abbrev"))
                       .compare(abbrev, Qt::CaseInsensitive) == 0) {
                addProblem(problems, false, name + QStringLiteral(
                    " has the same abbreviation (%1) as \"%2\".")
                    .arg(abbrev, other->key));
                break;
            }
        }
    }
}

void validateAbility(const YamlNodePtr& entry, QList<Problem>* problems) {
    const QString name = QStringLiteral("Ability \"%1\"").arg(entry->key);
    if (fieldText(entry, QStringLiteral("kind")).isEmpty())
        addProblem(problems, true, name + QStringLiteral(
            " needs its kind (form, berserk or meditation)."));
    if (fieldText(entry, QStringLiteral("start")).isEmpty())
        addProblem(problems, true, name + QStringLiteral(" needs the command that starts it."));
    if (fieldText(entry, QStringLiteral("activated")).isEmpty())
        addProblem(problems, true, name + QStringLiteral(
            " needs the line that shows it started."));
    if (fieldText(entry, QStringLiteral("expired")).isEmpty())
        addProblem(problems, false, name + QStringLiteral(
            " has no line that shows it ended."));
}

void validateZone(const YamlNodePtr& entry, QList<Problem>* problems) {
    static const QRegularExpression zoneName(QStringLiteral("^[A-Za-z0-9_\\-]+$"));
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    const QString name = QStringLiteral("Zone \"%1\"").arg(entry->key);
    if (!zoneName.match(entry->key).hasMatch())
        addProblem(problems, true, name + QStringLiteral(
            ": a zone name may hold letters, digits, _ and - only."));
    const QStringList rooms = commaNumbers(entry);
    for (const QString& room : rooms) {
        if (!digits.match(room).hasMatch()) {
            addProblem(problems, true, name + QStringLiteral(
                ": \"%1\" is not a room number.").arg(room));
        }
    }
    if (rooms.isEmpty())
        addProblem(problems, false, name + QStringLiteral(
            " has no rooms. The hunt ignores a zone with no rooms."));
}

void validateCommand(const YamlNodePtr& entry, QList<Problem>* problems) {
    const QString name = QStringLiteral("Command \"%1\"").arg(entry->key);
    const bool lines = !fieldLines(entry, QStringLiteral("success")).isEmpty()
        || !fieldLines(entry, QStringLiteral("failure")).isEmpty()
        || !fieldLines(entry, QStringLiteral("confirm")).isEmpty();
    if (!lines && !fieldYes(entry, QStringLiteral("silent"))
        && !fieldYes(entry, QStringLiteral("unverified"))) {
        addProblem(problems, true, name + QStringLiteral(
            " has no answer line. A script that sends it would stop. Add a "
            "line, or mark it \"No lines recorded yet\"."));
    }
}

// zasele.yaml keep/trash: a flat list or a map of family lists.
QStringList materialNames(const YamlNodePtr& node) {
    QStringList names;
    if (!node) return names;
    QStringList values = node->listValues();
    for (const YamlNodePtr& family : node->children) values << family->listValues();
    for (const QString& value : values) {
        const QString name = value.trimmed().toLower();
        if (!name.isEmpty()) names << name;
    }
    return names;
}

// A material on both lists would always be kept, never trashed; the
// editor refuses the save instead of guessing (Brachius 2026-11-01).
void validateZaseleLists(const YamlDocument& doc, QList<Problem>* problems) {
    const QStringList keep = materialNames(doc.topNode(QStringLiteral("keep")));
    QStringList both;
    for (const QString& name : materialNames(doc.topNode(QStringLiteral("trash")))) {
        if (keep.contains(name) && !both.contains(name)) both << name;
    }
    for (const QString& name : both)
        addProblem(problems, true, QStringLiteral(
            "\"%1\" is on both the keep list and the trash list. Take it off one.")
            .arg(name));
}

void applyStamp(YamlDocument* doc, const QString& stamp) {
    const QByteArray line = stamp.toUtf8() + (doc->crlf ? "\r" : "");
    auto replaceIn = [&line](QList<QByteArray>* lines) {
        for (int i = 0; i < lines->size(); ++i) {
            if (lines->at(i).startsWith("# Data Editor ")) {
                (*lines)[i] = line;
                return true;
            }
        }
        return false;
    };
    for (const YamlNodePtr& node : doc->top) {
        if (replaceIn(&node->leading)) return;
    }
    if (replaceIn(&doc->tail)) return;
    QList<QByteArray>* target = doc->top.isEmpty() ? &doc->tail
                                                   : &doc->top.first()->leading;
    int at = 0;
    while (at < target->size() && isCommentRaw(target->at(at))) ++at;
    target->insert(at, line);
}

} // namespace

QList<FileSpec> allFileSpecs() {
    return QList<FileSpec>() << spellFile() << zoneFile() << commandFile()
                             << zaseleFile() << craftingFile();
}

SectionSpec genericSection(const YamlNodePtr& topNode) {
    SectionSpec section;
    section.topKey = topNode->key;
    section.label = topNode->key;
    section.noun = QStringLiteral("entry");
    section.itemLabel = QStringLiteral("Lines");
    if (topNode->kind != YamlNode::Map) section.entryKind = SectionSpec::WholeList;
    return section;
}

bool EditorDocument::load(const QString& filePath) {
    path = filePath;
    loadError.clear();
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        loadError = QStringLiteral("could not be opened: %1").arg(file.errorString());
        return false;
    }
    original = file.readAll();
    file.close();
    QString why;
    if (!pristine.parse(original, &why) || !doc.parse(original, &why)) {
        loadError = why;
        return false;
    }
    if (doc.render() != original) {
        loadError = QStringLiteral(
            "it would not be written back exactly as it is, so it is not edited here");
        return false;
    }
    return true;
}

bool EditorDocument::modified() const {
    return loadError.isEmpty() && doc.render() != original;
}

QList<EntryChange> EditorDocument::changes() const {
    QList<EntryChange> out;
    const QHash<QString, QByteArray> before = entrySignatures(pristine);
    const QHash<QString, QByteArray> after = entrySignatures(doc);
    // File order of the current document first, then what was removed.
    auto visit = [&](const QString& key) {
        if (key.endsWith(QLatin1Char('\n'))) return;
        if (!before.contains(key))
            out.append(makeChange(EntryChange::Added, key));
        else if (before.value(key) != after.value(key))
            out.append(makeChange(EntryChange::Changed, key));
    };
    for (const YamlNodePtr& top : doc.top) {
        if (top->kind == YamlNode::Map) {
            for (const YamlNodePtr& child : top->children)
                visit(top->key + QLatin1Char('\n') + child->key);
        } else {
            visit(QLatin1Char('\n') + top->key);
        }
    }
    QStringList removed;
    for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
        if (!it.key().endsWith(QLatin1Char('\n')) && !after.contains(it.key()))
            removed << it.key();
    }
    removed.sort();
    for (const QString& key : removed)
        out.append(makeChange(EntryChange::Removed, key));
    return out;
}

QList<YamlNodePtr>* sectionEntries(YamlDocument* doc, const SectionSpec& section) {
    if (section.topKey.isEmpty()) return &doc->top;
    const YamlNodePtr top = doc->topNode(section.topKey);
    if (!top || top->kind != YamlNode::Map) return nullptr;
    return &top->children;
}

YamlNodePtr findEntry(YamlDocument* doc, const SectionSpec& section,
                      const QString& name) {
    if (section.entryKind == SectionSpec::WholeList)
        return doc->topNode(section.topKey);
    QList<YamlNodePtr>* entries = sectionEntries(doc, section);
    if (!entries) return YamlNodePtr();
    for (const YamlNodePtr& node : *entries) {
        if (node->key == name) return node;
    }
    return YamlNodePtr();
}

YamlNodePtr addEntry(YamlDocument* doc, const SectionSpec& section,
                     const QString& name, QString* why) {
    auto refuse = [why](const QString& text) {
        if (why) *why = text;
        return YamlNodePtr();
    };
    QString reason;
    if (!validKey(name, &reason)) return refuse(reason);
    if (section.lowerCaseNames && name != name.toLower())
        return refuse(QStringLiteral("the name must be in small letters"));
    if (section.entryKind == SectionSpec::WholeList)
        return refuse(QStringLiteral("this page is one list; add a row instead"));

    YamlNodePtr top;
    if (!section.topKey.isEmpty()) {
        top = doc->topNode(section.topKey);
        if (!top) {
            top = makeNode(YamlNode::Map, section.topKey, 0);
            top->leading.append(blankLine(doc->crlf));
            doc->top.append(top);
        } else if (top->kind == YamlNode::Scalar && top->scalar.isEmpty()) {
            top->kind = YamlNode::Map;  // "keep:" with nothing under it yet
        } else if (top->kind != YamlNode::Map) {
            return refuse(QStringLiteral("the \"%1\" block is not a list of entries")
                          .arg(section.topKey));
        }
    }
    QList<YamlNodePtr>* entries = top ? &top->children : &doc->top;
    for (const YamlNodePtr& node : *entries) {
        if (node->key.compare(name, Qt::CaseInsensitive) == 0)
            return refuse(QStringLiteral("there is already a %1 named \"%2\"")
                          .arg(section.noun, node->key));
    }

    const int indent = top ? (entries->isEmpty() ? top->indent + 2
                                                 : entries->first()->indent)
                           : 0;
    YamlNodePtr node;
    switch (section.entryKind) {
    case SectionSpec::Fields:
        node = makeNode(YamlNode::Map, name, indent);
        break;
    case SectionSpec::BlockItems:
        node = makeNode(YamlNode::BlockList, name, indent);
        node->quoteItems = false;
        break;
    case SectionSpec::FlowItems:
        node = makeNode(YamlNode::FlowList, name, indent);
        break;
    default:
        node = makeNode(YamlNode::Scalar, name, indent);
        break;
    }

    // Entries separated by a blank line keep that look.
    bool blankSeparated = false;
    if (entries->size() >= 2) {
        for (const QByteArray& raw : entries->at(1)->leading) {
            if (isBlankRaw(raw)) blankSeparated = true;
        }
    }
    int at = entries->size();
    if (section.insert == SectionSpec::Alphabetical) {
        for (int i = 0; i < entries->size(); ++i) {
            if (entries->at(i)->key.compare(name, Qt::CaseInsensitive) > 0) {
                at = i;
                break;
            }
        }
    }
    if (at == 0 && !entries->isEmpty()) {
        // The first entry carries the comments above the whole block.
        const YamlNodePtr first = entries->first();
        node->leading = first->leading;
        first->leading.clear();
        if (blankSeparated) first->leading.append(blankLine(doc->crlf));
    } else if (blankSeparated) {
        node->leading.append(blankLine(doc->crlf));
    }
    entries->insert(at, node);
    return node;
}

bool removeEntry(YamlDocument* doc, const SectionSpec& section,
                 const QString& name) {
    QList<YamlNodePtr>* entries = sectionEntries(doc, section);
    if (!entries || section.entryKind == SectionSpec::WholeList) return false;
    for (int i = 0; i < entries->size(); ++i) {
        if (entries->at(i)->key != name) continue;
        const YamlNodePtr top = section.topKey.isEmpty()
            ? YamlNodePtr() : doc->topNode(section.topKey);
        removeNodeAt(entries, i, top ? &top->trailing : &doc->tail);
        return true;
    }
    return false;
}

bool setFieldText(const YamlNodePtr& entry, const SectionSpec& section,
                  const FieldSpec& field, const QString& value) {
    const QString text = value.trimmed();
    if (text.isEmpty()) return removeField(entry, field.key);
    static const QRegularExpression typed(
        QStringLiteral("^(-?\\d+|true|false)$"),
        QRegularExpression::CaseInsensitiveOption);
    // A text field whose value looks like a number or yes/no is quoted so
    // the scripts still read it as text.
    const bool quote = field.quote
        || ((field.type == FieldSpec::Text || field.type == FieldSpec::Choice)
            && typed.match(text).hasMatch());
    const YamlNodePtr existing = entry->child(field.key);
    if (existing && existing->kind == YamlNode::Scalar
        && existing->scalar == text)
        return false;
    return setScalar(ensureField(entry, section, field.key), text, quote);
}

bool setFieldLines(const YamlNodePtr& entry, const SectionSpec& section,
                   const FieldSpec& field, const QStringList& values) {
    const bool gameLines = field.type == FieldSpec::Lines;
    const YamlNodePtr existing = entry->child(field.key);
    const QStringList clean = cleanList(
        values, gameLines, existing ? existing->listValues() : QStringList());
    if (existing && existing->listValues() == clean) return false;
    if (clean.isEmpty()) return removeField(entry, field.key);
    return setList(ensureField(entry, section, field.key), clean, gameLines, true);
}

bool setEntryItems(const YamlNodePtr& entry, const QStringList& values) {
    const bool block = entry->kind != YamlNode::FlowList;
    const bool gameLines = entry->kind == YamlNode::BlockList && entry->quoteItems;
    const QStringList clean = cleanList(values, gameLines, entry->listValues());
    const bool isList = entry->kind == YamlNode::FlowList
        || entry->kind == YamlNode::BlockList;
    if (isList && entry->listValues() == clean) return false;
    // An empty "name:" line stays as it is until a first row is added.
    if (!isList && clean.isEmpty()) return false;
    return setList(entry, clean, block, gameLines);
}

QStringList commaNumbers(const YamlNodePtr& entry) {
    if (entry->kind != YamlNode::Scalar) return entry->listValues();
    QStringList rooms;
    for (const QString& part : entry->scalar.split(QLatin1Char(','))) {
        const QString room = part.trimmed();
        if (!room.isEmpty()) rooms << room;
    }
    return rooms;
}

bool setCommaNumbers(const YamlNodePtr& entry, const QStringList& rooms) {
    QStringList clean;
    for (const QString& room : rooms) {
        if (!room.trimmed().isEmpty()) clean << room.trimmed();
    }
    if (commaNumbers(entry) == clean) return false;
    if (entry->kind == YamlNode::BlockList) return setList(entry, clean, true, false);
    return setScalar(entry, clean.join(QStringLiteral(", ")), false);
}

QList<Problem> validate(const FileSpec& spec, const EditorDocument& document) {
    QList<Problem> problems;
    for (const EntryChange& change : document.changes()) {
        if (change.kind == EntryChange::Removed) continue;
        const YamlNodePtr entry = nodeFor(document.doc, change);
        if (!entry) continue;
        const SectionSpec* section = sectionFor(spec, change);
        const QString noun = section ? section->noun : QStringLiteral("entry");
        const QString label = QStringLiteral("%1 \"%2\"").arg(
            noun.left(1).toUpper() + noun.mid(1), entry->key);

        QString why;
        if (!validKey(entry->key, &why))
            addProblem(&problems, true, label + QStringLiteral(": ") + why + QLatin1Char('.'));
        if (section && section->lowerCaseNames && entry->key != entry->key.toLower())
            addProblem(&problems, true, label + QStringLiteral(
                ": the name must be in small letters."));
        // Two entries with one name: the scripts would read only one.
        if (!change.section.isEmpty()) {
            const YamlNodePtr top = document.doc.topNode(change.section);
            int same = 0;
            for (const YamlNodePtr& sibling : top->children) {
                if (sibling->key == entry->key) ++same;
            }
            if (same > 1)
                addProblem(&problems, true, label + QStringLiteral(
                    " is in the list twice."));
        } else {
            int same = 0;
            for (const YamlNodePtr& sibling : document.doc.top) {
                if (sibling->key == entry->key) ++same;
            }
            if (same > 1)
                addProblem(&problems, true, label + QStringLiteral(
                    " is in the list twice."));
        }
        if (entry->kind == YamlNode::Map && entry->children.isEmpty())
            addProblem(&problems, true, label + QStringLiteral(" has nothing filled in."));

        const QString file = spec.fileName;
        if (file == QStringLiteral("spell-messages.yaml")) {
            if (change.section == QStringLiteral("spells")
                && entry->kind == YamlNode::Map && !entry->children.isEmpty())
                validateSpell(entry, document.doc, &problems);
            else if (change.section == QStringLiteral("abilities")
                     && entry->kind == YamlNode::Map && !entry->children.isEmpty())
                validateAbility(entry, &problems);
        } else if (file == QStringLiteral("hunting-zones.yaml")) {
            validateZone(entry, &problems);
        } else if (file == QStringLiteral("command-messages.yaml")) {
            if (change.section == QStringLiteral("commands")
                && entry->kind == YamlNode::Map && !entry->children.isEmpty())
                validateCommand(entry, &problems);
        }
    }
    if (spec.fileName == QStringLiteral("zasele.yaml"))
        validateZaseleLists(document.doc, &problems);
    return problems;
}

QString describeChanges(const QList<EntryChange>& changes) {
    QStringList changed, added, removed;
    for (const EntryChange& change : changes) {
        QString name = change.name;
        name.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (change.kind == EntryChange::Added) added << name;
        else if (change.kind == EntryChange::Removed) removed << name;
        else changed << name;
    }
    auto group = [](const QString& verb, QStringList names) {
        const int limit = 6;
        const int extra = names.size() - limit;
        if (extra > 0) names = names.mid(0, limit);
        QString text = verb + QLatin1Char(' ') + names.join(QStringLiteral(", "));
        if (extra > 0) text += QStringLiteral(" and %1 more").arg(extra);
        return text;
    };
    QStringList parts;
    if (!changed.isEmpty()) parts << group(QStringLiteral("changed"), changed);
    if (!added.isEmpty()) parts << group(QStringLiteral("added"), added);
    if (!removed.isEmpty()) parts << group(QStringLiteral("removed"), removed);
    return parts.isEmpty() ? QStringLiteral("edited") : parts.join(QStringLiteral("; "));
}

SaveOutcome saveDocument(EditorDocument* document, const SaveOptions& options) {
    SaveOutcome outcome;
    if (!document->loadError.isEmpty()) {
        outcome.error = QStringLiteral("this file was not opened for editing");
        return outcome;
    }
    if (!document->modified()) {
        outcome.ok = true;
        outcome.nothingToSave = true;
        return outcome;
    }
    QFile onDisk(document->path);
    if (!onDisk.open(QIODevice::ReadOnly)) {
        outcome.error = QStringLiteral("the file could not be read again: %1")
                            .arg(onDisk.errorString());
        return outcome;
    }
    const QByteArray current = onDisk.readAll();
    onDisk.close();
    if (current != document->original) {
        outcome.error = QStringLiteral(
            "the file was changed by something else since it was opened here. "
            "Nothing was written. Reload it, then make the change again.");
        return outcome;
    }

    const QDateTime now = options.now.isValid() ? options.now
                                                : QDateTime::currentDateTime();
    outcome.stamp = QStringLiteral("# Data Editor %1: %2").arg(
        now.toString(QStringLiteral("yyyy-MM-dd HH:mm")),
        describeChanges(document->changes()));
    applyStamp(&document->doc, outcome.stamp);
    const QByteArray bytes = document->doc.render();

    // Read our own output back before it goes to disk: it must parse, mean
    // exactly what the pages hold, and come back out unchanged.
    YamlDocument check;
    QString why;
    if (!check.parse(bytes, &why) || check.toJson() != document->doc.toJson()
        || check.render() != bytes) {
        outcome.error = QStringLiteral(
            "the new text failed the editor's own read-back check (%1). "
            "Nothing was written.").arg(why.isEmpty() ? QStringLiteral("meaning changed") : why);
        return outcome;
    }

    const QFileInfo info(document->path);
    QDir backups(options.backupDirectory);
    bool backedUp = false;
    if (!options.backupDirectory.isEmpty() && backups.mkpath(QStringLiteral("."))) {
        const QStringList existing = backups.entryList(
            QStringList() << info.completeBaseName() + QStringLiteral("-*.")
                                 + info.suffix(),
            QDir::Files, QDir::Name | QDir::Reversed);
        if (!existing.isEmpty()) {
            QFile newest(backups.filePath(existing.first()));
            if (newest.open(QIODevice::ReadOnly)
                && newest.readAll() == document->original) {
                outcome.backupPath = newest.fileName();
                backedUp = true;
            }
        }
        if (!backedUp) {
            const QString target = backups.filePath(
                info.completeBaseName() + QLatin1Char('-')
                + now.toString(QStringLiteral("yyyyMMdd-HHmmss"))
                + QLatin1Char('.') + info.suffix());
            QFile backup(target);
            if (backup.open(QIODevice::WriteOnly)
                && backup.write(document->original) == document->original.size()) {
                backup.close();
                outcome.backupPath = target;
                backedUp = true;
            }
        }
    }
    if (!backedUp && !options.allowWithoutBackup) {
        outcome.backupFailed = true;
        outcome.error = QStringLiteral(
            "a backup copy could not be written to %1. Nothing was written.")
            .arg(QDir::toNativeSeparators(options.backupDirectory));
        return outcome;
    }

    QSaveFile out(document->path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size()
        || !out.commit()) {
        outcome.error = QStringLiteral("the file could not be written: %1")
                            .arg(out.errorString());
        return outcome;
    }
    document->original = bytes;
    document->pristine.parse(bytes, nullptr);
    document->doc.parse(bytes, nullptr);
    outcome.ok = true;
    return outcome;
}

QString findDataDirectory(const QString& start) {
    QDir dir(start);
    for (int depth = 0; depth < 10; ++depth) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral("data/spell-messages.yaml"))))
            return dir.filePath(QStringLiteral("data"));
        if (!dir.cdUp()) break;
    }
    // A player's install has no project data/ folder: the files are the
    // package's own game-data/ next to the program.
    const QDir packageData(QDir(start).filePath(QStringLiteral("game-data")));
    if (QFileInfo::exists(packageData.filePath(QStringLiteral("spell-messages.yaml"))))
        return packageData.path();
    return QString();
}

} // namespace DataEditor
