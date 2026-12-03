#include <QtTest/QtTest>

#include "workflowmessages.h"

class EngineWorkflowMessagesTest : public QObject {
    Q_OBJECT

private:
    static GrayEngine::WorkflowOwnerIdentity owner(
            const QString& character, qint64 scriptId = 1,
            qint64 generation = 1,
            const QString& scriptName = QStringLiteral("master-train")) {
        GrayEngine::WorkflowOwnerIdentity result;
        result.characterId = character;
        result.sessionGeneration = generation;
        result.scriptId = scriptId;
        result.scriptName = scriptName;
        return result;
    }

private slots:
    void threeSendersReachOneExactTargetInFifoOrder() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto jang = owner(QStringLiteral("Jang"));
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto tirax = owner(QStringLiteral("Tirax"));
        const auto braxa = owner(QStringLiteral("Braxa"));
        const auto croflux = owner(QStringLiteral("croflux"));

        QCOMPARE(messages.sendMessage(QStringLiteral("Luxur ready"), luxur,
                                      jang, 1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);
        QCOMPARE(messages.sendMessage(QStringLiteral("Tirax ready"), tirax,
                                      jang, 1001, 5000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);
        QCOMPARE(messages.sendMessage(QStringLiteral("not for Jang"), braxa,
                                      croflux, 1002, 5000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);
        QCOMPARE(messages.sendMessage(QStringLiteral("Braxa ready"), braxa,
                                      jang, 1003, 5000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);

        const QList<GrayEngine::WorkflowMessage> pending =
            messages.pendingForTarget(jang, 1004);
        QCOMPARE(pending.size(), 3);
        QCOMPARE(pending.at(0).sourceOwner.characterId, QStringLiteral("Luxur"));
        QCOMPARE(pending.at(1).sourceOwner.characterId, QStringLiteral("Tirax"));
        QCOMPARE(pending.at(2).sourceOwner.characterId, QStringLiteral("Braxa"));

        GrayEngine::WorkflowMessage received;
        QVERIFY(messages.takeNext(jang, 1004, &received));
        QCOMPARE(received.text, QStringLiteral("Luxur ready"));
        const QList<GrayEngine::WorkflowMessage> drained =
            messages.takeAll(jang, 1004);
        QCOMPARE(drained.size(), 2);
        QCOMPARE(drained.at(0).text, QStringLiteral("Tirax ready"));
        QCOMPARE(drained.at(1).text, QStringLiteral("Braxa ready"));
        QCOMPARE(messages.pendingForTarget(croflux, 1004).size(), 1);
    }

    void acceptedMessageSurvivesSourceExit() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto jang = owner(QStringLiteral("Jang"));
        const auto sent = messages.sendMessage(
            QStringLiteral("handoff start"), luxur, jang, 1000, 5000);

        QCOMPARE(messages.ownerEnded(luxur, 1001), 0);
        GrayEngine::WorkflowMessage retained;
        QVERIFY(messages.pendingMessage(sent.messageId, &retained));
        QVERIFY(messages.takeNext(jang, 1001, &retained));
        QCOMPARE(retained.text, QStringLiteral("handoff start"));
    }

    void targetExitDiscardsOnlyThatExactMailbox() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto oldJang = owner(QStringLiteral("Jang"), 1, 1);
        const auto newJang = owner(QStringLiteral("Jang"), 2, 2);
        messages.sendMessage(QStringLiteral("old notice"), luxur,
                             oldJang, 1000, 5000);
        messages.sendMessage(QStringLiteral("new notice"), luxur,
                             newJang, 1001, 5000);

        QCOMPARE(messages.ownerEnded(oldJang, 1002), 1);
        QCOMPARE(messages.pendingForTarget(oldJang, 1002).size(), 0);
        const QList<GrayEngine::WorkflowMessage> pending =
            messages.pendingForTarget(newJang, 1002);
        QCOMPARE(pending.size(), 1);
        QCOMPARE(pending.first().text, QStringLiteral("new notice"));
    }

    void replacementScriptCannotConsumeStaleNotices() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto firstJang = owner(QStringLiteral("Jang"), 7, 1);
        const auto replacementJang = owner(QStringLiteral("Jang"), 8, 1);
        messages.sendMessage(QStringLiteral("for old script"), luxur,
                             firstJang, 1000, 5000);

        GrayEngine::WorkflowMessage result;
        QVERIFY(!messages.takeNext(replacementJang, 1001, &result));
        QVERIFY(messages.takeNext(firstJang, 1001, &result));
    }

    void ttlExpiryIsDeterministic() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto jang = owner(QStringLiteral("Jang"));
        const auto sent = messages.sendMessage(
            QStringLiteral("brief notice"), luxur, jang, 1000, 50);

        GrayEngine::WorkflowMessage result;
        QVERIFY(messages.pendingMessage(sent.messageId, &result));
        QCOMPARE(messages.pendingForTarget(jang, 1049).size(), 1);
        messages.evaluate(1050);
        QVERIFY(!messages.pendingMessage(sent.messageId, &result));
        QVERIFY(!messages.takeNext(jang, 1050, &result));
    }

    void invalidRequestsAreRejected() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto jang = owner(QStringLiteral("Jang"));
        const QString tooLong(
            GrayEngine::WorkflowMessageRegistry::maximumTextLength() + 1,
            QLatin1Char('x'));

        QCOMPARE(messages.sendMessage(QString(), luxur, jang,
                                      1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.sendMessage(tooLong, luxur, jang,
                                      1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.sendMessage(QStringLiteral("notice"), {}, jang,
                                      1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.sendMessage(QStringLiteral("notice"), luxur, {},
                                      1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.sendMessage(QStringLiteral("notice"), luxur, luxur,
                                      1000, 5000).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.sendMessage(QStringLiteral("notice"), luxur, jang,
                                      1000, 0).reason,
                 GrayEngine::WorkflowMessageReason::InvalidRequest);
        QCOMPARE(messages.pendingCount(), 0);
    }

    void registryCapacityIsBounded() {
        GrayEngine::WorkflowMessageRegistry messages;
        const auto luxur = owner(QStringLiteral("Luxur"));
        const auto jang = owner(QStringLiteral("Jang"));

        for (int index = 0;
             index < GrayEngine::WorkflowMessageRegistry::maximumPendingCount();
             ++index) {
            QCOMPARE(messages.sendMessage(
                         QStringLiteral("notice %1").arg(index), luxur,
                         jang, 1000, 5000).reason,
                     GrayEngine::WorkflowMessageReason::Sent);
        }
        const auto overflow = messages.sendMessage(
            QStringLiteral("overflow"), luxur, jang, 1000, 5000);
        QCOMPARE(overflow.reason, GrayEngine::WorkflowMessageReason::Capacity);
        QCOMPARE(messages.pendingCount(),
                 GrayEngine::WorkflowMessageRegistry::maximumPendingCount());
    }

    void availabilitySignalFollowsSuccessfulInsertion() {
        GrayEngine::WorkflowMessageRegistry messages;
        QSignalSpy available(
            &messages, &GrayEngine::WorkflowMessageRegistry::messageAvailable);
        const auto sent = messages.sendMessage(
            QStringLiteral("handoff ready"), owner(QStringLiteral("Luxur")),
            owner(QStringLiteral("Jang")), 1000, 5000);

        QCOMPARE(available.count(), 1);
        QCOMPARE(available.takeFirst().at(0).toLongLong(), sent.messageId);
        GrayEngine::WorkflowMessage stored;
        QVERIFY(messages.pendingMessage(sent.messageId, &stored));
        QCOMPARE(stored.text, QStringLiteral("handoff ready"));
    }
};

QTEST_APPLESS_MAIN(EngineWorkflowMessagesTest)

#include "tst_engine_workflow_messages.moc"
