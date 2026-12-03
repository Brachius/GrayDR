#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QTextStream>

#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "luaengine.h"
#include "sessionstate.h"

namespace {

constexpr int SkillsPerCharacter = 100;
constexpr int ChurnCycles = 200;
constexpr int ExactReads = 100000;
constexpr int LuaReadBatches = 10;
constexpr int ChildTimeoutMs = 60000;

quint64 privateBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters;
    ZeroMemory(&counters, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
            sizeof(counters))) {
        return static_cast<quint64>(counters.PrivateUsage);
    }
#endif
    return 0;
}

quint64 nonNegativeDelta(quint64 after, quint64 before) {
    return after >= before ? after - before : 0;
}

bool populateSkills(GrayEngine::SessionState* state, int generation) {
    state->beginSkillRefresh(generation, QStringLiteral("scale-probe"));
    for (int index = 0; index < SkillsPerCharacter; ++index) {
        GrayEngine::SkillRecord record;
        record.name = QStringLiteral("Skill %1")
                          .arg(index, 3, 10, QLatin1Char('0'));
        record.rank = (generation + index) % 10000;
        record.percent = (generation + index) % 101;
        record.mindstate = (generation + index) % 35;
        if (!state->upsertSkill(record, generation,
                                QStringLiteral("scale-probe"))) {
            return false;
        }
    }
    state->completeSkillRefresh(generation, QStringLiteral("scale-probe"));
    return state->skillCount() == SkillsPerCharacter;
}

int runStateProbe(int characters) {
    const quint64 before = privateBytes();
    std::vector<std::unique_ptr<GrayEngine::SessionState>> states;
    states.reserve(static_cast<size_t>(characters));
    for (int index = 0; index < characters; ++index) {
        states.emplace_back(new GrayEngine::SessionState);
        if (!populateSkills(states.back().get(), 1)) return 10;
    }
    const quint64 afterInitial = privateBytes();

    QElapsedTimer churnTimer;
    churnTimer.start();
    for (int cycle = 0; cycle < ChurnCycles; ++cycle) {
        for (const auto& state : states) {
            if (!populateSkills(state.get(), cycle + 2)) return 11;
        }
    }
    const qint64 churnMs = churnTimer.elapsed();
    const quint64 afterChurn = privateBytes();

    QElapsedTimer readTimer;
    readTimer.start();
    bool found = false;
    qint64 rankTotal = 0;
    for (int index = 0; index < ExactReads; ++index) {
        const auto& state = states.at(static_cast<size_t>(index % characters));
        const GrayEngine::SkillRecord record = state->skillRecord(
            QStringLiteral("skill %1")
                .arg(index % SkillsPerCharacter, 3, 10, QLatin1Char('0')),
            &found);
        if (!found) return 12;
        rankTotal += record.rank;
    }
    const qint64 readMs = readTimer.elapsed();

    for (const auto& state : states)
        state->beginSkillRefresh(9999, QStringLiteral("scale-probe-cleanup"));
    const quint64 afterClear = privateBytes();
    states.clear();
    const quint64 afterDestroy = privateBytes();

    const quint64 retainedDelta = nonNegativeDelta(afterInitial, before);
    const quint64 churnGrowth = nonNegativeDelta(afterChurn, afterInitial);
    const quint64 retainedPerCharacter = characters > 0
        ? retainedDelta / static_cast<quint64>(characters) : 0;
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "skills-scale|case=state-" << characters
           << "|characters=" << characters
           << "|skills_per_character=" << SkillsPerCharacter
           << "|cycles=" << ChurnCycles
           << "|exact_reads=" << ExactReads
           << "|retained_delta_bytes=" << retainedDelta
           << "|retained_per_character_bytes=" << retainedPerCharacter
           << "|churn_growth_bytes=" << churnGrowth
           << "|after_clear_delta_bytes=" << nonNegativeDelta(afterClear, before)
           << "|after_destroy_delta_bytes=" << nonNegativeDelta(afterDestroy, before)
           << "|churn_ms=" << churnMs
           << "|read_ms=" << readMs
           << "|rank_total=" << rankTotal << '\n';
    report.flush();

    const quint64 retainedBudget = qMax<quint64>(2 * 1024 * 1024,
        static_cast<quint64>(characters) * 64 * 1024);
    const quint64 churnBudget = qMax<quint64>(2 * 1024 * 1024,
        static_cast<quint64>(characters) * 16 * 1024);
    if (retainedDelta > retainedBudget) return 13;
    if (churnGrowth > churnBudget) return 14;
    if (afterDestroy > afterChurn + 1024 * 1024) return 15;
    return 0;
}

int runLuaProbe(int characters) {
    std::vector<std::unique_ptr<GrayEngine::SessionState>> states;
    std::vector<std::unique_ptr<GrayEngine::LuaEngine>> engines;
    states.reserve(static_cast<size_t>(characters));
    engines.reserve(static_cast<size_t>(characters));
    const quint64 privateBefore = privateBytes();
    quint64 baselineLuaBytes = 0;
    for (int index = 0; index < characters; ++index) {
        states.emplace_back(new GrayEngine::SessionState);
        if (!populateSkills(states.back().get(), 1)) return 20;
        engines.emplace_back(new GrayEngine::LuaEngine(nullptr,
                                                        states.back().get()));
        QString error;
        if (!engines.back()->run("collectgarbage('collect')", &error)) return 21;
        baselineLuaBytes += engines.back()->luaMemoryBytes();
    }
    const quint64 privateAfterCreate = privateBytes();

    const int readsPerCharacter =
        (ExactReads + characters - 1) / characters;
    QElapsedTimer timer;
    timer.start();
    for (const auto& engine : engines) {
        const int readsPerBatch =
            (readsPerCharacter + LuaReadBatches - 1) / LuaReadBatches;
        int completedReads = 0;
        while (completedReads < readsPerCharacter) {
            const int batchReads = qMin(readsPerBatch,
                                        readsPerCharacter - completedReads);
            const QString source = QStringLiteral(R"lua(
for index=1,%1 do
  local skill,reason=dr.skills.get('Skill 050')
  assert(skill and not reason and skill.name=='Skill 050')
end
)lua").arg(batchReads);
            QString error;
            if (!engine->run(source, &error)) {
                QTextStream(stderr) << error << '\n';
                return 22;
            }
            completedReads += batchReads;
        }
        const QString snapshotSource = QStringLiteral(R"lua(
for index=1,20 do
  local snapshot=dr.skills.snapshot()
  assert(snapshot.complete and #snapshot.skills==100)
end
collectgarbage('collect')
)lua");
        QString error;
        if (!engine->run(snapshotSource, &error)) {
            QTextStream(stderr) << error << '\n';
            return 22;
        }
    }
    const qint64 elapsedMs = timer.elapsed();
    const quint64 privateAfterWork = privateBytes();

    quint64 afterLuaBytes = 0;
    quint64 maximumPeakDelta = 0;
    for (const auto& engine : engines) {
        afterLuaBytes += engine->luaMemoryBytes();
        const quint64 current = engine->luaMemoryBytes();
        const quint64 peak = engine->peakLuaMemoryBytes();
        maximumPeakDelta = qMax(maximumPeakDelta,
                                nonNegativeDelta(peak, current));
    }
    const quint64 luaGrowth = nonNegativeDelta(afterLuaBytes, baselineLuaBytes);
    const quint64 privateGrowth = nonNegativeDelta(privateAfterWork,
                                                    privateAfterCreate);
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "skills-scale|case=lua-" << characters
           << "|characters=" << characters
           << "|skills_per_character=" << SkillsPerCharacter
           << "|exact_reads=" << readsPerCharacter * characters
           << "|snapshots=" << 20 * characters
           << "|baseline_lua_bytes=" << baselineLuaBytes
           << "|after_lua_bytes=" << afterLuaBytes
           << "|lua_growth_bytes=" << luaGrowth
           << "|maximum_peak_delta_bytes=" << maximumPeakDelta
           << "|private_retained_bytes="
           << nonNegativeDelta(privateAfterCreate, privateBefore)
           << "|private_work_growth_bytes=" << privateGrowth
           << "|elapsed_ms=" << elapsedMs << '\n';
    report.flush();

    if (luaGrowth > static_cast<quint64>(characters) * 4096) return 23;
    // `modified_rank` adds one required scalar to each projected skill. The
    // measured 100-record snapshot now peaks at 131,127 bytes on MinGW, just
    // over the former 128 KiB bound. Keep a small, explicit 160 KiB ceiling
    // rather than allowing an unbounded regression.
    if (maximumPeakDelta > 160 * 1024) return 24;
    if (privateGrowth > qMax<quint64>(2 * 1024 * 1024,
            static_cast<quint64>(characters) * 32 * 1024)) return 25;
    return 0;
}

int runProbe(const QString& name) {
    const QStringList parts = name.split(QLatin1Char('-'));
    if (parts.size() != 2) return 2;
    bool ok = false;
    const int characters = parts.at(1).toInt(&ok);
    if (!ok || !QList<int>{1, 6, 64}.contains(characters)) return 3;
    if (parts.at(0) == QStringLiteral("state"))
        return runStateProbe(characters);
    if (parts.at(0) == QStringLiteral("lua"))
        return runLuaProbe(characters);
    return 4;
}

} // namespace

class EngineSkillsScaleTest : public QObject {
    Q_OBJECT

private slots:
    void measuresStateAndLuaAtOneSixAndSixtyFourCharacters() {
        const QStringList cases = {
            QStringLiteral("state-1"), QStringLiteral("state-6"),
            QStringLiteral("state-64"), QStringLiteral("lua-1"),
            QStringLiteral("lua-6"), QStringLiteral("lua-64")
        };
        for (const QString& name : cases) {
            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(),
                          {QStringLiteral("--skills-scale-probe"), name});
            QVERIFY2(process.waitForStarted(1000),
                     qPrintable(process.errorString()));
            const bool finished = process.waitForFinished(ChildTimeoutMs);
            if (!finished) {
                process.kill();
                QVERIFY(process.waitForFinished(1000));
            }
            const QString output = QString::fromUtf8(process.readAll()).trimmed();
            qInfo().noquote() << output;
            QVERIFY2(finished,
                qPrintable(QStringLiteral("skills scale probe %1 exceeded %2 ms")
                               .arg(name).arg(ChildTimeoutMs)));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            QVERIFY2(output.startsWith(
                         QStringLiteral("skills-scale|case=%1|").arg(name)),
                     qPrintable(output));
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probe = arguments.indexOf(QStringLiteral("--skills-scale-probe"));
    if (probe >= 0) {
        if (probe + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probe + 1));
    }
    EngineSkillsScaleTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_skills_scale.moc"
