#ifndef GRAYDR_ENGINE_FINANCIALLEDGERSTORE_H
#define GRAYDR_ENGINE_FINANCIALLEDGERSTORE_H

#include <QHash>
#include <QJsonObject>
#include <QString>

class QSqlDatabase;

namespace GrayEngine {

struct FinancialEvent {
    QString eventId;
    qint64 occurredAt = 0;
    QString character;
    QString category;
    QString source;
    QString subtype;
    QString creature;
    qint64 amountOriginal = 0;
    QString currencyOriginal;
    bool duringMaster = false;
    QJsonObject details;
};

struct FinancialSummary {
    qint64 overall = 0;
    qint64 fees = 0;
    qint64 hunting = 0;
    qint64 workorders = 0;
    qint64 workorderPayments = 0;
    qint64 materialExpenses = 0;
    qint64 burgle = 0;
    qint64 unassigned = 0;
    QHash<QString, qint64> huntingSubtypes;
    QHash<QString, qint64> huntingSources;
    QHash<QString, qint64> runtimes;
    QHash<QString, qint64> materialTotals;
    QHash<QString, qint64> disciplineAmounts;
    QHash<QString, qint64> disciplineSeconds;
};

// Shared profile-local financial event ledger. Every character writes to the
// same WAL database, while character remains an explicit attribution column.
// The store exposes accounting operations rather than SQL or filesystem paths
// to Lua.
class FinancialLedgerStore final {
public:
    explicit FinancialLedgerStore(QString directory);
    ~FinancialLedgerStore();

    bool ready() const { return ready_; }
    QString errorString() const { return error_; }
    QString filePath() const { return filePath_; }

    bool addEvent(const FinancialEvent& event, QString* identifier,
                  QString* error = nullptr);
    bool identifierExists(const QString& identifier, bool* exists,
                          QString* error = nullptr) const;
    bool nextPouchIdentifier(const QString& day, QString* identifier,
                             QString* error = nullptr);

    bool recoverOpenRuntimes(const QString& character,
                             QString* error = nullptr);
    bool startRuntime(const QString& character, const QString& script,
                      const QString& detail, const QString& creature,
                      qint64 now, qint64* identifier,
                      QString* error = nullptr);
    bool touchRuntime(qint64 identifier, qint64 now,
                      QString* error = nullptr);
    bool endRuntime(qint64 identifier, qint64 now,
                    QString* error = nullptr);

    bool summary(const QString& character, qint64 from,
                 const QString& creature, qint64 now,
                 FinancialSummary* result, QString* error = nullptr) const;

    static QString normalizeCurrency(const QString& currency);
    static qint64 kronarCopper(qint64 amount, const QString& currency);

private:
    bool initialize();
    bool exec(const QString& sql, QString* error = nullptr) const;
    void setError(QString* target, const QString& value) const;

    QString filePath_;
    QString connectionName_;
    bool ready_ = false;
    QString error_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_FINANCIALLEDGERSTORE_H
