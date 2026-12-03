#include <QtTest/QtTest>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QVector>

#include "characterruntime.h"
#include "enginesession.h"
#include "luaengine.h"
#include "runtimecoordinator.h"
#include "workflowleases.h"
#include "workflowmessages.h"

class EngineWorkflowLuaTest : public QObject {
    Q_OBJECT

private:
    static GrayEngine::CharacterRuntime* add(
            GrayEngine::RuntimeCoordinator& coordinator,
            const QString& character) {
        return coordinator.addCharacter(character);
    }

private slots:
    void leaseWaitResumesFromCoordinatorExpiryWithoutLuaPolling() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = add(
            coordinator, QStringLiteral("croflux"));
        QSignalSpy targetFinished(target->session(),
                                  &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy targetOutput(target->session(),
                                &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(source->session()->run(QStringLiteral(
            "local lease=dr.workflow.acquire('master-train:healing', {ttl_ms=100}); "
            "assert(lease.reason=='acquired' and lease.fencing_token>0); "
            "dr.wait_prompt()"), &error), qPrintable(error));
        QVERIFY2(target->session()->run(QStringLiteral(
            "local lease=dr.workflow.wait('master-train:healing', "
            "  {lease_ttl_ms=5000, timeout_ms=1000}); "
            "assert(lease.reason=='acquired' and lease.fencing_token>0); "
            "dr.log('target-fence', lease.fencing_token)"), &error), qPrintable(error));
        QVERIFY(target->session()->scriptRunning());

        QTRY_COMPARE_WITH_TIMEOUT(targetFinished.count(), 1, 1000);

        QVERIFY(targetFinished.at(0).at(0).toBool());
        QCOMPARE(targetOutput.count(), 1);
        QVERIFY(targetOutput.first().first().toString().startsWith(
            QStringLiteral("target-fence\t")));
        coordinator.stopScript(QStringLiteral("Luxur"));
    }

    void handoffUsesTargetCharacterAndAcknowledgesThroughEvents() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = add(
            coordinator, QStringLiteral("croflux"));
        QSignalSpy sourceOutput(source->session(),
                                &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy targetOutput(target->session(),
                                &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(target->session()->run(QStringLiteral(
            "local h=dr.workflow.next_handoff({timeout_ms=1000}); "
            "assert(h.reason=='requested' and h.handoff_id>0); "
            "assert(h.source_owner.character_id=='Luxur'); "
            "local a=dr.workflow.ack(h.handoff_id, {lease_ttl_ms=5000}); "
            "assert(a.reason=='acknowledged' and a.fencing_token>h.source_fencing_token); "
            "dr.log('target-fence', a.fencing_token); dr.wait_prompt()"),
            &error), qPrintable(error));
        QVERIFY2(source->session()->run(QStringLiteral(
            "local lease=dr.workflow.acquire('master-train:healing', {ttl_ms=5000}); "
            "local h=dr.workflow.handoff(lease.fencing_token, 'croflux', "
            "  {request_ttl_ms=1000}); "
            "assert(h.reason=='requested' and h.handoff_id>0); "
            "local done=dr.workflow.wait_result(h.handoff_id, {timeout_ms=1000}); "
            "assert(done.reason=='acknowledged'); "
            "assert(done.fencing_token>lease.fencing_token); "
            "dr.log('source-saw', done.fencing_token); dr.wait_prompt()"),
            &error), qPrintable(error));

        QCOMPARE(sourceOutput.count(), 1);
        QCOMPARE(targetOutput.count(), 1);
        QVERIFY(source->session()->scriptRunning());
        QVERIFY(target->session()->scriptRunning());
        const auto lease = coordinator.workflowLeases()->current(
            QStringLiteral("master-train:healing"),
            QDateTime::currentMSecsSinceEpoch());
        QCOMPARE(lease.owner.characterId, QStringLiteral("croflux"));
        coordinator.stopScript(QStringLiteral("Luxur"));
        coordinator.stopScript(QStringLiteral("croflux"));
    }

    void missingOrInactiveTargetReturnsStructuredInvalidRequest() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = add(
            coordinator, QStringLiteral("Luxur"));
        coordinator.addCharacter(QStringLiteral("croflux"));
        QSignalSpy finished(source->session(),
                            &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(source->session()->run(QStringLiteral(
            "local lease=dr.workflow.acquire('master-train:healing'); "
            "local missing=dr.workflow.handoff(lease.fencing_token, 'missing'); "
            "assert(missing.reason=='invalid_request' and missing.handoff_id==0); "
            "local inactive=dr.workflow.handoff(lease.fencing_token, 'croflux'); "
            "assert(inactive.reason=='invalid_request' and inactive.handoff_id==0)"),
            &error), qPrintable(error));

        QCOMPARE(finished.count(), 1);
        QVERIFY(finished.first().first().toBool());
    }

    void incomingHandoffWaitHasAnExplicitTimeoutResult() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* target = add(
            coordinator, QStringLiteral("croflux"));
        QSignalSpy finished(target->session(),
                            &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(target->session()->run(QStringLiteral(
            "local result=dr.workflow.next_handoff({timeout_ms=50}); "
            "assert(result.reason=='timeout')"), &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY(finished.first().first().toBool());
    }

    void handoffResultTimeoutDoesNotDiscardTheDurableRequest() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = add(
            coordinator, QStringLiteral("croflux"));
        QSignalSpy sourceOutput(source->session(),
                                &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QVERIFY2(target->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        QVERIFY2(source->session()->run(QStringLiteral(
            "local lease=dr.workflow.acquire('master-train:healing'); "
            "local h=dr.workflow.handoff(lease.fencing_token, 'croflux', "
            "  {request_ttl_ms=1000}); "
            "local result=dr.workflow.wait_result(h.handoff_id, {timeout_ms=50}); "
            "assert(result.reason=='timeout'); dr.log('still-pending'); "
            "dr.wait_prompt()"), &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(sourceOutput.count(), 1, 1000);

        QCOMPARE(coordinator.workflowLeases()->pendingHandoffCount(), 1);
        coordinator.stopScript(QStringLiteral("Luxur"));
        QCOMPARE(coordinator.workflowLeases()->pendingHandoffCount(), 0);
        coordinator.stopScript(QStringLiteral("croflux"));
    }

    void fourCharactersContendForOneResourceInWaitOrder() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* owner = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* first = add(
            coordinator, QStringLiteral("croflux"));
        GrayEngine::CharacterRuntime* second = add(
            coordinator, QStringLiteral("Tirax"));
        GrayEngine::CharacterRuntime* third = add(
            coordinator, QStringLiteral("Braxa"));
        QSignalSpy firstOutput(first->session(),
                               &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy secondOutput(second->session(),
                                &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy thirdOutput(third->session(),
                               &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(owner->session()->run(QStringLiteral(
            "local lease=dr.workflow.acquire('master-train:healing', {ttl_ms=5000}); "
            "assert(lease.reason=='acquired'); dr.wait_prompt()"),
            &error), qPrintable(error));
        auto queueWaiter = [&error](GrayEngine::CharacterRuntime* runtime,
                                    const QString& name) {
            return runtime->session()->run(QStringLiteral(
                "local lease=dr.workflow.wait('master-train:healing', "
                "  {lease_ttl_ms=5000, timeout_ms=5000}); "
                "assert(lease.reason=='acquired'); "
                "dr.log('%1', lease.fencing_token); dr.wait_prompt()").arg(name),
                &error);
        };
        QVERIFY2(queueWaiter(first, QStringLiteral("croflux")), qPrintable(error));
        QVERIFY2(queueWaiter(second, QStringLiteral("Tirax")), qPrintable(error));
        QVERIFY2(queueWaiter(third, QStringLiteral("Braxa")), qPrintable(error));
        QCOMPARE(coordinator.workflowLeases()->pendingWaitCount(), 3);

        coordinator.stopScript(QStringLiteral("Luxur"));
        QTRY_COMPARE_WITH_TIMEOUT(firstOutput.count(), 1, 1000);
        QCOMPARE(secondOutput.count(), 0);
        QCOMPARE(thirdOutput.count(), 0);
        QCOMPARE(coordinator.workflowLeases()->current(
            QStringLiteral("master-train:healing"),
            QDateTime::currentMSecsSinceEpoch()).owner.characterId,
            QStringLiteral("croflux"));

        coordinator.stopScript(QStringLiteral("croflux"));
        QTRY_COMPARE_WITH_TIMEOUT(secondOutput.count(), 1, 1000);
        QCOMPARE(thirdOutput.count(), 0);
        QCOMPARE(coordinator.workflowLeases()->current(
            QStringLiteral("master-train:healing"),
            QDateTime::currentMSecsSinceEpoch()).owner.characterId,
            QStringLiteral("Tirax"));

        coordinator.stopScript(QStringLiteral("Tirax"));
        QTRY_COMPARE_WITH_TIMEOUT(thirdOutput.count(), 1, 1000);
        QCOMPARE(coordinator.workflowLeases()->current(
            QStringLiteral("master-train:healing"),
            QDateTime::currentMSecsSinceEpoch()).owner.characterId,
            QStringLiteral("Braxa"));

        const qint64 firstFence = firstOutput.first().first().toString()
            .section(QLatin1Char('\t'), -1).toLongLong();
        const qint64 secondFence = secondOutput.first().first().toString()
            .section(QLatin1Char('\t'), -1).toLongLong();
        const qint64 thirdFence = thirdOutput.first().first().toString()
            .section(QLatin1Char('\t'), -1).toLongLong();
        QVERIFY(firstFence > 0);
        QVERIFY(secondFence > firstFence);
        QVERIFY(thirdFence > secondFence);
        QCOMPARE(coordinator.workflowLeases()->pendingWaitCount(), 0);
        coordinator.stopScript(QStringLiteral("Braxa"));
    }

    void roundTripBatonAcknowledgesWholeExchangeCompletion() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* giver = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* coordinatorRuntime = add(
            coordinator, QStringLiteral("Jang"));
        QSignalSpy giverFinished(giver->session(),
                                 &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy coordinatorFinished(
            coordinatorRuntime->session(),
            &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy giverOutput(giver->session(),
                               &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy coordinatorOutput(
            coordinatorRuntime->session(),
            &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(coordinatorRuntime->session()->run(QStringLiteral(
            "local request=dr.workflow.next_handoff({timeout_ms=1000}); "
            "assert(request.reason=='requested'); "
            "assert(request.source_owner.character_id=='Luxur'); "
            "local claimed=dr.workflow.ack(request.handoff_id, {lease_ttl_ms=5000}); "
            "assert(claimed.reason=='acknowledged'); "
            "local returned=dr.workflow.handoff(claimed.fencing_token, 'Luxur', "
            "  {request_ttl_ms=1000}); "
            "assert(returned.reason=='requested'); "
            "local done=dr.workflow.wait_result(returned.handoff_id, {timeout_ms=1000}); "
            "assert(done.reason=='acknowledged'); "
            "dr.log('jang-complete', done.fencing_token)"),
            &error), qPrintable(error));
        QVERIFY2(giver->session()->run(QStringLiteral(
            "local ticket=dr.workflow.acquire('master-train:collection:Luxur', "
            "  {ttl_ms=5000}); "
            "local sent=dr.workflow.handoff(ticket.fencing_token, 'Jang', "
            "  {request_ttl_ms=1000}); "
            "local claimed=dr.workflow.wait_result(sent.handoff_id, {timeout_ms=1000}); "
            "assert(claimed.reason=='acknowledged'); "
            "local returned=dr.workflow.next_handoff({timeout_ms=1000}); "
            "assert(returned.reason=='requested'); "
            "assert(returned.resource=='master-train:collection:Luxur'); "
            "assert(returned.source_owner.character_id=='Jang'); "
            "local completed=dr.workflow.ack(returned.handoff_id, {lease_ttl_ms=5000}); "
            "assert(completed.reason=='acknowledged'); "
            "local released=dr.workflow.release(completed.fencing_token); "
            "assert(released.reason=='released'); "
            "dr.log('luxur-complete', completed.fencing_token)"),
            &error), qPrintable(error));

        QCOMPARE(giverFinished.count(), 1);
        QCOMPARE(coordinatorFinished.count(), 1);
        QVERIFY(giverFinished.first().first().toBool());
        QVERIFY(coordinatorFinished.first().first().toBool());
        QCOMPARE(giverOutput.count(), 1);
        QCOMPARE(coordinatorOutput.count(), 1);
        QCOMPARE(coordinator.workflowLeases()->activeCount(
            QDateTime::currentMSecsSinceEpoch()), 0);
        QCOMPARE(coordinator.workflowLeases()->pendingHandoffCount(), 0);
    }

    void targetStopAfterClaimAllowsBoundedRecoveryWithNewFence() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* giver = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* coordinatorRuntime = add(
            coordinator, QStringLiteral("Jang"));
        QSignalSpy giverOutput(giver->session(),
                               &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy coordinatorOutput(
            coordinatorRuntime->session(),
            &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(coordinatorRuntime->session()->run(QStringLiteral(
            "local request=dr.workflow.next_handoff({timeout_ms=1000}); "
            "local claimed=dr.workflow.ack(request.handoff_id, {lease_ttl_ms=5000}); "
            "assert(claimed.reason=='acknowledged'); "
            "dr.log('jang-claimed', claimed.fencing_token); dr.wait_prompt()"),
            &error), qPrintable(error));
        QVERIFY2(giver->session()->run(QStringLiteral(
            "local ticket=dr.workflow.acquire('master-train:collection:Luxur', "
            "  {ttl_ms=5000}); "
            "local sent=dr.workflow.handoff(ticket.fencing_token, 'Jang', "
            "  {request_ttl_ms=1000}); "
            "local claimed=dr.workflow.wait_result(sent.handoff_id, {timeout_ms=1000}); "
            "assert(claimed.reason=='acknowledged'); "
            "local completion=dr.workflow.next_handoff({timeout_ms=100}); "
            "assert(completion.reason=='timeout'); "
            "local recovered=dr.workflow.acquire('master-train:collection:Luxur', "
            "  {ttl_ms=5000}); "
            "assert(recovered.reason=='acquired'); "
            "assert(recovered.fencing_token>claimed.fencing_token); "
            "dr.log('luxur-recovered', recovered.fencing_token); dr.wait_prompt()"),
            &error), qPrintable(error));
        QCOMPARE(coordinatorOutput.count(), 1);

        coordinator.stopScript(QStringLiteral("Jang"));
        QTRY_COMPARE_WITH_TIMEOUT(giverOutput.count(), 1, 1000);

        const GrayEngine::WorkflowLease lease =
            coordinator.workflowLeases()->current(
                QStringLiteral("master-train:collection:Luxur"),
                QDateTime::currentMSecsSinceEpoch());
        QCOMPARE(lease.owner.characterId, QStringLiteral("Luxur"));
        const qint64 claimedFence = coordinatorOutput.first().first().toString()
            .section(QLatin1Char('\t'), -1).toLongLong();
        const qint64 recoveredFence = giverOutput.first().first().toString()
            .section(QLatin1Char('\t'), -1).toLongLong();
        QVERIFY(recoveredFence > claimedFence);
        coordinator.stopScript(QStringLiteral("Luxur"));
    }

    // .gkaz (Brachius 2026-11-03): the real gkaz.lua, on real script actors and
    // the real saved-variable store, reaches that character running zasele,
    // one character alone or all with cascade; no zasele = says so and saves
    // nothing. The note this replaced passed here on the other delivery path
    // and failed live, so this test uses no notes at all.
    void gkazFlagReachesEachCharactersRunningZasele() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        const QString gkaz = QFINDTESTDATA("../deploy/common/scripts/gkaz.lua");
        QVERIFY(!gkaz.isEmpty());
        QVERIFY(QFile::copy(gkaz, QDir(scripts.path()).filePath(QStringLiteral("gkaz.lua"))));
        {
            QFile file(QDir(scripts.path()).filePath(QStringLiteral("zasele.lua")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("dr.vars.set('zasele_end_loop', nil)\n"
                       "for _ = 1, 800 do\n"
                       "  if dr.vars.get('zasele_end_loop') == true then\n"
                       "    dr.log('zasele saw the flag')\n"
                       "    return\n"
                       "  end\n"
                       "  dr.wait_ms(5)\n"
                       "end\n"
                       "dr.log('zasele never saw the flag')\n");
            file.close();
        }
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* jang = add(coordinator, QStringLiteral("Jang"));
        GrayEngine::CharacterRuntime* braxa = add(coordinator, QStringLiteral("Braxa"));
        jang->session()->setScriptsRoot(scripts.path());
        braxa->session()->setScriptsRoot(scripts.path());
        // dr.character and dr.vars: bound per character, as a real login binds them.
        jang->lua()->setScriptVarsDirectory(scripts.path(), QStringLiteral("Jang"));
        braxa->lua()->setScriptVarsDirectory(scripts.path(), QStringLiteral("Braxa"));
        QSignalSpy jangOutput(jang->session(), &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy braxaOutput(braxa->session(), &GrayEngine::EngineSession::scriptOutput);
        const auto saw = [](const QSignalSpy& spy, const QString& text) {
            for (const QList<QVariant>& line : spy) {
                if (line.first().toString().contains(text)) return true;
            }
            return false;
        };
        const QString sawFlag = QStringLiteral("zasele saw the flag");
    
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".gkaz"),
                                               GrayEngine::CommandSource::Manual));
        QTRY_VERIFY_WITH_TIMEOUT(saw(jangOutput,
            QStringLiteral("zasele is not running on Jang")), 3000);
    
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".zasele"),
                                               GrayEngine::CommandSource::Manual));
        QVERIFY(braxa->session()->submitCommand(QStringLiteral(".zasele"),
                                                GrayEngine::CommandSource::Manual));
        // One character: Jang stops, Braxa keeps going.
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".gkaz"),
                                               GrayEngine::CommandSource::Manual));
        QTRY_VERIFY_WITH_TIMEOUT(saw(jangOutput, sawFlag), 3000);
        QVERIFY(!saw(braxaOutput, sawFlag));
        // Cascade reaches the other character.
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".gkaz cascade"),
                                               GrayEngine::CommandSource::Manual));
        QTRY_VERIFY_WITH_TIMEOUT(saw(braxaOutput, sawFlag), 3000);
    }
    
    // dr.workflow.send(target, text, {script=...}) (Brachius 2026-09-21):
    // delivered to the target's RUNNING script of that name, not to the
    // script that started last. Live: an afk restart on Jang made afk the
    // last-started script and a night of handoff notices went to its
    // mailbox unread. No such script running = not sent.
    void messageAddressedToAScriptReachesThatScriptsMailbox() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        {
            QFile file(QDir(scripts.path()).filePath(QStringLiteral("master-train.lua")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("local m = dr.workflow.receive({timeout_ms = 3000})\n"
                       "dr.log('master-train got|' .. tostring(m and m.text))\n");
            file.close();
        }
        {
            QFile file(QDir(scripts.path()).filePath(QStringLiteral("afk.lua")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("dr.wait_text('never-afk')\n");
            file.close();
        }
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* jang = add(coordinator, QStringLiteral("Jang"));
        GrayEngine::CharacterRuntime* braxa = add(coordinator, QStringLiteral("Braxa"));
        jang->session()->setScriptsRoot(scripts.path());
        QSignalSpy jangOutput(jang->session(), &GrayEngine::EngineSession::scriptOutput);
        QString error;

        // master-train first, afk after it: afk is the last-started script.
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".master-train"),
                                               GrayEngine::CommandSource::Manual));
        QVERIFY(jang->session()->submitCommand(QStringLiteral(".afk"),
                                               GrayEngine::CommandSource::Manual));
        QCOMPARE(jang->session()->runningScripts().size(), 2);

        // Addressed to master-train: master-train reads it.
        QVERIFY2(braxa->session()->run(QStringLiteral(
            "local sent = dr.workflow.send('Jang', 'handoff start', "
            "  {ttl_ms = 5000, script = 'master-train'})\n"
            "assert(sent.reason == 'sent', tostring(sent.reason))\n"
            "assert(sent.target_owner.script_name:find('master-train', 1, true))"),
            &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!jangOutput.isEmpty(), 3000);
        QCOMPARE(jangOutput.last().first().toString(),
                 QStringLiteral("master-train got|handoff start"));

        // Addressed to a script that is not running: not sent.
        QVERIFY2(braxa->session()->run(QStringLiteral(
            "local sent = dr.workflow.send('Jang', 'handoff start', "
            "  {ttl_ms = 5000, script = 'handoff-receive'})\n"
            "assert(sent.reason ~= 'sent', tostring(sent.reason))"),
            &error), qPrintable(error));

        // Unaddressed: the last-started script (afk), which never reads it.
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 0);
        QVERIFY2(braxa->session()->run(QStringLiteral(
            "local sent = dr.workflow.send('Jang', 'handoff start', {ttl_ms = 5000})\n"
            "assert(sent.reason == 'sent')\n"
            "assert(sent.target_owner.script_name:find('afk', 1, true))"),
            &error), qPrintable(error));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 1);
    }

    void oneCoordinatorReceivesThreeExactSenderRequestsInOrder() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* jang = add(
            coordinator, QStringLiteral("Jang"));
        GrayEngine::CharacterRuntime* luxur = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* tirax = add(
            coordinator, QStringLiteral("Tirax"));
        GrayEngine::CharacterRuntime* braxa = add(
            coordinator, QStringLiteral("Braxa"));
        QSignalSpy jangFinished(jang->session(),
                                &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy jangOutput(jang->session(),
                              &GrayEngine::EngineSession::scriptOutput);
        QString error;

        QVERIFY2(jang->session()->run(QStringLiteral(
            "local one=dr.workflow.receive({timeout_ms=1000}); "
            "local two=dr.workflow.receive({timeout_ms=1000}); "
            "local three=dr.workflow.receive({timeout_ms=1000}); "
            "assert(one.reason=='message' and one.source_owner.character_id=='Luxur'); "
            "assert(two.reason=='message' and two.source_owner.character_id=='Tirax'); "
            "assert(three.reason=='message' and three.source_owner.character_id=='Braxa'); "
            "assert(one.text=='handoff start' and two.text=='handoff ready' "
            "  and three.text=='handoff start'); "
            "dr.log('authority-order', one.source_owner.character_id, "
            "  two.source_owner.character_id, three.source_owner.character_id)"),
            &error), qPrintable(error));

        auto sendToJang = [&error](GrayEngine::CharacterRuntime* sender,
                                   const QString& text) {
            return sender->session()->run(QStringLiteral(
                "local sent=dr.workflow.send('Jang', '%1', {ttl_ms=5000}); "
                "assert(sent.reason=='sent' and sent.sent); "
                "assert(sent.target_owner.character_id=='Jang')").arg(text),
                &error);
        };
        QVERIFY2(sendToJang(luxur, QStringLiteral("handoff start")),
                 qPrintable(error));
        QVERIFY2(sendToJang(tirax, QStringLiteral("handoff ready")),
                 qPrintable(error));
        QVERIFY2(sendToJang(braxa, QStringLiteral("handoff start")),
                 qPrintable(error));

        QCOMPARE(jangFinished.count(), 1);
        QVERIFY(jangFinished.first().first().toBool());
        QCOMPARE(jangOutput.count(), 1);
        QCOMPARE(jangOutput.first().first().toString(),
                 QStringLiteral("authority-order\tLuxur\tTirax\tBraxa"));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 0);
    }

    void sixtyFourCharactersKeepDistinctIdentityAndOrderedCoordinatorMessages() {
        constexpr int senderCount = 63;
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* authority = add(
            coordinator, QStringLiteral("ScaleAuthority"));
        QSignalSpy authorityFinished(
            authority->session(), &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy authorityOutput(
            authority->session(), &GrayEngine::EngineSession::scriptOutput);
        QSet<qint64> generations;
        generations.insert(authority->workflowSessionIdentity().generation);
        QString error;

        QVERIFY2(authority->session()->run(QStringLiteral(
            "dr.wait_prompt(); local notices=dr.workflow.drain(); "
            "assert(#notices==63); "
            "for i, notice in ipairs(notices) do "
            "  assert(notice.reason=='message'); "
            "  assert(notice.text=='sequence:'..tostring(i)); "
            "end; dr.log('scale-drained', #notices)"),
            &error), qPrintable(error));
        QVERIFY(authority->session()->scriptRunning());

        for (int index = 1; index <= senderCount; ++index) {
            const QString character = QStringLiteral("Scale%1").arg(
                index, 2, 10, QLatin1Char('0'));
            GrayEngine::CharacterRuntime* sender = add(coordinator, character);
            const auto identity = sender->workflowSessionIdentity();
            QVERIFY(identity.isValid());
            QCOMPARE(identity.characterId, character);
            QVERIFY(!generations.contains(identity.generation));
            generations.insert(identity.generation);

            const QString script = QStringLiteral(
                "local sent=dr.workflow.send('ScaleAuthority', "
                "  'sequence:%1', {ttl_ms=5000}); "
                "assert(sent.reason=='sent' and sent.sent); "
                "assert(sent.target_owner.character_id=='ScaleAuthority')")
                .arg(index);
            QVERIFY2(sender->session()->run(script, &error), qPrintable(error));
        }

        QCOMPARE(generations.size(), senderCount + 1);
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), senderCount);
        authority->session()->notifyPrompt();

        QCOMPARE(authorityFinished.count(), 1);
        QVERIFY(authorityFinished.first().first().toBool());
        QCOMPARE(authorityOutput.count(), 1);
        QCOMPARE(authorityOutput.first().first().toString(),
                 QStringLiteral("scale-drained\t63"));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 0);
    }

    void sixtyFourCharactersRunIndependentActiveScriptWorkloads() {
        constexpr int characterCount = 64;
        GrayEngine::RuntimeCoordinator coordinator;
        QVector<GrayEngine::CharacterRuntime*> runtimes;
        QHash<QString, QString> expectedOutput;
        QHash<QString, QStringList> actualOutput;
        QHash<QString, bool> successfulFinish;
        QString error;

        for (int index = 1; index <= characterCount; ++index) {
            const QString character = QStringLiteral("Independent%1").arg(
                index, 2, 10, QLatin1Char('0'));
            GrayEngine::CharacterRuntime* runtime = add(coordinator, character);
            runtimes.append(runtime);
            QObject::connect(
                runtime->session(), &GrayEngine::EngineSession::scriptOutput,
                &coordinator, [&actualOutput, character](const QString& output) {
                    actualOutput[character].append(output);
                });
            QObject::connect(
                runtime->session(), &GrayEngine::EngineSession::scriptFinished,
                &coordinator,
                [&successfulFinish, character](bool success, const QString&) {
                    successfulFinish.insert(character, success);
                });

            QString script;
            const int role = (index - 1) % 4;
            if (role == 0) {
                const int total = index * (index + 1) / 2;
                script = QStringLiteral(
                    "local total=0; for n=1,%1 do total=total+n end; "
                    "dr.wait_prompt(); dr.log('math', '%2', total)")
                    .arg(index).arg(character);
                expectedOutput.insert(character, QStringLiteral("math\t%1\t%2")
                    .arg(character).arg(total));
            } else if (role == 1) {
                const int count = index + 3;
                const int total = index * (count + 1);
                script = QStringLiteral(
                    "local values={}; for n=1,%1 do values[n]=n*%2 end; "
                    "dr.wait_prompt(); dr.log('table', '%3', "
                    "values[1]+values[#values])")
                    .arg(count).arg(index).arg(character);
                expectedOutput.insert(character, QStringLiteral("table\t%1\t%2")
                    .arg(character).arg(total));
            } else if (role == 2) {
                const int length = index + 5;
                script = QStringLiteral(
                    "local text=string.rep('x', %1); "
                    "dr.wait_prompt(); dr.log('string', '%2', #text)")
                    .arg(length).arg(character);
                expectedOutput.insert(character, QStringLiteral("string\t%1\t%2")
                    .arg(character).arg(length));
            } else {
                const int evens = index / 2;
                script = QStringLiteral(
                    "local evens=0; for n=1,%1 do "
                    "if math.fmod(n,2)==0 then evens=evens+1 end end; "
                    "dr.wait_prompt(); dr.log('branch', '%2', evens)")
                    .arg(index).arg(character);
                expectedOutput.insert(character, QStringLiteral("branch\t%1\t%2")
                    .arg(character).arg(evens));
            }

            QVERIFY2(runtime->session()->run(script, &error), qPrintable(error));
            QVERIFY(runtime->session()->scriptRunning());
        }

        QCOMPARE(runtimes.size(), characterCount);
        QCOMPARE(actualOutput.size(), 0);
        for (int index = runtimes.size() - 1; index >= 0; --index) {
            runtimes.at(index)->session()->notifyPrompt();
        }

        for (int index = 1; index <= characterCount; ++index) {
            const QString character = QStringLiteral("Independent%1").arg(
                index, 2, 10, QLatin1Char('0'));
            QCOMPARE(actualOutput.value(character).size(), 1);
            QCOMPARE(actualOutput.value(character).first(),
                     expectedOutput.value(character));
            QVERIFY(successfulFinish.value(character, false));
            QVERIFY(!runtimes.at(index - 1)->session()->scriptRunning());
        }
    }

    void coordinatorCanDrainNoticesAfterSendersHaveExited() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* jang = add(
            coordinator, QStringLiteral("Jang"));
        GrayEngine::CharacterRuntime* luxur = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* tirax = add(
            coordinator, QStringLiteral("Tirax"));
        QSignalSpy jangFinished(jang->session(),
                                &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(jang->session()->run(QStringLiteral(
            "dr.wait_prompt(); local notices=dr.workflow.drain(); "
            "assert(#notices==2); "
            "assert(notices[1].source_owner.character_id=='Luxur'); "
            "assert(notices[2].source_owner.character_id=='Tirax')"),
            &error), qPrintable(error));
        QVERIFY2(luxur->session()->run(QStringLiteral(
            "assert(dr.workflow.send('Jang', 'one').reason=='sent')"),
            &error), qPrintable(error));
        QVERIFY2(tirax->session()->run(QStringLiteral(
            "assert(dr.workflow.send('Jang', 'two').reason=='sent')"),
            &error), qPrintable(error));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 2);

        jang->session()->notifyPrompt();

        QCOMPARE(jangFinished.count(), 1);
        QVERIFY(jangFinished.first().first().toBool());
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 0);
    }

    void coordinatorReceiveHasOneExplicitBoundedTimeout() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* jang = add(
            coordinator, QStringLiteral("Jang"));
        QSignalSpy finished(jang->session(),
                            &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(jang->session()->run(QStringLiteral(
            "local notice=dr.workflow.receive({timeout_ms=50}); "
            "assert(notice.reason=='timeout')"), &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY(finished.first().first().toBool());
    }

    void stoppingLuaCompletesItsPendingLeaseWaitAsOwnerEnded() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = add(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = add(
            coordinator, QStringLiteral("croflux"));
        QString error;
        QVERIFY2(source->session()->run(QStringLiteral(
            "dr.workflow.acquire('master-train:healing', {ttl_ms=5000}); "
            "dr.wait_prompt()"), &error), qPrintable(error));
        QVERIFY2(target->session()->run(QStringLiteral(
            "dr.workflow.wait('master-train:healing', "
            "  {lease_ttl_ms=5000, timeout_ms=5000})"), &error), qPrintable(error));
        QCOMPARE(coordinator.workflowLeases()->pendingWaitCount(), 1);
        QSignalSpy completed(coordinator.workflowLeases(),
                             &GrayEngine::WorkflowLeaseRegistry::waitCompleted);

        coordinator.stopScript(QStringLiteral("croflux"));

        QCOMPARE(completed.count(), 1);
        const qint64 waitId = completed.first().first().toLongLong();
        GrayEngine::WorkflowLeaseWaitResult result;
        QVERIFY(coordinator.workflowLeases()->takeWaitResult(waitId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowLeaseWaitReason::OwnerEnded);
        coordinator.stopScript(QStringLiteral("Luxur"));
    }
};

QTEST_GUILESS_MAIN(EngineWorkflowLuaTest)

#include "tst_engine_workflow_lua.moc"
