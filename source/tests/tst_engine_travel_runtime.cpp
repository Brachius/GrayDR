#include <QtTest>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <memory>
#include <set>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "travelpackbuilder.h"
#include "travelpackruntime.h"

using namespace GrayEngine;

namespace {

constexpr int RoutesPerProbe = 96;
constexpr int ComparePairs = 40;
constexpr int ChildTimeoutMs = 120000;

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
    return after > before ? after - before : 0;
}

// Deterministic pair sampling; no wall-clock or global randomness so every
// run of a probe against the same pack measures the same routes.
struct DeterministicSequence {
    quint64 state = 88172645463325252ULL;
    quint64 next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
};

QJsonObject gridRoom(int index, int width, int height) {
    const int row = index / width;
    const int column = index % width;
    QJsonObject wayto;
    QJsonObject timeto;
    const auto link = [&](int neighbor, const char* direction) {
        wayto.insert(QString::number(neighbor), QString::fromLatin1(direction));
        timeto.insert(QString::number(neighbor), 0.2);
    };
    if (column + 1 < width) link(index + 1, "east");
    if (column > 0) link(index - 1, "west");
    if (row + 1 < height) link(index + width, "south");
    if (row > 0) link(index - width, "north");

    QJsonObject room;
    room.insert(QStringLiteral("id"), index);
    room.insert(QStringLiteral("uid"), QJsonArray{1000 + index});
    room.insert(QStringLiteral("title"),
                QJsonArray{QStringLiteral("Grid %1").arg(index)});
    room.insert(QStringLiteral("wayto"), wayto);
    room.insert(QStringLiteral("timeto"), timeto);
    return room;
}

QByteArray gridSource(int width, int height) {
    QJsonArray rooms;
    for (int index = 0; index < width * height; ++index)
        rooms.append(gridRoom(index, width, height));
    return QJsonDocument(rooms).toJson(QJsonDocument::Compact);
}

// Small fixture reaching every action kind and provenance, mirroring the
// pack-builder harness fixture.
// Rooms carrying a community map picture and a pixel box (pack schema v4),
// plus the two cases that must NOT produce a position: a room on no
// picture at all, and a room whose box is malformed.
QByteArray mapPositionSource() {
    QJsonArray rooms;

    QJsonObject first;
    first.insert(QStringLiteral("id"), 1);
    first.insert(QStringLiteral("uid"), QJsonArray{601});
    first.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Market")});
    first.insert(QStringLiteral("wayto"), QJsonObject{});
    first.insert(QStringLiteral("timeto"), QJsonObject{});
    first.insert(QStringLiteral("image"), QStringLiteral("town.png"));
    first.insert(QStringLiteral("image_coords"), QJsonArray{10, 20, 26, 36});
    rooms.append(first);

    QJsonObject second;
    second.insert(QStringLiteral("id"), 2);
    second.insert(QStringLiteral("uid"), QJsonArray{602});
    second.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Bridge")});
    second.insert(QStringLiteral("wayto"), QJsonObject{});
    second.insert(QStringLiteral("timeto"), QJsonObject{});
    second.insert(QStringLiteral("image"), QStringLiteral("town.png"));
    second.insert(QStringLiteral("image_coords"), QJsonArray{40, 20, 56, 36});
    rooms.append(second);

    // On a different picture entirely.
    QJsonObject third;
    third.insert(QStringLiteral("id"), 3);
    third.insert(QStringLiteral("uid"), QJsonArray{603});
    third.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Cave")});
    third.insert(QStringLiteral("wayto"), QJsonObject{});
    third.insert(QStringLiteral("timeto"), QJsonObject{});
    third.insert(QStringLiteral("image"), QStringLiteral("caves.png"));
    third.insert(QStringLiteral("image_coords"), QJsonArray{5, 5, 15, 15});
    rooms.append(third);

    // No picture at all: about a quarter of the real corpus looks like this.
    QJsonObject fourth;
    fourth.insert(QStringLiteral("id"), 4);
    fourth.insert(QStringLiteral("uid"), QJsonArray{604});
    fourth.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Nowhere")});
    fourth.insert(QStringLiteral("wayto"), QJsonObject{});
    fourth.insert(QStringLiteral("timeto"), QJsonObject{});
    rooms.append(fourth);

    // Malformed box (three numbers, not four): fail closed, store nothing,
    // and cost that room its dot rather than the whole build.
    QJsonObject fifth;
    fifth.insert(QStringLiteral("id"), 5);
    fifth.insert(QStringLiteral("uid"), QJsonArray{605});
    fifth.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Broken")});
    fifth.insert(QStringLiteral("wayto"), QJsonObject{});
    fifth.insert(QStringLiteral("timeto"), QJsonObject{});
    fifth.insert(QStringLiteral("image"), QStringLiteral("town.png"));
    fifth.insert(QStringLiteral("image_coords"), QJsonArray{1, 2, 3});
    rooms.append(fifth);

    return QJsonDocument(rooms).toJson(QJsonDocument::Compact);
}

QByteArray kindsSource() {
    QJsonObject wayto{
        {QStringLiteral("2"), QStringLiteral("north")},
        {QStringLiteral("3"), QStringLiteral("go door")},
        {QStringLiteral("4"), QStringLiteral("climb rope")},
        {QStringLiteral("5"), QStringLiteral("wait 2")},
        {QStringLiteral("6"), QStringLiteral("say \"hi\"")},
        {QStringLiteral("7"), QStringLiteral("swim river")},
        {QStringLiteral("8"), QStringLiteral("north;go door")},
        {QStringLiteral("9"), QStringLiteral("###garbled###")}
    };
    QJsonObject timeto{
        {QStringLiteral("2"), 0.5},
        {QStringLiteral("3"), QStringLiteral("5")},
        {QStringLiteral("4"), QJsonValue()},
        {QStringLiteral("5"), 0.2},
        {QStringLiteral("6"), 0.2},
        {QStringLiteral("7"), 0.2},
        {QStringLiteral("8"), 0.6}
    };
    QJsonArray rooms;
    QJsonObject first;
    first.insert(QStringLiteral("id"), 1);
    first.insert(QStringLiteral("uid"), QJsonArray{501});
    first.insert(QStringLiteral("title"), QJsonArray{QStringLiteral("Alpha")});
    first.insert(QStringLiteral("tags"),
                 QJsonArray{QStringLiteral("bank"), QStringLiteral("bank"),
                            QStringLiteral(""), QStringLiteral("town")});
    first.insert(QStringLiteral("wayto"), wayto);
    first.insert(QStringLiteral("timeto"), timeto);
    rooms.append(first);
    for (int id = 2; id <= 9; ++id) {
        QJsonObject room;
        room.insert(QStringLiteral("id"), id);
        if (id != 4)
            room.insert(QStringLiteral("uid"), QJsonArray{500 + id});
        room.insert(QStringLiteral("wayto"), QJsonObject());
        room.insert(QStringLiteral("timeto"), QJsonObject());
        rooms.append(room);
    }
    return QJsonDocument(rooms).toJson(QJsonDocument::Compact);
}

// The per-character travel footprint this slice permits: current typed room
// identity plus one bounded active route. Nothing else is retained.
struct TravelConsumer {
    qint64 currentRoomId = -1;
    QList<TravelRouteStep> activeRoute;
};

QList<QPair<qint64, qint64>> samplePairs(const QList<qint64>& roomIds,
                                          int count) {
    DeterministicSequence sequence;
    QList<QPair<qint64, qint64>> pairs;
    while (pairs.size() < count) {
        const qint64 from = roomIds.at(
            static_cast<int>(sequence.next() % roomIds.size()));
        const qint64 to = roomIds.at(
            static_cast<int>(sequence.next() % roomIds.size()));
        if (from == to)
            continue;
        pairs.append(qMakePair(from, to));
    }
    return pairs;
}

int runLoadProbe(const QString& packPath) {
    const quint64 before = privateBytes();
    TravelPackRuntime runtime;
    const TravelPackLoadResult result = runtime.load(packPath);
    if (!result.ok) {
        QTextStream(stderr) << result.diagnostic << '\n';
        return 10;
    }
    const quint64 afterLoad = privateBytes();
    const quint64 graphBytes = nonNegativeDelta(afterLoad, before);
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "travel-runtime|case=load"
           << "|rooms=" << result.roomCount
           << "|edges=" << result.edgeCount
           << "|load_ms=" << result.loadMs
           << "|graph_retained_bytes=" << graphBytes
           << "|graph_retained_per_room_bytes="
           << (result.roomCount > 0 ? graphBytes / result.roomCount : 0)
           << '\n';
    report.flush();
    return 0;
}

int runConsumersProbe(const QString& packPath, int consumers) {
    TravelPackRuntime runtime;
    const TravelPackLoadResult loaded = runtime.load(packPath);
    if (!loaded.ok) {
        QTextStream(stderr) << loaded.diagnostic << '\n';
        return 20;
    }
    const QList<qint64> roomIds = runtime.graph().roomIds();
    if (roomIds.size() < 2)
        return 21;

    const quint64 beforeConsumers = privateBytes();
    std::vector<std::unique_ptr<TravelConsumer>> pool;
    pool.reserve(static_cast<size_t>(consumers));
    for (int index = 0; index < consumers; ++index) {
        pool.emplace_back(new TravelConsumer);
        pool.back()->currentRoomId = roomIds.at(index % roomIds.size());
    }
    const quint64 afterIdle = privateBytes();

    const QList<QPair<qint64, qint64>> pairs =
        samplePairs(roomIds, RoutesPerProbe);
    qint64 totalPlanNs = 0;
    qint64 maximumPlanNs = 0;
    qint64 totalSteps = 0;
    int found = 0;
    QElapsedTimer timer;
    for (int index = 0; index < pairs.size(); ++index) {
        TravelConsumer* consumer = pool.at(
            static_cast<size_t>(index) % pool.size()).get();
        timer.start();
        const TravelRouteResult route = runtime.graph().planRoute(
            pairs.at(index).first, pairs.at(index).second);
        const qint64 elapsed = timer.nsecsElapsed();
        totalPlanNs += elapsed;
        maximumPlanNs = qMax(maximumPlanNs, elapsed);
        if (!route.ok)
            continue;
        ++found;
        totalSteps += route.steps.size();
        consumer->activeRoute = route.steps; // latest bounded route only
        consumer->currentRoomId = pairs.at(index).first;
    }
    const quint64 afterRoutes = privateBytes();

    const quint64 idleDelta = nonNegativeDelta(afterIdle, beforeConsumers);
    const quint64 activeDelta = nonNegativeDelta(afterRoutes, beforeConsumers);
    const quint64 idlePerConsumer =
        consumers > 0 ? idleDelta / static_cast<quint64>(consumers) : 0;
    const quint64 activePerConsumer =
        consumers > 0 ? activeDelta / static_cast<quint64>(consumers) : 0;
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "travel-runtime|case=consumers-" << consumers
           << "|consumers=" << consumers
           << "|rooms=" << loaded.roomCount
           << "|edges=" << loaded.edgeCount
           << "|routes_planned=" << pairs.size()
           << "|routes_found=" << found
           << "|total_route_steps=" << totalSteps
           << "|idle_retained_bytes=" << idleDelta
           << "|idle_per_consumer_bytes=" << idlePerConsumer
           << "|active_retained_bytes=" << activeDelta
           << "|active_per_consumer_bytes=" << activePerConsumer
           << "|plan_total_ms=" << totalPlanNs / 1000000
           << "|plan_mean_us="
           << (pairs.isEmpty() ? 0 : totalPlanNs / pairs.size() / 1000)
           << "|plan_max_us=" << maximumPlanNs / 1000
           << '\n';
    report.flush();

    if (found == 0)
        return 22;
    // The graph must be shared: idle consumers are near-free, and active
    // planning may retain one amortized planner workspace (allocator-held
    // O(rooms) scratch reused across plans) plus each consumer's own bounded
    // route — never a per-consumer graph copy or per-consumer workspace.
    if (idlePerConsumer > 16 * 1024)
        return 23;
    const quint64 workspaceAllowance = 8 * 1024 * 1024;
    if (activeDelta > workspaceAllowance +
            static_cast<quint64>(consumers) * 256 * 1024)
        return 24;
    return 0;
}

struct SqlPlanResult {
    bool ok = false;
    qint64 totalCostMs = 0;
};

SqlPlanResult sqlPlanRoute(QSqlDatabase& database, qint64 fromRoomId,
                           qint64 toRoomId) {
    SqlPlanResult result;
    QMap<qint64, qint64> costs;
    QSet<qint64> finalized;
    std::set<std::pair<qint64, qint64>> frontier;
    costs.insert(fromRoomId, 0);
    frontier.insert(std::make_pair(qint64(0), fromRoomId));
    QSqlQuery adjacency(database);
    // Mirror the in-memory planner's edge eligibility exactly (fixed
    // 2026-08-27; the raw query drifted when the graph learned to skip
    // quarantined actions and, without traveler facts, conditioned
    // edges — the comparison then reported phantom mismatches):
    // planRoute here runs with no traveler facts, so conditioned edges
    // are fail-closed out, and unsupported actions are never routable.
    adjacency.prepare(QStringLiteral(
        "SELECT to_key,cost_ms FROM edges WHERE from_key = ? "
        "AND action_kind != 'unsupported' AND conditions = ''"));
    while (!frontier.empty()) {
        const std::pair<qint64, qint64> current = *frontier.begin();
        frontier.erase(frontier.begin());
        finalized.insert(current.second);
        if (current.second == toRoomId) {
            result.ok = true;
            result.totalCostMs = current.first;
            return result;
        }
        adjacency.bindValue(0, current.second);
        if (!adjacency.exec())
            return result;
        while (adjacency.next()) {
            const qint64 to = adjacency.value(0).toLongLong();
            if (finalized.contains(to))
                continue;
            // planRoute's plan-time synthetic-room penalty (travelgraph
            // .cpp, kSyntheticKeyFlag bit 52) — mirrored here so costs
            // stay comparable; it is never stored in the pack.
            const qint64 syntheticPenaltyMs =
                (to & (qint64(1) << 52)) != 0 ? 3000 : 0;
            const qint64 nextCost = current.first +
                adjacency.value(1).toLongLong() + syntheticPenaltyMs;
            const auto known = costs.constFind(to);
            if (known == costs.constEnd() || nextCost < known.value()) {
                if (known != costs.constEnd())
                    frontier.erase(std::make_pair(known.value(), to));
                costs.insert(to, nextCost);
                frontier.insert(std::make_pair(nextCost, to));
            }
        }
    }
    return result;
}

// Storage-format evidence for the ENGINE_TRAVEL.md comparison: the same
// deterministic routes planned through the shared in-memory projection and
// through direct SQLite adjacency queries, with agreement required.
int runSqlCompareProbe(const QString& packPath) {
    TravelPackRuntime runtime;
    const TravelPackLoadResult loaded = runtime.load(packPath);
    if (!loaded.ok) {
        QTextStream(stderr) << loaded.diagnostic << '\n';
        return 30;
    }
    const QList<qint64> roomIds = runtime.graph().roomIds();
    if (roomIds.size() < 2)
        return 31;
    const QList<QPair<qint64, qint64>> pairs = samplePairs(roomIds, ComparePairs);

    qint64 memoryNs = 0;
    QList<TravelRouteResult> memoryRoutes;
    QElapsedTimer timer;
    for (const auto& pair : pairs) {
        timer.start();
        memoryRoutes.append(runtime.graph().planRoute(pair.first, pair.second));
        memoryNs += timer.nsecsElapsed();
    }

    const QString connection = QStringLiteral("travel-runtime-sqlcompare-") +
        QUuid::createUuid().toString(QUuid::WithoutBraces);
    qint64 sqlNs = 0;
    int mismatches = 0;
    {
        QSqlDatabase database =
            QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        QUrl url = QUrl::fromLocalFile(QFileInfo(packPath).absoluteFilePath());
        QUrlQuery urlQuery;
        urlQuery.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
        url.setQuery(urlQuery);
        database.setConnectOptions(
            QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        database.setDatabaseName(url.toString(QUrl::FullyEncoded));
        if (!database.open()) {
            QSqlDatabase::removeDatabase(connection);
            return 32;
        }
        for (int index = 0; index < pairs.size(); ++index) {
            timer.start();
            const SqlPlanResult viaSql = sqlPlanRoute(
                database, pairs.at(index).first, pairs.at(index).second);
            sqlNs += timer.nsecsElapsed();
            const TravelRouteResult& viaMemory = memoryRoutes.at(index);
            if (viaSql.ok != viaMemory.ok ||
                    (viaSql.ok && viaSql.totalCostMs != viaMemory.totalCostMs))
                ++mismatches;
        }
        database.close();
    }
    QSqlDatabase::removeDatabase(connection);

    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "travel-runtime|case=sqlcompare"
           << "|rooms=" << loaded.roomCount
           << "|edges=" << loaded.edgeCount
           << "|pairs=" << pairs.size()
           << "|mismatches=" << mismatches
           << "|memory_total_ms=" << memoryNs / 1000000
           << "|memory_mean_us=" << memoryNs / pairs.size() / 1000
           << "|sql_total_ms=" << sqlNs / 1000000
           << "|sql_mean_us=" << sqlNs / pairs.size() / 1000
           << "|load_ms=" << loaded.loadMs
           << '\n';
    report.flush();
    return mismatches == 0 ? 0 : 33;
}

// Timed destination-search evidence over a loaded pack: a curated-tag
// query, a broad title query (worst case: substring scan plus full-graph
// pricing), and a miss. Mechanics only — content assertions stay in the
// deterministic graph tests because real packs vary by map version.
int runSearchProbe(const QString& packPath) {
    TravelPackRuntime runtime;
    const TravelPackLoadResult loaded = runtime.load(packPath);
    if (!loaded.ok) {
        QTextStream(stderr) << loaded.diagnostic << '\n';
        return 20;
    }
    const QList<qint64> roomIds = runtime.graph().roomIds();
    if (roomIds.isEmpty())
        return 21;
    const qint64 start = roomIds.at(roomIds.size() / 2);
    QTextStream report(stdout, QIODevice::WriteOnly);
    const QStringList queries{QStringLiteral("bank"), QStringLiteral("Room"),
                              QStringLiteral("Crossing"),
                              QStringLiteral("zzz-no-such-place")};
    QElapsedTimer timer;
    for (const QString& query : queries) {
        timer.start();
        const GrayEngine::TravelSearchResult result =
            runtime.graph().searchDestinations(query, start, 10);
        const qint64 elapsedNs = timer.nsecsElapsed();
        if (!result.ok
            && result.reason != GrayEngine::TravelSearchReason::NoMatches)
            return 22;
        report << "travel-runtime|case=search"
               << "|text=" << query
               << "|matches=" << result.totalMatchCount
               << "|returned=" << result.candidates.size()
               << "|elapsed_us=" << (elapsedNs / 1000)
               << '\n';
    }
    report.flush();
    return 0;
}

// "route-<from>-<to>": the planned steps between two game rooms, one per
// line, or the reason there are none. A hand check of the shipped map
// (Brachius 2026-10-06, the Country Church / coffin route):
//   engine-travel-runtime.exe --travel-runtime-probe route-2030017-2220002
//       --pack <package>/game-data/travel-map.sqlite3
int runRouteProbe(const QString& packPath, const QString& spec) {
    const QStringList parts = spec.split(QLatin1Char('-'));
    if (parts.size() != 3) return 3;
    TravelPackRuntime runtime;
    const TravelPackLoadResult loaded = runtime.load(packPath);
    if (!loaded.ok) {
        QTextStream(stderr) << loaded.diagnostic << '\n';
        return 10;
    }
    const TravelRouteResult route = runtime.graph().planRoute(
        parts.at(1).toLongLong(), parts.at(2).toLongLong());
    QTextStream report(stdout, QIODevice::WriteOnly);
    report << "travel-runtime|case=route|from=" << parts.at(1) << "|to=" << parts.at(2)
           << "|ok=" << (route.ok ? 1 : 0) << "|reason=" << int(route.reason)
           << "|steps=" << route.steps.size() << "|cost_ms=" << route.totalCostMs << '\n';
    for (const TravelRouteStep& step : route.steps) {
        QString action;
        switch (step.action.kind) {
        case TravelActionKind::Direction: action = QStringLiteral("direction %1").arg(int(step.action.direction)); break;
        case TravelActionKind::Go: action = QStringLiteral("go %1").arg(step.action.text); break;
        case TravelActionKind::Climb: action = QStringLiteral("climb %1").arg(step.action.text); break;
        case TravelActionKind::Procedure: action = QStringLiteral("procedure %1").arg(step.action.text); break;
        case TravelActionKind::Compound: action = QStringLiteral("compound (%1 steps)").arg(step.action.steps.size()); break;
        default: action = QStringLiteral("kind %1 %2").arg(int(step.action.kind)).arg(step.action.text); break;
        }
        report << "  " << step.fromRoomId << " -> " << step.toRoomId << ": " << action << '\n';
    }
    report.flush();
    return route.ok ? 0 : 1;
}

int runProbe(const QString& name, const QString& packPath) {
    if (packPath.isEmpty() || !QFile::exists(packPath))
        return 5;
    if (name.startsWith(QStringLiteral("route-")))
        return runRouteProbe(packPath, name);
    if (name == QStringLiteral("load"))
        return runLoadProbe(packPath);
    if (name.startsWith(QStringLiteral("consumers-"))) {
        bool ok = false;
        const int consumers = name.mid(10).toInt(&ok);
        if (!ok || !QList<int>{1, 6, 64}.contains(consumers))
            return 3;
        return runConsumersProbe(packPath, consumers);
    }
    if (name == QStringLiteral("sqlcompare"))
        return runSqlCompareProbe(packPath);
    if (name == QStringLiteral("search"))
        return runSearchProbe(packPath);
    return 4;
}

} // namespace

class EngineTravelRuntimeTest : public QObject {
    Q_OBJECT

private:
    QString buildPack(const QByteArray& source, const QString& path) {
        const TravelPackBuildResult built = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), path);
        if (!built.ok)
            return built.diagnostic.isEmpty()
                ? QStringLiteral("pack build failed") : built.diagnostic;
        return QString();
    }

    void runChildProbe(const QString& name, const QString& packPath) {
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--travel-runtime-probe"), name,
                       QStringLiteral("--pack"), packPath});
        QVERIFY2(process.waitForStarted(1000), qPrintable(process.errorString()));
        const bool finished = process.waitForFinished(ChildTimeoutMs);
        if (!finished) {
            process.kill();
            QVERIFY(process.waitForFinished(1000));
        }
        const QString output = QString::fromUtf8(process.readAll()).trimmed();
        qInfo().noquote() << output;
        QVERIFY2(finished,
            qPrintable(QStringLiteral("travel runtime probe %1 exceeded %2 ms")
                           .arg(name).arg(ChildTimeoutMs)));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
        QVERIFY2(output.contains(
                     QStringLiteral("travel-runtime|case=%1|").arg(name)),
                 qPrintable(output));
    }

private slots:
    void roundTripsEveryActionKindCostAndMetadata() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath = temporary.filePath(QStringLiteral("pack.sqlite3"));
        const QString buildDiagnostic = buildPack(kindsSource(), packPath);
        QVERIFY2(buildDiagnostic.isEmpty(), qPrintable(buildDiagnostic));

        TravelPackRuntime runtime;
        const TravelPackLoadResult loaded = runtime.load(packPath);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QCOMPARE(loaded.roomCount, 9);
        QCOMPARE(loaded.edgeCount, 8);
        QVERIFY(runtime.isLoaded());
        QVERIFY(runtime.packGeneration() != 0);
        QCOMPARE(runtime.sourceSha256().size(), 64);
        QCOMPARE(runtime.packSha256().size(), 64);

        const TravelGraph& graph = runtime.graph();
        QCOMPARE(graph.roomCount(), 9);
        QCOMPARE(graph.edgeCount(), 8);
        QVERIFY(graph.containsRoom(501));
        // Converter-normalized tags survive the round trip deduplicated.
        QCOMPARE(graph.room(501).title, QStringLiteral("Alpha"));
        QCOMPARE(graph.room(501).tags,
                 QStringList({QStringLiteral("bank"), QStringLiteral("town")}));

        const QList<TravelEdge> outgoing = graph.edgesFrom(501);
        QCOMPARE(outgoing.size(), 8);
        QMap<TravelActionKind, int> kinds;
        for (const TravelEdge& edge : outgoing)
            kinds[edge.action.kind] += 1;
        QCOMPARE(kinds.value(TravelActionKind::Direction), 1);
        QCOMPARE(kinds.value(TravelActionKind::Go), 1);
        QCOMPARE(kinds.value(TravelActionKind::Climb), 1);
        QCOMPARE(kinds.value(TravelActionKind::Wait), 1);
        QCOMPARE(kinds.value(TravelActionKind::Say), 1);
        QCOMPARE(kinds.value(TravelActionKind::Compound), 1);
        QCOMPARE(kinds.value(TravelActionKind::Unsupported), 2);

        for (const TravelEdge& edge : outgoing) {
            if (edge.action.kind == TravelActionKind::Direction) {
                QCOMPARE(edge.action.direction, TravelDirection::North);
                QCOMPARE(edge.cost.provenance, TravelCostProvenance::Measured);
                QCOMPARE(edge.cost.ms, qint64(500));
            }
            if (edge.action.kind == TravelActionKind::Go) {
                QCOMPARE(edge.action.text, QStringLiteral("door"));
                QCOMPARE(edge.cost.provenance, TravelCostProvenance::Estimated);
                QCOMPARE(edge.cost.ms, qint64(5000));
            }
            if (edge.action.kind == TravelActionKind::Climb)
                QCOMPARE(edge.cost.provenance, TravelCostProvenance::Unknown);
            if (edge.action.kind == TravelActionKind::Wait)
                QCOMPARE(edge.action.waitMs, qint64(2000));
            if (edge.action.kind == TravelActionKind::Compound) {
                QCOMPARE(edge.action.steps.size(), 2);
                QCOMPARE(edge.action.steps.at(0).kind, TravelActionKind::Direction);
                QCOMPARE(edge.action.steps.at(1).kind, TravelActionKind::Go);
            }
        }

        const TravelRouteResult route = graph.planRoute(501, 502);
        QVERIFY(route.ok);
        QCOMPARE(route.steps.size(), 1);
        QCOMPARE(route.steps.first().cost.provenance,
                 TravelCostProvenance::Measured);
    }

    // v3 conditions survive pack round trip and gate planning by
    // traveler facts (travel-conditions-model.md).
    void loadsConditionedEdgesAndHonorsTravelerFacts() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath =
            temporary.filePath(QStringLiteral("conditioned.sqlite3"));
        const QByteArray overrides = QByteArray(
            "{\"edges\":[{\"from\":501,\"to\":502,\"action\":\"climb wall\","
            "\"conditions\":[{\"kind\":\"at_least\",\"key\":\"athletics\","
            "\"value\":\"100\"}]}]}");
        const TravelPackBuildResult built = TravelPackBuilder::build(
            kindsSource(), QStringLiteral("fixture.json"), packPath,
            overrides);
        QVERIFY2(built.ok, qPrintable(built.diagnostic));
        QCOMPARE(built.overrideEdgeCount, 1);

        TravelPackRuntime runtime;
        const TravelPackLoadResult loaded = runtime.load(packPath);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        const TravelGraph& graph = runtime.graph();
        QVERIFY(!graph.planRoute(501, 502).ok);
        QHash<QString, QString> facts{
            {QStringLiteral("athletics"), QStringLiteral("250")}};
        QVERIFY(graph.planRoute(501, 502, {}, &facts).ok);
    }

    // Community map picture positions (pack schema v4). Queried from the
    // pack on demand and never held in the graph, so the map window costs
    // nothing until it is opened.
    void servesMapPicturePositionsWithoutRetainingThem() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath = temporary.filePath(QStringLiteral("pack.sqlite3"));
        const QString buildDiagnostic = buildPack(mapPositionSource(), packPath);
        QVERIFY2(buildDiagnostic.isEmpty(), qPrintable(buildDiagnostic));

        TravelPackRuntime runtime;
        const TravelPackLoadResult loaded = runtime.load(packPath);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QCOMPARE(loaded.roomCount, 5);

        // A room with a picture reports where it sits on it.
        TravelMapPosition position;
        QVERIFY(runtime.mapPosition(601, &position));
        QCOMPARE(position.roomId, qint64(601));
        QCOMPARE(position.image, QStringLiteral("town.png"));
        QCOMPARE(position.x1, qint64(10));
        QCOMPARE(position.y1, qint64(20));
        QCOMPARE(position.x2, qint64(26));
        QCOMPARE(position.y2, qint64(36));
        QCOMPARE(position.title, QStringLiteral("Market"));

        // A room on no picture has no position, and says so rather than
        // returning a zeroed box that would draw a dot in the corner.
        TravelMapPosition missing;
        QVERIFY(!runtime.mapPosition(604, &missing));

        // A malformed box was refused at conversion time, not stored badly.
        TravelMapPosition malformed;
        QVERIFY(!runtime.mapPosition(605, &malformed));

        // An unknown room is simply absent.
        QVERIFY(!runtime.mapPosition(999999, &missing));
        QVERIFY(!runtime.mapPosition(601, nullptr));

        // Painting a whole picture: every room on it, in room order, and
        // nothing from any other picture.
        const QList<TravelMapPosition> town =
                runtime.roomsOnMapImage(QStringLiteral("town.png"));
        QCOMPARE(town.size(), 2);
        QCOMPARE(town.at(0).roomId, qint64(601));
        QCOMPARE(town.at(1).roomId, qint64(602));
        QCOMPARE(town.at(1).title, QStringLiteral("Bridge"));
        for (const TravelMapPosition &entry : town)
            QCOMPARE(entry.image, QStringLiteral("town.png"));

        const QList<TravelMapPosition> caves =
                runtime.roomsOnMapImage(QStringLiteral("caves.png"));
        QCOMPARE(caves.size(), 1);
        QCOMPARE(caves.at(0).roomId, qint64(603));

        // Nonsense in, empty out; never a scan of the whole table.
        QVERIFY(runtime.roomsOnMapImage(QStringLiteral("no-such.png")).isEmpty());
        QVERIFY(runtime.roomsOnMapImage(QString()).isEmpty());
        QVERIFY(runtime.roomsOnMapImage(QString(300, QLatin1Char('x'))).isEmpty());

        // The positions must NOT be in the graph: the graph carries rooms,
        // titles, tags and edges, and nothing about pictures.
        QCOMPARE(runtime.graph().roomCount(), 5);
    }

    // Event rooms (Brachius 2026-11-01): the game sends Andreshlew rooms with
    // no number. data/event-rooms.json names them (h1...); the builder
    // gives each its name's fixed key, the runtime finds it by the live
    // title + description, and a numbered room keeps its own number.
    void eventRoomsTakeTheirNamesAndAreFoundByTitleAndDescription() {
        QCOMPARE(roomLabel(eventRoomKey(QLatin1Char('h'), 249)), QStringLiteral("h249"));
        qint64 key = 0;
        QVERIFY(eventRoomKeyFromName(QStringLiteral("H249"), &key));
        QCOMPARE(key, eventRoomKey(QLatin1Char('h'), 249));
        QVERIFY(!eventRoomKeyFromName(QStringLiteral("magic_room"), &key));
        QVERIFY(!eventRoomName(10190, nullptr));
        QCOMPARE(roomLabel(10190), QStringLiteral("10190"));

        auto room = [](qint64 id, const QJsonArray& uid, const QString& title,
                       const QString& description, const QJsonObject& wayto) {
            QJsonObject value{{QStringLiteral("id"), id},
                              {QStringLiteral("title"), QJsonArray{title}},
                              {QStringLiteral("description"), QJsonArray{description}},
                              {QStringLiteral("wayto"), wayto},
                              {QStringLiteral("timeto"), QJsonObject()}};
            if (!uid.isEmpty()) value.insert(QStringLiteral("uid"), uid);
            return value;
        };
        const QString dockText = QStringLiteral("Overhead, sea plants woven into a mat spread from pillars of coral.");
        const QString roadText = QStringLiteral("A massive pearl-laced oyster filled with bright silk cushions.");
        const QByteArray source = QJsonDocument(QJsonArray{
            room(1, QJsonArray{10190}, QStringLiteral("[[The Crossing Docks, South End]]"),
                 QStringLiteral("A cacophony of smells."), QJsonObject{{QStringLiteral("2"), QStringLiteral("whistle for dolphin transport")}}),
            room(2, QJsonArray(), QStringLiteral("[[Andreshlew, South Dock]]"), dockText,
                 QJsonObject{{QStringLiteral("3"), QStringLiteral("north")}}),
            room(3, QJsonArray(), QStringLiteral("[[Andreshlew, Pearl Road]]"), roadText,
                 QJsonObject{{QStringLiteral("2"), QStringLiteral("south")}}),
            room(4, QJsonArray(), QStringLiteral("[[Andreshlew, Pearl Road]]"),
                 QStringLiteral("A room nobody named."), QJsonObject())
        }).toJson(QJsonDocument::Compact);
        auto named = [](const QString& name, const QString& title, const QString& description,
                        const QString& extra = QString()) {
            QJsonArray descriptions{description};
            if (!extra.isEmpty()) descriptions.append(extra);
            return QJsonObject{{QStringLiteral("name"), name},
                               {QStringLiteral("title"), title},
                               {QStringLiteral("descriptions"), descriptions}};
        };
        // The game's night text for Pearl Road, which the map source lacks
        // (h226 Sinuous Shore Road, Tirax 2026-11-15: "stretches through"
        // at night, "stretches to" in the map; the room went unknown and
        // travel sent "northwest" nine times from the room next door).
        const QString roadNight = QStringLiteral("A pearl-laced oyster glows softly in the night. Silk cushions.");
        const QByteArray overrides = QJsonDocument(QJsonObject{
            {QStringLiteral("event_rooms"), QJsonObject{{QStringLiteral("events"), QJsonArray{QJsonObject{
                 {QStringLiteral("letter"), QStringLiteral("h")},
                 {QStringLiteral("rooms"), QJsonArray{
                      named(QStringLiteral("h249"), QStringLiteral("Andreshlew, South Dock"), dockText),
                      named(QStringLiteral("h52"), QStringLiteral("Andreshlew, Pearl Road"), roadText,
                            roadNight)}}}}}}}
        }).toJson(QJsonDocument::Compact);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath = temporary.filePath(QStringLiteral("events.sqlite3"));
        const TravelPackBuildResult built = TravelPackBuilder::build(
            source, QStringLiteral("fixture.json"), packPath, overrides);
        QVERIFY2(built.ok, qPrintable(built.diagnostic));
        QCOMPARE(built.eventRoomCount, 2);
        QCOMPARE(built.eventDescriptionCount, 1);

        TravelPackRuntime runtime;
        const TravelPackLoadResult loaded = runtime.load(packPath);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        const qint64 dock = eventRoomKey(QLatin1Char('h'), 249);
        const qint64 road = eventRoomKey(QLatin1Char('h'), 52);
        QVERIFY(runtime.graph().containsRoom(dock));
        QVERIFY(runtime.graph().containsRoom(road));
        QVERIFY(runtime.graph().containsRoom(10190));
        // As the game shows it: brackets, "(**)", doubled spaces.
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, South Dock] (**)"),
                     QStringLiteral("Overhead,  sea plants woven into a mat spread from pillars of coral. ")),
                 dock);
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, Pearl Road] (**)"), roadText), road);
        // The night text from the event file finds the same room.
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, Pearl Road] (**)"),
                     QStringLiteral("A pearl-laced oyster glows softly in the night.  Pillows everywhere.")),
                 road);
        // Only the first sentence counts: the game rewrote a later one on
        // the East Dock (2026-11-01) and the room must still be known.
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, South Dock] (**)"),
                     dockText + QStringLiteral("  Their task is made more difficult a hole in the dock.")),
                 dock);
        // The unnamed room, a wrong description, a numbered room: unknown.
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, Pearl Road] (**)"),
                     QStringLiteral("A room nobody named.")), qint64(-1));
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[Andreshlew, South Dock] (**)"),
                     QStringLiteral("Something else.")), qint64(-1));
        QCOMPARE(runtime.unnumberedRoomKey(QStringLiteral("[The Crossing Docks, South End]"),
                     QStringLiteral("A cacophony of smells.")), qint64(-1));
        // The island's exits came over keyed by the names, and a route
        // runs between named rooms.
        const QList<TravelEdge> fromDock = runtime.graph().edgesFrom(dock);
        QCOMPARE(fromDock.size(), 1);
        QCOMPARE(fromDock.at(0).toRoomId, road);
        const TravelRouteResult route = runtime.graph().planRoute(road, dock);
        QVERIFY2(route.ok, qPrintable(QString::number(static_cast<int>(route.reason))));
        QCOMPARE(route.steps.size(), 1);
    }

    void failsClosedOnMissingAndTamperedPacks() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());

        TravelPackRuntime runtime;
        const TravelPackLoadResult missing = runtime.load(
            temporary.filePath(QStringLiteral("missing.sqlite3")));
        QVERIFY(!missing.ok);
        QCOMPARE(missing.error, TravelPackError::StorageFailure);
        QVERIFY(!runtime.isLoaded());

        const QString packPath = temporary.filePath(QStringLiteral("pack.sqlite3"));
        QVERIFY(buildPack(kindsSource(), packPath).isEmpty());
        // Tamper with one action payload through a plain writable connection.
        // The pack's validate() integrity checks cover structure, not content
        // semantics, so the loader itself must fail closed on this.
        {
            const QString name = QStringLiteral("tamper-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces);
            QSqlDatabase database =
                QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
            database.setDatabaseName(packPath);
            QVERIFY(database.open());
            QSqlQuery tamper(database);
            QVERIFY(tamper.exec(QStringLiteral(
                "UPDATE edges SET action_kind = 'teleport' "
                "WHERE action_kind = 'direction'")));
            database.close();
            database = QSqlDatabase();
            QSqlDatabase::removeDatabase(name);
        }
        const TravelPackLoadResult tampered = runtime.load(packPath);
        QVERIFY(!tampered.ok);
        QCOMPARE(tampered.error, TravelPackError::CorruptPack);
        QVERIFY(tampered.diagnostic.contains(QStringLiteral("action kind")));
        QVERIFY(!runtime.isLoaded());
        QCOMPARE(runtime.graph().roomCount(), 0);
    }

    void sharedConsumersStayBoundedAtOneSixAndSixtyFour() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath = temporary.filePath(QStringLiteral("grid.sqlite3"));
        const QString buildDiagnostic = buildPack(gridSource(50, 50), packPath);
        QVERIFY2(buildDiagnostic.isEmpty(), qPrintable(buildDiagnostic));

        runChildProbe(QStringLiteral("load"), packPath);
        runChildProbe(QStringLiteral("consumers-1"), packPath);
        runChildProbe(QStringLiteral("consumers-6"), packPath);
        runChildProbe(QStringLiteral("consumers-64"), packPath);
        runChildProbe(QStringLiteral("search"), packPath);
    }

    void sqlDirectAndInMemoryPlannersAgree() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString packPath = temporary.filePath(QStringLiteral("grid.sqlite3"));
        QVERIFY(buildPack(gridSource(30, 30), packPath).isEmpty());
        runChildProbe(QStringLiteral("sqlcompare"), packPath);
    }
};

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    const int probe = arguments.indexOf(QStringLiteral("--travel-runtime-probe"));
    if (probe >= 0) {
        if (probe + 1 >= arguments.size()) return 2;
        const int pack = arguments.indexOf(QStringLiteral("--pack"));
        if (pack < 0 || pack + 1 >= arguments.size()) return 2;
        return runProbe(arguments.at(probe + 1), arguments.at(pack + 1));
    }
    EngineTravelRuntimeTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_engine_travel_runtime.moc"
