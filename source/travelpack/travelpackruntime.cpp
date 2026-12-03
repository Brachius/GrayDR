#include "travelpackruntime.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>

namespace GrayEngine {

namespace {

QString boundedDiagnostic(const QString &message)
{
    const QString clean = message.simplified();
    return clean.size() <= 320 ? clean : clean.left(317) + QStringLiteral("...");
}

QString uniqueConnectionName()
{
    return QStringLiteral("travel-pack-load-") +
            QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void closeConnection(QSqlDatabase *database, const QString &name)
{
    database->close();
    *database = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

bool directionFromName(const QString &name, TravelDirection *out)
{
    static const QMap<QString, TravelDirection> table = {
        {QStringLiteral("north"), TravelDirection::North},
        {QStringLiteral("south"), TravelDirection::South},
        {QStringLiteral("east"), TravelDirection::East},
        {QStringLiteral("west"), TravelDirection::West},
        {QStringLiteral("northeast"), TravelDirection::Northeast},
        {QStringLiteral("northwest"), TravelDirection::Northwest},
        {QStringLiteral("southeast"), TravelDirection::Southeast},
        {QStringLiteral("southwest"), TravelDirection::Southwest},
        {QStringLiteral("up"), TravelDirection::Up},
        {QStringLiteral("down"), TravelDirection::Down},
        {QStringLiteral("out"), TravelDirection::Out},
        {QStringLiteral("aft"), TravelDirection::Aft},
        {QStringLiteral("forward"), TravelDirection::Forward},
        {QStringLiteral("port"), TravelDirection::Port},
        {QStringLiteral("starboard"), TravelDirection::Starboard}
    };
    const auto it = table.constFind(name);
    if (it == table.constEnd())
        return false;
    *out = it.value();
    return true;
}

bool actionKindFromName(const QString &name, TravelActionKind *out)
{
    static const QMap<QString, TravelActionKind> table = {
        {QStringLiteral("direction"), TravelActionKind::Direction},
        {QStringLiteral("go"), TravelActionKind::Go},
        {QStringLiteral("climb"), TravelActionKind::Climb},
        {QStringLiteral("wait"), TravelActionKind::Wait},
        {QStringLiteral("say"), TravelActionKind::Say},
        {QStringLiteral("interact"), TravelActionKind::Interact},
        {QStringLiteral("compound"), TravelActionKind::Compound},
        {QStringLiteral("procedure"), TravelActionKind::Procedure},
        {QStringLiteral("unsupported"), TravelActionKind::Unsupported}
    };
    const auto it = table.constFind(name);
    if (it == table.constEnd())
        return false;
    *out = it.value();
    return true;
}

bool provenanceFromName(const QString &name, TravelCostProvenance *out)
{
    if (name == QStringLiteral("measured")) {
        *out = TravelCostProvenance::Measured;
        return true;
    }
    if (name == QStringLiteral("estimated")) {
        *out = TravelCostProvenance::Estimated;
        return true;
    }
    if (name == QStringLiteral("unknown")) {
        *out = TravelCostProvenance::Unknown;
        return true;
    }
    return false;
}

bool actionFromPayload(TravelActionKind kind, const QJsonObject &payload,
                       bool allowCompound, TravelAction *out,
                       QString *diagnostic)
{
    TravelAction action;
    action.kind = kind;
    switch (kind) {
    case TravelActionKind::Direction: {
        const QJsonValue value = payload.value(QStringLiteral("direction"));
        if (!value.isString() ||
                !directionFromName(value.toString(), &action.direction)) {
            *diagnostic = QStringLiteral("edge has an unknown direction payload");
            return false;
        }
        break;
    }
    case TravelActionKind::Go:
    case TravelActionKind::Climb:
    case TravelActionKind::Say:
    case TravelActionKind::Interact:
    case TravelActionKind::Procedure:
    case TravelActionKind::Unsupported: {
        const QJsonValue value = payload.value(QStringLiteral("text"));
        if (!value.isString()) {
            *diagnostic = QStringLiteral("edge action payload is missing text");
            return false;
        }
        action.text = value.toString();
        break;
    }
    case TravelActionKind::Wait: {
        const QJsonValue value = payload.value(QStringLiteral("wait_ms"));
        if (!value.isDouble()) {
            *diagnostic = QStringLiteral("edge wait payload is missing wait_ms");
            return false;
        }
        action.waitMs = static_cast<qint64>(value.toDouble());
        break;
    }
    case TravelActionKind::Compound: {
        if (!allowCompound) {
            *diagnostic = QStringLiteral("edge contains a nested compound action");
            return false;
        }
        const QJsonValue value = payload.value(QStringLiteral("steps"));
        if (!value.isArray()) {
            *diagnostic = QStringLiteral("edge compound payload is missing steps");
            return false;
        }
        const QJsonArray steps = value.toArray();
        for (const QJsonValue &stepValue : steps) {
            if (!stepValue.isObject()) {
                *diagnostic = QStringLiteral("edge compound step is not an object");
                return false;
            }
            const QJsonObject stepObject = stepValue.toObject();
            TravelActionKind stepKind = TravelActionKind::Unspecified;
            if (!stepObject.value(QStringLiteral("kind")).isString() ||
                    !actionKindFromName(
                        stepObject.value(QStringLiteral("kind")).toString(),
                        &stepKind)) {
                *diagnostic = QStringLiteral("edge compound step has an unknown kind");
                return false;
            }
            TravelAction step;
            if (!actionFromPayload(stepKind, stepObject, false, &step, diagnostic))
                return false;
            action.steps.append(step);
        }
        break;
    }
    case TravelActionKind::Unspecified:
        *diagnostic = QStringLiteral("edge action kind is unspecified");
        return false;
    }
    *out = action;
    return true;
}

} // namespace

TravelPackLoadResult TravelPackRuntime::load(const QString &packPath)
{
    TravelPackLoadResult result;
    graph_ = TravelGraph();
    eventRooms_.clear();
    loaded_ = false;

    QElapsedTimer timer;
    timer.start();

    const TravelPackValidationResult validation = TravelPackBuilder::validate(packPath);
    if (!validation.ok) {
        result.error = validation.error;
        result.diagnostic = validation.diagnostic;
        return result;
    }
    packGeneration_ = validation.generation;
    sourceSha256_ = validation.sourceSha256;
    packSha256_ = validation.packSha256;
    packPath_ = packPath;

    const QString connection = uniqueConnectionName();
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

    QMap<qint64, QStringList> tagsByRoom;
    QSqlQuery tagQuery(database);
    if (!tagQuery.exec(QStringLiteral(
            "SELECT room_key,tag FROM room_tags ORDER BY room_key,ordinal"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(tagQuery.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    while (tagQuery.next())
        tagsByRoom[tagQuery.value(0).toLongLong()].append(tagQuery.value(1).toString());

    QMap<qint64, QStringList> extraTitlesByRoom;
    QSqlQuery titleQuery(database);
    if (!titleQuery.exec(QStringLiteral(
            "SELECT room_key,title FROM room_titles ORDER BY room_key,ordinal"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(titleQuery.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    while (titleQuery.next())
        extraTitlesByRoom[titleQuery.value(0).toLongLong()]
                .append(titleQuery.value(1).toString());

    QMap<qint64, QStringList> descriptionsByRoom;
    QSqlQuery descriptionQuery(database);
    if (!descriptionQuery.exec(QStringLiteral(
            "SELECT room_key,description FROM room_descriptions "
            "ORDER BY room_key,ordinal"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(descriptionQuery.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    while (descriptionQuery.next())
        descriptionsByRoom[descriptionQuery.value(0).toLongLong()]
                .append(descriptionQuery.value(1).toString());

    QSqlQuery roomQuery(database);
    if (!roomQuery.exec(QStringLiteral(
            "SELECT room_key,title FROM rooms ORDER BY room_key"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(roomQuery.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    while (roomQuery.next()) {
        TravelRoom room;
        room.roomId = roomQuery.value(0).toLongLong();
        room.title = roomQuery.value(1).toString();
        room.tags = tagsByRoom.value(room.roomId);
        room.extraTitles = extraTitlesByRoom.value(room.roomId);
        room.descriptions = descriptionsByRoom.value(room.roomId);
        if (eventRoomName(room.roomId, nullptr)) {
            const QStringList titles = QStringList(room.title) + room.extraTitles;
            for (const QString &title : titles) {
                for (const QString &description : room.descriptions) {
                    const QString identity = eventRoomIdentity(title, description);
                    const auto found = eventRooms_.constFind(identity);
                    eventRooms_.insert(identity, found == eventRooms_.constEnd() ||
                                                         found.value() == room.roomId
                                                     ? room.roomId : -1);
                }
            }
        }
        const TravelMutationResult added = graph_.addRoom(room);
        if (!added.accepted) {
            result.error = TravelPackError::CorruptPack;
            result.diagnostic = QStringLiteral(
                    "pack room %1 violates the graph contract (reason %2)")
                    .arg(room.roomId)
                    .arg(static_cast<int>(added.reason));
            closeConnection(&database, connection);
            graph_ = TravelGraph();
            return result;
        }
    }

    QSqlQuery edgeQuery(database);
    if (!edgeQuery.exec(QStringLiteral(
            "SELECT from_key,to_key,action_kind,action_payload,cost_ms,"
            "cost_provenance,conditions FROM edges "
            "ORDER BY from_key,to_key"))) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(edgeQuery.lastError().text());
        closeConnection(&database, connection);
        graph_ = TravelGraph();
        return result;
    }
    while (edgeQuery.next()) {
        TravelEdge edge;
        edge.fromRoomId = edgeQuery.value(0).toLongLong();
        edge.toRoomId = edgeQuery.value(1).toLongLong();

        TravelActionKind kind = TravelActionKind::Unspecified;
        QString diagnostic;
        if (!actionKindFromName(edgeQuery.value(2).toString(), &kind)) {
            result.error = TravelPackError::CorruptPack;
            result.diagnostic = QStringLiteral("pack edge has unknown action kind");
            closeConnection(&database, connection);
            graph_ = TravelGraph();
            return result;
        }
        const QJsonDocument payload =
                QJsonDocument::fromJson(edgeQuery.value(3).toString().toUtf8());
        if (!payload.isObject() ||
                !actionFromPayload(kind, payload.object(), true, &edge.action,
                                   &diagnostic)) {
            result.error = TravelPackError::CorruptPack;
            result.diagnostic = diagnostic.isEmpty()
                    ? QStringLiteral("pack edge payload is malformed") : diagnostic;
            closeConnection(&database, connection);
            graph_ = TravelGraph();
            return result;
        }
        edge.cost.ms = edgeQuery.value(4).toLongLong();
        if (!provenanceFromName(edgeQuery.value(5).toString(),
                                &edge.cost.provenance)) {
            result.error = TravelPackError::CorruptPack;
            result.diagnostic = QStringLiteral("pack edge has unknown cost provenance");
            closeConnection(&database, connection);
            graph_ = TravelGraph();
            return result;
        }
        const QString conditionsJson = edgeQuery.value(6).toString();
        if (!conditionsJson.isEmpty()) {
            const QJsonDocument conditionsDocument =
                    QJsonDocument::fromJson(conditionsJson.toUtf8());
            if (!conditionsDocument.isArray()) {
                result.error = TravelPackError::CorruptPack;
                result.diagnostic =
                        QStringLiteral("pack edge conditions are not a "
                                       "JSON array");
                closeConnection(&database, connection);
                graph_ = TravelGraph();
                return result;
            }
            for (const QJsonValue &conditionValue :
                 conditionsDocument.array()) {
                const QJsonObject conditionObject = conditionValue.toObject();
                const QString kindName =
                        conditionObject.value(QStringLiteral("kind")).toString();
                TravelCondition condition;
                if (kindName == QStringLiteral("at_least")) {
                    condition.kind = TravelConditionKind::FactAtLeast;
                } else if (kindName == QStringLiteral("equals")) {
                    condition.kind = TravelConditionKind::FactEquals;
                } else {
                    result.error = TravelPackError::CorruptPack;
                    result.diagnostic = QStringLiteral(
                            "pack edge condition has unknown kind");
                    closeConnection(&database, connection);
                    graph_ = TravelGraph();
                    return result;
                }
                condition.key =
                        conditionObject.value(QStringLiteral("key")).toString();
                condition.value =
                        conditionObject.value(QStringLiteral("value")).toString();
                edge.conditions.append(condition);
            }
        }
        const TravelMutationResult added = graph_.addEdge(edge);
        if (!added.accepted) {
            result.error = TravelPackError::CorruptPack;
            result.diagnostic = QStringLiteral(
                    "pack edge %1->%2 violates the graph contract (reason %3)")
                    .arg(edge.fromRoomId)
                    .arg(edge.toRoomId)
                    .arg(static_cast<int>(added.reason));
            closeConnection(&database, connection);
            graph_ = TravelGraph();
            return result;
        }
    }
    closeConnection(&database, connection);

    if (graph_.roomCount() != validation.roomCount ||
            graph_.edgeCount() != validation.edgeCount) {
        result.error = TravelPackError::CorruptPack;
        result.diagnostic = QStringLiteral("loaded graph counts disagree with pack metadata");
        graph_ = TravelGraph();
        return result;
    }

    loaded_ = true;
    result.ok = true;
    result.error = TravelPackError::None;
    result.loadMs = timer.elapsed();
    result.roomCount = graph_.roomCount();
    result.edgeCount = graph_.edgeCount();
    return result;
}


namespace {

// Same immutable read-only open the loader uses. Map queries run against
// the pack on disk rather than a cached copy in memory, because the map
// window is opened occasionally and the graph is shared by every
// character in the process; holding ~14k positions resident for a window
// nobody may open is the kind of cost this engine exists to avoid.
bool openPackReadOnly(const QString &packPath, QSqlDatabase *database,
                      QString *connection)
{
    *connection = uniqueConnectionName();
    *database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), *connection);
    QUrl url = QUrl::fromLocalFile(QFileInfo(packPath).absoluteFilePath());
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
    url.setQuery(urlQuery);
    database->setConnectOptions(
            QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
    database->setDatabaseName(url.toString(QUrl::FullyEncoded));
    if (!database->open()) {
        closeConnection(database, *connection);
        return false;
    }
    return true;
}

void readMapRow(const QSqlQuery &query, TravelMapPosition *out)
{
    out->roomId = query.value(0).toLongLong();
    out->image = query.value(1).toString();
    out->x1 = query.value(2).toLongLong();
    out->y1 = query.value(3).toLongLong();
    out->x2 = query.value(4).toLongLong();
    out->y2 = query.value(5).toLongLong();
    out->title = query.value(6).toString();
}

} // namespace

qint64 TravelPackRuntime::unnumberedRoomKey(const QString &title,
                                            const QString &description) const
{
    if (!loaded_)
        return -1;
    return eventRooms_.value(eventRoomIdentity(title, description), -1);
}

bool TravelPackRuntime::mapPosition(qint64 roomId, TravelMapPosition *out) const
{
    if (out == nullptr || packPath_.isEmpty() || !loaded_)
        return false;
    QSqlDatabase database;
    QString connection;
    if (!openPackReadOnly(packPath_, &database, &connection))
        return false;
    bool found = false;
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT p.room_key,p.image,p.x1,p.y1,p.x2,p.y2,r.title "
            "FROM room_map_positions p "
            "JOIN rooms r ON r.room_key = p.room_key "
            "WHERE p.room_key = ?"));
    query.addBindValue(roomId);
    if (query.exec() && query.next()) {
        readMapRow(query, out);
        found = true;
    }
    closeConnection(&database, connection);
    return found;
}

QList<TravelMapPosition> TravelPackRuntime::roomsOnMapImage(
        const QString &image) const
{
    QList<TravelMapPosition> rooms;
    if (image.isEmpty() || image.size() > 256 || packPath_.isEmpty() || !loaded_)
        return rooms;
    QSqlDatabase database;
    QString connection;
    if (!openPackReadOnly(packPath_, &database, &connection))
        return rooms;
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT p.room_key,p.image,p.x1,p.y1,p.x2,p.y2,r.title "
            "FROM room_map_positions p "
            "JOIN rooms r ON r.room_key = p.room_key "
            "WHERE p.image = ? ORDER BY p.room_key"));
    query.addBindValue(image);
    if (query.exec()) {
        // The busiest picture in the corpus holds 330 rooms; the cap is a
        // bound against a malformed pack, never a real limit.
        const int maximumRooms = 4096;
        while (query.next() && rooms.size() < maximumRooms) {
            TravelMapPosition position;
            readMapRow(query, &position);
            rooms.append(position);
        }
    }
    closeConnection(&database, connection);
    return rooms;
}

} // namespace GrayEngine
