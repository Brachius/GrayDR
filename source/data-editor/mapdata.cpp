#include "mapdata.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>

#include <algorithm>

namespace DataEditor {

namespace {

QString firstExisting(const QStringList& candidates) {
    for (const QString& candidate : candidates) {
        if (!candidate.isEmpty() && QFileInfo::exists(candidate))
            return QDir::cleanPath(candidate);
    }
    return QString();
}

// The newest package folder under the package root (engine-lab-<stamp>).
QString newestPackage(const QString& packageRoot) {
    QDir root(packageRoot);
    if (!root.exists()) return QString();
    QStringList names = root.entryList(QStringList() << QStringLiteral("engine-lab-*"),
                                       QDir::Dirs | QDir::NoDotAndDotDot,
                                       QDir::Name | QDir::Reversed);
    for (const QString& name : names) {
        if (!name.contains(QStringLiteral(".incomplete-")))
            return root.filePath(name);
    }
    return QString();
}

QString isoNow() {
    return QDateTime::currentDateTime().toString(Qt::ISODate);
}

} // namespace

MapPaths locateMapPaths(const QString& applicationDirectory,
                        const QString& dataDirectory) {
    MapPaths paths;
    paths.dataDirectory = dataDirectory;
    const QString project = QDir(dataDirectory).filePath(QStringLiteral(".."));
    // The editor runs from a package folder: the pack is beside it and the
    // shared logs folder is one level up. Started elsewhere (the build
    // tree, a test), fall back to the newest package.
    const QString packageRoot = QDir(project).filePath(
        QStringLiteral("Codex/Work/graydr-engine-lab-package"));
    const QString newest = newestPackage(packageRoot);
    paths.packPath = firstExisting(QStringList()
        << QDir(applicationDirectory).filePath(QStringLiteral("game-data/travel-map.sqlite3"))
        << (newest.isEmpty() ? QString()
                             : QDir(newest).filePath(QStringLiteral("game-data/travel-map.sqlite3"))));
    paths.issuesPath = firstExisting(QStringList()
        << QDir(applicationDirectory).filePath(QStringLiteral("../logs/map-issues.jsonl"))
        << QDir(packageRoot).filePath(QStringLiteral("logs/map-issues.jsonl")));
    paths.automapPath = firstExisting(QStringList()
        << QDir(applicationDirectory).filePath(QStringLiteral("../logs/map-automap.jsonl"))
        << QDir(packageRoot).filePath(QStringLiteral("logs/map-automap.jsonl")));
    paths.toolPath = firstExisting(QStringList()
        << QDir(project).filePath(QStringLiteral("Codex/Work/graydr-engine-lab-tooling/engine_lab_tool.rb")));
    return paths;
}

// ------------------------------------------------------------------ RoomBook

RoomBook::RoomBook() {}

RoomBook::~RoomBook() { close(); }

bool RoomBook::open(const QString& packPath, QString* why) {
    close();
    if (packPath.isEmpty() || !QFileInfo::exists(packPath)) {
        if (why) *why = QStringLiteral("the travel map was not found");
        return false;
    }
    static int counter = 0;
    connection_ = QStringLiteral("dataeditor-map-%1").arg(++counter);
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection_);
        database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        QUrl url = QUrl::fromLocalFile(packPath);
        url.setScheme(QStringLiteral("file"));
        database.setDatabaseName(url.toString(QUrl::FullyEncoded));
        if (!database.open()) {
            if (why) *why = database.lastError().text();
            database = QSqlDatabase();
            QSqlDatabase::removeDatabase(connection_);
            connection_.clear();
            return false;
        }
    }
    open_ = true;
    return true;
}

void RoomBook::close() {
    if (!connection_.isEmpty()) {
        { QSqlDatabase::database(connection_, false).close(); }
        QSqlDatabase::removeDatabase(connection_);
        connection_.clear();
    }
    open_ = false;
}

bool RoomBook::hasRoom(qint64 key) const {
    if (!open_) return false;
    QSqlQuery query(QSqlDatabase::database(connection_));
    query.prepare(QStringLiteral("SELECT 1 FROM rooms WHERE room_key = ?"));
    query.addBindValue(key);
    return query.exec() && query.next();
}

QString RoomBook::title(qint64 key) const {
    if (!open_) return QString();
    QSqlQuery query(QSqlDatabase::database(connection_));
    query.prepare(QStringLiteral("SELECT title FROM rooms WHERE room_key = ?"));
    query.addBindValue(key);
    if (query.exec() && query.next()) return query.value(0).toString();
    return QString();
}

bool RoomBook::hasLink(qint64 from, qint64 to) const {
    if (!open_) return false;
    QSqlQuery query(QSqlDatabase::database(connection_));
    query.prepare(QStringLiteral("SELECT 1 FROM edges WHERE from_key = ? AND to_key = ?"));
    query.addBindValue(from);
    query.addBindValue(to);
    return query.exec() && query.next();
}

RoomInfo RoomBook::room(qint64 key) const {
    RoomInfo info;
    if (!open_) return info;
    QSqlDatabase database = QSqlDatabase::database(connection_);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT title FROM rooms WHERE room_key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next()) return info;
    info.key = key;
    info.title = query.value(0).toString();
    QSqlQuery tags(database);
    tags.prepare(QStringLiteral("SELECT tag FROM room_tags WHERE room_key = ? ORDER BY ordinal"));
    tags.addBindValue(key);
    if (tags.exec()) {
        while (tags.next()) info.tags << tags.value(0).toString();
    }
    QSqlQuery edges(database);
    edges.prepare(QStringLiteral(
        "SELECT to_key,action_kind,action_payload,conditions FROM edges "
        "WHERE from_key = ? ORDER BY to_key"));
    edges.addBindValue(key);
    if (edges.exec()) {
        while (edges.next()) {
            RoomExit exit;
            exit.to = edges.value(0).toLongLong();
            exit.kind = edges.value(1).toString();
            const QJsonObject payload =
                QJsonDocument::fromJson(edges.value(2).toString().toUtf8()).object();
            exit.benched = exit.kind == QStringLiteral("unsupported");
            exit.command = exit.benched ? QString() : commandWords(exit.kind, payload);
            const QString conditions = edges.value(3).toString();
            if (!conditions.isEmpty()) {
                for (const QJsonValue& value : QJsonDocument::fromJson(conditions.toUtf8()).array())
                    exit.requires << requirementWords(value.toObject());
            }
            info.exits << exit;
        }
    }
    return info;
}

QList<RoomInfo> RoomBook::search(const QString& text, int limit) const {
    QList<RoomInfo> found;
    if (!open_) return found;
    const QString wanted = text.trimmed();
    if (wanted.isEmpty()) return found;
    QSqlQuery query(QSqlDatabase::database(connection_));
    bool numeric = false;
    wanted.toLongLong(&numeric);
    if (numeric) {
        query.prepare(QStringLiteral(
            "SELECT room_key,title FROM rooms WHERE CAST(room_key AS TEXT) LIKE ? "
            "ORDER BY room_key LIMIT ?"));
        query.addBindValue(wanted + QLatin1Char('%'));
    } else {
        query.prepare(QStringLiteral(
            "SELECT room_key,title FROM rooms WHERE title LIKE ? "
            "ORDER BY title, room_key LIMIT ?"));
        query.addBindValue(QLatin1Char('%') + wanted + QLatin1Char('%'));
    }
    query.addBindValue(limit);
    if (query.exec()) {
        while (query.next()) {
            RoomInfo info;
            info.key = query.value(0).toLongLong();
            info.title = query.value(1).toString();
            found << info;
        }
    }
    return found;
}

// ---------------------------------------------------------------- word helpers

QString plainTitle(const QString& title) {
    QString plain = title.trimmed();
    while (plain.startsWith(QLatin1Char('[')) && plain.endsWith(QLatin1Char(']')))
        plain = plain.mid(1, plain.size() - 2).trimmed();
    return plain;
}

// Mirrors the walker's travelCommandText: the pack keeps the words after
// the verb for go/climb/say and the whole command for interact.
QString commandWords(const QString& kind, const QJsonObject& payload) {
    const QString text = payload.value(QStringLiteral("text")).toString();
    if (kind == QStringLiteral("direction"))
        return payload.value(QStringLiteral("direction")).toString();
    if (kind == QStringLiteral("go"))
        return QStringLiteral("go ") + text;
    if (kind == QStringLiteral("climb"))
        return text == QStringLiteral("climb") ? text : QStringLiteral("climb ") + text;
    if (kind == QStringLiteral("say"))
        return QStringLiteral("say ") + text;
    if (kind == QStringLiteral("wait"))
        return QStringLiteral("wait %1 s").arg(
            payload.value(QStringLiteral("wait_ms")).toDouble() / 1000.0);
    if (kind == QStringLiteral("procedure"))
        return QStringLiteral("crossing: ") + payload.value(QStringLiteral("text")).toString();
    if (kind == QStringLiteral("compound")) {
        QStringList steps;
        for (const QJsonValue& value : payload.value(QStringLiteral("steps")).toArray()) {
            const QJsonObject step = value.toObject();
            steps << commandWords(step.value(QStringLiteral("kind")).toString(), step);
        }
        return steps.join(QStringLiteral("; "));
    }
    if (kind == QStringLiteral("unsupported"))
        return QStringLiteral("(benched: %1)").arg(payload.value(QStringLiteral("text")).toString());
    return payload.value(QStringLiteral("text")).toString();
}

QString requirementWords(const QJsonObject& condition) {
    const QString kind = condition.value(QStringLiteral("kind")).toString();
    const QString key = condition.value(QStringLiteral("key")).toString();
    const QString value = condition.value(QStringLiteral("value")).toVariant().toString();
    if (kind == QStringLiteral("at_least"))
        return QStringLiteral("%1 at least %2").arg(key, value);
    return QStringLiteral("%1 is %2").arg(key, value);
}

QString reverseCommand(const QString& command) {
    static const QHash<QString, QString> pairs = {
        {QStringLiteral("north"), QStringLiteral("south")},
        {QStringLiteral("south"), QStringLiteral("north")},
        {QStringLiteral("east"), QStringLiteral("west")},
        {QStringLiteral("west"), QStringLiteral("east")},
        {QStringLiteral("northeast"), QStringLiteral("southwest")},
        {QStringLiteral("southwest"), QStringLiteral("northeast")},
        {QStringLiteral("northwest"), QStringLiteral("southeast")},
        {QStringLiteral("southeast"), QStringLiteral("northwest")},
        {QStringLiteral("up"), QStringLiteral("down")},
        {QStringLiteral("down"), QStringLiteral("up")},
        // The short forms Brachius types.
        {QStringLiteral("n"), QStringLiteral("south")},
        {QStringLiteral("s"), QStringLiteral("north")},
        {QStringLiteral("e"), QStringLiteral("west")},
        {QStringLiteral("w"), QStringLiteral("east")},
        {QStringLiteral("ne"), QStringLiteral("southwest")},
        {QStringLiteral("sw"), QStringLiteral("northeast")},
        {QStringLiteral("nw"), QStringLiteral("southeast")},
        {QStringLiteral("se"), QStringLiteral("northwest")},
        {QStringLiteral("u"), QStringLiteral("down")},
        {QStringLiteral("d"), QStringLiteral("up")},
    };
    return pairs.value(command.trimmed().toLower());
}

QString reasonWords(int reason, const QString& matchedText) {
    // TravelExecutionReason: 6 CommandFailure, 7 Timeout, 8 WrongRoom,
    // 9 CrossingUnavailable, 10 Interrupted, 11 Disconnected, 12 Cancelled.
    switch (reason) {
    case 6:
        return matchedText.isEmpty()
            ? QStringLiteral("the game refused the command: the map's command is wrong here")
            : QStringLiteral("the game answered \"%1\": the map's command is wrong here")
                  .arg(matchedText);
    case 7:
        return QStringLiteral("no room arrived within 15 seconds: a slow passage, "
                              "a hidden wait, or a command the game ignored");
    case 8:
        return QStringLiteral("the move ended in a different room than the map says");
    case 9:
        return matchedText.isEmpty()
            ? QStringLiteral("the crossing could not be used (fare, citizenship, skill)")
            : QStringLiteral("the crossing could not be used: \"%1\"").arg(matchedText);
    case 10: return QStringLiteral("the walk was interrupted");
    case 11: return QStringLiteral("the connection dropped during the walk");
    case 12: return QStringLiteral("the walk was cancelled");
    case 5: return QStringLiteral("the map holds a benched link here");
    default: return QStringLiteral("the walk stopped (reason %1)").arg(reason);
    }
}

// ---------------------------------------------------------------- problems

QList<MapProblem> readProblems(const QString& issuesPath,
                               const QJsonArray& decisions, QString* why) {
    QList<MapProblem> problems;
    QFile file(issuesPath);
    if (issuesPath.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        if (why) *why = QStringLiteral("the failure capture was not found (%1)")
                            .arg(issuesPath.isEmpty() ? QStringLiteral("no logs folder") : issuesPath);
        return problems;
    }
    QHash<QString, QString> decidedAt;
    for (const QJsonValue& value : decisions) {
        const QJsonObject decision = value.toObject();
        const QString key = QStringLiteral("%1>%2")
            .arg(static_cast<qint64>(decision.value(QStringLiteral("from")).toDouble()))
            .arg(static_cast<qint64>(decision.value(QStringLiteral("to")).toDouble()));
        const QString at = decision.value(QStringLiteral("at")).toString();
        if (at > decidedAt.value(key)) decidedAt.insert(key, at);
    }
    QHash<QString, int> index;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QJsonObject issue = QJsonDocument::fromJson(line).object();
        if (issue.isEmpty()) continue;
        const qint64 from = static_cast<qint64>(issue.value(QStringLiteral("from")).toDouble(-1));
        const qint64 to = static_cast<qint64>(issue.value(QStringLiteral("to")).toDouble(-1));
        if (from < 0 || to < 0) continue;
        const QString stamp = issue.value(QStringLiteral("ts")).toString();
        const QString key = QStringLiteral("%1>%2").arg(from).arg(to);
        if (decidedAt.contains(key) && stamp <= decidedAt.value(key)) continue;
        int at = index.value(key, -1);
        if (at < 0) {
            MapProblem fresh;
            fresh.from = from;
            fresh.to = to;
            fresh.firstSeen = stamp;
            problems << fresh;
            at = problems.size() - 1;
            index.insert(key, at);
        }
        MapProblem& problem = problems[at];
        ++problem.count;
        problem.lastSeen = stamp;
        problem.command = issue.value(QStringLiteral("command")).toString();
        problem.reason = issue.value(QStringLiteral("reason")).toInt();
        problem.matchedText = issue.value(QStringLiteral("matched_text")).toString();
        problem.diagnostic = issue.value(QStringLiteral("diagnostic")).toString();
        const QString character = issue.value(QStringLiteral("character")).toString();
        if (!character.isEmpty() && !problem.characters.contains(character))
            problem.characters << character;
    }
    std::sort(problems.begin(), problems.end(),
              [](const MapProblem& a, const MapProblem& b) {
                  if (a.count != b.count) return a.count > b.count;
                  return a.lastSeen > b.lastSeen;
              });
    return problems;
}

// ------------------------------------------------------------------ walks

QList<WalkRow> readWalks(const QString& automapPath, const QJsonArray& walksDone,
                         QString* why) {
    QList<WalkRow> rows;
    QFile file(automapPath);
    if (automapPath.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        if (why) *why = QStringLiteral("no recorded walks yet (type .automap in the game, "
                                       "walk, then .automap stop)");
        return rows;
    }
    QSet<QString> done;
    for (const QJsonValue& value : walksDone)
        done.insert(value.toObject().value(QStringLiteral("walk")).toString());
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty()) continue;
        const QJsonObject record = QJsonDocument::fromJson(line).object();
        if (record.value(QStringLiteral("kind")).toString() != QStringLiteral("move")) continue;
        WalkRow row;
        row.when = record.value(QStringLiteral("ts")).toString();
        row.character = record.value(QStringLiteral("character")).toString();
        row.from = static_cast<qint64>(record.value(QStringLiteral("from")).toDouble(-1));
        row.to = static_cast<qint64>(record.value(QStringLiteral("to")).toDouble(-1));
        row.title = record.value(QStringLiteral("title")).toString();
        for (const QJsonValue& exit : record.value(QStringLiteral("exits")).toArray())
            row.exits << exit.toString();
        for (const QJsonValue& command : record.value(QStringLiteral("commands")).toArray())
            row.commands << command.toString();
        row.darkSteps = record.value(QStringLiteral("dark_steps")).toInt();
        row.id = QStringLiteral("%1|%2|%3").arg(row.when).arg(row.from).arg(row.to);
        if (row.to <= 0 || row.commands.isEmpty() || done.contains(row.id)) continue;
        rows << row;
    }
    return rows;
}

namespace {

// A command that moves the character: a direction word (long or short)
// or one of the verbs a map link may start with.
bool isMoveCommand(const QString& text) {
    const QString command = text.trimmed().toLower();
    static const QStringList moveVerbs = {
        QStringLiteral("north"), QStringLiteral("south"), QStringLiteral("east"),
        QStringLiteral("west"), QStringLiteral("northeast"), QStringLiteral("northwest"),
        QStringLiteral("southeast"), QStringLiteral("southwest"), QStringLiteral("up"),
        QStringLiteral("down"), QStringLiteral("out"), QStringLiteral("n"), QStringLiteral("s"),
        QStringLiteral("e"), QStringLiteral("w"), QStringLiteral("ne"), QStringLiteral("nw"),
        QStringLiteral("se"), QStringLiteral("sw"), QStringLiteral("u"), QStringLiteral("d"),
    };
    if (moveVerbs.contains(command)) return true;
    for (const QString& verb : { QStringLiteral("go "), QStringLiteral("climb"),
                                 QStringLiteral("swim"), QStringLiteral("jump"),
                                 QStringLiteral("crawl"), QStringLiteral("enter") }) {
        if (command.startsWith(verb)) return true;
    }
    return false;
}

// A command that opens the way for the move after it (search; go hidden
// entrance). Part of the link, never dropped.
bool isWayCommand(const QString& text) {
    const QString command = text.trimmed().toLower();
    for (const QString& verb : { QStringLiteral("search"), QStringLiteral("open"),
                                 QStringLiteral("push"), QStringLiteral("pull"),
                                 QStringLiteral("knock"), QStringLiteral("unlock"),
                                 QStringLiteral("pry"), QStringLiteral("dig") }) {
        if (command == verb || command.startsWith(verb + QLatin1Char(' '))) return true;
    }
    return false;
}

QStringList trimmedCommands(const WalkRow& row) {
    QStringList commands;
    for (const QString& command : row.commands) {
        const QString trimmed = command.trimmed();
        if (!trimmed.isEmpty()) commands << trimmed;
    }
    return commands;
}

int lastMoveIndex(const QStringList& commands) {
    for (int i = commands.size() - 1; i >= 0; --i)
        if (isMoveCommand(commands.at(i))) return i;
    return -1;
}

} // namespace

bool walkLooksLikeDarkRoom(const WalkRow& row) {
    if (row.darkSteps <= 0 || row.commands.isEmpty()) return false;
    return !isMoveCommand(row.commands.last());
}

QString walkCommand(const WalkRow& row) {
    return trimmedCommands(row).join(QStringLiteral("; "));
}

QString walkLightWord(const WalkRow& row) {
    if (!walkLooksLikeDarkRoom(row)) return QString();
    const QStringList commands = trimmedCommands(row);
    const int move = lastMoveIndex(commands);
    // The first thing typed after the move is the light going on ("rub my
    // orb", "light my lantern"); its last word names the light.
    for (int i = move + 1; i < commands.size(); ++i) {
        const QString command = commands.at(i).toLower();
        if (command == QStringLiteral("l") || command == QStringLiteral("look")) continue;
        const QStringList words = command.split(QLatin1Char(' '), QString::SkipEmptyParts);
        return words.isEmpty() ? QString() : words.last();
    }
    return QString();
}

QString walkMoveCommand(const WalkRow& row, const WalkRow* previous) {
    QStringList commands = trimmedCommands(row);
    const int move = lastMoveIndex(commands);
    if (move < 0) return QString();
    // Everything after the last move was typed after arriving: the light
    // going on, the look. Not part of the way in.
    commands = commands.mid(0, move + 1);
    // Coming out of a dark room, the first thing typed is the light going
    // off, named by the same word the light was lit with.
    const QString lightWord = previous ? walkLightWord(*previous) : QString();
    while (commands.size() > 1 && !lightWord.isEmpty()
           && !isMoveCommand(commands.first()) && !isWayCommand(commands.first())
           && commands.first().toLower().split(QLatin1Char(' '), QString::SkipEmptyParts)
                  .contains(lightWord)) {
        commands.removeFirst();
    }
    // What is left must all be the way in; anything else needs a look.
    for (const QString& command : commands)
        if (!isMoveCommand(command) && !isWayCommand(command)) return QString();
    return commands.join(QStringLiteral("; "));
}

// ------------------------------------------------------------ requirements

QJsonArray requirementsToJson(const QList<LinkRequirement>& requirements) {
    QJsonArray array;
    for (const LinkRequirement& requirement : requirements) {
        if (requirement.key.trimmed().isEmpty() || requirement.value.trimmed().isEmpty())
            continue;
        QJsonObject condition;
        condition.insert(QStringLiteral("kind"),
                         requirement.kind == QStringLiteral("equals")
                             ? QStringLiteral("equals") : QStringLiteral("at_least"));
        condition.insert(QStringLiteral("key"), requirement.key.trimmed().toLower()
                                                     .replace(QLatin1Char(' '), QLatin1Char('_')));
        condition.insert(QStringLiteral("value"), requirement.value.trimmed());
        array.append(condition);
    }
    return array;
}

bool parseRequirementWords(const QString& text, LinkRequirement* requirement) {
    static const QRegularExpression atLeast(
        QStringLiteral("^\\s*([A-Za-z][A-Za-z _'-]*?)\\s+at least\\s+(\\d+)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression equals(
        QStringLiteral("^\\s*([A-Za-z][A-Za-z _'-]*?)\\s+is\\s+(\\S.*?)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch match = atLeast.match(text);
    if (match.hasMatch()) {
        requirement->kind = QStringLiteral("at_least");
        requirement->key = match.captured(1).trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('_'));
        requirement->value = match.captured(2);
        return true;
    }
    match = equals.match(text);
    if (match.hasMatch()) {
        requirement->kind = QStringLiteral("equals");
        requirement->key = match.captured(1).trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('_'));
        requirement->value = match.captured(2).trimmed();
        return true;
    }
    return false;
}

QString requirementToWords(const LinkRequirement& requirement) {
    QJsonObject condition;
    condition.insert(QStringLiteral("kind"), requirement.kind);
    condition.insert(QStringLiteral("key"), requirement.key);
    condition.insert(QStringLiteral("value"), requirement.value);
    return requirementWords(condition);
}

QList<LinkRequirement> requirementsFromJson(const QJsonArray& conditions) {
    QList<LinkRequirement> requirements;
    for (const QJsonValue& value : conditions) {
        const QJsonObject condition = value.toObject();
        LinkRequirement requirement;
        requirement.kind = condition.value(QStringLiteral("kind")).toString();
        requirement.key = condition.value(QStringLiteral("key")).toString();
        requirement.value = condition.value(QStringLiteral("value")).toVariant().toString();
        if (!requirement.key.isEmpty()) requirements << requirement;
    }
    return requirements;
}

// ---------------------------------------------------------------- crossings

namespace {

QString yamlQuoted(const QString& text) {
    QString out = text;
    out.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    out.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + out + QLatin1Char('"');
}

QStringList splitLines(const QString& text) {
    QStringList lines;
    for (const QString& line : text.split(QRegularExpression(QStringLiteral("[\\n;]")))) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) lines << trimmed;
    }
    return lines;
}

} // namespace

QStringList crossingTemplateNames() {
    return QStringList() << QStringLiteral("ferry") << QStringLiteral("search")
                         << QStringLiteral("gate") << QStringLiteral("timed");
}

QString crossingTemplateLabel(const QString& templateName) {
    if (templateName == QStringLiteral("ferry")) return QStringLiteral("Ferry or barge (board, wait for the ride, get off)");
    if (templateName == QStringLiteral("search")) return QStringLiteral("Search, then go (a hidden or opened way)");
    if (templateName == QStringLiteral("gate")) return QStringLiteral("Gate, guard or toll (a line that lets you pass, one that refuses)");
    if (templateName == QStringLiteral("timed")) return QStringLiteral("Slow passage (swim, climb, crawl: wait for the arrival line)");
    return templateName;
}

QList<CrossingField> crossingFields(const QString& templateName) {
    QList<CrossingField> fields;
    auto add = [&fields](const QString& key, const QString& label, const QString& help,
                         const QString& fallback, bool required) {
        CrossingField field;
        field.key = key;
        field.label = label;
        field.help = help;
        field.fallback = fallback;
        field.required = required;
        fields << field;
    };
    if (templateName == QStringLiteral("ferry")) {
        add(QStringLiteral("board"), QStringLiteral("Board command"),
            QStringLiteral("what you type at the dock, like go ferry or climb gangplank"),
            QStringLiteral("go ferry"), true);
        add(QStringLiteral("boarded"), QStringLiteral("Game line when you are aboard"),
            QStringLiteral("a piece of the line, like The Captain gives you a little nod; one per line"),
            QString(), false);
        add(QStringLiteral("missed"), QStringLiteral("Game line when the boat is away"),
            QStringLiteral("a piece of the line the game prints when you must wait, like ferry has just pulled away; one per line"),
            QString(), false);
        add(QStringLiteral("coming"), QStringLiteral("Game line when the boat pulls in"),
            QStringLiteral("what the game prints when the boat arrives at the dock, like pulls into the dock; one per line"),
            QStringLiteral("pulls into the dock"), false);
        add(QStringLiteral("docked"), QStringLiteral("Game line when the ride is over"),
            QStringLiteral("what the game prints when the boat docks on the far side, like reaches the dock and its crew ties the ferry off; one per line"),
            QString(), true);
        add(QStringLiteral("exit"), QStringLiteral("Exit command"),
            QStringLiteral("what gets you off, like go dock"), QStringLiteral("go dock"), true);
        add(QStringLiteral("auto"), QStringLiteral("The game puts you off by itself (yes/no)"),
            QStringLiteral("yes when the boat drops you on the dock without a command"), QStringLiteral("no"), true);
        add(QStringLiteral("wait"), QStringLiteral("Longest wait, minutes"),
            QStringLiteral("how long to wait for the boat or the ride before giving up"), QStringLiteral("5"), true);
    } else if (templateName == QStringLiteral("search")) {
        add(QStringLiteral("first"), QStringLiteral("First command"),
            QStringLiteral("the command that opens the way, like search or open armoire"), QStringLiteral("search"), true);
        add(QStringLiteral("opened"), QStringLiteral("Game line when the way is open"),
            QStringLiteral("a piece of the line, like revealing a secret tunnel; one per line; blank = go on after the command"),
            QString(), false);
        add(QStringLiteral("go"), QStringLiteral("Move command"),
            QStringLiteral("the move itself, like go hidden entrance"), QString(), true);
    } else if (templateName == QStringLiteral("gate")) {
        add(QStringLiteral("command"), QStringLiteral("Move command"),
            QStringLiteral("like go gate"), QStringLiteral("go gate"), true);
        add(QStringLiteral("pass"), QStringLiteral("Game line when you pass"),
            QStringLiteral("a piece of the line, like You pass; one per line"), QString(), true);
        add(QStringLiteral("refused"), QStringLiteral("Game line when you are refused"),
            QStringLiteral("a piece of the line, like Sorry, you're not a citizen; one per line"), QString(), false);
        add(QStringLiteral("reason"), QStringLiteral("Why it refuses"),
            QStringLiteral("one word for the report: citizenship, fare, guild"), QStringLiteral("refused"), false);
        add(QStringLiteral("second"), QStringLiteral("Second try command"),
            QStringLiteral("what to send when the first answer asks for it, like knock gate; blank = none"), QString(), false);
        add(QStringLiteral("second_when"), QStringLiteral("Game line that asks for the second try"),
            QStringLiteral("a piece of the line, like KNOCK"), QString(), false);
    } else if (templateName == QStringLiteral("timed")) {
        add(QStringLiteral("command"), QStringLiteral("Move command"),
            QStringLiteral("like go gap or swim east"), QString(), true);
        add(QStringLiteral("arrived"), QStringLiteral("Game line when you arrive"),
            QStringLiteral("a piece of the line the game prints when the passage is over; one per line"), QString(), true);
        add(QStringLiteral("wait"), QStringLiteral("Longest wait, seconds"),
            QStringLiteral("how long the passage can take before giving up"), QStringLiteral("120"), true);
    }
    return fields;
}

QString crossingNameFromWords(const QString& words) {
    QString name;
    for (const QChar& ch : words.trimmed().toLower()) {
        if (ch.isLetterOrNumber()) name += ch;
        else if (!name.isEmpty() && !name.endsWith(QLatin1Char('-'))) name += QLatin1Char('-');
    }
    while (name.endsWith(QLatin1Char('-'))) name.chop(1);
    return name;
}

QString crossingDraftProblem(const CrossingDraft& draft) {
    if (!crossingTemplateNames().contains(draft.templateName)) return QStringLiteral("pick a kind of crossing");
    if (draft.name.isEmpty() || crossingNameFromWords(draft.name) != draft.name)
        return QStringLiteral("the name needs letters, numbers and dashes only, like shard-ferry-north");
    if (draft.from <= 0 || draft.to <= 0) return QStringLiteral("the from and to rooms need numbers");
    for (const CrossingField& field : crossingFields(draft.templateName)) {
        if (field.required && draft.values.value(field.key).trimmed().isEmpty())
            return QStringLiteral("%1 is needed").arg(field.label);
    }
    return QString();
}

QString renderCrossing(const CrossingDraft& draft, const QString& when) {
    auto value = [&draft](const QString& key) { return draft.values.value(key).trimmed(); };
    QStringList out;
    out << QStringLiteral("  # Made in the Data Editor %1: room %2 -> %3 (%4).")
               .arg(when).arg(draft.from).arg(draft.to).arg(crossingTemplateLabel(draft.templateName));
    out << QStringLiteral("  - name: %1").arg(draft.name);
    auto matchers = [](const QString& text, const QString& indent, const QString& outcomeText) {
        QStringList lines;
        for (const QString& piece : splitLines(text))
            lines << QStringLiteral("%1- { kind: fragment, text: %2%3 }")
                      .arg(indent, yamlQuoted(piece), outcomeText);
        return lines;
    };
    if (draft.templateName == QStringLiteral("ferry")) {
        const int waitMs = qMax(1, value(QStringLiteral("wait")).toInt()) * 60000;
        const bool autoOff = value(QStringLiteral("auto")).toLower().startsWith(QLatin1Char('y'));
        const QString arrive = QStringLiteral(
            "- arrive: { timeout_ms: 15000, fresh: true, auto_disembark: %1, manual_exit: %2 }")
            .arg(autoOff ? QStringLiteral("true") : QStringLiteral("false"))
            .arg(yamlQuoted(value(QStringLiteral("exit"))));
        out << QStringLiteral("    maximum_restarts: 5");
        out << QStringLiteral("    steps:");
        out << QStringLiteral("      - send: %1").arg(yamlQuoted(value(QStringLiteral("board"))));
        if (value(QStringLiteral("boarded")).isEmpty()) {
            // Only the shapes seen live: with no "aboard" line to branch
            // on, the ride follows the board command directly.
            out << QStringLiteral("      - wait_for:");
            out << QStringLiteral("          any:");
            out << matchers(value(QStringLiteral("docked")), QStringLiteral("            "), QString());
            out << QStringLiteral("          timeout_ms: %1").arg(waitMs);
            out << QStringLiteral("      ") + arrive;
        } else {
            const bool await = !value(QStringLiteral("missed")).isEmpty();
            out << QStringLiteral("      - expect:");
            out << matchers(value(QStringLiteral("boarded")), QStringLiteral("          "),
                            QStringLiteral(", outcome: branch, branch: ride"));
            if (await)
                out << matchers(value(QStringLiteral("missed")), QStringLiteral("          "),
                                QStringLiteral(", outcome: branch, branch: await"));
            out << QStringLiteral("    branches:");
            if (await) {
                out << QStringLiteral("      await:");
                out << QStringLiteral("        steps:");
                out << QStringLiteral("          - wait_for:");
                out << QStringLiteral("              any:");
                out << matchers(value(QStringLiteral("coming")).isEmpty()
                                    ? QStringLiteral("pulls into the dock\npulls up to the dock")
                                    : value(QStringLiteral("coming")),
                                QStringLiteral("                "), QString());
                out << QStringLiteral("              timeout_ms: %1").arg(waitMs);
                out << QStringLiteral("          - restart: true");
            }
            out << QStringLiteral("      ride:");
            out << QStringLiteral("        steps:");
            out << QStringLiteral("          - wait_for:");
            out << QStringLiteral("              any:");
            out << matchers(value(QStringLiteral("docked")), QStringLiteral("                "), QString());
            out << QStringLiteral("              timeout_ms: %1").arg(waitMs);
            out << QStringLiteral("          ") + arrive;
        }
    } else if (draft.templateName == QStringLiteral("search")) {
        out << QStringLiteral("    steps:");
        out << QStringLiteral("      - send: %1").arg(yamlQuoted(value(QStringLiteral("first"))));
        if (!value(QStringLiteral("opened")).isEmpty()) {
            out << QStringLiteral("      - expect:");
            out << matchers(value(QStringLiteral("opened")), QStringLiteral("          "),
                            QStringLiteral(", outcome: proceed"));
            out << QStringLiteral("        on_timeout: { outcome: proceed }");
        }
        out << QStringLiteral("      - send: %1").arg(yamlQuoted(value(QStringLiteral("go"))));
        out << QStringLiteral("      - arrive: { timeout_ms: 30000 }");
    } else if (draft.templateName == QStringLiteral("gate")) {
        const bool second = !value(QStringLiteral("second")).isEmpty()
                            && !value(QStringLiteral("second_when")).isEmpty();
        out << QStringLiteral("    steps:");
        out << QStringLiteral("      - send: %1").arg(yamlQuoted(value(QStringLiteral("command"))));
        out << QStringLiteral("      - expect:");
        out << matchers(value(QStringLiteral("pass")), QStringLiteral("          "),
                        QStringLiteral(", outcome: proceed"));
        if (!value(QStringLiteral("refused")).isEmpty())
            out << matchers(value(QStringLiteral("refused")), QStringLiteral("          "),
                            QStringLiteral(", outcome: unavailable, reason: %1")
                                .arg(crossingNameFromWords(value(QStringLiteral("reason"))).isEmpty()
                                         ? QStringLiteral("refused")
                                         : crossingNameFromWords(value(QStringLiteral("reason")))));
        if (second)
            out << matchers(value(QStringLiteral("second_when")), QStringLiteral("          "),
                            QStringLiteral(", outcome: branch, branch: second"));
        out << QStringLiteral("      - arrive: {}");
        if (second) {
            out << QStringLiteral("    branches:");
            out << QStringLiteral("      second:");
            out << QStringLiteral("        steps:");
            out << QStringLiteral("          - send: %1").arg(yamlQuoted(value(QStringLiteral("second"))));
            out << QStringLiteral("          - expect:");
            out << matchers(value(QStringLiteral("pass")), QStringLiteral("              "),
                            QStringLiteral(", outcome: proceed"));
            if (!value(QStringLiteral("refused")).isEmpty())
                out << matchers(value(QStringLiteral("refused")), QStringLiteral("              "),
                                QStringLiteral(", outcome: unavailable, reason: %1")
                                    .arg(crossingNameFromWords(value(QStringLiteral("reason"))).isEmpty()
                                             ? QStringLiteral("refused")
                                             : crossingNameFromWords(value(QStringLiteral("reason")))));
            out << QStringLiteral("            on_room_change: proceed");
            out << QStringLiteral("          - arrive: { timeout_ms: 30000 }");
        }
    } else if (draft.templateName == QStringLiteral("timed")) {
        const int waitMs = qMax(5, value(QStringLiteral("wait")).toInt()) * 1000;
        out << QStringLiteral("    steps:");
        out << QStringLiteral("      - send: %1").arg(yamlQuoted(value(QStringLiteral("command"))));
        out << QStringLiteral("      - wait_for:");
        out << QStringLiteral("          any:");
        out << matchers(value(QStringLiteral("arrived")), QStringLiteral("            "), QString());
        out << QStringLiteral("          timeout_ms: %1").arg(waitMs);
        out << QStringLiteral("      - arrive: { timeout_ms: 20000, fresh: true }");
    }
    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QStringList MapEdits::crossingNames() const {
    QStringList names;
    static const QRegularExpression nameLine(QStringLiteral("^\\s*-\\s*name:\\s*([A-Za-z0-9_-]+)\\s*$"));
    for (const QByteArray& raw : crossingsText_.split('\n')) {
        const QRegularExpressionMatch match = nameLine.match(QString::fromUtf8(raw).trimmed());
        if (match.hasMatch()) names << match.captured(1);
    }
    return names;
}

bool MapEdits::crossingExists(const QString& name) const {
    return crossingNames().contains(name);
}

bool MapEdits::addCrossing(const CrossingDraft& draft, const QString& when,
                           bool linkExists, QString* why) {
    const QString problem = crossingDraftProblem(draft);
    if (!problem.isEmpty()) {
        if (why) *why = problem;
        return false;
    }
    if (crossingExists(draft.name)) {
        if (why) *why = QStringLiteral("a crossing named %1 already exists; pick another name").arg(draft.name);
        return false;
    }
    if (crossingsText_.isEmpty() || !crossingsText_.contains("procedures:")) {
        if (why) *why = QStringLiteral("the crossings file has no procedures: list; nothing was added");
        return false;
    }
    const bool crlf = crossingsText_.contains("\r\n");
    QByteArray block = renderCrossing(draft, when).toUtf8();
    if (crlf) block.replace("\n", "\r\n");
    if (!crossingsText_.endsWith('\n')) crossingsText_ += crlf ? "\r\n" : "\n";
    crossingsText_ += crlf ? "\r\n" : "\n";
    crossingsText_ += block;
    crossingsChanged_ = true;
    QJsonObject entry;
    entry.insert(QStringLiteral("from"), static_cast<double>(draft.from));
    entry.insert(QStringLiteral("to"), static_cast<double>(draft.to));
    if (!linkExists) entry.insert(QStringLiteral("add"), true);
    entry.insert(QStringLiteral("procedure"), draft.name);
    entry.insert(QStringLiteral("cost_ms"),
                 draft.templateName == QStringLiteral("ferry") ? 240000 : 30000);
    entry.insert(QStringLiteral("note"), QStringLiteral("Data Editor %1: %2 crossing")
                                             .arg(when, draft.templateName));
    putHandEntry(entry);
    changes_ << QStringLiteral("crossing %1 (%2 -> %3)").arg(draft.name).arg(draft.from).arg(draft.to);
    return true;
}

SaveOutcome MapEdits::saveCrossings(const SaveOptions& options, const QDateTime& now) {
    SaveOutcome outcome;
    if (!crossingsChanged_) {
        outcome.ok = true;
        outcome.nothingToSave = true;
        return outcome;
    }
    {
        QFile current(crossingsPath);
        if (current.exists() && current.open(QIODevice::ReadOnly)
            && current.readAll() != crossingsOriginal_) {
            outcome.error = QStringLiteral(
                "travel-crossings.yaml was changed by something else since it was opened "
                "here. Nothing was written. Reload, then make the change again.");
            return outcome;
        }
    }
    const QFileInfo info(crossingsPath);
    QDir backups(options.backupDirectory);
    bool backedUp = false;
    if (!options.backupDirectory.isEmpty() && backups.mkpath(QStringLiteral("."))) {
        const QString target = backups.filePath(
            info.completeBaseName() + QLatin1Char('-')
            + now.toString(QStringLiteral("yyyyMMdd-HHmmss")) + QLatin1Char('.') + info.suffix());
        QFile backup(target);
        if (backup.open(QIODevice::WriteOnly)
            && backup.write(crossingsOriginal_) == crossingsOriginal_.size()) {
            backup.close();
            outcome.backupPath = target;
            backedUp = true;
        }
    }
    if (!backedUp && !options.allowWithoutBackup) {
        outcome.backupFailed = true;
        outcome.error = QStringLiteral("a backup copy could not be written to %1. Nothing was written.")
            .arg(QDir::toNativeSeparators(options.backupDirectory));
        return outcome;
    }
    QSaveFile out(crossingsPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(crossingsText_) != crossingsText_.size()
        || !out.commit()) {
        outcome.error = QStringLiteral("travel-crossings.yaml could not be written: %1").arg(out.errorString());
        return outcome;
    }
    crossingsOriginal_ = crossingsText_;
    crossingsChanged_ = false;
    outcome.ok = true;
    return outcome;
}

// ---------------------------------------------------------------- MapEdits

bool MapEdits::loadFile(JsonFile* file, const QString& path, QString* why,
                        const QJsonObject& fresh) {
    file->path = path;
    file->changed = false;
    file->original.clear();
    file->doc = fresh;
    QFile source(path);
    if (!source.exists()) return true;       // written fresh on the first save
    if (!source.open(QIODevice::ReadOnly)) {
        if (why) *why = QStringLiteral("%1 could not be read").arg(path);
        return false;
    }
    file->original = source.readAll();
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file->original, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        if (why) *why = QStringLiteral("%1 is not readable JSON: %2")
                            .arg(path, error.errorString());
        return false;
    }
    file->doc = document.object();
    return true;
}

bool MapEdits::load(const QString& dataDirectory, QString* why) {
    changes_.clear();
    const QDir data(dataDirectory);
    handPath = data.filePath(QStringLiteral("travel-edge-overrides.json"));
    supplementPath = data.filePath(QStringLiteral("travel-map-supplement.json"));
    decisionsPath = data.filePath(QStringLiteral("travel-map-decisions.json"));
    issuesBenchPath = data.filePath(QStringLiteral("travel-edge-overrides-issues.json"));
    QJsonObject freshHand;
    freshHand.insert(QStringLiteral("edges"), QJsonArray());
    QJsonObject freshSupplement;
    freshSupplement.insert(QStringLiteral("_readme"), QJsonArray()
        << QStringLiteral("Rooms and links the community map never had; written by")
        << QStringLiteral("map_learn_promote.rb and the Data Editor's Map page.")
        << QStringLiteral("Merged into the travel map at the lowest priority."));
    freshSupplement.insert(QStringLiteral("rooms"), QJsonArray());
    freshSupplement.insert(QStringLiteral("edges"), QJsonArray());
    QJsonObject freshDecisions;
    freshDecisions.insert(QStringLiteral("_readme"), QJsonArray()
        << QStringLiteral("What the Data Editor's Map page decided about each failing")
        << QStringLiteral("link (fix, bench, ignore, retry) and when. A failure older")
        << QStringLiteral("than the decision is not shown again."));
    freshDecisions.insert(QStringLiteral("decisions"), QJsonArray());
    QJsonObject freshBench;
    freshBench.insert(QStringLiteral("edges"), QJsonArray());
    if (!loadFile(&hand_, handPath, why, freshHand)) return false;
    if (!loadFile(&supplement_, supplementPath, why, freshSupplement)) return false;
    if (!loadFile(&decisionsFile_, decisionsPath, why, freshDecisions)) return false;
    if (!loadFile(&issuesBench_, issuesBenchPath, why, freshBench)) return false;
    decisions_ = decisionsFile_.doc.value(QStringLiteral("decisions")).toArray();
    crossingsPath = data.filePath(QStringLiteral("travel-crossings.yaml"));
    crossingsOriginal_.clear();
    crossingsText_.clear();
    crossingsChanged_ = false;
    QFile crossings(crossingsPath);
    if (crossings.exists()) {
        if (!crossings.open(QIODevice::ReadOnly)) {
            if (why) *why = QStringLiteral("%1 could not be read").arg(crossingsPath);
            return false;
        }
        crossingsOriginal_ = crossings.readAll();
        crossingsText_ = crossingsOriginal_;
    }
    return true;
}

bool MapEdits::modified() const {
    return hand_.changed || supplement_.changed || decisionsFile_.changed
        || issuesBench_.changed || crossingsChanged_;
}

QStringList MapEdits::changes() const { return changes_; }

void MapEdits::decide(qint64 from, qint64 to, const QString& kind,
                      const QString& command, const QString& when) {
    QJsonObject decision;
    decision.insert(QStringLiteral("from"), static_cast<double>(from));
    decision.insert(QStringLiteral("to"), static_cast<double>(to));
    decision.insert(QStringLiteral("kind"), kind);
    if (!command.isEmpty()) decision.insert(QStringLiteral("command"), command);
    decision.insert(QStringLiteral("at"), when.isEmpty() ? isoNow() : when);
    // One decision per pair: the newest replaces the older.
    QJsonArray kept;
    for (const QJsonValue& value : decisions_) {
        const QJsonObject existing = value.toObject();
        if (static_cast<qint64>(existing.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(existing.value(QStringLiteral("to")).toDouble()) == to)
            continue;
        kept.append(existing);
    }
    kept.append(decision);
    decisions_ = kept;
    decisionsFile_.doc.insert(QStringLiteral("decisions"), decisions_);
    decisionsFile_.changed = true;
    changes_ << QStringLiteral("%1 %2 -> %3").arg(kind).arg(from).arg(to);
}

void MapEdits::markWalk(const QString& id, const QString& kind) {
    QJsonArray walks = decisionsFile_.doc.value(QStringLiteral("walks")).toArray();
    QJsonObject mark;
    mark.insert(QStringLiteral("walk"), id);
    mark.insert(QStringLiteral("kind"), kind);
    mark.insert(QStringLiteral("at"), isoNow());
    walks.append(mark);
    decisionsFile_.doc.insert(QStringLiteral("walks"), walks);
    decisionsFile_.changed = true;
    changes_ << QStringLiteral("walk %1 %2").arg(kind, id);
}

QJsonArray MapEdits::walksDone() const {
    return decisionsFile_.doc.value(QStringLiteral("walks")).toArray();
}

void MapEdits::replaceDecisions(const QJsonArray& decisions) {
    decisions_ = decisions;
    decisionsFile_.doc.insert(QStringLiteral("decisions"), decisions_);
    decisionsFile_.changed = true;
}

QString MapEdits::decisionFor(qint64 from, qint64 to) const {
    for (const QJsonValue& value : decisions_) {
        const QJsonObject decision = value.toObject();
        if (static_cast<qint64>(decision.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(decision.value(QStringLiteral("to")).toDouble()) == to)
            return decision.value(QStringLiteral("kind")).toString();
    }
    return QString();
}

void MapEdits::removeHandEntries(qint64 from, qint64 to) {
    QJsonArray kept;
    for (const QJsonValue& value : hand_.doc.value(QStringLiteral("edges")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to)
            continue;
        kept.append(entry);
    }
    hand_.doc.insert(QStringLiteral("edges"), kept);
}

void MapEdits::putHandEntry(const QJsonObject& entry) {
    const qint64 from = static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble());
    const qint64 to = static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble());
    removeHandEntries(from, to);
    QJsonArray edges = hand_.doc.value(QStringLiteral("edges")).toArray();
    edges.append(entry);
    hand_.doc.insert(QStringLiteral("edges"), edges);
    hand_.changed = true;
}

void MapEdits::fixLink(qint64 from, qint64 to, const QString& command,
                       const QList<LinkRequirement>& requirements,
                       const QString& note, bool packHasLink) {
    QJsonObject entry;
    entry.insert(QStringLiteral("from"), static_cast<double>(from));
    entry.insert(QStringLiteral("to"), static_cast<double>(to));
    if (!packHasLink) {
        entry.insert(QStringLiteral("add"), true);
        entry.insert(QStringLiteral("cost_ms"), 3000);
        // A supplement row for the same pair would be a second link.
        QJsonArray edges;
        for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
            const QJsonObject row = value.toObject();
            if (static_cast<qint64>(row.value(QStringLiteral("from")).toDouble()) == from
                && static_cast<qint64>(row.value(QStringLiteral("to")).toDouble()) == to) {
                supplement_.changed = true;
                continue;
            }
            edges.append(row);
        }
        supplement_.doc.insert(QStringLiteral("edges"), edges);
    }
    entry.insert(QStringLiteral("action"), command.trimmed());
    const QJsonArray conditions = requirementsToJson(requirements);
    if (!conditions.isEmpty()) entry.insert(QStringLiteral("conditions"), conditions);
    entry.insert(QStringLiteral("note"), note.isEmpty()
        ? QStringLiteral("Data Editor %1").arg(isoNow()) : note);
    putHandEntry(entry);
    changes_ << QStringLiteral("fix %1 -> %2: %3").arg(from).arg(to).arg(command.trimmed());
}

void MapEdits::fixLinkWithProcedure(qint64 from, qint64 to, const QString& procedure,
                                    const QList<LinkRequirement>& requirements,
                                    const QString& note) {
    QJsonObject entry;
    entry.insert(QStringLiteral("from"), static_cast<double>(from));
    entry.insert(QStringLiteral("to"), static_cast<double>(to));
    entry.insert(QStringLiteral("procedure"), procedure.trimmed());
    entry.insert(QStringLiteral("cost_ms"), 30000);
    const QJsonArray conditions = requirementsToJson(requirements);
    if (!conditions.isEmpty()) entry.insert(QStringLiteral("conditions"), conditions);
    entry.insert(QStringLiteral("note"), note.isEmpty()
        ? QStringLiteral("Data Editor %1").arg(isoNow()) : note);
    putHandEntry(entry);
    changes_ << QStringLiteral("crossing %1 -> %2: %3").arg(from).arg(to).arg(procedure.trimmed());
}

void MapEdits::addLink(qint64 from, qint64 to, const QString& command,
                       const QList<LinkRequirement>& requirements,
                       bool fromKnown, bool toKnown,
                       const QString& fromTitle, const QString& toTitle,
                       const QString& note) {
    const QJsonArray conditions = requirementsToJson(requirements);
    if (fromKnown && toKnown) {
        QJsonObject entry;
        entry.insert(QStringLiteral("from"), static_cast<double>(from));
        entry.insert(QStringLiteral("to"), static_cast<double>(to));
        entry.insert(QStringLiteral("add"), true);
        entry.insert(QStringLiteral("action"), command.trimmed());
        entry.insert(QStringLiteral("cost_ms"), 3000);
        if (!conditions.isEmpty()) entry.insert(QStringLiteral("conditions"), conditions);
        entry.insert(QStringLiteral("note"), note.isEmpty()
            ? QStringLiteral("Data Editor %1").arg(isoNow()) : note);
        putHandEntry(entry);
        changes_ << QStringLiteral("add %1 -> %2: %3").arg(from).arg(to).arg(command.trimmed());
        return;
    }
    // A room the map lacks: rooms first (only the unknown ones), then the
    // link, all in the supplement. Existing supplement rows are kept.
    QJsonArray rooms = supplement_.doc.value(QStringLiteral("rooms")).toArray();
    auto ensureRoom = [&rooms](qint64 key, const QString& title) {
        for (const QJsonValue& value : rooms) {
            if (static_cast<qint64>(value.toObject().value(QStringLiteral("key")).toDouble()) == key)
                return;
        }
        QJsonObject room;
        room.insert(QStringLiteral("key"), static_cast<double>(key));
        room.insert(QStringLiteral("title"), title);
        rooms.append(room);
    };
    if (!fromKnown) ensureRoom(from, fromTitle);
    if (!toKnown) ensureRoom(to, toTitle);
    supplement_.doc.insert(QStringLiteral("rooms"), rooms);
    QJsonArray edges;
    for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to)
            continue;
        edges.append(entry);
    }
    QJsonObject edge;
    edge.insert(QStringLiteral("from"), static_cast<double>(from));
    edge.insert(QStringLiteral("to"), static_cast<double>(to));
    edge.insert(QStringLiteral("action"), command.trimmed());
    edge.insert(QStringLiteral("cost_ms"), 3000);
    if (!conditions.isEmpty()) edge.insert(QStringLiteral("conditions"), conditions);
    edges.append(edge);
    supplement_.doc.insert(QStringLiteral("edges"), edges);
    supplement_.changed = true;
    changes_ << QStringLiteral("new %1 -> %2: %3").arg(from).arg(to).arg(command.trimmed());
}

void MapEdits::benchLink(qint64 from, qint64 to, const QString& note,
                         bool packHasLink) {
    if (!packHasLink) {
        // Nothing in the map to bench: the link only exists as a hand or
        // supplement addition, so that addition goes instead.
        const int before = hand_.doc.value(QStringLiteral("edges")).toArray().size();
        removeHandEntries(from, to);
        if (hand_.doc.value(QStringLiteral("edges")).toArray().size() != before)
            hand_.changed = true;
        QJsonArray edges;
        for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
            const QJsonObject row = value.toObject();
            if (static_cast<qint64>(row.value(QStringLiteral("from")).toDouble()) == from
                && static_cast<qint64>(row.value(QStringLiteral("to")).toDouble()) == to) {
                supplement_.changed = true;
                continue;
            }
            edges.append(row);
        }
        supplement_.doc.insert(QStringLiteral("edges"), edges);
        changes_ << QStringLiteral("drop %1 -> %2").arg(from).arg(to);
        return;
    }
    QJsonObject entry;
    entry.insert(QStringLiteral("from"), static_cast<double>(from));
    entry.insert(QStringLiteral("to"), static_cast<double>(to));
    entry.insert(QStringLiteral("benched"), true);
    entry.insert(QStringLiteral("note"), note.isEmpty()
        ? QStringLiteral("benched in the Data Editor %1").arg(isoNow()) : note);
    putHandEntry(entry);
    changes_ << QStringLiteral("bench %1 -> %2").arg(from).arg(to);
}

void MapEdits::giveAnotherChance(qint64 from, qint64 to) {
    const int before = hand_.doc.value(QStringLiteral("edges")).toArray().size();
    removeHandEntries(from, to);
    if (hand_.doc.value(QStringLiteral("edges")).toArray().size() != before)
        hand_.changed = true;
    QJsonArray kept;
    bool removed = false;
    for (const QJsonValue& value : issuesBench_.doc.value(QStringLiteral("edges")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to) {
            removed = true;
            continue;
        }
        kept.append(entry);
    }
    if (removed) {
        issuesBench_.doc.insert(QStringLiteral("edges"), kept);
        issuesBench_.changed = true;
    }
    changes_ << QStringLiteral("another chance %1 -> %2").arg(from).arg(to);
}

bool MapEdits::setRequirements(qint64 from, qint64 to,
                               const QList<LinkRequirement>& requirements,
                               const QString& currentCommand) {
    QJsonObject entry = entryFor(from, to);
    const QJsonArray conditions = requirementsToJson(requirements);
    if (entry.value(QStringLiteral("source")).toString() == QStringLiteral("hand")) {
        entry.remove(QStringLiteral("source"));
        if (conditions.isEmpty()) entry.remove(QStringLiteral("conditions"));
        else entry.insert(QStringLiteral("conditions"), conditions);
        putHandEntry(entry);
    } else if (entry.value(QStringLiteral("source")).toString() == QStringLiteral("supplement")) {
        QJsonArray edges;
        for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
            QJsonObject row = value.toObject();
            if (static_cast<qint64>(row.value(QStringLiteral("from")).toDouble()) == from
                && static_cast<qint64>(row.value(QStringLiteral("to")).toDouble()) == to) {
                if (conditions.isEmpty()) row.remove(QStringLiteral("conditions"));
                else row.insert(QStringLiteral("conditions"), conditions);
            }
            edges.append(row);
        }
        supplement_.doc.insert(QStringLiteral("edges"), edges);
        supplement_.changed = true;
    } else {
        if (currentCommand.trimmed().isEmpty()) return false;
        fixLink(from, to, currentCommand, requirements,
                QStringLiteral("requirements set in the Data Editor %1").arg(isoNow()));
        return true;
    }
    changes_ << QStringLiteral("requires %1 -> %2").arg(from).arg(to);
    return true;
}

void MapEdits::setRoomDark(qint64 key, bool dark) {
    // A supplement room: the tag lives on the room itself.
    QJsonArray rooms = supplement_.doc.value(QStringLiteral("rooms")).toArray();
    for (int i = 0; i < rooms.size(); ++i) {
        QJsonObject room = rooms.at(i).toObject();
        if (static_cast<qint64>(room.value(QStringLiteral("key")).toDouble()) != key) continue;
        QJsonArray tags = room.value(QStringLiteral("tags")).toArray();
        QJsonArray kept;
        for (const QJsonValue& tag : tags)
            if (tag.toString() != QStringLiteral("dark")) kept.append(tag);
        if (dark) kept.append(QStringLiteral("dark"));
        if (kept.isEmpty()) room.remove(QStringLiteral("tags"));
        else room.insert(QStringLiteral("tags"), kept);
        rooms.replace(i, room);
        supplement_.doc.insert(QStringLiteral("rooms"), rooms);
        supplement_.changed = true;
        changes_ << QStringLiteral("%1 %2").arg(dark ? QStringLiteral("dark") : QStringLiteral("lit")).arg(key);
        return;
    }
    // A room the map knows: a hand "rooms" entry, one per room.
    QJsonArray entries = hand_.doc.value(QStringLiteral("rooms")).toArray();
    QJsonArray kept;
    for (const QJsonValue& value : entries) {
        if (static_cast<qint64>(value.toObject().value(QStringLiteral("key")).toDouble()) != key)
            kept.append(value);
    }
    QJsonObject entry;
    entry.insert(QStringLiteral("key"), static_cast<double>(key));
    entry.insert(dark ? QStringLiteral("tags") : QStringLiteral("remove_tags"),
                 QJsonArray() << QStringLiteral("dark"));
    entry.insert(QStringLiteral("note"), QStringLiteral("Data Editor %1").arg(isoNow()));
    kept.append(entry);
    hand_.doc.insert(QStringLiteral("rooms"), kept);
    hand_.changed = true;
    changes_ << QStringLiteral("%1 %2").arg(dark ? QStringLiteral("dark") : QStringLiteral("lit")).arg(key);
}

int MapEdits::roomDarkOverride(qint64 key) const {
    for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("rooms")).toArray()) {
        const QJsonObject room = value.toObject();
        if (static_cast<qint64>(room.value(QStringLiteral("key")).toDouble()) != key) continue;
        for (const QJsonValue& tag : room.value(QStringLiteral("tags")).toArray())
            if (tag.toString() == QStringLiteral("dark")) return 1;
        return -1;
    }
    for (const QJsonValue& value : hand_.doc.value(QStringLiteral("rooms")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("key")).toDouble()) != key) continue;
        for (const QJsonValue& tag : entry.value(QStringLiteral("tags")).toArray())
            if (tag.toString() == QStringLiteral("dark")) return 1;
        for (const QJsonValue& tag : entry.value(QStringLiteral("remove_tags")).toArray())
            if (tag.toString() == QStringLiteral("dark")) return 0;
    }
    return -1;
}

QJsonObject MapEdits::entryFor(qint64 from, qint64 to) const {
    for (const QJsonValue& value : hand_.doc.value(QStringLiteral("edges")).toArray()) {
        QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to) {
            entry.insert(QStringLiteral("source"), QStringLiteral("hand"));
            return entry;
        }
    }
    for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
        QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to) {
            entry.insert(QStringLiteral("source"), QStringLiteral("supplement"));
            return entry;
        }
    }
    if (isBenchedByMachine(from, to)) {
        QJsonObject entry;
        entry.insert(QStringLiteral("from"), static_cast<double>(from));
        entry.insert(QStringLiteral("to"), static_cast<double>(to));
        entry.insert(QStringLiteral("benched"), true);
        entry.insert(QStringLiteral("source"), QStringLiteral("bench"));
        return entry;
    }
    return QJsonObject();
}

QList<QJsonObject> MapEdits::entriesFrom(qint64 from) const {
    QList<QJsonObject> entries;
    for (const QJsonValue& value : hand_.doc.value(QStringLiteral("edges")).toArray()) {
        QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from) {
            entry.insert(QStringLiteral("source"), QStringLiteral("hand"));
            entries << entry;
        }
    }
    for (const QJsonValue& value : supplement_.doc.value(QStringLiteral("edges")).toArray()) {
        QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from) {
            entry.insert(QStringLiteral("source"), QStringLiteral("supplement"));
            entries << entry;
        }
    }
    return entries;
}

bool MapEdits::isBenchedByMachine(qint64 from, qint64 to) const {
    for (const QJsonValue& value : issuesBench_.doc.value(QStringLiteral("edges")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (static_cast<qint64>(entry.value(QStringLiteral("from")).toDouble()) == from
            && static_cast<qint64>(entry.value(QStringLiteral("to")).toDouble()) == to)
            return true;
    }
    return false;
}

SaveOutcome MapEdits::saveFile(JsonFile* file, const SaveOptions& options,
                               const QDateTime& now) {
    SaveOutcome outcome;
    if (!file->changed) {
        outcome.ok = true;
        outcome.nothingToSave = true;
        return outcome;
    }
    // The file changed on disk since it was read: refuse, like the yaml save.
    // (Read in its own scope: an open handle blocks the write on Windows.)
    {
        QFile current(file->path);
        if (current.exists() && current.open(QIODevice::ReadOnly)
            && current.readAll() != file->original) {
            outcome.error = QStringLiteral(
                "%1 was changed by something else since it was opened here. "
                "Nothing was written. Reload, then make the change again.")
                .arg(QFileInfo(file->path).fileName());
            return outcome;
        }
    }
    const QFileInfo info(file->path);
    QDir backups(options.backupDirectory);
    bool backedUp = file->original.isEmpty();   // a new file has nothing to keep
    if (!backedUp && !options.backupDirectory.isEmpty()
        && backups.mkpath(QStringLiteral("."))) {
        const QStringList existing = backups.entryList(
            QStringList() << info.completeBaseName() + QStringLiteral("-*.") + info.suffix(),
            QDir::Files, QDir::Name | QDir::Reversed);
        if (!existing.isEmpty()) {
            QFile newest(backups.filePath(existing.first()));
            if (newest.open(QIODevice::ReadOnly) && newest.readAll() == file->original) {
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
                && backup.write(file->original) == file->original.size()) {
                backup.close();
                outcome.backupPath = target;
                backedUp = true;
            }
        }
    }
    if (!backedUp && !options.allowWithoutBackup) {
        outcome.backupFailed = true;
        outcome.error = QStringLiteral("a backup copy could not be written to %1. Nothing was written.")
            .arg(QDir::toNativeSeparators(options.backupDirectory));
        return outcome;
    }
    const QByteArray bytes = QJsonDocument(file->doc).toJson(QJsonDocument::Indented);
    QSaveFile out(file->path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        outcome.error = QStringLiteral("%1 could not be written: %2")
            .arg(info.fileName(), out.errorString());
        return outcome;
    }
    file->original = bytes;
    file->changed = false;
    outcome.ok = true;
    return outcome;
}

SaveOutcome MapEdits::save(const SaveOptions& options) {
    const QDateTime now = options.now.isValid() ? options.now : QDateTime::currentDateTime();
    SaveOutcome total;
    total.ok = true;
    total.nothingToSave = !modified();
    QStringList errors;
    for (JsonFile* file : { &hand_, &supplement_, &decisionsFile_, &issuesBench_ }) {
        const SaveOutcome outcome = saveFile(file, options, now);
        if (!outcome.ok) {
            total.ok = false;
            total.backupFailed = total.backupFailed || outcome.backupFailed;
            errors << outcome.error;
        } else if (!outcome.backupPath.isEmpty()) {
            total.backupPath = outcome.backupPath;
        }
    }
    {
        const SaveOutcome outcome = saveCrossings(options, now);
        if (!outcome.ok) {
            total.ok = false;
            total.backupFailed = total.backupFailed || outcome.backupFailed;
            errors << outcome.error;
        } else if (!outcome.backupPath.isEmpty()) {
            total.backupPath = outcome.backupPath;
        }
    }
    total.error = errors.join(QStringLiteral(" "));
    if (total.ok) {
        total.stamp = QStringLiteral("Map: %1").arg(changes_.join(QStringLiteral("; ")));
        changes_.clear();
    }
    return total;
}

} // namespace DataEditor
