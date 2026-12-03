#include <QtTest>

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "travelpackbuilder.h"

using namespace GrayEngine;

namespace {

QJsonObject room(qint64 id, const QJsonArray &uid, const QJsonObject &wayto,
                 const QJsonObject &timeto, const QString &title = QString()) {
    QJsonObject value;
    value.insert(QStringLiteral("id"), id);
    if (!uid.isEmpty())
        value.insert(QStringLiteral("uid"), uid);
    if (!title.isEmpty())
        value.insert(QStringLiteral("title"), QJsonArray{title});
    value.insert(QStringLiteral("wayto"), wayto);
    value.insert(QStringLiteral("timeto"), timeto);
    return value;
}

// A single source room (id=1) reaching every classified action kind and
// every cost-provenance case, plus three destination keys that must be
// excluded (empty key, non-numeric key, numeric key with no matching room).
// Rooms id=2..9 are minimal destinations exercising uid/synthetic keying:
// id=3 has only the observed uid-0 sentinel, id=4 has no uid at all.
QByteArray fixtureSource() {
    QJsonObject wayto{
        {QStringLiteral("2"), QStringLiteral("north")},
        {QStringLiteral("3"), QStringLiteral("go door")},
        {QStringLiteral("4"), QStringLiteral("climb rope")},
        {QStringLiteral("5"), QStringLiteral("wait 2")},
        {QStringLiteral("6"), QStringLiteral("say \"hi\"")},
        {QStringLiteral("7"), QStringLiteral("swim river")},
        {QStringLiteral("8"), QStringLiteral("north;go door")},
        {QStringLiteral("9"), QStringLiteral("###garbled###")},
        {QStringLiteral(""), QStringLiteral("broken-key")},
        {QStringLiteral("NOTES"), QStringLiteral("see notes")},
        {QStringLiteral("99"), QStringLiteral("north")}
    };
    QJsonObject timeto{
        {QStringLiteral("2"), 0.5},
        {QStringLiteral("3"), QStringLiteral("5")},
        {QStringLiteral("4"), QJsonValue()},
        {QStringLiteral("5"), 0.2},
        {QStringLiteral("6"), 0.2},
        {QStringLiteral("7"), 0.2},
        {QStringLiteral("8"), 0.6}
        // "9" deliberately has no timeto entry: missing -> Unknown provenance.
    };

    QJsonObject alpha = room(1, QJsonArray{501}, wayto, timeto,
                             QStringLiteral("Alpha"));
    // Title variants, description variants (with a duplicate and an empty
    // entry to drop), and tags including retained meta:* map metadata.
    alpha.insert(QStringLiteral("title"),
                 QJsonArray{QStringLiteral("Alpha"),
                            QStringLiteral("Alpha (night)")});
    alpha.insert(QStringLiteral("description"),
                 QJsonArray{QStringLiteral("A sunny square."),
                            QStringLiteral("A moonlit square."),
                            QStringLiteral("A sunny square."),
                            QStringLiteral("")});
    alpha.insert(QStringLiteral("tags"),
                 QJsonArray{QStringLiteral("bank"),
                            QStringLiteral("meta:mapname:Test Page"),
                            QStringLiteral("meta:mapcategory:Test")});

    QJsonArray rooms{
        alpha,
        room(2, QJsonArray{502}, QJsonObject(), QJsonObject()),
        room(3, QJsonArray{0}, QJsonObject(), QJsonObject()),
        room(4, QJsonArray(), QJsonObject(), QJsonObject()),
        room(5, QJsonArray{505}, QJsonObject(), QJsonObject()),
        room(6, QJsonArray{506}, QJsonObject(), QJsonObject()),
        room(7, QJsonArray{507}, QJsonObject(), QJsonObject()),
        room(8, QJsonArray{508}, QJsonObject(), QJsonObject()),
        room(9, QJsonArray{509}, QJsonObject(), QJsonObject())
    };
    return QJsonDocument(rooms).toJson(QJsonDocument::Compact);
}

QByteArray readBytes(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

QByteArray sha256(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

QString connectionName(const QString &prefix) {
    return prefix + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QSqlDatabase openDatabase(const QString &path, const QString &name, bool immutable) {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    if (immutable) {
        QUrl url = QUrl::fromLocalFile(path);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
        url.setQuery(query);
        database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        database.setDatabaseName(url.toString(QUrl::FullyEncoded));
    } else {
        database.setDatabaseName(path);
    }
    return database;
}

void closeDatabase(QSqlDatabase *database, const QString &name) {
    database->close();
    *database = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

qint64 roomKeyForLegacyId(QSqlDatabase database, qint64 legacyId, bool *synthetic = nullptr) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT room_key,is_synthetic_key FROM rooms WHERE legacy_id = ?"));
    query.addBindValue(legacyId);
    if (!query.exec() || !query.next())
        return -1;
    if (synthetic)
        *synthetic = query.value(1).toInt() != 0;
    return query.value(0).toLongLong();
}

QJsonObject edgePayload(QSqlDatabase database, qint64 fromKey, qint64 toKey,
                       QString *kind, qint64 *costMs, QString *provenance) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT action_kind,action_payload,cost_ms,cost_provenance "
            "FROM edges WHERE from_key = ? AND to_key = ?"));
    query.addBindValue(fromKey);
    query.addBindValue(toKey);
    if (!query.exec() || !query.next())
        return QJsonObject();
    *kind = query.value(0).toString();
    *costMs = query.value(2).toLongLong();
    *provenance = query.value(3).toString();
    return QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
}

} // namespace

class EngineTravelPackTest : public QObject {
    Q_OBJECT

private slots:
    void deterministicBuilderEmitsCompleteVersionedPack();
    void keysOnUidAndMintsDeterministicSyntheticKeysForRoomsWithoutOne();
    void excludesInvalidAndDanglingDestinationsWithDiagnostics();
    void classifiesEveryTypedActionKind();
    void normalizesObservedClimbAbbreviations();
    void plainCommandWaytosBecomeInteractEdges();
    void classifiesCostProvenance();
    void schemaDriftAndDuplicateIdsFailClosed();
    void corruptAndIncompatiblePacksAreRejected();
    void immutableReadOnlyOpenSupportsQueriesButRejectsWrites();
    void quarantinesLichScriptWaytosAndAppliesEdgeOverrides();
    void roomTagsComeFromTheSupplementAndTheOverrides();
};

void EngineTravelPackTest::deterministicBuilderEmitsCompleteVersionedPack() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QByteArray source = fixtureSource();
    const QString firstPath = temporary.filePath(QStringLiteral("first.sqlite3"));
    const QString secondPath = temporary.filePath(QStringLiteral("second.sqlite3"));

    const TravelPackBuildResult first = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), firstPath);
    QVERIFY2(first.ok, qPrintable(first.diagnostic));
    const TravelPackBuildResult second = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), secondPath);
    QVERIFY2(second.ok, qPrintable(second.diagnostic));

    QCOMPARE(first.roomCount, 9);
    QCOMPARE(first.edgeCount, 8);
    QCOMPARE(first.excludedEdgeCount, 3);
    QCOMPARE(first.syntheticKeyCount, 2);
    QCOMPARE(first.metadataTagCount, 2);
    QCOMPARE(first.extraTitleCount, 1);
    QCOMPARE(first.descriptionCount, 2);
    QCOMPARE(first.droppedDescriptionCount, 2);
    QCOMPARE(first.sourceSha256, sha256(source));
    QCOMPARE(first.packSha256, second.packSha256);
    QCOMPARE(readBytes(firstPath), readBytes(secondPath));

    // The v2 tables round-trip all source metadata. Map metadata remains
    // script-queryable instead of being discarded during compilation.
    {
        const QString name = connectionName(QStringLiteral("v2-tables"));
        QSqlDatabase database = openDatabase(firstPath, name, true);
        QVERIFY(database.open());
        QSqlQuery query(database);
        QVERIFY(query.exec(QStringLiteral(
            "SELECT title FROM room_titles ORDER BY room_key,ordinal")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), QStringLiteral("Alpha (night)"));
        QVERIFY(!query.next());
        QVERIFY(query.exec(QStringLiteral(
            "SELECT description FROM room_descriptions "
            "ORDER BY room_key,ordinal")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), QStringLiteral("A sunny square."));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toString(), QStringLiteral("A moonlit square."));
        QVERIFY(!query.next());
        QVERIFY(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM room_tags WHERE tag LIKE 'meta:%'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 2);
        QVERIFY(query.exec(QStringLiteral(
            "SELECT COUNT(*) FROM room_tags WHERE tag = 'bank'")));
        QVERIFY(query.next());
        QCOMPARE(query.value(0).toInt(), 1);
        closeDatabase(&database, name);
    }

    const TravelPackValidationResult validation = TravelPackBuilder::validate(firstPath);
    QVERIFY2(validation.ok, qPrintable(validation.diagnostic));
    QCOMPARE(validation.schemaVersion, TravelPackBuilder::SchemaVersion);
    QCOMPARE(validation.roomCount, 9);
    QCOMPARE(validation.edgeCount, 8);
    QCOMPARE(validation.sourceSha256, sha256(source));
    QCOMPARE(validation.packSha256, sha256(readBytes(firstPath)));
}

void EngineTravelPackTest::keysOnUidAndMintsDeterministicSyntheticKeysForRoomsWithoutOne() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QByteArray source = fixtureSource();
    const QString firstPath = temporary.filePath(QStringLiteral("first.sqlite3"));
    const QString secondPath = temporary.filePath(QStringLiteral("second.sqlite3"));
    QVERIFY(TravelPackBuilder::build(source, QStringLiteral("fixture.json"), firstPath).ok);
    QVERIFY(TravelPackBuilder::build(source, QStringLiteral("fixture.json"), secondPath).ok);

    const QString firstName = connectionName(QStringLiteral("keying-first"));
    const QString secondName = connectionName(QStringLiteral("keying-second"));
    QSqlDatabase firstDatabase = openDatabase(firstPath, firstName, false);
    QSqlDatabase secondDatabase = openDatabase(secondPath, secondName, false);
    QVERIFY(firstDatabase.open());
    QVERIFY(secondDatabase.open());

    bool synthetic = false;
    QCOMPARE(roomKeyForLegacyId(firstDatabase, 1, &synthetic), qint64(501));
    QVERIFY(!synthetic);
    QCOMPARE(roomKeyForLegacyId(firstDatabase, 2, &synthetic), qint64(502));
    QVERIFY(!synthetic);

    // id=3 has only the observed uid-0 sentinel; id=4 has no uid at all.
    // Both must fall back to a synthetic key, and that key must be
    // identical across two independent builds of the same source bytes.
    const qint64 syntheticIdThree = roomKeyForLegacyId(firstDatabase, 3, &synthetic);
    QVERIFY(synthetic);
    QCOMPARE(roomKeyForLegacyId(secondDatabase, 3, &synthetic), syntheticIdThree);
    QVERIFY(synthetic);

    const qint64 syntheticIdFour = roomKeyForLegacyId(firstDatabase, 4, &synthetic);
    QVERIFY(synthetic);
    QCOMPARE(roomKeyForLegacyId(secondDatabase, 4, &synthetic), syntheticIdFour);
    QVERIFY(synthetic);

    QVERIFY(syntheticIdThree != syntheticIdFour);
    QVERIFY(syntheticIdThree != 501 && syntheticIdThree != 502);

    closeDatabase(&firstDatabase, firstName);
    closeDatabase(&secondDatabase, secondName);
}

void EngineTravelPackTest::excludesInvalidAndDanglingDestinationsWithDiagnostics() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    const TravelPackBuildResult result = TravelPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.json"), path);
    QVERIFY2(result.ok, qPrintable(result.diagnostic));
    QCOMPARE(result.excludedEdgeCount, 3);

    const QString name = connectionName(QStringLiteral("excluded"));
    QSqlDatabase database = openDatabase(path, name, false);
    QVERIFY(database.open());
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM edges")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 8);
    closeDatabase(&database, name);
}

void EngineTravelPackTest::classifiesEveryTypedActionKind() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    QVERIFY(TravelPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.json"), path).ok);

    const QString name = connectionName(QStringLiteral("actions"));
    QSqlDatabase database = openDatabase(path, name, false);
    QVERIFY(database.open());

    const qint64 fromKey = roomKeyForLegacyId(database, 1);
    QString kind;
    qint64 costMs = 0;
    QString provenance;

    const QJsonObject direction = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 2), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("direction"));
    QCOMPARE(direction.value(QStringLiteral("direction")).toString(), QStringLiteral("north"));

    const QJsonObject go = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 3), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("go"));
    QCOMPARE(go.value(QStringLiteral("text")).toString(), QStringLiteral("door"));

    const QJsonObject climb = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 4), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("climb"));
    QCOMPARE(climb.value(QStringLiteral("text")).toString(), QStringLiteral("rope"));

    const QJsonObject wait = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 5), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("wait"));
    QCOMPARE(wait.value(QStringLiteral("wait_ms")).toDouble(), 2000.0);

    const QJsonObject say = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 6), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("say"));
    QCOMPARE(say.value(QStringLiteral("text")).toString(), QStringLiteral("hi"));

    const QJsonObject residual = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 7), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("unsupported"));
    QVERIFY(residual.value(QStringLiteral("text")).toString().startsWith(QStringLiteral("residual:")));
    QVERIFY(!residual.value(QStringLiteral("text")).toString().contains(QStringLiteral("swim")));

    const QJsonObject compound = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 8), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("compound"));
    const QJsonArray steps = compound.value(QStringLiteral("steps")).toArray();
    QCOMPARE(steps.size(), 2);
    QCOMPARE(steps.at(0).toObject().value(QStringLiteral("kind")).toString(),
             QStringLiteral("direction"));
    QCOMPARE(steps.at(0).toObject().value(QStringLiteral("direction")).toString(),
             QStringLiteral("north"));
    QCOMPARE(steps.at(1).toObject().value(QStringLiteral("kind")).toString(),
             QStringLiteral("go"));
    QCOMPARE(steps.at(1).toObject().value(QStringLiteral("text")).toString(),
             QStringLiteral("door"));

    const QJsonObject garbled = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 9), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("unsupported"));
    QVERIFY(garbled.value(QStringLiteral("text")).toString().startsWith(QStringLiteral("residual:")));
    QVERIFY(!garbled.value(QStringLiteral("text")).toString().contains(QStringLiteral("garbled")));

    closeDatabase(&database, name);
}

void EngineTravelPackTest::normalizesObservedClimbAbbreviations() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QJsonArray rooms{
        room(1, QJsonArray{501},
             QJsonObject{{QStringLiteral("2"), QStringLiteral("cli cliff")},
                         {QStringLiteral("3"), QStringLiteral("clim ladder")}},
             QJsonObject{{QStringLiteral("2"), 0.2},
                         {QStringLiteral("3"), 0.2}}),
        room(2, QJsonArray{502}, QJsonObject(), QJsonObject()),
        room(3, QJsonArray{503}, QJsonObject(), QJsonObject())
    };
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    const TravelPackBuildResult built = TravelPackBuilder::build(
            QJsonDocument(rooms).toJson(QJsonDocument::Compact),
            QStringLiteral("climb-abbreviations.json"), path);
    QVERIFY2(built.ok, qPrintable(built.diagnostic));
    QCOMPARE(built.unsupportedActionCount, 0);

    const QString name = connectionName(QStringLiteral("climb-abbreviations"));
    QSqlDatabase database = openDatabase(path, name, false);
    QVERIFY(database.open());
    QString kind;
    qint64 costMs = 0;
    QString provenance;
    QJsonObject payload = edgePayload(database, 501, 502,
                                     &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("climb"));
    QCOMPARE(payload.value(QStringLiteral("text")).toString(),
             QStringLiteral("cliff"));
    payload = edgePayload(database, 501, 503,
                          &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("climb"));
    QCOMPARE(payload.value(QStringLiteral("text")).toString(),
             QStringLiteral("ladder"));
    closeDatabase(&database, name);
}

// The community map reaches the Crossing Observatory's third level (the
// Moon Mage guild room) with the plain command "touch hand"; quarantining
// it as a residual made the whole level unreachable and go2 walked to
// Riverhaven instead (live 2026-09-12). Known plain verbs are interact
// edges, "g" abbreviates go, and swims stay quarantined behind their
// athletics-gated procedures.
void EngineTravelPackTest::plainCommandWaytosBecomeInteractEdges() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QJsonArray rooms{
        room(1, QJsonArray{501},
             QJsonObject{{QStringLiteral("2"), QStringLiteral("touch hand")},
                         {QStringLiteral("3"), QStringLiteral("swim river")},
                         {QStringLiteral("4"), QStringLiteral("g arch")},
                         {QStringLiteral("5"), QStringLiteral("open door")},
                         {QStringLiteral("6"), QStringLiteral("touch 12 things")},
                         {QStringLiteral("7"), QStringLiteral("tap knocker")}},
             QJsonObject{{QStringLiteral("2"), 0.2},
                         {QStringLiteral("3"), 0.2},
                         {QStringLiteral("4"), 0.2},
                         {QStringLiteral("5"), 0.2},
                         {QStringLiteral("6"), 0.2},
                         {QStringLiteral("7"), 2.0}}),
        room(2, QJsonArray{502}, QJsonObject(), QJsonObject()),
        room(3, QJsonArray{503}, QJsonObject(), QJsonObject()),
        room(4, QJsonArray{504}, QJsonObject(), QJsonObject()),
        room(5, QJsonArray{505}, QJsonObject(), QJsonObject()),
        room(6, QJsonArray{506}, QJsonObject(), QJsonObject()),
        room(7, QJsonArray{507}, QJsonObject(), QJsonObject())
    };
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    const TravelPackBuildResult built = TravelPackBuilder::build(
            QJsonDocument(rooms).toJson(QJsonDocument::Compact),
            QStringLiteral("plain-commands.json"), path);
    QVERIFY2(built.ok, qPrintable(built.diagnostic));
    // swim river + the digit-bearing touch stay quarantined.
    QCOMPARE(built.unsupportedActionCount, 2);

    const QString name = connectionName(QStringLiteral("plain-commands"));
    QSqlDatabase database = openDatabase(path, name, false);
    QVERIFY(database.open());
    const qint64 fromKey = roomKeyForLegacyId(database, 1);
    QString kind;
    qint64 costMs = 0;
    QString provenance;

    const QJsonObject touch = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 2), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("interact"));
    QCOMPARE(touch.value(QStringLiteral("text")).toString(), QStringLiteral("touch hand"));

    edgePayload(database, fromKey, roomKeyForLegacyId(database, 3), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("unsupported"));

    const QJsonObject go = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 4), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("go"));
    QCOMPARE(go.value(QStringLiteral("text")).toString(), QStringLiteral("arch"));

    const QJsonObject open = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 5), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("interact"));
    QCOMPARE(open.value(QStringLiteral("text")).toString(), QStringLiteral("open door"));

    edgePayload(database, fromKey, roomKeyForLegacyId(database, 6), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("unsupported"));

    // The Crossing Thieves' Guild door (Raven's Court, 2026-09-13).
    const QJsonObject tap = edgePayload(
            database, fromKey, roomKeyForLegacyId(database, 7), &kind, &costMs, &provenance);
    QCOMPARE(kind, QStringLiteral("interact"));
    QCOMPARE(tap.value(QStringLiteral("text")).toString(), QStringLiteral("tap knocker"));
    closeDatabase(&database, name);
}

void EngineTravelPackTest::classifiesCostProvenance() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    QVERIFY(TravelPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.json"), path).ok);

    const QString name = connectionName(QStringLiteral("provenance"));
    QSqlDatabase database = openDatabase(path, name, false);
    QVERIFY(database.open());
    const qint64 fromKey = roomKeyForLegacyId(database, 1);
    QString kind;
    qint64 costMs = 0;
    QString provenance;

    edgePayload(database, fromKey, roomKeyForLegacyId(database, 2), &kind, &costMs, &provenance);
    QCOMPARE(provenance, QStringLiteral("measured"));
    QCOMPARE(costMs, qint64(500));

    edgePayload(database, fromKey, roomKeyForLegacyId(database, 3), &kind, &costMs, &provenance);
    QCOMPARE(provenance, QStringLiteral("estimated"));
    QCOMPARE(costMs, qint64(5000));

    // Unknown provenance no longer means cost 0: the builder floors
    // non-direction edges to 1000ms (2026-08-14 — zero-cost community
    // edges were routing catnip; Undershard "go well").
    edgePayload(database, fromKey, roomKeyForLegacyId(database, 4), &kind, &costMs, &provenance);
    QCOMPARE(provenance, QStringLiteral("unknown"));
    QCOMPARE(costMs, qint64(1000));

    edgePayload(database, fromKey, roomKeyForLegacyId(database, 9), &kind, &costMs, &provenance);
    QCOMPARE(provenance, QStringLiteral("unknown"));
    QCOMPARE(costMs, qint64(1000));

    closeDatabase(&database, name);
}

void EngineTravelPackTest::schemaDriftAndDuplicateIdsFailClosed() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());

    QJsonArray driftRooms{room(1, QJsonArray{501}, QJsonObject(), QJsonObject())};
    QJsonObject withSurprise = driftRooms.first().toObject();
    withSurprise.insert(QStringLiteral("surprise"), true);
    driftRooms[0] = withSurprise;
    const TravelPackBuildResult drift = TravelPackBuilder::build(
            QJsonDocument(driftRooms).toJson(QJsonDocument::Compact),
            QStringLiteral("drift.json"),
            temporary.filePath(QStringLiteral("drift.sqlite3")));
    QVERIFY(!drift.ok);
    QCOMPARE(drift.error, TravelPackError::SchemaDrift);
    QVERIFY(drift.diagnostic.contains(QStringLiteral("surprise")));

    QJsonArray duplicateRooms{
        room(1, QJsonArray{501}, QJsonObject(), QJsonObject()),
        room(1, QJsonArray{502}, QJsonObject(), QJsonObject())
    };
    const TravelPackBuildResult duplicate = TravelPackBuilder::build(
            QJsonDocument(duplicateRooms).toJson(QJsonDocument::Compact),
            QStringLiteral("duplicate.json"),
            temporary.filePath(QStringLiteral("duplicate.sqlite3")));
    QVERIFY(!duplicate.ok);
    QCOMPARE(duplicate.error, TravelPackError::DuplicateRecord);
}

void EngineTravelPackTest::corruptAndIncompatiblePacksAreRejected() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());

    const QString missingPath = temporary.filePath(QStringLiteral("missing.sqlite3"));
    const TravelPackValidationResult missing = TravelPackBuilder::validate(missingPath);
    QVERIFY(!missing.ok);
    QCOMPARE(missing.error, TravelPackError::StorageFailure);

    const QString garbagePath = temporary.filePath(QStringLiteral("garbage.sqlite3"));
    QFile garbage(garbagePath);
    QVERIFY(garbage.open(QIODevice::WriteOnly));
    garbage.write(QByteArrayLiteral("not a sqlite database"));
    garbage.close();
    const TravelPackValidationResult corrupt = TravelPackBuilder::validate(garbagePath);
    QVERIFY(!corrupt.ok);
    QCOMPARE(corrupt.error, TravelPackError::CorruptPack);
}

void EngineTravelPackTest::immutableReadOnlyOpenSupportsQueriesButRejectsWrites() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("pack.sqlite3"));
    QVERIFY(TravelPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.json"), path).ok);

    const QString name = connectionName(QStringLiteral("immutable"));
    QSqlDatabase database = openDatabase(path, name, true);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM rooms")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 9);

    QSqlQuery write(database);
    QVERIFY(!write.exec(QStringLiteral("DELETE FROM rooms")));
    closeDatabase(&database, name);
}

// The live 2026-08-13 Shard West Bridge failure class: map waytos that
// are Lich script code must be quarantined (never spoken into the game),
// and the native per-route override data is how such crossings return.
void EngineTravelPackTest::quarantinesLichScriptWaytosAndAppliesEdgeOverrides() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QJsonObject wayto{
        {QStringLiteral("2"),
         QStringLiteral(";e start_script('bescort', ['west']);"
                        "wait_while{running?('bescort')};")}
    };
    const QJsonArray rooms{
        room(1, QJsonArray{501}, wayto, QJsonObject(), QStringLiteral("Bridge")),
        room(2, QJsonArray{502}, QJsonObject(), QJsonObject(),
             QStringLiteral("Gates"))
    };
    const QByteArray source =
            QJsonDocument(rooms).toJson(QJsonDocument::Compact);

    // Without overrides the lich-script wayto is quarantined.
    const QString benchedPath = temporary.filePath(QStringLiteral("benched.sqlite3"));
    const TravelPackBuildResult benched = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), benchedPath);
    QVERIFY2(benched.ok, qPrintable(benched.diagnostic));
    QCOMPARE(benched.unsupportedActionCount, 1);
    QCOMPARE(benched.overrideEdgeCount, 0);
    {
        const QString name = connectionName(QStringLiteral("benched"));
        QSqlDatabase database = openDatabase(benchedPath, name, true);
        QVERIFY(database.open());
        QString kind;
        qint64 costMs = 0;
        QString provenance;
        edgePayload(database, 501, 502, &kind, &costMs, &provenance);
        QCOMPARE(kind, QStringLiteral("unsupported"));
        closeDatabase(&database, name);
    }

    // The override replaces it with a live-verified executable action.
    const QByteArray overrides = QJsonDocument(QJsonObject{
        {QStringLiteral("edges"), QJsonArray{QJsonObject{
             {QStringLiteral("from"), 501},
             {QStringLiteral("to"), 502},
             {QStringLiteral("action"), QStringLiteral(
                  "ask malik about thieves;buy rag;offer 99990000000;"
                  "offer 99990000000")},
             {QStringLiteral("cost_ms"), 400},
             {QStringLiteral("conditions"), QJsonArray{QJsonObject{
                  {QStringLiteral("kind"), QStringLiteral("at_least")},
                  {QStringLiteral("key"), QStringLiteral("athletics")},
                  {QStringLiteral("value"), QStringLiteral("100")}}}}}}}
    }).toJson(QJsonDocument::Compact);
    const QString restoredPath = temporary.filePath(QStringLiteral("restored.sqlite3"));
    const TravelPackBuildResult restored = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), restoredPath, overrides);
    QVERIFY2(restored.ok, qPrintable(restored.diagnostic));
    QCOMPARE(restored.unsupportedActionCount, 0);
    QCOMPARE(restored.overrideEdgeCount, 1);
    {
        const QString name = connectionName(QStringLiteral("restored"));
        QSqlDatabase database = openDatabase(restoredPath, name, true);
        QVERIFY(database.open());
        QString kind;
        qint64 costMs = 0;
        QString provenance;
        const QJsonObject payload =
                edgePayload(database, 501, 502, &kind, &costMs, &provenance);
        QCOMPARE(kind, QStringLiteral("compound"));
        const QJsonArray steps = payload.value(QStringLiteral("steps")).toArray();
        QCOMPARE(steps.size(), 4);
        QCOMPARE(steps.at(0).toObject().value(QStringLiteral("kind")).toString(),
                 QStringLiteral("interact"));
        QCOMPARE(steps.at(0).toObject().value(QStringLiteral("text")).toString(),
                 QStringLiteral("ask malik about thieves"));
        QCOMPARE(steps.at(3).toObject().value(QStringLiteral("text")).toString(),
                 QStringLiteral("offer 99990000000"));
        QCOMPARE(costMs, qint64(400));
        QCOMPARE(provenance, QStringLiteral("measured"));
        // v3: traveler conditions round-trip through the conditions
        // column.
        QSqlQuery conditionsQuery(database);
        conditionsQuery.prepare(QStringLiteral(
                "SELECT conditions FROM edges WHERE from_key = ? AND "
                "to_key = ?"));
        conditionsQuery.addBindValue(501);
        conditionsQuery.addBindValue(502);
        QVERIFY(conditionsQuery.exec() && conditionsQuery.next());
        const QJsonArray storedConditions =
                QJsonDocument::fromJson(
                        conditionsQuery.value(0).toString().toUtf8())
                        .array();
        QCOMPARE(storedConditions.size(), 1);
        const QJsonObject storedCondition = storedConditions.first().toObject();
        QCOMPARE(storedCondition.value(QStringLiteral("kind")).toString(),
                 QStringLiteral("at_least"));
        QCOMPARE(storedCondition.value(QStringLiteral("key")).toString(),
                 QStringLiteral("athletics"));
        QCOMPARE(storedCondition.value(QStringLiteral("value")).toString(),
                 QStringLiteral("100"));
        closeDatabase(&database, name);
    }

    // "benched": true quarantines an edge (conditional movement the
    // engine cannot qualify yet) instead of replacing its action.
    const QByteArray benchOverride = QJsonDocument(QJsonObject{
        {QStringLiteral("edges"), QJsonArray{QJsonObject{
             {QStringLiteral("from"), 501},
             {QStringLiteral("to"), 502},
             {QStringLiteral("benched"), true}}}}
    }).toJson(QJsonDocument::Compact);
    const QString benchPath = temporary.filePath(QStringLiteral("bench.sqlite3"));
    const TravelPackBuildResult benchResult = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), benchPath, benchOverride);
    QVERIFY2(benchResult.ok, qPrintable(benchResult.diagnostic));
    QCOMPARE(benchResult.unsupportedActionCount, 1);
    QCOMPARE(benchResult.overrideEdgeCount, 1);
    {
        const QString name = connectionName(QStringLiteral("bench"));
        QSqlDatabase database = openDatabase(benchPath, name, true);
        QVERIFY(database.open());
        QString kind;
        qint64 costMs = 0;
        QString provenance;
        const QJsonObject payload =
                edgePayload(database, 501, 502, &kind, &costMs, &provenance);
        QCOMPARE(kind, QStringLiteral("unsupported"));
        QCOMPARE(payload.value(QStringLiteral("text")).toString(),
                 QStringLiteral("override-benched"));
        closeDatabase(&database, name);
    }

    // Overrides fail closed: naming a missing edge or an action that does
    // not classify as executable aborts the build with a diagnostic.
    const QByteArray danglingOverride = QJsonDocument(QJsonObject{
        {QStringLiteral("edges"), QJsonArray{QJsonObject{
             {QStringLiteral("from"), 501},
             {QStringLiteral("to"), 777},
             {QStringLiteral("action"), QStringLiteral("go gate")}}}}
    }).toJson(QJsonDocument::Compact);
    const TravelPackBuildResult dangling = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"),
            temporary.filePath(QStringLiteral("dangling.sqlite3")),
            danglingOverride);
    QVERIFY(!dangling.ok);
    QCOMPARE(dangling.error, TravelPackError::InvalidSource);
    QVERIFY2(dangling.diagnostic.contains(QStringLiteral("matches no edge")),
             qPrintable(dangling.diagnostic));

    const QByteArray scriptOverride = QJsonDocument(QJsonObject{
        {QStringLiteral("edges"), QJsonArray{QJsonObject{
             {QStringLiteral("from"), 501},
             {QStringLiteral("to"), 502},
             {QStringLiteral("action"), QStringLiteral(";e do_thing()")}}}}
    }).toJson(QJsonDocument::Compact);
    const TravelPackBuildResult script = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"),
            temporary.filePath(QStringLiteral("script.sqlite3")),
            scriptOverride);
    QVERIFY(!script.ok);
    QVERIFY2(script.diagnostic.contains(
                     QStringLiteral("does not classify as executable")),
             qPrintable(script.diagnostic));
}

// Data Editor, Map tab (2026-10-10): a dark room is a "dark" tag. A room the
// map knows is tagged through the overrides' "rooms" list (add or remove);
// a room learned from a walk carries its tags in the supplement. An unknown
// room in the "rooms" list is skipped, never fatal.
void EngineTravelPackTest::roomTagsComeFromTheSupplementAndTheOverrides() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QJsonArray rooms{
        room(1, QJsonArray{501}, QJsonObject{{QStringLiteral("2"), QStringLiteral("north")}},
             QJsonObject(), QStringLiteral("Bridge")),
        room(2, QJsonArray{502}, QJsonObject(), QJsonObject(), QStringLiteral("Gates"))
    };
    const QByteArray source = QJsonDocument(rooms).toJson(QJsonDocument::Compact);
    const QByteArray overrides = QJsonDocument(QJsonObject{
        {QStringLiteral("rooms"), QJsonArray{
             QJsonObject{{QStringLiteral("key"), 501},
                         {QStringLiteral("tags"), QJsonArray{QStringLiteral("dark"), QStringLiteral("dark")}}},
             QJsonObject{{QStringLiteral("key"), 777},
                         {QStringLiteral("tags"), QJsonArray{QStringLiteral("dark")}}}}},
        {QStringLiteral("supplement"), QJsonObject{
             {QStringLiteral("rooms"), QJsonArray{QJsonObject{
                  {QStringLiteral("key"), 9001},
                  {QStringLiteral("title"), QStringLiteral("[New Cave]")},
                  {QStringLiteral("tags"), QJsonArray{QStringLiteral("dark")}}}}},
             {QStringLiteral("edges"), QJsonArray{QJsonObject{
                  {QStringLiteral("from"), 502},
                  {QStringLiteral("to"), 9001},
                  {QStringLiteral("action"), QStringLiteral("go cave")}}}}}}
    }).toJson(QJsonDocument::Compact);
    const QString path = temporary.filePath(QStringLiteral("tags.sqlite3"));
    const TravelPackBuildResult built = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), path, overrides);
    QVERIFY2(built.ok, qPrintable(built.diagnostic));
    QCOMPARE(built.roomTagOverrideCount, 1);
    QCOMPARE(built.supplementRoomCount, 1);
    QCOMPARE(built.supplementEdgeCount, 1);
    {
        const QString name = connectionName(QStringLiteral("tags"));
        QSqlDatabase database = openDatabase(path, name, true);
        QVERIFY(database.open());
        QSqlQuery tags(database);
        QVERIFY(tags.exec(QStringLiteral(
                "SELECT room_key, tag FROM room_tags WHERE tag = 'dark' ORDER BY room_key")));
        QList<qint64> tagged;
        while (tags.next()) tagged << tags.value(0).toLongLong();
        QCOMPARE(tagged, QList<qint64>() << 501 << 9001);
        closeDatabase(&database, name);
    }
    // remove_tags takes the mark off again.
    const QByteArray removal = QJsonDocument(QJsonObject{
        {QStringLiteral("rooms"), QJsonArray{QJsonObject{
             {QStringLiteral("key"), 501},
             {QStringLiteral("tags"), QJsonArray{QStringLiteral("dark")}},
             {QStringLiteral("remove_tags"), QJsonArray{QStringLiteral("dark")}}}}}
    }).toJson(QJsonDocument::Compact);
    const QString litPath = temporary.filePath(QStringLiteral("lit.sqlite3"));
    const TravelPackBuildResult lit = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), litPath, removal);
    QVERIFY2(lit.ok, qPrintable(lit.diagnostic));
    {
        const QString name = connectionName(QStringLiteral("lit"));
        QSqlDatabase database = openDatabase(litPath, name, true);
        QVERIFY(database.open());
        QSqlQuery tags(database);
        QVERIFY(tags.exec(QStringLiteral("SELECT COUNT(*) FROM room_tags WHERE tag = 'dark'")));
        QVERIFY(tags.next());
        QCOMPARE(tags.value(0).toInt(), 0);
        closeDatabase(&database, name);
    }
}

QTEST_APPLESS_MAIN(EngineTravelPackTest)

#include "tst_engine_travel_pack.moc"
