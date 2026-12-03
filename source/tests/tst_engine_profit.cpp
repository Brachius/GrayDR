#include "financialledgerstore.h"

#include <QTemporaryDir>
#include <QtTest>

class EngineProfitTest final : public QObject {
    Q_OBJECT

private slots:
    void directJangPouchWriteAttributesOwner() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        GrayEngine::FinancialLedgerStore store(directory.path());
        QVERIFY2(store.ready(), qPrintable(store.errorString()));

        GrayEngine::FinancialEvent event;
        event.eventId = QStringLiteral("20260820-001");
        event.occurredAt = 1000;
        event.character = QStringLiteral("Brachius");
        event.category = QStringLiteral("hunting");
        event.source = QStringLiteral("gem-pouch");
        event.subtype = QStringLiteral("ground_gems");
        event.amountOriginal = 288890;
        event.currencyOriginal = QStringLiteral("Dokoras");
        event.duringMaster = true;
        event.details.insert(QStringLiteral("adjective"), QStringLiteral("black"));
        event.details.insert(QStringLiteral("sold_by"), QStringLiteral("Jang"));
        QString id;
        QString error;
        QVERIFY2(store.addEvent(event, &id, &error), qPrintable(error));
        QCOMPARE(id, event.eventId);

        GrayEngine::FinancialSummary summary;
        QVERIFY2(store.summary(QStringLiteral("Brachius"), 0, QString(), 1100,
                               &summary, &error), qPrintable(error));
        const qint64 converted = GrayEngine::FinancialLedgerStore::kronarCopper(
            288890, QStringLiteral("Dokoras"));
        QCOMPARE(summary.hunting, converted);
        QCOMPARE(summary.overall, converted);
        QCOMPARE(summary.huntingSubtypes.value(QStringLiteral("ground_gems")),
                 converted);
        QCOMPARE(summary.huntingSources.value(QStringLiteral("gem-pouch")),
                 converted);

        GrayEngine::FinancialSummary jang;
        QVERIFY(store.summary(QStringLiteral("Jang"), 0, QString(), 1100,
                              &jang, &error));
        QCOMPARE(jang.hunting, qint64(0));
    }

    void duplicateIdentifiersAreIdempotentAndConflictsFail() {
        QTemporaryDir directory;
        GrayEngine::FinancialLedgerStore store(directory.path());
        QVERIFY(store.ready());
        GrayEngine::FinancialEvent event;
        event.eventId = QStringLiteral("fixed-id");
        event.occurredAt = 2000;
        event.character = QStringLiteral("Alaint");
        event.category = QStringLiteral("hunting");
        event.source = QStringLiteral("combat-trainer");
        event.subtype = QStringLiteral("ground_coins");
        event.amountOriginal = 10;
        event.currencyOriginal = QStringLiteral("Kronars");
        QString id;
        QString error;
        QVERIFY(store.addEvent(event, &id, &error));
        QVERIFY(store.addEvent(event, &id, &error));
        event.amountOriginal = 11;
        QVERIFY(!store.addEvent(event, &id, &error));
        QVERIFY(error.contains(QStringLiteral("conflicting")));
    }

    void openRuntimeRecoversAtLastHeartbeat() {
        QTemporaryDir directory;
        qint64 runtime = 0;
        {
            GrayEngine::FinancialLedgerStore store(directory.path());
            QVERIFY(store.ready());
            QString error;
            QVERIFY(store.startRuntime(QStringLiteral("Tirax"),
                QStringLiteral("combat-trainer"), QString(),
                QStringLiteral("fuligin moths"), 3000, &runtime, &error));
            QVERIFY(store.touchRuntime(runtime, 3060, &error));
        }
        GrayEngine::FinancialLedgerStore recovered(directory.path());
        QString error;
        QVERIFY(recovered.recoverOpenRuntimes(QStringLiteral("Tirax"), &error));
        GrayEngine::FinancialSummary summary;
        QVERIFY(recovered.summary(QStringLiteral("Tirax"), 0, QString(), 4000,
                                  &summary, &error));
        QCOMPARE(summary.runtimes.value(QStringLiteral("combat-trainer")),
                 qint64(60));
    }

    void sharedStoresAllocateDistinctPouchIdentifiers() {
        QTemporaryDir directory;
        GrayEngine::FinancialLedgerStore first(directory.path());
        GrayEngine::FinancialLedgerStore second(directory.path());
        QVERIFY(first.ready());
        QVERIFY(second.ready());
        QString one, two, error;
        QVERIFY(first.nextPouchIdentifier(QStringLiteral("20260820"), &one, &error));
        QVERIFY(second.nextPouchIdentifier(QStringLiteral("20260820"), &two, &error));
        QCOMPARE(one, QStringLiteral("20260820-001"));
        QCOMPARE(two, QStringLiteral("20260820-002"));
    }

    void currencyConversionMatchesPortContract() {
        QCOMPARE(GrayEngine::FinancialLedgerStore::kronarCopper(
            451, QStringLiteral("Dokoras")), qint64(625));
        QCOMPARE(GrayEngine::FinancialLedgerStore::kronarCopper(
            4, QStringLiteral("Lirums")), qint64(5));
        QCOMPARE(GrayEngine::FinancialLedgerStore::kronarCopper(
            123, QStringLiteral("Kronars")), qint64(123));
    }
};

QTEST_APPLESS_MAIN(EngineProfitTest)
#include "tst_engine_profit.moc"
