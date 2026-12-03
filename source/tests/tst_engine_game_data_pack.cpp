#include <QtTest>

#include <QCryptographicHash>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "spellpackbuilder.h"

using namespace GrayEngine;

namespace {

QByteArray fixtureSource(const QByteArray &secondAbbreviation = QByteArrayLiteral("BETA"),
                         const QByteArray &secondName = QByteArrayLiteral("Beta Ward")) {
    QByteArray yaml = QByteArrayLiteral(
            "---\n"
            "spell_data:\n"
            "  Alpha Force:\n"
            "    skill: Utility\n"
            "    abbrev: ALPHA\n"
            "    mana: 5\n"
            "    recast: -1\n"
            "    harmless: true\n"
            "    mana_type: ap\n"
            "    prep: prepare\n"
            "    guild:\n"
            "    minrank: 10\n"
            "    maxrank: 500\n"
            "    minmana: 5\n"
            "    maxmana: 100\n"
            "    before:\n"
            "      - message: release alpha\n"
            "        matches:\n"
            "          - Alpha fades.\n"
            "          - Release what?\n"
            "  ");
    yaml += secondName;
    yaml += QByteArrayLiteral(
            ":\n"
            "    Skill: Warding\n"
            "    abbrev: ");
    yaml += secondAbbreviation;
    yaml += QByteArrayLiteral(
            "\n"
            "    mana: 12\n"
            "    mana_type: life\n"
            "    prep: prepare\n"
            "    guild: Ranger\n"
            "    ritual: true\n"
            "    stats:\n"
            "      - Agility\n"
            "      - Wisdom\n"
            "    after:\n"
            "      - message: invoke beta\n"
            "        matches:\n"
            "          - You invoke Beta Ward.\n"
            "      - message: perceive self\n");
    return yaml;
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
    return prefix + QLatin1Char('-') +
            QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QSqlDatabase openDatabase(const QString &path,
                          const QString &name,
                          bool immutable) {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    if (immutable) {
        QUrl url = QUrl::fromLocalFile(path);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
        url.setQuery(query);
        database.setConnectOptions(
                QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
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

QString metadataValue(QSqlDatabase database, const QString &key) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT value FROM pack_metadata WHERE key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next())
        return QString();
    return query.value(0).toString();
}

} // namespace

class EngineGameDataPackTest : public QObject {
    Q_OBJECT

private slots:
    void deterministicBuilderEmitsCompleteVersionedPack();
    void duplicateNamesAndAbbreviationsFailClosed();
    void sourceDigestAndNamedIndexesAreRecorded();
    void corruptAndIncompatiblePacksAreRejected();
    void immutableReadOnlyOpenSupportsQueriesButRejectsWrites();
    void schemaDriftCannotOverwriteAnExistingPack();
};

void EngineGameDataPackTest::deterministicBuilderEmitsCompleteVersionedPack() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QByteArray source = fixtureSource();
    const QString firstPath = temporary.filePath(QStringLiteral("first.sqlite3"));
    const QString secondPath = temporary.filePath(QStringLiteral("second.sqlite3"));

    const SpellPackBuildResult first = SpellPackBuilder::build(
            source, QStringLiteral("fixture.yaml"), firstPath);
    QVERIFY2(first.ok, qPrintable(first.diagnostic));
    const SpellPackBuildResult second = SpellPackBuilder::build(
            source, QStringLiteral("fixture.yaml"), secondPath);
    QVERIFY2(second.ok, qPrintable(second.diagnostic));
    QCOMPARE(first.spellCount, 2);
    QCOMPARE(first.sourceSha256, sha256(source));
    QCOMPARE(first.packSha256, second.packSha256);
    QCOMPARE(readBytes(firstPath), readBytes(secondPath));

    const SpellPackValidationResult validation = SpellPackBuilder::validate(firstPath);
    QVERIFY2(validation.ok, qPrintable(validation.diagnostic));
    QCOMPARE(validation.schemaVersion, SpellPackBuilder::SchemaVersion);
    QCOMPARE(validation.spellCount, 2);
    QCOMPARE(validation.sourceSha256, sha256(source));
    QCOMPARE(validation.packSha256, sha256(readBytes(firstPath)));

    const QString name = connectionName(QStringLiteral("complete-pack"));
    QSqlDatabase database = openDatabase(firstPath, name, true);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM spell_actions")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 3);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM spell_action_matches")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 3);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM spell_stats")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 2);
    QVERIFY(query.exec(QStringLiteral(
            "SELECT skill,recast,harmless FROM spells WHERE name = 'Alpha Force'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("Utility"));
    QCOMPARE(query.value(1).toInt(), -1);
    QCOMPARE(query.value(2).toInt(), 1);
    QVERIFY(query.exec(QStringLiteral(
            "SELECT skill,ritual FROM spells WHERE name = 'Beta Ward'")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("Warding"));
    QCOMPARE(query.value(1).toInt(), 1);
    closeDatabase(&database, name);
}

void EngineGameDataPackTest::duplicateNamesAndAbbreviationsFailClosed() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());

    const SpellPackBuildResult duplicateName = SpellPackBuilder::build(
            fixtureSource(QByteArrayLiteral("BETA"), QByteArrayLiteral("alpha force")),
            QStringLiteral("duplicate-name.yaml"),
            temporary.filePath(QStringLiteral("duplicate-name.sqlite3")));
    QVERIFY(!duplicateName.ok);
    QCOMPARE(duplicateName.error, SpellPackError::DuplicateRecord);
    QVERIFY(duplicateName.diagnostic.contains(QStringLiteral("name"),
                                               Qt::CaseInsensitive));

    const SpellPackBuildResult duplicateAbbreviation = SpellPackBuilder::build(
            fixtureSource(QByteArrayLiteral("alpha")),
            QStringLiteral("duplicate-abbreviation.yaml"),
            temporary.filePath(QStringLiteral("duplicate-abbreviation.sqlite3")));
    QVERIFY(!duplicateAbbreviation.ok);
    QCOMPARE(duplicateAbbreviation.error, SpellPackError::DuplicateRecord);
    QVERIFY(duplicateAbbreviation.diagnostic.contains(
            QStringLiteral("abbreviation"), Qt::CaseInsensitive));
}

void EngineGameDataPackTest::sourceDigestAndNamedIndexesAreRecorded() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QByteArray source = fixtureSource();
    const QString path = temporary.filePath(QStringLiteral("indexed.sqlite3"));
    const SpellPackBuildResult build = SpellPackBuilder::build(
            source, QStringLiteral("fixture.yaml"), path);
    QVERIFY2(build.ok, qPrintable(build.diagnostic));

    const QString name = connectionName(QStringLiteral("index-pack"));
    QSqlDatabase database = openDatabase(path, name, true);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QCOMPARE(metadataValue(database, QStringLiteral("schema_version")),
             QString::number(SpellPackBuilder::SchemaVersion));
    QCOMPARE(metadataValue(database, QStringLiteral("source_sha256")),
             QString::fromLatin1(sha256(source)));
    QCOMPARE(metadataValue(database, QStringLiteral("spell_count")),
             QStringLiteral("2"));

    QSqlQuery indexes(database);
    QVERIFY(indexes.exec(QStringLiteral(
            "SELECT name FROM sqlite_master WHERE type = 'index' ORDER BY name")));
    QStringList names;
    while (indexes.next())
        names.append(indexes.value(0).toString());
    QVERIFY(names.contains(QStringLiteral("idx_spells_abbreviation_key")));
    QVERIFY(names.contains(QStringLiteral("idx_spells_name_key")));
    QVERIFY(names.contains(QStringLiteral("idx_spells_page")));

    QSqlQuery plan(database);
    QVERIFY(plan.exec(QStringLiteral(
            "EXPLAIN QUERY PLAN SELECT name FROM spells WHERE name_key = 'alpha force'")));
    QVERIFY(plan.next());
    QVERIFY(plan.value(3).toString().contains(QStringLiteral("idx_spells_name_key")));
    closeDatabase(&database, name);
}

void EngineGameDataPackTest::corruptAndIncompatiblePacksAreRejected() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString goodPath = temporary.filePath(QStringLiteral("good.sqlite3"));
    const SpellPackBuildResult build = SpellPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.yaml"), goodPath);
    QVERIFY2(build.ok, qPrintable(build.diagnostic));

    const QString corruptPath = temporary.filePath(QStringLiteral("corrupt.sqlite3"));
    QVERIFY(QFile::copy(goodPath, corruptPath));
    QFile corrupt(corruptPath);
    QVERIFY(corrupt.open(QIODevice::ReadWrite));
    QVERIFY(corrupt.resize(64));
    corrupt.close();
    const SpellPackValidationResult corruptResult =
            SpellPackBuilder::validate(corruptPath);
    QVERIFY(!corruptResult.ok);
    QCOMPARE(corruptResult.error, SpellPackError::CorruptPack);

    const QString incompatiblePath = temporary.filePath(
            QStringLiteral("incompatible.sqlite3"));
    QVERIFY(QFile::copy(goodPath, incompatiblePath));
    const QString name = connectionName(QStringLiteral("incompatible-pack"));
    QSqlDatabase database = openDatabase(incompatiblePath, name, false);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 999")));
    closeDatabase(&database, name);

    const SpellPackValidationResult incompatibleResult =
            SpellPackBuilder::validate(incompatiblePath);
    QVERIFY(!incompatibleResult.ok);
    QCOMPARE(incompatibleResult.error, SpellPackError::IncompatiblePack);

    const QString tamperedPath = temporary.filePath(QStringLiteral("tampered.sqlite3"));
    QVERIFY(QFile::copy(goodPath, tamperedPath));
    const QString tamperedName = connectionName(QStringLiteral("tampered-pack"));
    database = openDatabase(tamperedPath, tamperedName, false);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery tamper(database);
    QVERIFY(tamper.exec(QStringLiteral(
            "UPDATE pack_metadata SET value = '0000000000000000000000000000000000000000000000000000000000000000' "
            "WHERE key = 'source_sha256'")));
    closeDatabase(&database, tamperedName);
    const SpellPackValidationResult tamperedResult =
            SpellPackBuilder::validate(tamperedPath);
    QVERIFY(!tamperedResult.ok);
    QCOMPARE(tamperedResult.error, SpellPackError::CorruptPack);
}

void EngineGameDataPackTest::immutableReadOnlyOpenSupportsQueriesButRejectsWrites() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("immutable.sqlite3"));
    const SpellPackBuildResult build = SpellPackBuilder::build(
            fixtureSource(), QStringLiteral("fixture.yaml"), path);
    QVERIFY2(build.ok, qPrintable(build.diagnostic));

    const QString name = connectionName(QStringLiteral("immutable-pack"));
    QSqlDatabase database = openDatabase(path, name, true);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("SELECT COUNT(*) FROM spells")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 2);
    QVERIFY(!query.exec(QStringLiteral("DELETE FROM spells")));
    closeDatabase(&database, name);
}

void EngineGameDataPackTest::schemaDriftCannotOverwriteAnExistingPack() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("preserved.sqlite3"));
    QFile destination(path);
    QVERIFY(destination.open(QIODevice::WriteOnly));
    QCOMPARE(destination.write("preserve-this-pack"), qint64(18));
    destination.close();
    QByteArray drifted = fixtureSource();
    drifted.replace("    skill: Utility\n", "    future_policy: unsupported\n");

    const SpellPackBuildResult result = SpellPackBuilder::build(
            drifted, QStringLiteral("schema-drift.yaml"), path);

    QVERIFY(!result.ok);
    QCOMPARE(result.error, SpellPackError::InvalidSource);
    QVERIFY(result.diagnostic.contains(QStringLiteral("unknown field")));
    QCOMPARE(readBytes(path), QByteArrayLiteral("preserve-this-pack"));
}

QTEST_APPLESS_MAIN(EngineGameDataPackTest)

#include "tst_engine_game_data_pack.moc"
