#include <QtTest>

#include <QJsonArray>
#include <QJsonObject>

#include "../engine/cooperativetasks.h"
#include "../engine/enginesession.h"

using namespace GrayEngine;

class EngineTaskLuaTest : public QObject {
    Q_OBJECT

private slots:
    void luaPausesHandlesAndResumesATask();
    void restartAndAdvanceRemainExplicitCallerOutcomes();
    void scriptLifecycleCancelsAbandonedTasks();
    void supervisionProjectsTheActiveTask();
};

void EngineTaskLuaTest::luaPausesHandlesAndResumesATask() {
    EngineSession session;
    QString error;
    QVERIFY2(session.run(QStringLiteral(
        "local t=dr.task.begin('magic-training',{after_interrupt='resume'}); "
        "assert(t.task_id==1 and t.owner=='script:1' and t.state=='running'); "
        "local requested=dr.task.request_interrupt(t.task_id,'handoff:Luxur'); "
        "assert(requested.state=='interrupt_requested'); "
        "local c=dr.task.checkpoint(t.task_id,'after-cast-cleanup'); "
        "assert(c.accepted and c.reason=='interrupted' and c.state=='paused'); "
        "assert(c.after_interrupt=='resume' and c.interrupt_reason=='handoff:Luxur'); "
        "assert(dr.task.current().state=='paused'); "
        "local resumed=dr.task.resume(t.task_id); assert(resumed.state=='running'); "
        "local next=dr.task.checkpoint(t.task_id,'next-action'); "
        "assert(next.reason=='continue'); "
        "local done=dr.task.finish(t.task_id); assert(done.state=='finished'); "
        "assert(dr.task.current()==nil)"), &error), qPrintable(error));

    QCOMPARE(session.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Finished);
    QCOMPARE(session.cooperativeTasks()->record(1).lastCheckpoint,
             QStringLiteral("next-action"));
}

void EngineTaskLuaTest::restartAndAdvanceRemainExplicitCallerOutcomes() {
    EngineSession restart;
    QString error;
    QVERIFY2(restart.run(QStringLiteral(
        "local t=dr.task.begin('hunting',{after_interrupt='restart'}); "
        "dr.task.request_interrupt(t.task_id,'handoff'); "
        "local c=dr.task.checkpoint(t.task_id,'after-combat-cleanup'); "
        "assert(c.reason=='interrupted' and c.after_interrupt=='restart'); "
        "assert(c.state=='interrupted' and dr.task.current()==nil)"), &error),
        qPrintable(error));
    QCOMPARE(restart.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Interrupted);

    EngineSession advance;
    QVERIFY2(advance.run(QStringLiteral(
        "local t=dr.task.begin('crystal-arcana',{after_interrupt='advance'}); "
        "dr.task.request_interrupt(t.task_id,'handoff'); "
        "local c=dr.task.checkpoint(t.task_id,'after-current-crystal'); "
        "assert(c.reason=='interrupted' and c.after_interrupt=='advance'); "
        "assert(c.state=='interrupted')"), &error), qPrintable(error));
    QCOMPARE(advance.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Interrupted);
}

void EngineTaskLuaTest::scriptLifecycleCancelsAbandonedTasks() {
    EngineSession stopped;
    QString error;
    QVERIFY2(stopped.run(QStringLiteral(
        "dr.task.begin('training',{after_interrupt='resume'}); dr.wait_prompt()"),
        &error), qPrintable(error));
    QCOMPARE(stopped.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Running);
    stopped.stopScript();
    QCOMPARE(stopped.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Cancelled);

    EngineSession failed;
    QVERIFY(!failed.run(QStringLiteral(
        "dr.task.begin('training',{after_interrupt='resume'}); error('fixture')"),
        &error));
    QVERIFY(error.contains(QStringLiteral("fixture")));
    QCOMPARE(failed.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Cancelled);
}

void EngineTaskLuaTest::supervisionProjectsTheActiveTask() {
    EngineSession session;
    QString error;
    QVERIFY2(session.run(QStringLiteral(
        "local t=dr.task.begin('workorders',{after_interrupt='finish_current'}); "
        "dr.task.request_interrupt(t.task_id,'handoff:Tirax'); dr.wait_prompt(); "
        "local c=dr.task.checkpoint(t.task_id,'between-items'); "
        "assert(c.reason=='finish_current'); dr.task.finish(t.task_id)"), &error),
        qPrintable(error));

    const QJsonObject supervision = session.supervisionState();
    QCOMPARE(supervision.value(QStringLiteral("schema_version")).toInt(), 1);
    const QJsonArray tasks = supervision.value(QStringLiteral("tasks")).toArray();
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().toObject().value(QStringLiteral("state")).toString(),
             QStringLiteral("interrupt_requested"));
    QCOMPARE(tasks.first().toObject()
                 .value(QStringLiteral("after_interrupt")).toString(),
             QStringLiteral("finish_current"));
    QCOMPARE(tasks.first().toObject()
                 .value(QStringLiteral("interrupt_reason")).toString(),
             QStringLiteral("handoff:Tirax"));

    const QJsonArray scripts = supervision.value(QStringLiteral("scripts")).toArray();
    QCOMPARE(scripts.size(), 1);
    QCOMPARE(scripts.first().toObject()
                 .value(QStringLiteral("active_task_id")).toInt(), 1);

    session.notifyPrompt();
    QCOMPARE(session.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Finished);
}

QTEST_MAIN(EngineTaskLuaTest)
#include "tst_engine_task_lua.moc"
