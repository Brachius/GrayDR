#include <QtTest>

#include <QDir>

#include "../engine/enginesession.h"

using namespace GrayEngine;

namespace {

QString luaPath(const QString& path) {
    return QStringLiteral("[=[%1]=]").arg(QDir::fromNativeSeparators(path));
}

QString examplePath(const char* relativePath) {
    const QString path = QFINDTESTDATA(relativePath);
    Q_ASSERT(!path.isEmpty());
    return luaPath(path);
}

void runExample(const QString& script) {
    EngineSession session;
    QString error;
    QVERIFY2(session.run(script, &error), qPrintable(error));
}

} // namespace

class EngineTaskExamplesTest : public QObject {
    Q_OBJECT

private slots:
    void directCoordinatorOwnsOrderingAndFlags();
    void directFailureIsAttemptedOnceThenCleared();
    void directParticipantSendsFactsOnceAndDoesNotRetry();
    void nativeResumeServicesAtCheckpointThenResumes();
    void nativeRestartAndAdvanceRemainCallerDecisions();
    void nativeFinishCurrentDefersHandoffUntilNaturalCompletion();
};

void EngineTaskExamplesTest::directCoordinatorOwnsOrderingAndFlags() {
    const QString module = examplePath(
        "../examples/master-train/direct_port.lua");
    runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local queue={
  {reason='message',source_owner={character_id='Tirax'},text='handoff start'},
  {reason='message',source_owner={character_id='Tirax'},text='handoff ready'},
  {reason='message',source_owner={character_id='Braxa'},text='handoff start'},
  {reason='message',source_owner={character_id='Braxa'},text='handoff ready'}
}
local calls={safe=0,travel=0,service=0,cleanup=0,returning=0}
local api={workflow={drain=function() local q=queue; queue={}; return q end},
  log=function() end}
api.workflow.acquire_lease=function() error('leases are not part of this path') end
local ops={
  safe_stop_current=function() calls.safe=calls.safe+1 end,
  travel=function(room) assert(room==999); calls.travel=calls.travel+1 end,
  service_handoff=function(giver,timeout)
    assert(giver=='Braxa' and timeout==1200); calls.service=calls.service+1
  end,
  cleanup=function() calls.cleanup=calls.cleanup+1 end,
  return_to_origin=function() calls.returning=calls.returning+1 end
}
local coordinator=example.new_coordinator(
  {participants={'Braxa','Tirax','Luxur'},room_id=999,phase_timeout_ms=1200},ops,api)
local result=coordinator:service_one()
assert(result.reason=='complete' and result.giver=='Braxa')
assert(calls.safe==1 and calls.travel==1 and calls.service==1)
assert(calls.cleanup==1 and calls.returning==1)
local braxa=coordinator:flags_for('Braxa')
local tirax=coordinator:flags_for('Tirax')
assert(not braxa.start and not braxa.ready)
assert(tirax.start and tirax.ready)
)LUA").arg(module));
}

void EngineTaskExamplesTest::directFailureIsAttemptedOnceThenCleared() {
    const QString module = examplePath(
        "../examples/master-train/direct_port.lua");
    runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local queue={
  {reason='message',source_owner={character_id='Luxur'},text='handoff start'},
  {reason='message',source_owner={character_id='Luxur'},text='handoff ready'}
}
local calls={service=0,cleanup=0,returning=0,logs=0}
local api={workflow={drain=function() local q=queue; queue={}; return q end},
  log=function(text) assert(text:find('fixture failure')); calls.logs=calls.logs+1 end}
local ops={
  safe_stop_current=function() end,
  travel=function() end,
  service_handoff=function() calls.service=calls.service+1; error('fixture failure') end,
  cleanup=function() calls.cleanup=calls.cleanup+1 end,
  return_to_origin=function() calls.returning=calls.returning+1 end
}
local coordinator=example.new_coordinator(
  {participants={'Luxur'},room_id=1},ops,api)
local failed=coordinator:service_one()
assert(failed.reason=='failed' and failed.giver=='Luxur')
assert(calls.service==1 and calls.cleanup==1 and calls.returning==1 and calls.logs==1)
local second=coordinator:service_one()
assert(second.reason=='idle' and calls.service==1)
local state=coordinator:flags_for('Luxur')
assert(not state.start and not state.ready)
)LUA").arg(module));
}

void EngineTaskExamplesTest::directParticipantSendsFactsOnceAndDoesNotRetry() {
    const QString module = examplePath(
        "../examples/master-train/direct_port.lua");
    runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local calls={send=0,transfer=0,cleanup=0,returning=0}
local api={workflow={send=function(target,text,options)
  assert(target=='Jang' and options.ttl_ms==5000)
  calls.send=calls.send+1
  if text=='handoff start' then return {reason='sent'} end
  assert(text=='handoff ready')
  return {reason='rejected'}
end},log=function() end}
local ops={
  safe_stop_current=function() end,
  travel=function(room) assert(room==77) end,
  wait_for_start=function() error('must not run after rejected ready notice') end,
  transfer_payload=function() calls.transfer=calls.transfer+1 end,
  cleanup=function() calls.cleanup=calls.cleanup+1 end,
  return_to_origin=function() calls.returning=calls.returning+1 end
}
local result=example.notify_and_transfer(
  {coordinator='Jang',room_id=77,notice_ttl_ms=5000},ops,api)
assert(result.reason=='failed')
assert(calls.send==2 and calls.transfer==0)
assert(calls.cleanup==1 and calls.returning==1)
)LUA").arg(module));
}

void EngineTaskExamplesTest::nativeResumeServicesAtCheckpointThenResumes() {
    const QString module = examplePath(
        "../examples/master-train/coordinator_authority.lua");
    runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local queue={
  {reason='message',source_owner={character_id='Tirax'},text='handoff start'},
  {reason='message',source_owner={character_id='Tirax'},text='handoff ready'}
}
local calls={step=0,service=0,cleanup=0,returning=0}
local api={task=dr.task,workflow={drain=function() local q=queue; queue={}; return q end},
  log=function() end}
api.workflow.acquire_lease=function() error('leases are not part of this path') end
local ops={
  run_safe_step=function(name) assert(name=='magic training'); calls.step=calls.step+1 end,
  travel=function(room) assert(room==42) end,
  service_handoff=function(giver) assert(giver=='Tirax'); calls.service=calls.service+1 end,
  cleanup=function() calls.cleanup=calls.cleanup+1 end,
  return_to_origin=function() calls.returning=calls.returning+1 end
}
local coordinator=example.new(
  {participants={'Tirax','Braxa'},room_id=42},ops,api)
local task=coordinator:begin_task('magic training','resume')
local result=coordinator:safe_step(task,'after-prep')
assert(result.reason=='handoff' and result.after_interrupt=='resume')
assert(result.giver=='Tirax' and result.handoff.reason=='complete')
assert(calls.step==1 and calls.service==1 and calls.cleanup==1 and calls.returning==1)
assert(dr.task.current().state=='running')
coordinator:finish_task(task,true)
assert(dr.task.current()==nil)
)LUA").arg(module));
}

void EngineTaskExamplesTest::nativeRestartAndAdvanceRemainCallerDecisions() {
    const QString module = examplePath(
        "../examples/master-train/coordinator_authority.lua");
    for (const QString& policy : {QStringLiteral("restart"),
                                  QStringLiteral("advance")}) {
        runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local queue={
  {reason='message',source_owner={character_id='Braxa'},text='handoff start'},
  {reason='message',source_owner={character_id='Braxa'},text='handoff ready'}
}
local calls={service=0}
local api={task=dr.task,workflow={drain=function() local q=queue; queue={}; return q end},
  log=function() end}
local ops={run_safe_step=function() end,travel=function() end,
  service_handoff=function() calls.service=calls.service+1 end,
  cleanup=function() end,return_to_origin=function() end}
local coordinator=example.new({participants={'Braxa'},room_id=1},ops,api)
local task=coordinator:begin_task('workorders','%2')
local result=coordinator:safe_step(task,'between-items')
assert(result.reason=='handoff' and result.after_interrupt=='%2')
assert(calls.service==1 and dr.task.current()==nil)
-- The module reports the policy. It does not silently restart or advance.
)LUA").arg(module, policy));
    }
}

void EngineTaskExamplesTest::nativeFinishCurrentDefersHandoffUntilNaturalCompletion() {
    const QString module = examplePath(
        "../examples/master-train/coordinator_authority.lua");
    runExample(QStringLiteral(R"LUA(
local example=dofile(%1)
local queue={
  {reason='message',source_owner={character_id='Luxur'},text='handoff start'},
  {reason='message',source_owner={character_id='Luxur'},text='handoff ready'}
}
local calls={service=0}
local api={task=dr.task,workflow={drain=function() local q=queue; queue={}; return q end},
  log=function() end}
local ops={run_safe_step=function() end,travel=function() end,
  service_handoff=function() calls.service=calls.service+1 end,
  cleanup=function() end,return_to_origin=function() end}
local coordinator=example.new({participants={'Luxur'},room_id=1},ops,api)
local task=coordinator:begin_task('combat cycle','finish_current')
local result=coordinator:safe_step(task,'after-volley')
assert(result.reason=='finish_current' and calls.service==0)
assert(dr.task.current().state=='interrupt_requested')
local finished=coordinator:finish_task(task,true)
assert(finished.handoff.reason=='complete' and calls.service==1)
assert(dr.task.current()==nil)
)LUA").arg(module));
}

QTEST_MAIN(EngineTaskExamplesTest)
#include "tst_engine_task_examples.moc"
