#include "travelpackbuilder.h"

#include "travelaction.h"
#include "travelgraph.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>

namespace GrayEngine {

const int TravelPackBuilder::SchemaVersion;

namespace {

const qint64 kMaxSourceBytes = 64 * 1024 * 1024;
const int kMaxRooms = 100000;
// Room keys must survive an IEEE double round trip (Lua numbers, JSON):
// bit 52 keeps every synthetic key below 2^53 (exactly representable)
// while staying structurally disjoint from real uids (< 2^31). Must
// match kSyntheticKeyFlag in engine/travelexecutor.cpp.
const qint64 kSyntheticKeyFlag = qint64(1) << 52;
const qint64 kSyntheticKeyMask = kSyntheticKeyFlag - 1;

const QSet<QString> &knownRoomFields()
{
    static const QSet<QString> fields = {
        QStringLiteral("check_location"), QStringLiteral("climate"),
        QStringLiteral("description"), QStringLiteral("id"),
        QStringLiteral("image"), QStringLiteral("image_coords"),
        QStringLiteral("location"), QStringLiteral("paths"),
        QStringLiteral("tags"), QStringLiteral("terrain"),
        QStringLiteral("timeto"), QStringLiteral("title"),
        QStringLiteral("uid"), QStringLiteral("unique_loot"),
        QStringLiteral("wayto")
    };
    return fields;
}

QString boundedDiagnostic(const QString &message)
{
    const QString clean = message.simplified();
    return clean.size() <= 320 ? clean : clean.left(317) + QStringLiteral("...");
}

struct SourceRoom {
    qint64 legacyId = -1;
    QString title;
    QStringList extraTitles;   // variants beyond the first
    QStringList descriptions;  // all variants, in source order
    QStringList tags;
    QList<qint64> uids;
    QJsonObject wayto;
    QJsonObject timeto;
    // Community map artwork: which picture this room is drawn on and its
    // pixel box on it. Facts from the community mapping effort, same
    // category as uids and exits; empty when the room is on no picture.
    QString mapImage;
    QList<qint64> mapCoords;
};

struct SourceParseResult {
    bool ok = false;
    TravelPackError error = TravelPackError::InvalidSource;
    QString diagnostic;
    QList<SourceRoom> rooms;
};

bool integerKey(const QString &value, qint64 *out)
{
    static const QRegularExpression pattern(QStringLiteral("\\A(?:0|[1-9]\\d*)\\z"));
    if (!pattern.match(value).hasMatch())
        return false;
    bool ok = false;
    const qint64 parsed = value.toLongLong(&ok);
    if (!ok)
        return false;
    *out = parsed;
    return true;
}

bool readStringArray(const QJsonObject &room, const QString &field,
                     QStringList *out, QString *diagnostic)
{
    if (!room.contains(field))
        return true;
    const QJsonValue value = room.value(field);
    if (!value.isArray()) {
        *diagnostic = QStringLiteral("%1 must be an array").arg(field);
        return false;
    }
    for (const QJsonValue &entry : value.toArray()) {
        if (!entry.isString()) {
            *diagnostic = QStringLiteral("%1 entries must be strings").arg(field);
            return false;
        }
        out->append(entry.toString());
    }
    return true;
}

bool readIntegerArray(const QJsonObject &room, const QString &field,
                      QList<qint64> *out, QString *diagnostic)
{
    if (!room.contains(field))
        return true;
    const QJsonValue value = room.value(field);
    if (!value.isArray()) {
        *diagnostic = QStringLiteral("%1 must be an array").arg(field);
        return false;
    }
    for (const QJsonValue &entry : value.toArray()) {
        if (!entry.isDouble() || std::floor(entry.toDouble()) != entry.toDouble()) {
            *diagnostic = QStringLiteral("%1 entries must be integers").arg(field);
            return false;
        }
        out->append(static_cast<qint64>(entry.toDouble()));
    }
    return true;
}

SourceParseResult parseSource(const QByteArray &jsonSource)
{
    SourceParseResult result;
    if (jsonSource.isEmpty()) {
        result.diagnostic = QStringLiteral("map source is empty");
        return result;
    }
    if (jsonSource.size() > kMaxSourceBytes) {
        result.diagnostic = QStringLiteral("map source exceeds %1 bytes").arg(kMaxSourceBytes);
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(jsonSource, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        result.diagnostic = QStringLiteral("invalid map JSON: %1").arg(parseError.errorString());
        return result;
    }
    if (!document.isArray()) {
        result.diagnostic = QStringLiteral("map root must be an array");
        return result;
    }
    const QJsonArray root = document.array();
    if (root.size() > kMaxRooms) {
        result.diagnostic = QStringLiteral("map exceeds %1 rooms").arg(kMaxRooms);
        return result;
    }

    QSet<qint64> seenIds;
    for (const QJsonValue &entry : root) {
        if (!entry.isObject()) {
            result.error = TravelPackError::SchemaDrift;
            result.diagnostic = QStringLiteral("map room must be an object");
            return result;
        }
        const QJsonObject room = entry.toObject();
        for (auto it = room.constBegin(); it != room.constEnd(); ++it) {
            if (!knownRoomFields().contains(it.key())) {
                result.error = TravelPackError::SchemaDrift;
                result.diagnostic = QStringLiteral("unknown map field: %1").arg(it.key());
                return result;
            }
        }
        if (!room.contains(QStringLiteral("id")) ||
                !room.contains(QStringLiteral("wayto")) ||
                !room.contains(QStringLiteral("timeto"))) {
            result.error = TravelPackError::SchemaDrift;
            result.diagnostic = QStringLiteral("map room is missing id, wayto, or timeto");
            return result;
        }
        const QJsonValue idValue = room.value(QStringLiteral("id"));
        if (!idValue.isDouble() || std::floor(idValue.toDouble()) != idValue.toDouble() ||
                idValue.toDouble() < 0) {
            result.error = TravelPackError::SchemaDrift;
            result.diagnostic = QStringLiteral("map room id must be a non-negative integer");
            return result;
        }
        const qint64 legacyId = static_cast<qint64>(idValue.toDouble());
        if (seenIds.contains(legacyId)) {
            result.error = TravelPackError::DuplicateRecord;
            result.diagnostic = QStringLiteral("duplicate map room id: %1").arg(legacyId);
            return result;
        }
        seenIds.insert(legacyId);

        const QJsonValue waytoValue = room.value(QStringLiteral("wayto"));
        const QJsonValue timetoValue = room.value(QStringLiteral("timeto"));
        if (!waytoValue.isObject() || !timetoValue.isObject()) {
            result.error = TravelPackError::SchemaDrift;
            result.diagnostic = QStringLiteral("wayto and timeto must be objects");
            return result;
        }

        SourceRoom sourceRoom;
        sourceRoom.legacyId = legacyId;
        sourceRoom.wayto = waytoValue.toObject();
        sourceRoom.timeto = timetoValue.toObject();

        QString diagnostic;
        QStringList titles;
        if (!readStringArray(room, QStringLiteral("title"), &titles, &diagnostic) ||
                !readStringArray(room, QStringLiteral("description"),
                                 &sourceRoom.descriptions, &diagnostic) ||
                !readStringArray(room, QStringLiteral("tags"), &sourceRoom.tags, &diagnostic) ||
                !readIntegerArray(room, QStringLiteral("uid"), &sourceRoom.uids, &diagnostic)) {
            result.error = TravelPackError::SchemaDrift;
            result.diagnostic = boundedDiagnostic(diagnostic);
            return result;
        }
        if (!titles.isEmpty()) {
            sourceRoom.title = titles.first();
            sourceRoom.extraTitles = titles.mid(1);
        }

        // Map artwork position (optional; ~14k of the ~19k rooms have one).
        // Fail-closed: anything that is not a plain picture name plus
        // exactly four numbers is simply not stored, so a malformed entry
        // costs that one room its dot on the map and nothing else.
        const QJsonValue imageValue = room.value(QStringLiteral("image"));
        const QJsonValue coordsValue = room.value(QStringLiteral("image_coords"));
        if (imageValue.isString() && coordsValue.isArray()) {
            const QString image = imageValue.toString().trimmed();
            const QJsonArray coords = coordsValue.toArray();
            if (!image.isEmpty() && image.size() <= 256 && coords.size() == 4) {
                bool numeric = true;
                QList<qint64> box;
                for (const QJsonValue &value : coords) {
                    if (!value.isDouble()) {
                        numeric = false;
                        break;
                    }
                    box.append(static_cast<qint64>(value.toDouble()));
                }
                if (numeric) {
                    sourceRoom.mapImage = image;
                    sourceRoom.mapCoords = box;
                }
            }
        }

        result.rooms.append(sourceRoom);
    }

    result.ok = true;
    result.error = TravelPackError::None;
    return result;
}

qint64 syntheticKey(const QByteArray &sourceSha256, qint64 legacyId)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(sourceSha256);
    const QByteArray idBytes = QByteArray::number(legacyId);
    hash.addData(idBytes);
    const QByteArray digest = hash.result();
    qint64 value = 0;
    for (int index = 0; index < 8 && index < digest.size(); ++index)
        value = (value << 8) | static_cast<unsigned char>(digest.at(index));
    return kSyntheticKeyFlag | (value & kSyntheticKeyMask);
}

// Canonical room key: the first non-zero uid (0 is an observed sentinel
// meaning "no real uid" in the legacy corpus), else a deterministic
// synthetic key structurally disjoint from every real uid (bit 62 reserved;
// all measured real uids stay far below 2^31).
qint64 canonicalKeyFor(const SourceRoom &room, const QByteArray &sourceSha256)
{
    for (qint64 uid : room.uids) {
        if (uid != 0)
            return uid;
    }
    return syntheticKey(sourceSha256, room.legacyId);
}

QString diagnosticTag(const QString &prefix, const QString &rawText = QString())
{
    if (rawText.isEmpty())
        return prefix;
    const QByteArray hash =
            QCryptographicHash::hash(rawText.toUtf8(), QCryptographicHash::Sha256).toHex();
    return prefix + QStringLiteral(":") + QString::fromLatin1(hash.left(8));
}

TravelAction unsupportedAction(const QString &prefix, const QString &rawText = QString())
{
    TravelAction action;
    action.kind = TravelActionKind::Unsupported;
    action.text = diagnosticTag(prefix, rawText);
    return action;
}

bool tryParseLeadingNumber(const QString &text, double *out)
{
    static const QRegularExpression pattern(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const QRegularExpressionMatch match = pattern.match(text);
    if (!match.hasMatch())
        return false;
    bool ok = false;
    *out = match.captured(1).toDouble(&ok);
    return ok;
}

const TravelDirection *directionFor(const QString &word)
{
    static const QMap<QString, TravelDirection> table = {
        {QStringLiteral("n"), TravelDirection::North},
        {QStringLiteral("north"), TravelDirection::North},
        {QStringLiteral("s"), TravelDirection::South},
        {QStringLiteral("south"), TravelDirection::South},
        {QStringLiteral("e"), TravelDirection::East},
        {QStringLiteral("east"), TravelDirection::East},
        {QStringLiteral("w"), TravelDirection::West},
        {QStringLiteral("west"), TravelDirection::West},
        {QStringLiteral("ne"), TravelDirection::Northeast},
        {QStringLiteral("northeast"), TravelDirection::Northeast},
        {QStringLiteral("nw"), TravelDirection::Northwest},
        {QStringLiteral("northwest"), TravelDirection::Northwest},
        {QStringLiteral("se"), TravelDirection::Southeast},
        {QStringLiteral("southeast"), TravelDirection::Southeast},
        {QStringLiteral("sw"), TravelDirection::Southwest},
        {QStringLiteral("southwest"), TravelDirection::Southwest},
        {QStringLiteral("u"), TravelDirection::Up},
        {QStringLiteral("up"), TravelDirection::Up},
        {QStringLiteral("d"), TravelDirection::Down},
        {QStringLiteral("down"), TravelDirection::Down},
        {QStringLiteral("out"), TravelDirection::Out},
        {QStringLiteral("aft"), TravelDirection::Aft},
        {QStringLiteral("forward"), TravelDirection::Forward},
        {QStringLiteral("port"), TravelDirection::Port},
        {QStringLiteral("starboard"), TravelDirection::Starboard}
    };
    const auto it = table.constFind(word.toLower());
    return it == table.constEnd() ? nullptr : &it.value();
}

// Classifies one wayto segment (a whole non-compound value, or one
// semicolon-separated piece of a compound value) into a typed action.
// Structural classification only; unsupported forms are quarantined behind
// an opaque diagnostic tag, never interpreted.
TravelAction classifySegment(const QString &segment)
{
    const QString trimmed = segment.trimmed();
    if (trimmed.isEmpty())
        return TravelAction(); // caller filters empty compound-split artifacts

    static const QRegularExpression goPattern(
            QStringLiteral("\\Ago\\s+(\\S.*)\\z"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch goMatch = goPattern.match(trimmed);
    if (goMatch.hasMatch()) {
        TravelAction action;
        action.kind = TravelActionKind::Go;
        action.text = goMatch.captured(1).trimmed();
        if (action.text.isEmpty() ||
                !(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("go"), trimmed);
        return action;
    }

    // The community map contains 97 direct CLIMB abbreviations (88 `cli`,
    // 9 `clim`). They are ordinary DragonRealms command abbreviations, not
    // opaque legacy scripts, and must retain the same typed climb edge as the
    // fully spelled command.
    static const QRegularExpression climbPattern(
            QStringLiteral("\\A(?:cli|clim|climb)(?:\\s+(\\S.*))?\\z"),
            QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch climbMatch = climbPattern.match(trimmed);
    if (climbMatch.hasMatch()) {
        TravelAction action;
        action.kind = TravelActionKind::Climb;
        const QString object = climbMatch.captured(1).trimmed();
        action.text = object.isEmpty() ? QStringLiteral("climb") : object;
        if (!(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("climb"), trimmed);
        return action;
    }

    static const QRegularExpression waitPattern(
            QStringLiteral("\\A(?:wait|pause)\\b"), QRegularExpression::CaseInsensitiveOption);
    if (waitPattern.match(trimmed).hasMatch()) {
        TravelAction action;
        action.kind = TravelActionKind::Wait;
        double seconds = 0.0;
        if (tryParseLeadingNumber(trimmed, &seconds))
            action.waitMs = qBound<qint64>(0, qint64(seconds * 1000.0),
                                           TravelAction::maximumWaitMs());
        return action;
    }

    if (trimmed.contains(QLatin1Char('"')) || trimmed.contains(QLatin1Char('\''))) {
        static const QRegularExpression quotedPattern(QStringLiteral("[\"']([^\"']*)[\"']"));
        const QRegularExpressionMatch quotedMatch = quotedPattern.match(trimmed);
        TravelAction action;
        action.kind = TravelActionKind::Say;
        action.text = quotedMatch.hasMatch() ? quotedMatch.captured(1) : trimmed;
        if (action.text.isEmpty())
            action.text = QStringLiteral("say");
        if (!(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("say"), trimmed);
        return action;
    }

    // "g <thing>" is the community map's abbreviation of GO (4 uses).
    static const QRegularExpression goAbbreviationPattern(
            QStringLiteral("\\Ag\\s+(\\S.*)\\z"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch goAbbreviation = goAbbreviationPattern.match(trimmed);
    if (goAbbreviation.hasMatch()) {
        TravelAction action;
        action.kind = TravelActionKind::Go;
        action.text = goAbbreviation.captured(1).trimmed();
        if (action.text.isEmpty() ||
                !(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("go"), trimmed);
        return action;
    }

    // Plain multi-word game commands. Lich sends every string wayto to the
    // game verbatim; these are the verbs the community map uses that way
    // (touch hand = Crossing Observatory second -> third level, the Moon
    // Mage guild room, live 2026-09-12; open door, knock knocker, tap
    // knocker = the Crossing Thieves' Guild door off Raven's Court
    // 2026-09-13, swing <dir>, shuffle <dir>, crawl <dir>, push/pull
    // <thing>, get <thing>).
    // SWIM and DIVE deliberately stay quarantined: river swims are only
    // reachable through the athletics-gated crossing procedures, never as
    // a raw community edge that would put a weak swimmer in the water.
    static const QRegularExpression plainCommandPattern(
            QStringLiteral("\\A(touch|open|knock|tap|swing|shuffle|crawl|push|pull|get)"
                           "(?:\\s+[A-Za-z']+){1,3}\\z"),
            QRegularExpression::CaseInsensitiveOption);
    if (plainCommandPattern.match(trimmed).hasMatch()) {
        TravelAction action;
        action.kind = TravelActionKind::Interact;
        action.text = trimmed;
        if (!(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("interact"), trimmed);
        return action;
    }

    static const QRegularExpression singleWordPattern(QStringLiteral("\\A[A-Za-z]+\\z"));
    if (singleWordPattern.match(trimmed).hasMatch()) {
        if (const TravelDirection *direction = directionFor(trimmed)) {
            TravelAction action;
            action.kind = TravelActionKind::Direction;
            action.direction = *direction;
            return action;
        }
        TravelAction action;
        action.kind = TravelActionKind::Interact;
        action.text = trimmed;
        if (!(action.text.toUtf8().size() <= TravelAction::maximumTextUtf8Bytes()))
            return unsupportedAction(QStringLiteral("interact"), trimmed);
        return action;
    }

    return unsupportedAction(QStringLiteral("residual"), trimmed);
}

TravelAction classifyOverrideCommandSegment(const QString &segment)
{
    TravelAction action = classifySegment(segment);
    if (action.kind != TravelActionKind::Unsupported)
        return action;
    const QString trimmed = segment.trimmed();
    // Overrides are generated or reviewed offline, unlike raw community-map
    // waytos. A decoded fput command such as "ask malik about thieves" is a
    // literal game command and may safely use the existing Interact action.
    // Keep control characters and oversized payloads fail-closed.
    if (trimmed.isEmpty() || trimmed.contains(QLatin1Char('\r')) ||
            trimmed.contains(QLatin1Char('\n')) ||
            trimmed.toUtf8().size() > TravelAction::maximumTextUtf8Bytes())
        return action;
    action.kind = TravelActionKind::Interact;
    action.text = trimmed;
    return action;
}

TravelAction classifyWaytoValue(const QJsonValue &value,
                                bool trustedOverrideCommands = false)
{
    if (value.isNull())
        return unsupportedAction(QStringLiteral("null-action"));
    if (!value.isString())
        return unsupportedAction(QStringLiteral("non-string"));

    const QString text = value.toString();
    // Two Lich-script shapes are nothing but one compass move, and travel
    // already does what their Ruby adds - waits out roundtime, and stands
    // and re-sends after a knockdown:
    //   ;e move('ne') ; waitrt?                (342 in the map: swamps)
    //   ;e fput('south'); pause; unless checkstanding then fput('stand');
    //      move('south'); end                  (Zaulfung's Boar Trail)
    // Rooms without a uid (Zaulfung's Dense Swamp) cannot take a uid-keyed
    // override, so the builder decodes them itself (2026-10-02: go2 to
    // Aldauth's Maw had no route). Only a bare direction is accepted.
    static const QRegularExpression lichSingleMove(
            QStringLiteral("\\A;e\\s*(?:move|fput)\\s*\\(?\\s*['\"]([A-Za-z]+)['\"]\\s*\\)?"
                           "\\s*(?:;\\s*(?:waitrt\\??|pause(?:\\s+[\\d.]+)?)\\s*)*;?\\s*\\z"));
    static const QRegularExpression lichMoveOrStand(
            QStringLiteral("\\A;e\\s*fput\\(\\s*'([A-Za-z]+)'\\s*\\);\\s*pause;\\s*"
                           "unless\\s+checkstanding\\s+then\\s+fput\\(\\s*'stand'\\s*\\);"
                           "\\s*move\\(\\s*'\\1'\\s*\\);\\s*end\\s*\\z"));
    for (const QRegularExpression *shape : {&lichSingleMove, &lichMoveOrStand}) {
        const QRegularExpressionMatch match = shape->match(text.trimmed());
        if (!match.hasMatch())
            continue;
        if (const TravelDirection *direction = directionFor(match.captured(1))) {
            TravelAction action;
            action.kind = TravelActionKind::Direction;
            action.direction = *direction;
            return action;
        }
    }
    // A leading semicolon is the Lich client prefix: the wayto is Lich
    // script/Ruby code (";e start_script('bescort', ...)"), never game
    // commands. Splitting it as a game-command compound leaked quoted
    // fragments as say steps that typed script names into the game
    // (caught live 2026-08-13 at Shard's West Bridge). Quarantine the
    // whole class; native per-route transport data replaces them.
    if (text.trimmed().startsWith(QLatin1Char(';')))
        return unsupportedAction(QStringLiteral("lich-script"), text);
    if (!text.contains(QLatin1Char(';')))
        return trustedOverrideCommands
            ? classifyOverrideCommandSegment(text) : classifySegment(text);

    const QStringList rawSegments = text.split(QLatin1Char(';'));
    QList<TravelAction> steps;
    for (const QString &segment : rawSegments) {
        if (segment.trimmed().isEmpty())
            continue;
        TravelAction step = trustedOverrideCommands
            ? classifyOverrideCommandSegment(segment)
            : classifySegment(segment);
        if (step.kind == TravelActionKind::Unspecified)
            continue;
        steps.append(step);
    }
    if (steps.isEmpty())
        return unsupportedAction(QStringLiteral("empty-compound"));
    if (steps.size() > TravelAction::maximumCompoundSteps())
        return unsupportedAction(QStringLiteral("oversized-compound"));
    // One unsupported sub-step poisons the whole edge: a route cannot
    // execute a compound it can only partially perform (caught live
    // 2026-08-13 — portal hops with an unsupported residual step were
    // being planned as walkable and priced the whole map wrong).
    for (const TravelAction &step : steps) {
        if (step.kind == TravelActionKind::Unsupported)
            return step;
    }

    TravelAction compound;
    compound.kind = TravelActionKind::Compound;
    compound.steps = steps;
    return compound;
}

QString actionKindName(TravelActionKind kind)
{
    switch (kind) {
    case TravelActionKind::Unspecified: return QStringLiteral("unspecified");
    case TravelActionKind::Direction: return QStringLiteral("direction");
    case TravelActionKind::Go: return QStringLiteral("go");
    case TravelActionKind::Climb: return QStringLiteral("climb");
    case TravelActionKind::Wait: return QStringLiteral("wait");
    case TravelActionKind::Say: return QStringLiteral("say");
    case TravelActionKind::Interact: return QStringLiteral("interact");
    case TravelActionKind::Compound: return QStringLiteral("compound");
    case TravelActionKind::Procedure: return QStringLiteral("procedure");
    case TravelActionKind::Unsupported: return QStringLiteral("unsupported");
    }
    return QStringLiteral("unspecified");
}

QString directionName(TravelDirection direction)
{
    switch (direction) {
    case TravelDirection::North: return QStringLiteral("north");
    case TravelDirection::South: return QStringLiteral("south");
    case TravelDirection::East: return QStringLiteral("east");
    case TravelDirection::West: return QStringLiteral("west");
    case TravelDirection::Northeast: return QStringLiteral("northeast");
    case TravelDirection::Northwest: return QStringLiteral("northwest");
    case TravelDirection::Southeast: return QStringLiteral("southeast");
    case TravelDirection::Southwest: return QStringLiteral("southwest");
    case TravelDirection::Up: return QStringLiteral("up");
    case TravelDirection::Down: return QStringLiteral("down");
    case TravelDirection::Out: return QStringLiteral("out");
    case TravelDirection::Aft: return QStringLiteral("aft");
    case TravelDirection::Forward: return QStringLiteral("forward");
    case TravelDirection::Port: return QStringLiteral("port");
    case TravelDirection::Starboard: return QStringLiteral("starboard");
    }
    return QStringLiteral("north");
}

QJsonObject actionToJson(const TravelAction &action)
{
    QJsonObject object;
    switch (action.kind) {
    case TravelActionKind::Direction:
        object.insert(QStringLiteral("direction"), directionName(action.direction));
        break;
    case TravelActionKind::Go:
    case TravelActionKind::Climb:
    case TravelActionKind::Say:
    case TravelActionKind::Interact:
    case TravelActionKind::Procedure:
    case TravelActionKind::Unsupported:
        object.insert(QStringLiteral("text"), action.text);
        break;
    case TravelActionKind::Wait:
        object.insert(QStringLiteral("wait_ms"), action.waitMs);
        break;
    case TravelActionKind::Compound: {
        QJsonArray steps;
        for (const TravelAction &step : action.steps) {
            QJsonObject stepObject = actionToJson(step);
            stepObject.insert(QStringLiteral("kind"), actionKindName(step.kind));
            steps.append(stepObject);
        }
        object.insert(QStringLiteral("steps"), steps);
        break;
    }
    case TravelActionKind::Unspecified:
        break;
    }
    return object;
}

QString provenanceName(TravelCostProvenance provenance)
{
    switch (provenance) {
    case TravelCostProvenance::Unknown: return QStringLiteral("unknown");
    case TravelCostProvenance::Estimated: return QStringLiteral("estimated");
    case TravelCostProvenance::Measured: return QStringLiteral("measured");
    }
    return QStringLiteral("unknown");
}

TravelEdgeCost classifyTimetoValue(const QJsonValue &value)
{
    TravelEdgeCost cost;
    if (value.isUndefined()) {
        cost.provenance = TravelCostProvenance::Unknown;
        return cost;
    }
    if (value.isNull()) {
        cost.provenance = TravelCostProvenance::Unknown;
        return cost;
    }
    if (value.isDouble()) {
        cost.provenance = TravelCostProvenance::Measured;
        cost.ms = qBound<qint64>(0, qint64(value.toDouble() * 1000.0),
                                 TravelGraph::maximumEdgeCostMs());
        return cost;
    }
    if (value.isString()) {
        cost.provenance = TravelCostProvenance::Estimated;
        bool ok = false;
        const double seconds = value.toString().toDouble(&ok);
        if (ok)
            cost.ms = qBound<qint64>(0, qint64(seconds * 1000.0),
                                     TravelGraph::maximumEdgeCostMs());
        return cost;
    }
    cost.provenance = TravelCostProvenance::Unknown;
    return cost;
}

quint64 generationFromDigest(const QByteArray &digest)
{
    quint64 generation = 0;
    const int count = std::min(8, digest.size());
    for (int index = 0; index < count; ++index)
        generation = (generation << 8) | static_cast<unsigned char>(digest.at(index));
    generation &= static_cast<quint64>(std::numeric_limits<qint64>::max());
    return generation == 0 ? 1 : generation;
}

bool isLowercaseSha256(const QByteArray &value)
{
    if (value.size() != 64)
        return false;
    for (char character : value) {
        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

QString uniqueConnectionName(const QString &prefix)
{
    return prefix + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void closeConnection(QSqlDatabase *database, const QString &name)
{
    database->close();
    *database = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

bool execute(QSqlDatabase database, const QString &sql, QString *diagnostic)
{
    QSqlQuery query(database);
    if (query.exec(sql))
        return true;
    *diagnostic = boundedDiagnostic(query.lastError().text());
    return false;
}

bool insertMetadata(QSqlDatabase database, const QString &key, const QString &value,
                    QString *diagnostic)
{
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT INTO pack_metadata(key, value) VALUES(?, ?)"));
    query.addBindValue(key);
    query.addBindValue(value);
    if (query.exec())
        return true;
    *diagnostic = boundedDiagnostic(query.lastError().text());
    return false;
}

struct BuiltRoom {
    qint64 key = 0;
    qint64 legacyId = 0;
    QString title;
    QStringList extraTitles;
    QStringList descriptions;
    QStringList tags;
    bool synthetic = false;
    QString mapImage;
    bool hasMapPosition = false;
    qint64 mapX1 = 0, mapY1 = 0, mapX2 = 0, mapY2 = 0;
};

struct BuiltEdge {
    qint64 fromKey = 0;
    qint64 toKey = 0;
    TravelAction action;
    TravelEdgeCost cost;
    QList<TravelCondition> conditions;
};

int mapPositionRows(const QList<BuiltRoom> &rooms)
{
    int count = 0;
    for (const BuiltRoom &room : rooms) {
        if (room.hasMapPosition)
            ++count;
    }
    return count;
}

bool buildDatabase(const QString &path, const QList<BuiltRoom> &rooms,
                   const QList<BuiltEdge> &edges, const QByteArray &sourceSha256,
                   quint64 generation, QString *diagnostic)
{
    const QString connection = uniqueConnectionName(QStringLiteral("travel-pack-build"));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(path);
    if (!database.open()) {
        *diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return false;
    }
    const QStringList setup = {
        QStringLiteral("PRAGMA page_size = 4096"),
        QStringLiteral("PRAGMA auto_vacuum = NONE"),
        QStringLiteral("PRAGMA journal_mode = OFF"),
        QStringLiteral("PRAGMA synchronous = OFF"),
        QStringLiteral("PRAGMA temp_store = MEMORY"),
        QStringLiteral("PRAGMA locking_mode = EXCLUSIVE"),
        QStringLiteral("PRAGMA application_id = %1").arg(TravelPackFormat::ApplicationId),
        QStringLiteral("PRAGMA user_version = %1").arg(TravelPackBuilder::SchemaVersion),
        QStringLiteral(
                "CREATE TABLE pack_metadata("
                "key TEXT PRIMARY KEY NOT NULL,value TEXT NOT NULL) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE rooms("
                "room_key INTEGER PRIMARY KEY NOT NULL,legacy_id INTEGER NOT NULL,"
                "title TEXT,is_synthetic_key INTEGER NOT NULL "
                "CHECK(is_synthetic_key IN (0,1))) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE room_tags("
                "room_key INTEGER NOT NULL,ordinal INTEGER NOT NULL,tag TEXT NOT NULL,"
                "PRIMARY KEY(room_key,ordinal),"
                "FOREIGN KEY(room_key) REFERENCES rooms(room_key)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE room_titles("
                "room_key INTEGER NOT NULL,ordinal INTEGER NOT NULL,title TEXT NOT NULL,"
                "PRIMARY KEY(room_key,ordinal),"
                "FOREIGN KEY(room_key) REFERENCES rooms(room_key)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE room_descriptions("
                "room_key INTEGER NOT NULL,ordinal INTEGER NOT NULL,"
                "description TEXT NOT NULL,"
                "PRIMARY KEY(room_key,ordinal),"
                "FOREIGN KEY(room_key) REFERENCES rooms(room_key)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE edges("
                "from_key INTEGER NOT NULL,to_key INTEGER NOT NULL,"
                "action_kind TEXT NOT NULL,action_payload TEXT NOT NULL,"
                "cost_ms INTEGER NOT NULL,cost_provenance TEXT NOT NULL,"
                "conditions TEXT NOT NULL DEFAULT '',"
                "PRIMARY KEY(from_key,to_key),"
                "FOREIGN KEY(from_key) REFERENCES rooms(room_key),"
                "FOREIGN KEY(to_key) REFERENCES rooms(room_key)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE room_map_positions("
                "room_key INTEGER PRIMARY KEY NOT NULL,image TEXT NOT NULL,"
                "x1 INTEGER NOT NULL,y1 INTEGER NOT NULL,"
                "x2 INTEGER NOT NULL,y2 INTEGER NOT NULL,"
                "FOREIGN KEY(room_key) REFERENCES rooms(room_key)) WITHOUT ROWID"),
        QStringLiteral("CREATE UNIQUE INDEX idx_rooms_legacy_id ON rooms(legacy_id)"),
        QStringLiteral("CREATE INDEX idx_room_map_positions_image "
                       "ON room_map_positions(image)")
    };
    for (const QString &statement : setup) {
        if (!execute(database, statement, diagnostic)) {
            closeConnection(&database, connection);
            return false;
        }
    }
    if (!database.transaction()) {
        *diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return false;
    }
    const QList<QPair<QString, QString>> metadata = {
        {QStringLiteral("generation"), QString::number(generation)},
        {QStringLiteral("pack_kind"), QStringLiteral("dragonrealms-map")},
        {QStringLiteral("schema_version"), QString::number(TravelPackBuilder::SchemaVersion)},
        {QStringLiteral("source_sha256"), QString::fromLatin1(sourceSha256)},
        {QStringLiteral("room_count"), QString::number(rooms.size())},
        {QStringLiteral("edge_count"), QString::number(edges.size())},
        {QStringLiteral("map_position_count"), QString::number(mapPositionRows(rooms))}
    };
    bool ok = true;
    for (const auto &entry : metadata)
        ok = ok && insertMetadata(database, entry.first, entry.second, diagnostic);

    for (const BuiltRoom &room : rooms) {
        QSqlQuery query(database);
        query.prepare(QStringLiteral(
                "INSERT INTO rooms(room_key,legacy_id,title,is_synthetic_key) "
                "VALUES(?,?,?,?)"));
        query.addBindValue(room.key);
        query.addBindValue(room.legacyId);
        query.addBindValue(room.title);
        query.addBindValue(room.synthetic ? 1 : 0);
        if (!query.exec()) {
            *diagnostic = boundedDiagnostic(query.lastError().text());
            ok = false;
            break;
        }
        if (ok && room.hasMapPosition) {
            QSqlQuery mapQuery(database);
            mapQuery.prepare(QStringLiteral(
                    "INSERT INTO room_map_positions(room_key,image,x1,y1,x2,y2) "
                    "VALUES(?,?,?,?,?,?)"));
            mapQuery.addBindValue(room.key);
            mapQuery.addBindValue(room.mapImage);
            mapQuery.addBindValue(room.mapX1);
            mapQuery.addBindValue(room.mapY1);
            mapQuery.addBindValue(room.mapX2);
            mapQuery.addBindValue(room.mapY2);
            if (!mapQuery.exec()) {
                *diagnostic = boundedDiagnostic(mapQuery.lastError().text());
                ok = false;
                break;
            }
        }
        for (int index = 0; index < room.tags.size(); ++index) {
            QSqlQuery tagQuery(database);
            tagQuery.prepare(QStringLiteral(
                    "INSERT INTO room_tags(room_key,ordinal,tag) VALUES(?,?,?)"));
            tagQuery.addBindValue(room.key);
            tagQuery.addBindValue(index);
            tagQuery.addBindValue(room.tags.at(index));
            if (!tagQuery.exec()) {
                *diagnostic = boundedDiagnostic(tagQuery.lastError().text());
                ok = false;
                break;
            }
        }
        for (int index = 0; ok && index < room.extraTitles.size(); ++index) {
            QSqlQuery titleQuery(database);
            titleQuery.prepare(QStringLiteral(
                    "INSERT INTO room_titles(room_key,ordinal,title) VALUES(?,?,?)"));
            titleQuery.addBindValue(room.key);
            titleQuery.addBindValue(index);
            titleQuery.addBindValue(room.extraTitles.at(index));
            if (!titleQuery.exec()) {
                *diagnostic = boundedDiagnostic(titleQuery.lastError().text());
                ok = false;
            }
        }
        for (int index = 0; ok && index < room.descriptions.size(); ++index) {
            QSqlQuery descriptionQuery(database);
            descriptionQuery.prepare(QStringLiteral(
                    "INSERT INTO room_descriptions(room_key,ordinal,description) "
                    "VALUES(?,?,?)"));
            descriptionQuery.addBindValue(room.key);
            descriptionQuery.addBindValue(index);
            descriptionQuery.addBindValue(room.descriptions.at(index));
            if (!descriptionQuery.exec()) {
                *diagnostic = boundedDiagnostic(
                    descriptionQuery.lastError().text());
                ok = false;
            }
        }
        if (!ok)
            break;
    }

    if (ok) {
        for (const BuiltEdge &edge : edges) {
            const QJsonObject payload = actionToJson(edge.action);
            // Non-null empty string: a null QString binds as SQL NULL and
            // trips the NOT NULL constraint.
            QString conditionsJson = QStringLiteral("");
            if (!edge.conditions.isEmpty()) {
                QJsonArray conditionArray;
                for (const TravelCondition &condition : edge.conditions) {
                    conditionArray.append(QJsonObject{
                        {QStringLiteral("kind"),
                         condition.kind == TravelConditionKind::FactAtLeast
                             ? QStringLiteral("at_least")
                             : QStringLiteral("equals")},
                        {QStringLiteral("key"), condition.key},
                        {QStringLiteral("value"), condition.value}});
                }
                conditionsJson = QString::fromUtf8(
                        QJsonDocument(conditionArray)
                                .toJson(QJsonDocument::Compact));
            }
            QSqlQuery query(database);
            query.prepare(QStringLiteral(
                    "INSERT INTO edges(from_key,to_key,action_kind,action_payload,"
                    "cost_ms,cost_provenance,conditions) VALUES(?,?,?,?,?,?,?)"));
            query.addBindValue(edge.fromKey);
            query.addBindValue(edge.toKey);
            query.addBindValue(actionKindName(edge.action.kind));
            query.addBindValue(QString::fromUtf8(
                    QJsonDocument(payload).toJson(QJsonDocument::Compact)));
            query.addBindValue(edge.cost.ms);
            query.addBindValue(provenanceName(edge.cost.provenance));
            query.addBindValue(conditionsJson);
            if (!query.exec()) {
                *diagnostic = boundedDiagnostic(query.lastError().text());
                ok = false;
                break;
            }
        }
    }

    if (!ok || !database.commit()) {
        if (diagnostic->isEmpty())
            *diagnostic = boundedDiagnostic(database.lastError().text());
        database.rollback();
        closeConnection(&database, connection);
        return false;
    }
    if (!execute(database, QStringLiteral("VACUUM"), diagnostic)) {
        closeConnection(&database, connection);
        return false;
    }
    closeConnection(&database, connection);
    return true;
}

QByteArray fileSha256(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd())
        hash.addData(file.read(64 * 1024));
    return hash.result().toHex();
}

QString metadataValue(QSqlDatabase database, const QString &key)
{
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT value FROM pack_metadata WHERE key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next())
        return QString();
    return query.value(0).toString();
}

TravelPackValidationResult validateDatabase(const QString &packPath)
{
    TravelPackValidationResult result;
    if (!QFile::exists(packPath)) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("travel pack is unavailable");
        return result;
    }
    const QString connection = uniqueConnectionName(QStringLiteral("travel-pack-validate"));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    QUrl url = QUrl::fromLocalFile(QFileInfo(packPath).absoluteFilePath());
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
    url.setQuery(urlQuery);
    database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
    database.setDatabaseName(url.toString(QUrl::FullyEncoded));
    if (!database.open()) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery quickCheck(database);
    if (!quickCheck.exec(QStringLiteral("PRAGMA quick_check")) || !quickCheck.next() ||
            quickCheck.value(0).toString() != QStringLiteral("ok")) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack integrity check failed");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery applicationId(database);
    QSqlQuery userVersion(database);
    if (!applicationId.exec(QStringLiteral("PRAGMA application_id")) ||
            !applicationId.next() ||
            applicationId.value(0).toInt() != TravelPackFormat::ApplicationId ||
            !userVersion.exec(QStringLiteral("PRAGMA user_version")) ||
            !userVersion.next()) {
        result.error = TravelPackError::IncompatiblePack;
        result.diagnostic = QStringLiteral("travel pack identity is incompatible");
        closeConnection(&database, connection);
        return result;
    }
    result.schemaVersion = userVersion.value(0).toInt();
    if (result.schemaVersion != TravelPackBuilder::SchemaVersion) {
        result.error = TravelPackError::IncompatiblePack;
        result.diagnostic = QStringLiteral("travel pack schema version is incompatible");
        closeConnection(&database, connection);
        return result;
    }
    const QSet<QString> requiredTables = {
        QStringLiteral("pack_metadata"), QStringLiteral("rooms"),
        QStringLiteral("room_tags"), QStringLiteral("room_titles"),
        QStringLiteral("room_descriptions"), QStringLiteral("edges")
    };
    QSet<QString> tables;
    QSqlQuery objects(database);
    if (!objects.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'table'"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack schema cannot be read");
        closeConnection(&database, connection);
        return result;
    }
    while (objects.next())
        tables.insert(objects.value(0).toString());
    if (!tables.contains(requiredTables)) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack schema is incomplete");
        closeConnection(&database, connection);
        return result;
    }

    bool generationOk = false;
    bool roomCountOk = false;
    bool edgeCountOk = false;
    result.generation = metadataValue(database, QStringLiteral("generation")).toULongLong(&generationOk);
    result.roomCount = metadataValue(database, QStringLiteral("room_count")).toInt(&roomCountOk);
    result.edgeCount = metadataValue(database, QStringLiteral("edge_count")).toInt(&edgeCountOk);
    result.sourceSha256 = metadataValue(database, QStringLiteral("source_sha256")).toLatin1();
    if (metadataValue(database, QStringLiteral("schema_version")) !=
                QString::number(TravelPackBuilder::SchemaVersion) ||
            metadataValue(database, QStringLiteral("pack_kind")) !=
                QStringLiteral("dragonrealms-map") ||
            !generationOk || result.generation == 0 || !roomCountOk || result.roomCount < 0 ||
            !edgeCountOk || result.edgeCount < 0 ||
            !isLowercaseSha256(result.sourceSha256) ||
            result.generation != generationFromDigest(QByteArray::fromHex(result.sourceSha256))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack metadata is invalid");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery roomCount(database);
    QSqlQuery edgeCount(database);
    if (!roomCount.exec(QStringLiteral("SELECT COUNT(*) FROM rooms")) || !roomCount.next() ||
            roomCount.value(0).toInt() != result.roomCount ||
            !edgeCount.exec(QStringLiteral("SELECT COUNT(*) FROM edges")) || !edgeCount.next() ||
            edgeCount.value(0).toInt() != result.edgeCount) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack record count is inconsistent");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery foreignKeys(database);
    if (!foreignKeys.exec(QStringLiteral("PRAGMA foreign_key_check")) || foreignKeys.next()) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("travel pack relationships are corrupt");
        closeConnection(&database, connection);
        return result;
    }
    closeConnection(&database, connection);
    result.packSha256 = fileSha256(packPath);
    if (result.packSha256.size() != 64) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("travel pack cannot be hashed");
        return result;
    }
    result.ok = true;
    result.error = TravelPackError::None;
    result.diagnostic.clear();
    return result;
}

// data/event-rooms.json ({"events":[{"letter":"h","rooms":[{"name","title",
// "descriptions"}]}]}, embedded in the overrides document as
// "event_rooms") as identity -> key. A name that is not letter+number,
// or a letter that does not match its event, is a broken file: fail.
// `wordings` gets every description the file lists per key, so a wording
// the map source lacks (the game's night text) still reaches the room.
bool readEventRooms(const QJsonValue &value, QHash<QString, qint64> *out,
                    QHash<qint64, QStringList> *wordings, QString *diagnostic)
{
    for (const QJsonValue &eventValue :
         value.toObject().value(QStringLiteral("events")).toArray()) {
        const QJsonObject event = eventValue.toObject();
        const QString letter = event.value(QStringLiteral("letter")).toString();
        for (const QJsonValue &roomValue :
             event.value(QStringLiteral("rooms")).toArray()) {
            const QJsonObject room = roomValue.toObject();
            const QString name = room.value(QStringLiteral("name")).toString();
            qint64 key = 0;
            if (letter.size() != 1 || !name.startsWith(letter) ||
                    !eventRoomKeyFromName(name, &key)) {
                *diagnostic = QStringLiteral("event room name '%1' is not "
                                             "its event letter plus a number")
                                      .arg(name);
                return false;
            }
            const QString title = room.value(QStringLiteral("title")).toString();
            for (const QJsonValue &description :
                 room.value(QStringLiteral("descriptions")).toArray()) {
                out->insert(eventRoomIdentity(title, description.toString()), key);
                (*wordings)[key].append(description.toString());
            }
        }
    }
    return true;
}

} // namespace

TravelPackBuildResult TravelPackBuilder::build(const QByteArray &jsonSource,
                                               const QString &sourceName,
                                               const QString &destinationPath,
                                               const QByteArray &overridesJson)
{
    Q_UNUSED(sourceName);
    TravelPackBuildResult result;
    const SourceParseResult parsed = parseSource(jsonSource);
    if (!parsed.ok) {
        result.error = parsed.error;
        result.diagnostic = parsed.diagnostic;
        return result;
    }

    result.sourceSha256 = QCryptographicHash::hash(jsonSource, QCryptographicHash::Sha256).toHex();
    result.generation = generationFromDigest(QByteArray::fromHex(result.sourceSha256));

    // Event rooms (data/event-rooms.json in the overrides document): an
    // unnumbered room whose title + description is listed takes its
    // name's fixed key instead of the source-derived one.
    QHash<QString, qint64> eventRooms;
    QHash<qint64, QStringList> eventWordings;
    if (!overridesJson.trimmed().isEmpty()) {
        const QJsonObject overrides = QJsonDocument::fromJson(overridesJson).object();
        QString eventDiagnostic;
        if (!readEventRooms(overrides.value(QStringLiteral("event_rooms")),
                            &eventRooms, &eventWordings, &eventDiagnostic)) {
            result.error = TravelPackError::InvalidSource;
            result.diagnostic = eventDiagnostic;
            return result;
        }
    }

    QMap<qint64, qint64> legacyIdToKey;
    QList<BuiltRoom> builtRooms;
    QSet<qint64> usedKeys;
    for (const SourceRoom &room : parsed.rooms) {
        qint64 key = canonicalKeyFor(room, result.sourceSha256);
        if ((key & kSyntheticKeyFlag) != 0 && !eventRooms.isEmpty()) {
            for (const QString &description : room.descriptions) {
                const auto found = eventRooms.constFind(
                        eventRoomIdentity(room.title, description));
                if (found != eventRooms.constEnd()) {
                    key = found.value();
                    ++result.eventRoomCount;
                    break;
                }
            }
        }
        if (usedKeys.contains(key)) {
            result.error = TravelPackError::DuplicateRecord;
            result.diagnostic = QStringLiteral("duplicate room key after canonicalization");
            return result;
        }
        usedKeys.insert(key);
        legacyIdToKey.insert(room.legacyId, key);

        BuiltRoom builtRoom;
        builtRoom.key = key;
        builtRoom.legacyId = room.legacyId;
        builtRoom.title = room.title;
        if (!room.mapImage.isEmpty() && room.mapCoords.size() == 4) {
            builtRoom.mapImage = room.mapImage;
            builtRoom.hasMapPosition = true;
            builtRoom.mapX1 = room.mapCoords.at(0);
            builtRoom.mapY1 = room.mapCoords.at(1);
            builtRoom.mapX2 = room.mapCoords.at(2);
            builtRoom.mapY2 = room.mapCoords.at(3);
            ++result.mapPositionCount;
        }
        // Legacy tag lists occasionally contain exact duplicates or empty
        // entries; the runtime graph contract requires non-empty,
        // deduplicated tags, so the offline converter is where that noise
        // gets dropped (counted, not silent). Metadata tags are retained as
        // room capabilities. They remain ordinary data (not engine logic),
        // allowing Lua to consume facilities such as meta:trashcan:* without
        // another C++ change.
        for (const QString &tag : room.tags) {
            if (tag.isEmpty() || builtRoom.tags.contains(tag)) {
                ++result.droppedTagCount;
                continue;
            }
            if (tag.startsWith(QStringLiteral("meta:"))) {
                ++result.metadataTagCount;
            }
            builtRoom.tags.append(tag);
        }
        for (const QString &title : room.extraTitles) {
            if (title.isEmpty() || title == builtRoom.title ||
                    builtRoom.extraTitles.contains(title)) {
                ++result.droppedTitleVariantCount;
                continue;
            }
            builtRoom.extraTitles.append(title);
            ++result.extraTitleCount;
        }
        for (const QString &description : room.descriptions) {
            if (description.isEmpty() ||
                    builtRoom.descriptions.contains(description)) {
                ++result.droppedDescriptionCount;
                continue;
            }
            builtRoom.descriptions.append(description);
            ++result.descriptionCount;
        }
        // A named event room also takes the wordings the event file lists
        // that the map source lacks (same title + first sentence = same
        // wording), so GrayDR knows the room by either text.
        if (eventWordings.contains(key)) {
            QSet<QString> known;
            for (const QString &description : builtRoom.descriptions)
                known.insert(eventRoomIdentity(builtRoom.title, description));
            for (const QString &description : eventWordings.value(key)) {
                const QString identity = eventRoomIdentity(builtRoom.title, description);
                if (description.trimmed().isEmpty() || known.contains(identity))
                    continue;
                known.insert(identity);
                builtRoom.descriptions.append(description);
                ++result.eventDescriptionCount;
            }
        }
        builtRoom.synthetic = (key & kSyntheticKeyFlag) != 0;
        if (builtRoom.synthetic)
            ++result.syntheticKeyCount;
        builtRooms.append(builtRoom);
    }

    QList<BuiltEdge> builtEdges;
    for (const SourceRoom &room : parsed.rooms) {
        const qint64 fromKey = legacyIdToKey.value(room.legacyId);
        for (auto it = room.wayto.constBegin(); it != room.wayto.constEnd(); ++it) {
            qint64 destinationLegacyId = -1;
            if (!integerKey(it.key(), &destinationLegacyId) ||
                    !legacyIdToKey.contains(destinationLegacyId)) {
                ++result.excludedEdgeCount;
                continue;
            }
            BuiltEdge edge;
            edge.fromKey = fromKey;
            edge.toKey = legacyIdToKey.value(destinationLegacyId);
            edge.action = classifyWaytoValue(it.value());
            edge.cost = classifyTimetoValue(room.timeto.value(it.key()));
            // Community timeto data records 0.0 for edges nobody measured
            // — mostly secret passages ("go well" into Undershard). A
            // free edge outbids every honest one, so the planner funnels
            // whole routes through them (live-hit 2026-08-14: Shard ->
            // Therenborough planned through the Undershard smuggler
            // tunnels). Floor: plain directions cost at least one server
            // round trip; anything needing a named target at least a
            // second, matching the wayto converter's floor.
            {
                const qint64 floorMs =
                        edge.action.kind == TravelActionKind::Direction
                        ? 200 : 1000;
                if (edge.cost.ms < floorMs)
                    edge.cost.ms = floorMs;
            }
            if (edge.action.kind == TravelActionKind::Unsupported)
                ++result.unsupportedActionCount;
            builtEdges.append(edge);
        }
    }

    // Native per-route crossing data: each override replaces the action
    // of an existing edge (typically a quarantined lich-script crossing)
    // with a live-verified game command sequence. Fail-closed on unknown
    // edges or non-executable actions so map drift is caught offline.
    if (!overridesJson.trimmed().isEmpty()) {
        QJsonParseError overridesError;
        const QJsonDocument overridesDocument =
                QJsonDocument::fromJson(overridesJson, &overridesError);
        if (overridesError.error != QJsonParseError::NoError ||
                !overridesDocument.isObject()) {
            result.error = TravelPackError::InvalidSource;
            result.diagnostic =
                    QStringLiteral("edge overrides are not a JSON object: ")
                    + overridesError.errorString();
            return result;
        }
        const QJsonArray overrideEntries =
                overridesDocument.object().value(QStringLiteral("edges")).toArray();
        for (const QJsonValue &entryValue : overrideEntries) {
            const QJsonObject entry = entryValue.toObject();
            const qint64 fromKey = static_cast<qint64>(
                    entry.value(QStringLiteral("from")).toDouble(-1));
            const qint64 toKey = static_cast<qint64>(
                    entry.value(QStringLiteral("to")).toDouble(-1));
            // "benched": true quarantines the edge instead of replacing
            // it: for conditional movements (skill checks, access gates)
            // the engine cannot qualify yet.
            const bool benched =
                    entry.value(QStringLiteral("benched")).toBool(false);
            // "optional": true marks machine-generated entries (the
            // wayto converter, 2026-08-14): a non-matching edge or an
            // unclassifiable action is SKIPPED and counted instead of
            // aborting the build. Hand-written entries stay fail-closed.
            const bool optionalEntry =
                    entry.value(QStringLiteral("optional")).toBool(false);
            const QString procedureName =
                    entry.value(QStringLiteral("procedure")).toString();
            const QString actionText =
                    entry.value(QStringLiteral("action")).toString();
            TravelAction action;
            if (benched) {
                action = unsupportedAction(QStringLiteral("override-benched"));
            } else if (!procedureName.isEmpty()) {
                // Named multi-step crossing performed from
                // data/travel-crossings.yaml at runtime (fail-closed
                // there if the name is unknown).
                action.kind = TravelActionKind::Procedure;
                action.text = procedureName;
            } else {
                action = classifyWaytoValue(QJsonValue(actionText), true);
            }
            if (!benched && procedureName.isEmpty() &&
                    (action.kind == TravelActionKind::Unsupported ||
                     action.kind == TravelActionKind::Unspecified)) {
                if (optionalEntry) {
                    ++result.skippedOptionalOverrideCount;
                    continue;
                }
                result.error = TravelPackError::InvalidSource;
                result.diagnostic =
                        QStringLiteral("edge override %1->%2 action does not "
                                       "classify as executable: %3")
                                .arg(fromKey).arg(toKey).arg(actionText);
                return result;
            }
            // Optional per-edge traveler conditions (see
            // travel-conditions-model.md): validated here so a typo'd
            // condition aborts the pack build instead of silently
            // shipping an edge nobody can use.
            QList<TravelCondition> conditions;
            const QJsonArray conditionEntries =
                    entry.value(QStringLiteral("conditions")).toArray();
            for (const QJsonValue &conditionValue : conditionEntries) {
                const QJsonObject conditionObject = conditionValue.toObject();
                const QString kindName =
                        conditionObject.value(QStringLiteral("kind")).toString();
                TravelCondition condition;
                if (kindName == QStringLiteral("at_least")) {
                    condition.kind = TravelConditionKind::FactAtLeast;
                } else if (kindName == QStringLiteral("equals")) {
                    condition.kind = TravelConditionKind::FactEquals;
                } else {
                    result.error = TravelPackError::InvalidSource;
                    result.diagnostic = QStringLiteral(
                            "edge override %1->%2 condition kind must be "
                            "'equals' or 'at_least': %3")
                            .arg(fromKey).arg(toKey).arg(kindName);
                    return result;
                }
                condition.key =
                        conditionObject.value(QStringLiteral("key")).toString();
                condition.value =
                        conditionObject.value(QStringLiteral("value"))
                                .toVariant().toString();
                if (condition.key.isEmpty() || condition.value.isEmpty()) {
                    result.error = TravelPackError::InvalidSource;
                    result.diagnostic = QStringLiteral(
                            "edge override %1->%2 condition needs key and "
                            "value").arg(fromKey).arg(toKey);
                    return result;
                }
                conditions.append(condition);
            }

            bool applied = false;
            for (BuiltEdge &edge : builtEdges) {
                if (edge.fromKey != fromKey || edge.toKey != toKey)
                    continue;
                if (edge.action.kind == TravelActionKind::Unsupported)
                    --result.unsupportedActionCount;
                edge.action = action;
                if (action.kind == TravelActionKind::Unsupported)
                    ++result.unsupportedActionCount;
                if (entry.contains(QStringLiteral("cost_ms"))) {
                    edge.cost.ms = static_cast<qint64>(
                            entry.value(QStringLiteral("cost_ms")).toDouble(0));
                    edge.cost.provenance = TravelCostProvenance::Measured;
                }
                edge.conditions = conditions;
                applied = true;
            }
            if (!applied) {
                // "add": true creates a NEW edge instead of modifying
                // one — for passages the community map never had (the
                // Segoltha bank-hop, 2026-08-14). Both rooms must exist.
                if (entry.value(QStringLiteral("add")).toBool(false)) {
                    bool fromExists = false;
                    bool toExists = false;
                    for (const BuiltRoom &room : builtRooms) {
                        fromExists = fromExists || room.key == fromKey;
                        toExists = toExists || room.key == toKey;
                    }
                    if (fromExists && toExists) {
                        BuiltEdge added;
                        added.fromKey = fromKey;
                        added.toKey = toKey;
                        added.action = action;
                        added.cost.ms = static_cast<qint64>(
                                entry.value(QStringLiteral("cost_ms"))
                                        .toDouble(3000));
                        added.cost.provenance =
                                TravelCostProvenance::Estimated;
                        added.conditions = conditions;
                        builtEdges.append(added);
                        ++result.overrideEdgeCount;
                        continue;
                    }
                }
                if (optionalEntry) {
                    ++result.skippedOptionalOverrideCount;
                    continue;
                }
                result.error = TravelPackError::InvalidSource;
                result.diagnostic =
                        QStringLiteral("edge override %1->%2 matches no edge "
                                       "in the source map")
                                .arg(fromKey).arg(toKey);
                return result;
            }
            ++result.overrideEdgeCount;
        }
        // Learned-map supplement (user design 2026-08-14: the engine
        // records every room and transition it observes while walking —
        // crossings' interiors, the community map's blind spots — and
        // this merges them in at the LOWEST priority: rooms only when
        // absent, edges only when no from->to edge exists at all. The
        // map grows from play instead of staying frozen community data.
        const QJsonObject supplement = overridesDocument.object()
                .value(QStringLiteral("supplement")).toObject();
        if (!supplement.isEmpty()) {
            QSet<qint64> existingRooms;
            for (const BuiltRoom &room : builtRooms)
                existingRooms.insert(room.key);
            for (const QJsonValue &roomValue :
                 supplement.value(QStringLiteral("rooms")).toArray()) {
                const QJsonObject roomObject = roomValue.toObject();
                const qint64 key = static_cast<qint64>(
                        roomObject.value(QStringLiteral("key")).toDouble(-1));
                if (key <= 0 || existingRooms.contains(key))
                    continue;
                BuiltRoom learned;
                learned.key = key;
                // legacy_id is UNIQUE in the pack schema; learned rooms
                // have no community id, so use the negated key.
                learned.legacyId = -key;
                learned.title =
                        roomObject.value(QStringLiteral("title")).toString();
                // Tags recorded with the room ("dark": needs a light).
                for (const QJsonValue &tagValue :
                     roomObject.value(QStringLiteral("tags")).toArray()) {
                    const QString tag = tagValue.toString().trimmed();
                    if (!tag.isEmpty() && !learned.tags.contains(tag))
                        learned.tags.append(tag);
                }
                builtRooms.append(learned);
                existingRooms.insert(key);
                ++result.supplementRoomCount;
            }
            QSet<QPair<qint64, qint64>> existingPairs;
            for (const BuiltEdge &edge : builtEdges)
                existingPairs.insert(qMakePair(edge.fromKey, edge.toKey));
            for (const QJsonValue &edgeValue :
                 supplement.value(QStringLiteral("edges")).toArray()) {
                const QJsonObject edgeObject = edgeValue.toObject();
                const qint64 fromKey = static_cast<qint64>(
                        edgeObject.value(QStringLiteral("from")).toDouble(-1));
                const qint64 toKey = static_cast<qint64>(
                        edgeObject.value(QStringLiteral("to")).toDouble(-1));
                if (fromKey <= 0 || toKey <= 0 ||
                        !existingRooms.contains(fromKey) ||
                        !existingRooms.contains(toKey) ||
                        existingPairs.contains(qMakePair(fromKey, toKey)))
                    continue;
                const TravelAction action = classifyWaytoValue(QJsonValue(
                        edgeObject.value(QStringLiteral("action"))
                                .toString()));
                if (action.kind == TravelActionKind::Unsupported ||
                        action.kind == TravelActionKind::Unspecified)
                    continue;
                BuiltEdge learned;
                learned.fromKey = fromKey;
                learned.toKey = toKey;
                learned.action = action;
                learned.cost.ms = static_cast<qint64>(
                        edgeObject.value(QStringLiteral("cost_ms"))
                                .toDouble(3000));
                learned.cost.provenance = TravelCostProvenance::Estimated;
                // Passage-interior edges carry capability gates.
                for (const QJsonValue &conditionValue :
                     edgeObject.value(QStringLiteral("conditions"))
                             .toArray()) {
                    const QJsonObject conditionObject =
                            conditionValue.toObject();
                    TravelCondition condition;
                    const QString kindName = conditionObject
                            .value(QStringLiteral("kind")).toString();
                    if (kindName == QStringLiteral("at_least"))
                        condition.kind = TravelConditionKind::FactAtLeast;
                    else if (kindName == QStringLiteral("equals"))
                        condition.kind = TravelConditionKind::FactEquals;
                    else
                        continue;
                    condition.key = conditionObject
                            .value(QStringLiteral("key")).toString();
                    condition.value = conditionObject
                            .value(QStringLiteral("value"))
                            .toVariant().toString();
                    if (!condition.key.isEmpty() &&
                            !condition.value.isEmpty())
                        learned.conditions.append(condition);
                }
                builtEdges.append(learned);
                existingPairs.insert(qMakePair(fromKey, toKey));
                ++result.supplementEdgeCount;
            }
        }
        // Room tags from the overrides' "rooms" list (Data Editor, Map tab,
        // 2026-10-10): tags are ADDED to a room the map already has (a
        // dark room marked by hand); an unknown room is skipped, never
        // fatal, so a room that left the community map cannot break the
        // build. A tag may also be removed with "remove_tags".
        for (const QJsonValue &roomValue :
             overridesDocument.object().value(QStringLiteral("rooms")).toArray()) {
            const QJsonObject roomObject = roomValue.toObject();
            const qint64 key = static_cast<qint64>(
                    roomObject.value(QStringLiteral("key")).toDouble(-1));
            if (key <= 0)
                continue;
            for (BuiltRoom &room : builtRooms) {
                if (room.key != key)
                    continue;
                bool changed = false;
                for (const QJsonValue &tagValue :
                     roomObject.value(QStringLiteral("tags")).toArray()) {
                    const QString tag = tagValue.toString().trimmed();
                    if (!tag.isEmpty() && !room.tags.contains(tag)) {
                        room.tags.append(tag);
                        changed = true;
                    }
                }
                for (const QJsonValue &tagValue :
                     roomObject.value(QStringLiteral("remove_tags")).toArray()) {
                    const QString tag = tagValue.toString().trimmed();
                    if (room.tags.removeAll(tag) > 0)
                        changed = true;
                }
                if (changed)
                    ++result.roomTagOverrideCount;
                break;
            }
        }
    }

    result.roomCount = builtRooms.size();
    result.edgeCount = builtEdges.size();

    const QFileInfo destination(destinationPath);
    QDir directory = destination.absoluteDir();
    if (!directory.exists()) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("travel pack destination directory is unavailable");
        return result;
    }
    QTemporaryFile temporary(directory.filePath(QStringLiteral(".travel-pack-XXXXXX.sqlite3")));
    temporary.setAutoRemove(true);
    if (!temporary.open()) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("temporary travel pack cannot be created");
        return result;
    }
    const QString temporaryPath = temporary.fileName();
    temporary.close();
    QString diagnostic;
    if (!buildDatabase(temporaryPath, builtRooms, builtEdges, result.sourceSha256,
                       result.generation, &diagnostic)) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = diagnostic;
        return result;
    }
    const TravelPackValidationResult validation = validateDatabase(temporaryPath);
    if (!validation.ok) {
        result.error = validation.error;
        result.diagnostic = validation.diagnostic;
        return result;
    }
    QFile input(temporaryPath);
    QSaveFile output(destinationPath);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("travel pack output cannot be opened");
        return result;
    }
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(64 * 1024);
        if (chunk.isEmpty() && input.error() != QFile::NoError) {
            result.error = TravelPackError::StorageFailure;
            result.diagnostic = QStringLiteral("temporary travel pack cannot be read");
            output.cancelWriting();
            return result;
        }
        if (output.write(chunk) != chunk.size()) {
            result.error = TravelPackError::StorageFailure;
            result.diagnostic = QStringLiteral("travel pack output write failed");
            output.cancelWriting();
            return result;
        }
    }
    if (!output.commit()) {
        result.error = TravelPackError::StorageFailure;
        result.diagnostic = QStringLiteral("travel pack output could not be committed");
        return result;
    }
    result.packSha256 = fileSha256(destinationPath);
    result.ok = true;
    result.error = TravelPackError::None;
    result.diagnostic.clear();
    return result;
}

TravelPackValidationResult TravelPackBuilder::validate(const QString &packPath)
{
    return validateDatabase(packPath);
}

} // namespace GrayEngine
