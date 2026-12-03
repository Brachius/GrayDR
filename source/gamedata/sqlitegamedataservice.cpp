#include "sqlitegamedataservice.h"

#include "spellpackformat.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <limits>

namespace GrayEngine {
namespace {

const int kTokenDigestBytes = 16;
const int kTokenRawBytes = 4 + 8 + 8 + kTokenDigestBytes;

QString boundedDiagnostic(const QString &message) {
    const QString clean = message.simplified();
    return clean.size() <= 320 ? clean : clean.left(317) + QStringLiteral("...");
}

QString uniqueConnectionName() {
    return QStringLiteral("engine-game-data-") +
            QUuid::createUuid().toString(QUuid::WithoutBraces);
}

quint64 generationFromDigest(const QByteArray &digest) {
    quint64 generation = 0;
    const int count = std::min(8, digest.size());
    for (int index = 0; index < count; ++index)
        generation = (generation << 8) | static_cast<unsigned char>(digest.at(index));
    generation &= static_cast<quint64>(std::numeric_limits<qint64>::max());
    return generation == 0 ? 1 : generation;
}

bool isLowercaseSha256(const QByteArray &value) {
    if (value.size() != 64)
        return false;
    for (char character : value) {
        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

QString metadataValue(QSqlDatabase database, const QString &key) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT value FROM pack_metadata WHERE key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next())
        return QString();
    return query.value(0).toString();
}

int optionalInteger(const QVariant &value) {
    return value.isNull() ? -1 : value.toInt();
}

SpellRecord recordFromQuery(const QSqlQuery &query) {
    SpellRecord record;
    record.name = query.value(1).toString();
    record.abbreviation = query.value(2).toString();
    record.skill = query.value(3).toString();
    record.manaType = query.value(4).toString();
    record.preparation = query.value(5).toString();
    record.guild = query.value(6).toString();
    record.baseMana = optionalInteger(query.value(7));
    record.minimumMana = optionalInteger(query.value(8));
    record.maximumMana = optionalInteger(query.value(9));
    record.minimumRank = optionalInteger(query.value(10));
    record.maximumRank = optionalInteger(query.value(11));
    record.harmless = query.value(12).toInt() != 0;
    record.ritual = query.value(13).toInt() != 0;
    record.cyclic = query.value(14).toInt() != 0;
    return record;
}

QString recordProjection() {
    return QStringLiteral(
            "sort_ordinal,name,abbreviation,skill,mana_type,preparation,guild,"
            "base_mana,minimum_mana,maximum_mana,minimum_rank,maximum_rank,"
            "harmless,ritual,cyclic");
}

QByteArray queryFingerprint(const SpellPageQuery &query) {
    QByteArray canonical;
    QDataStream stream(&canonical, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    const QStringList values = {
        query.namePrefix.toCaseFolded(), query.skill, query.guild, query.manaType
    };
    for (const QString &value : values) {
        const QByteArray bytes = value.toUtf8();
        stream << quint32(bytes.size());
        if (!bytes.isEmpty())
            stream.writeRawData(bytes.constData(), bytes.size());
    }
    return QCryptographicHash::hash(canonical, QCryptographicHash::Sha256)
            .left(kTokenDigestBytes);
}

QByteArray encodeContinuation(quint64 generation,
                              qint64 sortOrdinal,
                              const SpellPageQuery &query) {
    QByteArray raw;
    QDataStream stream(&raw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream.writeRawData("GDP2", 4);
    stream << generation << sortOrdinal;
    const QByteArray digest = queryFingerprint(query);
    stream.writeRawData(digest.constData(), digest.size());
    return raw.toBase64(QByteArray::Base64UrlEncoding |
                        QByteArray::OmitTrailingEquals);
}

bool decodeContinuation(const QByteArray &token,
                        quint64 expectedGeneration,
                        const SpellPageQuery &query,
                        qint64 maximumOrdinal,
                        qint64 *sortOrdinal) {
    if (token.isEmpty()) {
        *sortOrdinal = -1;
        return true;
    }
    for (const char character : token) {
        const bool valid = (character >= 'A' && character <= 'Z') ||
                (character >= 'a' && character <= 'z') ||
                (character >= '0' && character <= '9') ||
                character == '-' || character == '_';
        if (!valid)
            return false;
    }
    const QByteArray raw = QByteArray::fromBase64(token, QByteArray::Base64UrlEncoding);
    if (raw.size() != kTokenRawBytes)
        return false;
    if (raw.toBase64(QByteArray::Base64UrlEncoding |
                     QByteArray::OmitTrailingEquals) != token)
        return false;
    QDataStream stream(raw);
    stream.setByteOrder(QDataStream::BigEndian);
    char magic[4] = {};
    quint64 generation = 0;
    qint64 ordinal = -1;
    if (stream.readRawData(magic, 4) != 4 || QByteArray(magic, 4) != QByteArrayLiteral("GDP2"))
        return false;
    stream >> generation >> ordinal;
    QByteArray digest(kTokenDigestBytes, '\0');
    if (stream.readRawData(digest.data(), digest.size()) != digest.size() ||
            stream.status() != QDataStream::Ok || generation != expectedGeneration ||
            ordinal < 0 || ordinal > maximumOrdinal ||
            digest != queryFingerprint(query))
        return false;
    *sortOrdinal = ordinal;
    return true;
}

QString prefixUpperBound(const QString &foldedPrefix) {
    QString upper = foldedPrefix;
    upper.append(QChar(0xdbff));
    upper.append(QChar(0xdfff));
    return upper;
}

RecipePageResult failedRecipePage(GameDataError error,
                                  const QString &diagnostic,
                                  quint64 generation = 0) {
    RecipePageResult result;
    result.error = error;
    result.diagnostic = diagnostic;
    result.packGeneration = generation;
    return result;
}

QByteArray recipeQueryFingerprint(const RecipePageQuery &query) {
    QByteArray canonical;
    QDataStream stream(&canonical, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    QStringList values = {
        query.nameContains.toCaseFolded(), query.material.toCaseFolded(),
        query.workOrderOnly ? QStringLiteral("1") : QStringLiteral("0")
    };
    QStringList types;
    for (const QString &type : query.types)
        types.append(type.toCaseFolded());
    std::sort(types.begin(), types.end());
    values.append(types);
    for (const QString &value : values) {
        const QByteArray bytes = value.toUtf8();
        stream << quint32(bytes.size());
        if (!bytes.isEmpty())
            stream.writeRawData(bytes.constData(), bytes.size());
    }
    return QCryptographicHash::hash(canonical, QCryptographicHash::Sha256)
            .left(kTokenDigestBytes);
}

QByteArray encodeRecipeContinuation(quint64 generation,
                                    qint64 sortOrdinal,
                                    const RecipePageQuery &query) {
    QByteArray raw;
    QDataStream stream(&raw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream.writeRawData("GDR3", 4);
    stream << generation << sortOrdinal;
    const QByteArray digest = recipeQueryFingerprint(query);
    stream.writeRawData(digest.constData(), digest.size());
    return raw.toBase64(QByteArray::Base64UrlEncoding |
                        QByteArray::OmitTrailingEquals);
}

bool decodeRecipeContinuation(const QByteArray &token,
                              quint64 expectedGeneration,
                              const RecipePageQuery &query,
                              qint64 maximumOrdinal,
                              qint64 *sortOrdinal) {
    if (token.isEmpty()) {
        *sortOrdinal = -1;
        return true;
    }
    const QByteArray raw = QByteArray::fromBase64(
            token, QByteArray::Base64UrlEncoding);
    if (raw.size() != kTokenRawBytes)
        return false;
    if (raw.toBase64(QByteArray::Base64UrlEncoding |
                     QByteArray::OmitTrailingEquals) != token)
        return false;
    QDataStream stream(raw);
    stream.setByteOrder(QDataStream::BigEndian);
    char magic[4] = {};
    quint64 generation = 0;
    qint64 ordinal = -1;
    if (stream.readRawData(magic, 4) != 4 ||
            QByteArray(magic, 4) != QByteArrayLiteral("GDR3"))
        return false;
    stream >> generation >> ordinal;
    QByteArray digest(kTokenDigestBytes, '\0');
    if (stream.readRawData(digest.data(), digest.size()) != digest.size() ||
            stream.status() != QDataStream::Ok ||
            generation != expectedGeneration ||
            ordinal < 0 || ordinal > maximumOrdinal ||
            digest != recipeQueryFingerprint(query))
        return false;
    *sortOrdinal = ordinal;
    return true;
}

RecipeRecord recipeFromQuery(const QSqlQuery &query) {
    RecipeRecord record;
    record.name = query.value(1).toString();
    record.noun = query.value(2).toString();
    record.type = query.value(3).toString();
    record.chapter = optionalInteger(query.value(4));
    record.volume = optionalInteger(query.value(5));
    record.material = query.value(6).toString();
    record.workOrder = query.value(7).toInt() != 0;
    const QString parts = query.value(8).toString();
    if (!parts.isEmpty())
        record.parts = parts.split(QLatin1Char(';'));
    record.herb1 = query.value(9).toString();
    record.herb1Stock = optionalInteger(query.value(10));
    record.herb2 = query.value(11).toString();
    record.herb2Stock = optionalInteger(query.value(12));
    record.container = query.value(13).toString();
    record.item = optionalInteger(query.value(14));
    record.enchantStock1 = optionalInteger(query.value(15));
    record.enchantStockName1 = query.value(16).toString();
    record.enchantStock2 = optionalInteger(query.value(17));
    record.enchantStockName2 = query.value(18).toString();
    record.enchantStock3 = optionalInteger(query.value(19));
    record.enchantStockName3 = query.value(20).toString();
    record.enchantStock4 = optionalInteger(query.value(21));
    record.enchantStockName4 = query.value(22).toString();
    return record;
}

QString recipeProjection() {
    return QStringLiteral(
            "sort_ordinal,name,noun,type,chapter,volume,material,work_order,"
            "parts,herb1,herb1_stock,herb2,herb2_stock,container,item,"
            "enchant_stock1,enchant_stock1_name,enchant_stock2,"
            "enchant_stock2_name,enchant_stock3,enchant_stock3_name,"
            "enchant_stock4,enchant_stock4_name");
}

QString escapeLikeFragment(QString fragment) {
    fragment.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    fragment.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    fragment.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return fragment;
}

SpellLookupResult failedLookup(GameDataError error,
                               const QString &diagnostic,
                               quint64 generation = 0) {
    SpellLookupResult result;
    result.error = error;
    result.diagnostic = diagnostic;
    result.packGeneration = generation;
    return result;
}

SpellPageResult failedPage(GameDataError error,
                           const QString &diagnostic,
                           quint64 generation = 0) {
    SpellPageResult result;
    result.error = error;
    result.diagnostic = diagnostic;
    result.packGeneration = generation;
    return result;
}

} // namespace

struct SqliteGameDataService::Impl {
    QString connectionName;
    QSqlDatabase database;
    QThread *ownerThread = nullptr;
    GameDataQueryLimits limits;
    GameDataPackInfo info;

    explicit Impl(const GameDataQueryLimits &queryLimits)
        : ownerThread(QThread::currentThread()), limits(queryLimits) {
        info.error = GameDataError::Unavailable;
    }

    bool ownerThreadCurrent() const {
        return QThread::currentThread() == ownerThread;
    }

    void close() {
        if (connectionName.isEmpty())
            return;
        database.close();
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        connectionName.clear();
    }

    void fail(GameDataError error, const QString &diagnostic) {
        info = GameDataPackInfo();
        info.error = error;
        info.diagnostic = boundedDiagnostic(diagnostic);
        close();
    }

    void open(const QString &packPath) {
        if (!QFileInfo::exists(packPath)) {
            fail(GameDataError::Unavailable, QStringLiteral("game-data pack is unavailable"));
            return;
        }
        connectionName = uniqueConnectionName();
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        QUrl url = QUrl::fromLocalFile(QFileInfo(packPath).absoluteFilePath());
        QUrlQuery urlQuery;
        urlQuery.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
        url.setQuery(urlQuery);
        database.setConnectOptions(QStringLiteral(
                "QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        database.setDatabaseName(url.toString(QUrl::FullyEncoded));
        if (!database.open()) {
            fail(GameDataError::CorruptPack, database.lastError().text());
            return;
        }
        QSqlQuery queryOnly(database);
        queryOnly.exec(QStringLiteral("PRAGMA query_only = ON"));

        QSqlQuery quickCheck(database);
        if (!quickCheck.exec(QStringLiteral("PRAGMA quick_check")) ||
                !quickCheck.next() ||
                quickCheck.value(0).toString() != QStringLiteral("ok")) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack integrity check failed"));
            return;
        }
        QSqlQuery applicationId(database);
        QSqlQuery userVersion(database);
        if (!applicationId.exec(QStringLiteral("PRAGMA application_id")) ||
                !applicationId.next() ||
                applicationId.value(0).toInt() != SpellPackFormat::ApplicationId ||
                !userVersion.exec(QStringLiteral("PRAGMA user_version")) ||
                !userVersion.next()) {
            fail(GameDataError::IncompatiblePack,
                 QStringLiteral("game-data pack identity is incompatible"));
            return;
        }
        const int schemaVersion = userVersion.value(0).toInt();
        if (schemaVersion != SpellPackFormat::SchemaVersion) {
            fail(GameDataError::IncompatiblePack,
                 QStringLiteral("game-data pack schema version is incompatible"));
            return;
        }
        const QSet<QString> requiredTables = {
            QStringLiteral("pack_metadata"), QStringLiteral("spells"),
            QStringLiteral("spell_actions"),
            QStringLiteral("spell_action_matches"),
            QStringLiteral("spell_stats"), QStringLiteral("recipes")
        };
        const QSet<QString> requiredIndexes = {
            QStringLiteral("idx_spells_name_key"),
            QStringLiteral("idx_spells_abbreviation_key"),
            QStringLiteral("idx_spells_page"), QStringLiteral("idx_spells_filters"),
            QStringLiteral("idx_recipes_name_key"),
            QStringLiteral("idx_recipes_type")
        };
        QSet<QString> tables;
        QSet<QString> indexes;
        QSqlQuery objects(database);
        if (!objects.exec(QStringLiteral(
                "SELECT type,name FROM sqlite_master WHERE type IN ('table','index')"))) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack schema cannot be read"));
            return;
        }
        while (objects.next()) {
            if (objects.value(0).toString() == QStringLiteral("table"))
                tables.insert(objects.value(1).toString());
            else
                indexes.insert(objects.value(1).toString());
        }
        if (!tables.contains(requiredTables) || !indexes.contains(requiredIndexes)) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack schema is incomplete"));
            return;
        }

        bool generationOk = false;
        bool countOk = false;
        const quint64 generation = metadataValue(
                database, QStringLiteral("generation")).toULongLong(&generationOk);
        const int spellCount = metadataValue(
                database, QStringLiteral("spell_count")).toInt(&countOk);
        const QByteArray sourceSha256 = metadataValue(
                database, QStringLiteral("source_sha256")).toLatin1();
        if (metadataValue(database, QStringLiteral("schema_version")) !=
                    QString::number(SpellPackFormat::SchemaVersion) ||
                metadataValue(database, QStringLiteral("pack_kind")) !=
                    QStringLiteral("dragonrealms-spells") ||
                !generationOk || generation == 0 || !countOk || spellCount <= 0 ||
                !isLowercaseSha256(sourceSha256) ||
                generation != generationFromDigest(QByteArray::fromHex(sourceSha256))) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack metadata is invalid"));
            return;
        }
        QSqlQuery count(database);
        if (!count.exec(QStringLiteral(
                "SELECT COUNT(*),MIN(sort_ordinal),MAX(sort_ordinal),"
                "COUNT(DISTINCT sort_ordinal) FROM spells")) ||
                !count.next() || count.value(0).toInt() != spellCount ||
                count.value(1).toInt() != 0 ||
                count.value(2).toInt() != spellCount - 1 ||
                count.value(3).toInt() != spellCount) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack record ordinals are inconsistent"));
            return;
        }
        QSqlQuery foreignKeys(database);
        if (!foreignKeys.exec(QStringLiteral("PRAGMA foreign_key_check")) ||
                foreignKeys.next()) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data pack relationships are corrupt"));
            return;
        }
        bool recipeCountOk = false;
        const int recipeCount = metadataValue(
                database, QStringLiteral("recipe_count")).toInt(&recipeCountOk);
        QSqlQuery recipeRows(database);
        if (!recipeCountOk || recipeCount < 0 ||
                !recipeRows.exec(QStringLiteral("SELECT COUNT(*) FROM recipes")) ||
                !recipeRows.next() ||
                recipeRows.value(0).toInt() != recipeCount) {
            fail(GameDataError::CorruptPack,
                 QStringLiteral("game-data recipe records are inconsistent"));
            return;
        }
        info.error = GameDataError::None;
        info.diagnostic.clear();
        info.schemaVersion = schemaVersion;
        info.generation = generation;
        info.sourceSha256 = sourceSha256;
        info.spellCount = spellCount;
        info.recipeCount = recipeCount;
    }
};

SqliteGameDataService::SqliteGameDataService(
        const QString &packPath, const GameDataQueryLimits &limits)
    : impl_(new Impl(limits)) {
    impl_->open(packPath);
}

SqliteGameDataService::~SqliteGameDataService() {
    impl_->close();
}

GameDataPackInfo SqliteGameDataService::packInfo() const {
    if (!impl_->ownerThreadCurrent()) {
        GameDataPackInfo result;
        result.error = GameDataError::Unavailable;
        result.diagnostic = QStringLiteral(
                "game-data service was called from a non-owner thread");
        return result;
    }
    return impl_->info;
}

SpellLookupResult SqliteGameDataService::lookupSpell(
        const SpellLookupQuery &query) {
    if (!impl_->ownerThreadCurrent()) {
        return failedLookup(GameDataError::Unavailable,
                            QStringLiteral("game-data service was called from a non-owner thread"));
    }
    const GameDataValidationResult request =
            GameDataQueryPolicy::validate(query, impl_->limits);
    if (!request.valid)
        return failedLookup(request.error, request.diagnostic);
    if (!impl_->info.available())
        return failedLookup(impl_->info.error, impl_->info.diagnostic);

    const QString key = query.term.toCaseFolded();
    const QString projection = recordProjection();
    QSqlQuery sql(impl_->database);
    sql.prepare(QStringLiteral("SELECT %1 FROM spells WHERE name_key = ? LIMIT 1")
                .arg(projection));
    sql.addBindValue(key);
    if (!sql.exec()) {
        return failedLookup(GameDataError::CorruptPack,
                            boundedDiagnostic(sql.lastError().text()),
                            impl_->info.generation);
    }
    bool found = sql.next();
    if (!found) {
        sql.finish();
        sql.prepare(QStringLiteral(
                "SELECT %1 FROM spells WHERE abbreviation_key = ? LIMIT 1")
                    .arg(projection));
        sql.addBindValue(key);
        if (!sql.exec()) {
            return failedLookup(GameDataError::CorruptPack,
                                boundedDiagnostic(sql.lastError().text()),
                                impl_->info.generation);
        }
        found = sql.next();
    }
    SpellLookupResult result;
    result.packGeneration = impl_->info.generation;
    result.found = found;
    if (found)
        result.spell = recordFromQuery(sql);
    const GameDataValidationResult response =
            GameDataQueryPolicy::validate(result, query, impl_->limits);
    if (!response.valid)
        return failedLookup(response.error, response.diagnostic,
                            impl_->info.generation);
    return result;
}

SpellPageResult SqliteGameDataService::findSpells(const SpellPageQuery &query) {
    if (!impl_->ownerThreadCurrent()) {
        return failedPage(GameDataError::Unavailable,
                          QStringLiteral("game-data service was called from a non-owner thread"));
    }
    const GameDataValidationResult request =
            GameDataQueryPolicy::validate(query, impl_->limits);
    if (!request.valid)
        return failedPage(request.error, request.diagnostic);
    if (!impl_->info.available())
        return failedPage(impl_->info.error, impl_->info.diagnostic);

    qint64 afterOrdinal = -1;
    if (!decodeContinuation(query.continuation, impl_->info.generation, query,
                            impl_->info.spellCount - 1, &afterOrdinal)) {
        return failedPage(GameDataError::InvalidQuery,
                          QStringLiteral("spell continuation token does not match this query"),
                          impl_->info.generation);
    }
    QString sqlText = QStringLiteral("SELECT %1 FROM spells WHERE sort_ordinal > :after")
            .arg(recordProjection());
    const QString foldedPrefix = query.namePrefix.toCaseFolded();
    if (!foldedPrefix.isEmpty())
        sqlText += QStringLiteral(" AND name_key >= :prefix AND name_key < :prefix_upper");
    if (!query.skill.isEmpty())
        sqlText += QStringLiteral(" AND skill = :skill");
    if (!query.guild.isEmpty())
        sqlText += QStringLiteral(" AND guild = :guild");
    if (!query.manaType.isEmpty())
        sqlText += QStringLiteral(" AND mana_type = :mana_type");
    sqlText += QStringLiteral(" ORDER BY sort_ordinal LIMIT :row_limit");

    QSqlQuery sql(impl_->database);
    sql.prepare(sqlText);
    sql.bindValue(QStringLiteral(":after"), afterOrdinal);
    if (!foldedPrefix.isEmpty()) {
        sql.bindValue(QStringLiteral(":prefix"), foldedPrefix);
        sql.bindValue(QStringLiteral(":prefix_upper"), prefixUpperBound(foldedPrefix));
    }
    if (!query.skill.isEmpty())
        sql.bindValue(QStringLiteral(":skill"), query.skill);
    if (!query.guild.isEmpty())
        sql.bindValue(QStringLiteral(":guild"), query.guild);
    if (!query.manaType.isEmpty())
        sql.bindValue(QStringLiteral(":mana_type"), query.manaType);
    sql.bindValue(QStringLiteral(":row_limit"), query.limit + 1);
    if (!sql.exec()) {
        return failedPage(GameDataError::CorruptPack,
                          boundedDiagnostic(sql.lastError().text()),
                          impl_->info.generation);
    }

    SpellPageResult result;
    result.packGeneration = impl_->info.generation;
    qint64 lastOrdinal = afterOrdinal;
    while (sql.next()) {
        if (result.spells.size() == query.limit) {
            result.hasMore = true;
            break;
        }
        lastOrdinal = sql.value(0).toLongLong();
        result.spells.append(recordFromQuery(sql));
    }
    if (result.hasMore)
        result.continuation = encodeContinuation(
                impl_->info.generation, lastOrdinal, query);
    const GameDataValidationResult response =
            GameDataQueryPolicy::validate(result, query, impl_->limits);
    if (!response.valid)
        return failedPage(response.error, response.diagnostic,
                          impl_->info.generation);
    return result;
}

RecipePageResult SqliteGameDataService::findRecipes(
        const RecipePageQuery &query) {
    if (!impl_->ownerThreadCurrent()) {
        return failedRecipePage(GameDataError::Unavailable,
                QStringLiteral("game-data service was called from a non-owner thread"));
    }
    const GameDataValidationResult request =
            GameDataQueryPolicy::validate(query, impl_->limits);
    if (!request.valid)
        return failedRecipePage(request.error, request.diagnostic);
    if (!impl_->info.available()) {
        return failedRecipePage(impl_->info.error, impl_->info.diagnostic);
    }

    qint64 afterOrdinal = -1;
    if (!decodeRecipeContinuation(query.continuation, impl_->info.generation,
                                  query, impl_->info.recipeCount - 1,
                                  &afterOrdinal)) {
        return failedRecipePage(GameDataError::InvalidQuery,
                QStringLiteral("recipe continuation token does not match this query"),
                impl_->info.generation);
    }
    QString sqlText = QStringLiteral(
            "SELECT %1 FROM recipes WHERE sort_ordinal > :after")
            .arg(recipeProjection());
    if (!query.nameContains.isEmpty()) {
        sqlText += QStringLiteral(
                " AND name_key LIKE :name_fragment ESCAPE '\\'");
    }
    if (!query.material.isEmpty())
        sqlText += QStringLiteral(" AND material = :material");
    if (query.workOrderOnly)
        sqlText += QStringLiteral(" AND work_order = 1");
    for (int index = 0; index < query.types.size(); ++index) {
        sqlText += index == 0 ? QStringLiteral(" AND (type_key = :type0")
                              : QStringLiteral(" OR type_key = :type%1").arg(index);
    }
    if (!query.types.isEmpty())
        sqlText += QStringLiteral(")");
    sqlText += QStringLiteral(" ORDER BY sort_ordinal LIMIT :row_limit");

    QSqlQuery sql(impl_->database);
    sql.prepare(sqlText);
    sql.bindValue(QStringLiteral(":after"), afterOrdinal);
    if (!query.nameContains.isEmpty()) {
        sql.bindValue(QStringLiteral(":name_fragment"),
                      QStringLiteral("%") +
                      escapeLikeFragment(query.nameContains.toCaseFolded()) +
                      QStringLiteral("%"));
    }
    if (!query.material.isEmpty())
        sql.bindValue(QStringLiteral(":material"), query.material);
    for (int index = 0; index < query.types.size(); ++index) {
        sql.bindValue(QStringLiteral(":type%1").arg(index),
                      query.types.at(index).toCaseFolded());
    }
    sql.bindValue(QStringLiteral(":row_limit"), query.limit + 1);
    if (!sql.exec()) {
        return failedRecipePage(GameDataError::CorruptPack,
                boundedDiagnostic(sql.lastError().text()),
                impl_->info.generation);
    }
    RecipePageResult result;
    result.packGeneration = impl_->info.generation;
    qint64 lastOrdinal = afterOrdinal;
    while (sql.next()) {
        if (result.recipes.size() == query.limit) {
            result.hasMore = true;
            break;
        }
        lastOrdinal = sql.value(0).toLongLong();
        result.recipes.append(recipeFromQuery(sql));
    }
    if (result.hasMore) {
        result.continuation = encodeRecipeContinuation(
                impl_->info.generation, lastOrdinal, query);
    }
    return result;
}

} // namespace GrayEngine
