#include "financialledgerstore.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace {

QString queryError(const QSqlQuery& query) {
    return query.lastError().text().trimmed();
}

QString compactJson(const QJsonObject& value) {
    return QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact));
}

QString nonNull(QString value) {
    return value.isNull() ? QStringLiteral("") : value;
}

} // namespace

namespace GrayEngine {

FinancialLedgerStore::FinancialLedgerStore(QString directory) {
    directory = QDir::cleanPath(std::move(directory));
    if (!directory.isEmpty()) {
        QDir().mkpath(directory);
        filePath_ = QDir(directory).filePath(QStringLiteral("profit-tracker.sqlite3"));
        connectionName_ = QStringLiteral("graydr-profit-%1")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        ready_ = initialize();
    } else {
        error_ = QStringLiteral("profit ledger directory is not configured");
    }
}

FinancialLedgerStore::~FinancialLedgerStore() {
    if (connectionName_.isEmpty()) return;
    {
        QSqlDatabase database = QSqlDatabase::database(connectionName_, false);
        if (database.isValid()) database.close();
    }
    QSqlDatabase::removeDatabase(connectionName_);
}

bool FinancialLedgerStore::initialize() {
    QSqlDatabase database = QSqlDatabase::addDatabase(
        QStringLiteral("QSQLITE"), connectionName_);
    database.setDatabaseName(filePath_);
    database.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!database.open()) {
        error_ = database.lastError().text().trimmed();
        return false;
    }
    const QStringList statements = {
        QStringLiteral("PRAGMA journal_mode=WAL"),
        QStringLiteral("PRAGMA synchronous=FULL"),
        QStringLiteral("PRAGMA foreign_keys=ON"),
        QStringLiteral("PRAGMA wal_autocheckpoint=1000"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS metadata ("
            "key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS events ("
            "event_id TEXT PRIMARY KEY, occurred_at INTEGER NOT NULL, "
            "character TEXT NOT NULL, category TEXT NOT NULL, "
            "source TEXT NOT NULL, subtype TEXT NOT NULL, "
            "creature TEXT NOT NULL DEFAULT '', amount_original INTEGER NOT NULL, "
            "currency_original TEXT NOT NULL, amount_kronar_copper INTEGER NOT NULL, "
            "during_master INTEGER NOT NULL DEFAULT 0, details_json TEXT NOT NULL DEFAULT '{}')"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_profit_events_character_time "
                       "ON events(character, occurred_at)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS runtimes ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, character TEXT NOT NULL, "
            "script TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '', "
            "creature TEXT NOT NULL DEFAULT '', started_at INTEGER NOT NULL, "
            "last_seen_at INTEGER NOT NULL, ended_at INTEGER)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_profit_runtimes_character_time "
                       "ON runtimes(character, started_at)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS pouch_sequences ("
            "day TEXT PRIMARY KEY, next_value INTEGER NOT NULL)"),
        QStringLiteral("INSERT OR REPLACE INTO metadata(key, value) "
                       "VALUES ('schema_version', '1')")
    };
    for (const QString& statement : statements) {
        if (!exec(statement, &error_)) return false;
    }
    return true;
}

bool FinancialLedgerStore::exec(const QString& sql, QString* error) const {
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    if (query.exec(sql)) return true;
    setError(error, queryError(query));
    return false;
}

void FinancialLedgerStore::setError(QString* target, const QString& value) const {
    if (target) *target = value.isEmpty()
        ? QStringLiteral("profit ledger operation failed") : value;
}

QString FinancialLedgerStore::normalizeCurrency(const QString& currency) {
    QString value = currency.trimmed().toLower();
    if (value.endsWith(QLatin1Char('s'))) value.chop(1);
    if (value == QStringLiteral("dokora")) return QStringLiteral("Dokora");
    if (value == QStringLiteral("lirum")) return QStringLiteral("Lirum");
    return QStringLiteral("Kronar");
}

qint64 FinancialLedgerStore::kronarCopper(qint64 amount,
                                           const QString& currency) {
    const QString normalized = normalizeCurrency(currency);
    if (normalized == QStringLiteral("Dokora"))
        return ((amount * 625) + (amount >= 0 ? 225 : -225)) / 451;
    if (normalized == QStringLiteral("Lirum"))
        return ((amount * 5) + (amount >= 0 ? 2 : -2)) / 4;
    return amount;
}

bool FinancialLedgerStore::addEvent(const FinancialEvent& event,
                                     QString* identifier, QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QString id = event.eventId.trimmed();
    if (id.isEmpty()) {
        id = QStringLiteral("%1-%2-%3")
            .arg(event.category, event.character,
                 QUuid::createUuid().toString(QUuid::WithoutBraces));
    }
    const QString currency = normalizeCurrency(event.currencyOriginal);
    const qint64 converted = kronarCopper(event.amountOriginal, currency);
    const QString details = compactJson(event.details);
    QSqlDatabase database = QSqlDatabase::database(connectionName_);
    if (!database.transaction()) {
        setError(error, QStringLiteral("begin event transaction: %1")
                           .arg(database.lastError().text()));
        return false;
    }
    QSqlQuery insert(database);
    insert.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO events "
        "(event_id, occurred_at, character, category, source, subtype, creature, "
        "amount_original, currency_original, amount_kronar_copper, during_master, details_json) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    insert.addBindValue(id);
    insert.addBindValue(event.occurredAt > 0 ? event.occurredAt
                                             : QDateTime::currentSecsSinceEpoch());
    insert.addBindValue(event.character);
    insert.addBindValue(event.category);
    insert.addBindValue(event.source);
    insert.addBindValue(event.subtype);
    insert.addBindValue(nonNull(event.creature));
    insert.addBindValue(event.amountOriginal);
    insert.addBindValue(currency);
    insert.addBindValue(converted);
    insert.addBindValue(event.duringMaster ? 1 : 0);
    insert.addBindValue(details);
    if (!insert.exec()) {
        database.rollback();
        setError(error, QStringLiteral("insert event: %1").arg(queryError(insert)));
        return false;
    }
    QSqlQuery verify(database);
    verify.prepare(QStringLiteral(
        "SELECT character, category, source, subtype, creature, amount_original, "
        "currency_original, amount_kronar_copper, during_master, details_json "
        "FROM events WHERE event_id = ?"));
    verify.addBindValue(id);
    if (!verify.exec() || !verify.next()) {
        database.rollback();
        setError(error, QStringLiteral("verify event %1: %2")
                           .arg(id, queryError(verify)));
        return false;
    }
    const bool matches =
        verify.value(0).toString() == event.character &&
        verify.value(1).toString() == event.category &&
        verify.value(2).toString() == event.source &&
        verify.value(3).toString() == event.subtype &&
        verify.value(4).toString() == nonNull(event.creature) &&
        verify.value(5).toLongLong() == event.amountOriginal &&
        verify.value(6).toString() == currency &&
        verify.value(7).toLongLong() == converted &&
        verify.value(8).toInt() == (event.duringMaster ? 1 : 0) &&
        verify.value(9).toString() == details;
    if (!matches) {
        database.rollback();
        setError(error, QStringLiteral("conflicting financial event %1").arg(id));
        return false;
    }
    if (!database.commit()) {
        setError(error, QStringLiteral("commit event: %1")
                           .arg(database.lastError().text()));
        return false;
    }
    if (identifier) *identifier = id;
    return true;
}

bool FinancialLedgerStore::identifierExists(const QString& identifier,
                                              bool* exists,
                                              QString* error) const {
    if (!ready_) { setError(error, error_); return false; }
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    query.prepare(QStringLiteral("SELECT 1 FROM events WHERE event_id = ? LIMIT 1"));
    query.addBindValue(identifier);
    if (!query.exec()) {
        setError(error, QStringLiteral("check identifier: %1").arg(queryError(query)));
        return false;
    }
    if (exists) *exists = query.next();
    return true;
}

bool FinancialLedgerStore::nextPouchIdentifier(const QString& day,
                                                QString* identifier,
                                                QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QSqlDatabase database = QSqlDatabase::database(connectionName_);
    if (!database.transaction()) { setError(error, database.lastError().text()); return false; }
    QSqlQuery select(database);
    select.prepare(QStringLiteral("SELECT next_value FROM pouch_sequences WHERE day = ?"));
    select.addBindValue(day);
    if (!select.exec()) { database.rollback(); setError(error, queryError(select)); return false; }
    int value = select.next() ? select.value(0).toInt() : 1;
    QSqlQuery upsert(database);
    upsert.prepare(QStringLiteral("INSERT OR REPLACE INTO pouch_sequences(day, next_value) VALUES (?, ?)"));
    upsert.addBindValue(day);
    upsert.addBindValue(value + 1);
    if (!upsert.exec() || !database.commit()) {
        database.rollback(); setError(error, queryError(upsert)); return false;
    }
    if (identifier) *identifier = QStringLiteral("%1-%2").arg(day).arg(value, 3, 10, QLatin1Char('0'));
    return true;
}

bool FinancialLedgerStore::recoverOpenRuntimes(const QString& character,
                                                QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    query.prepare(QStringLiteral("UPDATE runtimes SET ended_at = last_seen_at "
                                 "WHERE character = ? AND ended_at IS NULL"));
    query.addBindValue(character);
    if (query.exec()) return true;
    setError(error, queryError(query)); return false;
}

bool FinancialLedgerStore::startRuntime(const QString& character,
                                         const QString& script,
                                         const QString& detail,
                                         const QString& creature, qint64 now,
                                         qint64* identifier, QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    query.prepare(QStringLiteral(
        "INSERT INTO runtimes(character, script, detail, creature, started_at, last_seen_at, ended_at) "
        "VALUES (?, ?, ?, ?, ?, ?, NULL)"));
    query.addBindValue(character); query.addBindValue(script);
    query.addBindValue(nonNull(detail)); query.addBindValue(nonNull(creature));
    query.addBindValue(now); query.addBindValue(now);
    if (!query.exec()) {
        setError(error, QStringLiteral("start runtime: %1").arg(queryError(query)));
        return false;
    }
    if (identifier) *identifier = query.lastInsertId().toLongLong();
    return true;
}

bool FinancialLedgerStore::touchRuntime(qint64 identifier, qint64 now,
                                         QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    query.prepare(QStringLiteral("UPDATE runtimes SET last_seen_at = ? "
                                 "WHERE id = ? AND ended_at IS NULL"));
    query.addBindValue(now); query.addBindValue(identifier);
    if (query.exec()) return true;
    setError(error, queryError(query)); return false;
}

bool FinancialLedgerStore::endRuntime(qint64 identifier, qint64 now,
                                       QString* error) {
    if (!ready_) { setError(error, error_); return false; }
    QSqlQuery query(QSqlDatabase::database(connectionName_));
    query.prepare(QStringLiteral("UPDATE runtimes SET last_seen_at = ?, ended_at = ? "
                                 "WHERE id = ? AND ended_at IS NULL"));
    query.addBindValue(now); query.addBindValue(now); query.addBindValue(identifier);
    if (query.exec()) return true;
    setError(error, queryError(query)); return false;
}

bool FinancialLedgerStore::summary(const QString& character, qint64 from,
                                    const QString& creature, qint64 now,
                                    FinancialSummary* result,
                                    QString* error) const {
    if (!ready_) { setError(error, error_); return false; }
    if (!result) { setError(error, QStringLiteral("summary result is required")); return false; }
    *result = FinancialSummary();
    QSqlDatabase database = QSqlDatabase::database(connectionName_);
    QString eventSql = QStringLiteral(
        "SELECT category, source, subtype, amount_kronar_copper, during_master, details_json "
        "FROM events WHERE character = ? AND occurred_at >= ?");
    if (!creature.trimmed().isEmpty()) eventSql += QStringLiteral(" AND lower(creature) LIKE ?");
    QSqlQuery events(database);
    events.prepare(eventSql);
    events.addBindValue(character); events.addBindValue(from);
    if (!creature.trimmed().isEmpty())
        events.addBindValue(QStringLiteral("%") + creature.toLower() + QStringLiteral("%"));
    if (!events.exec()) { setError(error, queryError(events)); return false; }
    while (events.next()) {
        const QString category = events.value(0).toString();
        const QString source = events.value(1).toString();
        const QString subtype = events.value(2).toString();
        const qint64 amount = events.value(3).toLongLong();
        if (events.value(4).toInt() == 1) result->overall += amount;
        if (category == QStringLiteral("fees")) result->fees += amount;
        if (category == QStringLiteral("hunting")) {
            result->hunting += amount;
            result->huntingSubtypes[subtype] += amount;
            result->huntingSources[source] += amount;
        } else if (category == QStringLiteral("workorders")) {
            result->workorders += amount;
            if (subtype == QStringLiteral("payment")) result->workorderPayments += amount;
            if (subtype == QStringLiteral("material")) result->materialExpenses += amount;
        } else if (category == QStringLiteral("burgle")) {
            result->burgle += amount;
        } else if (category == QStringLiteral("unassigned")) {
            ++result->unassigned;
        }
        const QJsonObject details = QJsonDocument::fromJson(
            events.value(5).toString().toUtf8()).object();
        const QString item = details.value(QStringLiteral("item")).toString();
        const QString discipline = details.value(QStringLiteral("discipline")).toString();
        if (category == QStringLiteral("workorders") && subtype == QStringLiteral("material"))
            result->materialTotals[item.isEmpty() ? QStringLiteral("Material") : item] += amount;
        if (category == QStringLiteral("workorders") && !discipline.isEmpty())
            result->disciplineAmounts[discipline] += amount;
    }

    QString runtimeSql = QStringLiteral(
        "SELECT script, detail, creature, started_at, last_seen_at, ended_at "
        "FROM runtimes WHERE character = ? AND COALESCE(ended_at, last_seen_at, ?) >= ?");
    QSqlQuery runtimes(database);
    runtimes.prepare(runtimeSql);
    runtimes.addBindValue(character); runtimes.addBindValue(now); runtimes.addBindValue(from);
    if (!runtimes.exec()) { setError(error, queryError(runtimes)); return false; }
    while (runtimes.next()) {
        const QString script = runtimes.value(0).toString();
        const QString detail = runtimes.value(1).toString();
        const QString runtimeCreature = runtimes.value(2).toString();
        if (!creature.trimmed().isEmpty() && script == QStringLiteral("combat-trainer") &&
            !runtimeCreature.contains(creature, Qt::CaseInsensitive)) continue;
        const qint64 started = qMax(from, runtimes.value(3).toLongLong());
        const qint64 last = runtimes.value(5).isNull()
            ? runtimes.value(4).toLongLong() : runtimes.value(5).toLongLong();
        const qint64 seconds = qMax<qint64>(0, last - started);
        result->runtimes[script] += seconds;
        if (script == QStringLiteral("workorders") && !detail.isEmpty())
            result->disciplineSeconds[detail] += seconds;
    }
    return true;
}

} // namespace GrayEngine
