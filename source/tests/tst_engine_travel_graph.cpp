#include <QtTest/QtTest>

#include <functional>

#include "travelaction.h"
#include "travelgraph.h"

using GrayEngine::TravelAction;
using GrayEngine::TravelActionKind;
using GrayEngine::TravelCondition;
using GrayEngine::TravelConditionKind;
using GrayEngine::TravelCostProvenance;
using GrayEngine::TravelDestinationReason;
using GrayEngine::TravelDirection;
using GrayEngine::TravelEdge;
using GrayEngine::TravelEdgeCost;
using GrayEngine::TravelGraph;
using GrayEngine::TravelGraphReason;
using GrayEngine::TravelRoom;
using GrayEngine::TravelRouteReason;
using GrayEngine::TravelRouteResult;
using GrayEngine::TravelSearchReason;
using GrayEngine::TravelSearchResult;

class EngineTravelGraphTest : public QObject {
    Q_OBJECT

private:
    static TravelRoom room(qint64 roomId, const QString& title = QString(),
                           const QStringList& tags = QStringList()) {
        TravelRoom value;
        value.roomId = roomId;
        value.title = title;
        value.tags = tags;
        return value;
    }

    static TravelAction directionAction(TravelDirection direction) {
        TravelAction action;
        action.kind = TravelActionKind::Direction;
        action.direction = direction;
        return action;
    }

    static TravelAction goAction(const QString& text = QStringLiteral("path")) {
        TravelAction action;
        action.kind = TravelActionKind::Go;
        action.text = text;
        return action;
    }

    static TravelEdgeCost cost(qint64 ms,
                               TravelCostProvenance provenance =
                                   TravelCostProvenance::Measured) {
        TravelEdgeCost value;
        value.ms = ms;
        value.provenance = provenance;
        return value;
    }

    static TravelEdge edge(qint64 fromRoomId, qint64 toRoomId,
                           const TravelAction& action = goAction(),
                           qint64 costMs = 1) {
        TravelEdge value;
        value.fromRoomId = fromRoomId;
        value.toRoomId = toRoomId;
        value.action = action;
        value.cost = cost(costMs);
        return value;
    }

    static void addLinearChain(TravelGraph& graph, qint64 roomCount) {
        for (qint64 id = 0; id < roomCount; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);
        for (qint64 id = 0; id + 1 < roomCount; ++id)
            QVERIFY(graph.addEdge(edge(id, id + 1)).accepted);
    }

private slots:
    void advertisedBoundsCoverTheMeasuredRealMap() {
        QCOMPARE(TravelGraph::maximumRoomCount(), 65536);
        QCOMPARE(TravelGraph::maximumEdgeCount(), 131072);
        QCOMPARE(TravelGraph::maximumEdgesPerRoom(), 64);
        QCOMPARE(TravelGraph::maximumTagsPerRoom(), 128);
        QCOMPARE(TravelGraph::maximumTagUtf8Bytes(), 256);
        QCOMPARE(TravelGraph::maximumTitleUtf8Bytes(), 256);
        QCOMPARE(TravelGraph::maximumEdgeCostMs(), qint64(3600000));
        QCOMPARE(TravelGraph::maximumRouteSteps(), 4096);
        QCOMPARE(TravelGraph::maximumDestinationCandidates(), 32);
        QCOMPARE(TravelAction::maximumTextUtf8Bytes(), 1024);
        QCOMPARE(TravelAction::maximumCompoundSteps(), 96);

        // The measured real-map corpus must fit inside the advertised bounds:
        // 18,523 rooms, 41,874 edges, out-degree 19, 87 tags/room, 121-byte
        // tags, 946-byte movement values, and (per the slice-2 value-free
        // action inventory) compound sequences up to 71 semicolon-separated
        // steps (ENGINE_TRAVEL.md).
        QVERIFY(TravelGraph::maximumRoomCount() >= 18523);
        QVERIFY(TravelGraph::maximumEdgeCount() >= 41874);
        QVERIFY(TravelGraph::maximumEdgesPerRoom() >= 19);
        QVERIFY(TravelGraph::maximumTagsPerRoom() >= 87);
        QVERIFY(TravelGraph::maximumTagUtf8Bytes() >= 121);
        QVERIFY(TravelAction::maximumTextUtf8Bytes() >= 946);
        QVERIFY(TravelAction::maximumCompoundSteps() >= 71);
    }

    void storesTypedRoomsAndDeterministicallyOrderedEdges() {
        TravelGraph graph;
        QCOMPARE(graph.generation(), qint64(0));

        QVERIFY(graph.addRoom(room(2, QStringLiteral("Crossing, Bank"),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(7, QStringLiteral("Crossing, Gate"))).accepted);
        QVERIFY(graph.addRoom(room(10, QStringLiteral("Crossing, Well"),
                                    {QStringLiteral("well"),
                                     QStringLiteral("water")})).accepted);

        QVERIFY(graph.addEdge(
            edge(2, 10, directionAction(TravelDirection::North), 4)).accepted);
        QVERIFY(graph.addEdge(
            edge(2, 7, directionAction(TravelDirection::East), 2)).accepted);
        QVERIFY(graph.addEdge(
            edge(7, 2, directionAction(TravelDirection::West), 2)).accepted);

        QCOMPARE(graph.roomCount(), 3);
        QCOMPARE(graph.edgeCount(), 3);
        QVERIFY(graph.containsRoom(10));
        QVERIFY(!graph.containsRoom(11));
        QCOMPARE(graph.room(10).title, QStringLiteral("Crossing, Well"));
        QCOMPARE(graph.room(10).tags,
                 QStringList({QStringLiteral("well"), QStringLiteral("water")}));

        const QList<TravelEdge> fromBank = graph.edgesFrom(2);
        QCOMPARE(fromBank.size(), 2);
        QCOMPARE(fromBank.at(0).toRoomId, qint64(7));
        QCOMPARE(fromBank.at(0).action.kind, TravelActionKind::Direction);
        QCOMPARE(fromBank.at(0).action.direction, TravelDirection::East);
        QCOMPARE(fromBank.at(1).toRoomId, qint64(10));
        QCOMPARE(fromBank.at(1).action.direction, TravelDirection::North);

        QCOMPARE(graph.generation(), qint64(6));
    }

    void rejectsMalformedRoomsAtomically() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1)).accepted);
        const qint64 generation = graph.generation();

        const auto negative = graph.addRoom(room(-5));
        QVERIFY(!negative.accepted);
        QCOMPARE(negative.reason, TravelGraphReason::InvalidRoom);

        const auto longTitle = graph.addRoom(
            room(2, QString(TravelGraph::maximumTitleUtf8Bytes() + 1,
                            QLatin1Char('t'))));
        QVERIFY(!longTitle.accepted);
        QCOMPARE(longTitle.reason, TravelGraphReason::InvalidRoom);

        const auto emptyTag = graph.addRoom(room(2, QString(), {QString()}));
        QVERIFY(!emptyTag.accepted);
        QCOMPARE(emptyTag.reason, TravelGraphReason::InvalidRoom);

        const auto longTag = graph.addRoom(
            room(2, QString(),
                 {QString(TravelGraph::maximumTagUtf8Bytes() + 1,
                          QLatin1Char('g'))}));
        QVERIFY(!longTag.accepted);
        QCOMPARE(longTag.reason, TravelGraphReason::InvalidRoom);

        QStringList tooManyTags;
        for (int index = 0; index <= TravelGraph::maximumTagsPerRoom(); ++index)
            tooManyTags << QStringLiteral("tag-%1").arg(index);
        const auto overTagged = graph.addRoom(room(2, QString(), tooManyTags));
        QVERIFY(!overTagged.accepted);
        QCOMPARE(overTagged.reason, TravelGraphReason::InvalidRoom);

        const auto duplicateTag = graph.addRoom(
            room(2, QString(),
                 {QStringLiteral("bank"), QStringLiteral("bank")}));
        QVERIFY(!duplicateTag.accepted);
        QCOMPARE(duplicateTag.reason, TravelGraphReason::InvalidRoom);

        const auto duplicateRoom = graph.addRoom(room(1));
        QVERIFY(!duplicateRoom.accepted);
        QCOMPARE(duplicateRoom.reason, TravelGraphReason::DuplicateRoom);

        QCOMPARE(graph.roomCount(), 1);
        QCOMPARE(graph.generation(), generation);
    }

    void rejectsMalformedEdgesAtomically() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1)).accepted);
        QVERIFY(graph.addRoom(room(2)).accepted);
        QVERIFY(graph.addEdge(edge(1, 2)).accepted);
        const qint64 generation = graph.generation();

        const auto unknownSource = graph.addEdge(edge(9, 2));
        QVERIFY(!unknownSource.accepted);
        QCOMPARE(unknownSource.reason, TravelGraphReason::UnknownSourceRoom);

        const auto unknownDestination = graph.addEdge(edge(2, 9));
        QVERIFY(!unknownDestination.accepted);
        QCOMPARE(unknownDestination.reason,
                 TravelGraphReason::UnknownDestinationRoom);

        const auto negativeCost = graph.addEdge(edge(2, 1, goAction(), -1));
        QVERIFY(!negativeCost.accepted);
        QCOMPARE(negativeCost.reason, TravelGraphReason::InvalidEdge);

        const auto oversizedCost = graph.addEdge(
            edge(2, 1, goAction(), TravelGraph::maximumEdgeCostMs() + 1));
        QVERIFY(!oversizedCost.accepted);
        QCOMPARE(oversizedCost.reason, TravelGraphReason::InvalidEdge);

        const auto unspecifiedAction = graph.addEdge(edge(2, 1, TravelAction()));
        QVERIFY(!unspecifiedAction.accepted);
        QCOMPARE(unspecifiedAction.reason, TravelGraphReason::InvalidEdge);

        const auto emptyGoText = graph.addEdge(edge(2, 1, goAction(QString())));
        QVERIFY(!emptyGoText.accepted);
        QCOMPARE(emptyGoText.reason, TravelGraphReason::InvalidEdge);

        const auto longGoText = graph.addEdge(edge(2, 1, goAction(
            QString(TravelAction::maximumTextUtf8Bytes() + 1, QLatin1Char('a')))));
        QVERIFY(!longGoText.accepted);
        QCOMPARE(longGoText.reason, TravelGraphReason::InvalidEdge);

        TravelAction invalidDirection;
        invalidDirection.kind = TravelActionKind::Direction;
        invalidDirection.direction = static_cast<TravelDirection>(999);
        const auto badDirection = graph.addEdge(edge(2, 1, invalidDirection));
        QVERIFY(!badDirection.accepted);
        QCOMPARE(badDirection.reason, TravelGraphReason::InvalidEdge);

        TravelAction negativeWait;
        negativeWait.kind = TravelActionKind::Wait;
        negativeWait.waitMs = -1;
        const auto badWait = graph.addEdge(edge(2, 1, negativeWait));
        QVERIFY(!badWait.accepted);
        QCOMPARE(badWait.reason, TravelGraphReason::InvalidEdge);

        TravelAction oversizedWait;
        oversizedWait.kind = TravelActionKind::Wait;
        oversizedWait.waitMs = TravelAction::maximumWaitMs() + 1;
        const auto badLongWait = graph.addEdge(edge(2, 1, oversizedWait));
        QVERIFY(!badLongWait.accepted);
        QCOMPARE(badLongWait.reason, TravelGraphReason::InvalidEdge);

        TravelAction emptyCompound;
        emptyCompound.kind = TravelActionKind::Compound;
        const auto badEmptyCompound = graph.addEdge(edge(2, 1, emptyCompound));
        QVERIFY(!badEmptyCompound.accepted);
        QCOMPARE(badEmptyCompound.reason, TravelGraphReason::InvalidEdge);

        TravelAction oversizedCompound;
        oversizedCompound.kind = TravelActionKind::Compound;
        for (int index = 0; index <= TravelAction::maximumCompoundSteps(); ++index)
            oversizedCompound.steps.append(directionAction(TravelDirection::North));
        const auto badOversizedCompound =
            graph.addEdge(edge(2, 1, oversizedCompound));
        QVERIFY(!badOversizedCompound.accepted);
        QCOMPARE(badOversizedCompound.reason, TravelGraphReason::InvalidEdge);

        TravelAction nestedCompound;
        nestedCompound.kind = TravelActionKind::Compound;
        nestedCompound.steps.append(directionAction(TravelDirection::North));
        TravelAction outerCompound;
        outerCompound.kind = TravelActionKind::Compound;
        outerCompound.steps.append(nestedCompound);
        const auto badNestedCompound = graph.addEdge(edge(2, 1, outerCompound));
        QVERIFY(!badNestedCompound.accepted);
        QCOMPARE(badNestedCompound.reason, TravelGraphReason::InvalidEdge);

        TravelEdge badProvenanceEdge = edge(2, 1, goAction());
        badProvenanceEdge.cost.provenance =
            static_cast<TravelCostProvenance>(999);
        const auto badProvenance = graph.addEdge(badProvenanceEdge);
        QVERIFY(!badProvenance.accepted);
        QCOMPARE(badProvenance.reason, TravelGraphReason::InvalidEdge);

        const auto duplicateEdge = graph.addEdge(
            edge(1, 2, goAction(QStringLiteral("river")), 9));
        QVERIFY(!duplicateEdge.accepted);
        QCOMPARE(duplicateEdge.reason, TravelGraphReason::DuplicateEdge);

        QCOMPARE(graph.edgeCount(), 1);
        QCOMPARE(graph.generation(), generation);
    }

    void acceptsEveryTypedActionKindAndPreservesCostProvenance() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 9; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);

        QVERIFY(graph.addEdge(
            edge(1, 2, directionAction(TravelDirection::North),
                 1)).accepted);

        TravelAction climb;
        climb.kind = TravelActionKind::Climb;
        climb.text = QStringLiteral("rope");
        QVERIFY(graph.addEdge(edge(1, 3, climb, 1)).accepted);

        TravelAction wait;
        wait.kind = TravelActionKind::Wait;
        wait.waitMs = 2000;
        QVERIFY(graph.addEdge(edge(1, 4, wait, 1)).accepted);

        TravelAction say;
        say.kind = TravelActionKind::Say;
        say.text = QStringLiteral("hello");
        QVERIFY(graph.addEdge(edge(1, 5, say, 1)).accepted);

        TravelAction interact;
        interact.kind = TravelActionKind::Interact;
        interact.text = QStringLiteral("swim river");
        QVERIFY(graph.addEdge(edge(1, 6, interact, 1)).accepted);

        TravelAction compound;
        compound.kind = TravelActionKind::Compound;
        compound.steps.append(directionAction(TravelDirection::North));
        compound.steps.append(goAction(QStringLiteral("door")));
        QVERIFY(graph.addEdge(edge(1, 7, compound, 1)).accepted);

        TravelAction unsupported;
        unsupported.kind = TravelActionKind::Unsupported;
        unsupported.text = QStringLiteral("legacy-form-12");
        QVERIFY(graph.addEdge(edge(1, 8, unsupported, 1)).accepted);

        TravelEdgeCost estimated = cost(5, TravelCostProvenance::Estimated);
        TravelEdge estimatedEdge = edge(1, 9, goAction(), 5);
        estimatedEdge.cost = estimated;
        QVERIFY(graph.addEdge(estimatedEdge).accepted);

        const QList<TravelEdge> outgoing = graph.edgesFrom(1);
        QCOMPARE(outgoing.size(), 8);

        const TravelRouteResult toCompound = graph.planRoute(1, 7);
        QVERIFY(toCompound.ok);
        QCOMPARE(toCompound.steps.size(), 1);
        QCOMPARE(toCompound.steps.first().action.kind, TravelActionKind::Compound);
        QCOMPARE(toCompound.steps.first().action.steps.size(), 2);
        QCOMPARE(toCompound.steps.first().action.steps.first().kind,
                 TravelActionKind::Direction);

        const TravelRouteResult toEstimated = graph.planRoute(1, 9);
        QVERIFY(toEstimated.ok);
        QCOMPARE(toEstimated.steps.first().cost.provenance,
                 TravelCostProvenance::Estimated);
        QCOMPARE(toEstimated.steps.first().cost.ms, qint64(5));

        // Quarantined edges are evidence, not routes (live 2026-08-13:
        // the executor refuses them, so planners must not cross them). A
        // destination only reachable through one is unreachable...
        const TravelRouteResult toUnsupported = graph.planRoute(1, 8);
        QVERIFY(!toUnsupported.ok);
        QCOMPARE(toUnsupported.reason, TravelRouteReason::Unreachable);

        // ...and a supported detour must win even when the quarantined
        // edge is cheaper.
        QVERIFY(graph.addEdge(edge(9, 8, goAction(QStringLiteral("arch")),
                                   400)).accepted);
        const TravelRouteResult detour = graph.planRoute(1, 8);
        QVERIFY(detour.ok);
        QCOMPARE(detour.steps.size(), 2);
        QCOMPARE(detour.steps.first().toRoomId, qint64(9));
        QCOMPARE(detour.steps.last().action.kind, TravelActionKind::Go);
    }

    // travel-conditions-model.md: conditioned edges serve only travelers
    // whose configured facts satisfy every condition; planners skip them
    // otherwise, exactly like quarantined actions (fail-closed).
    void conditionedEdgesServeOnlyQualifiedTravelers() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1, QStringLiteral("Bridge"))).accepted);
        QVERIFY(graph.addRoom(room(2, QStringLiteral("Vault"),
                                   {QStringLiteral("bank")})).accepted);

        TravelAction climb;
        climb.kind = TravelActionKind::Climb;
        climb.text = QStringLiteral("city wall");
        TravelEdge wall = edge(1, 2, climb, 100);
        TravelCondition athletics;
        athletics.kind = TravelConditionKind::FactAtLeast;
        athletics.key = QStringLiteral("athletics");
        athletics.value = QStringLiteral("100");
        wall.conditions.append(athletics);
        QVERIFY(graph.addEdge(wall).accepted);

        // No facts, or an insufficient fact: unreachable.
        QVERIFY(!graph.planRoute(1, 2).ok);
        QHash<QString, QString> weak{{QStringLiteral("athletics"),
                                      QStringLiteral("50")}};
        QVERIFY(!graph.planRoute(1, 2, {}, &weak).ok);
        // Qualified: the edge serves.
        QHash<QString, QString> strong{{QStringLiteral("athletics"),
                                        QStringLiteral("250")}};
        QVERIFY(graph.planRoute(1, 2, {}, &strong).ok);

        // Search pricing honors the same rule.
        QVERIFY(!graph.searchDestinations(QStringLiteral("bank"), 1, 10)
                     .candidates.first().reachable);
        QVERIFY(graph.searchDestinations(QStringLiteral("bank"), 1, 10,
                                         {}, &strong)
                    .candidates.first().reachable);

        // equals conditions compare case-insensitively.
        TravelEdge gate = edge(2, 1, goAction(QStringLiteral("gate")), 100);
        TravelCondition citizen;
        citizen.kind = TravelConditionKind::FactEquals;
        citizen.key = QStringLiteral("citizenship");
        citizen.value = QStringLiteral("Ilithi");
        gate.conditions.append(citizen);
        QVERIFY(graph.addEdge(gate).accepted);
        QVERIFY(!graph.planRoute(2, 1, {}, &strong).ok);
        QHash<QString, QString> ilithian{{QStringLiteral("citizenship"),
                                          QStringLiteral("ilithi")}};
        QVERIFY(graph.planRoute(2, 1, {}, &ilithian).ok);

        // Malformed conditions are rejected at insertion: at_least needs
        // a numeric value.
        QVERIFY(graph.addRoom(room(3)).accepted);
        TravelEdge bad = edge(1, 3, goAction(), 100);
        TravelCondition garbage;
        garbage.kind = TravelConditionKind::FactAtLeast;
        garbage.key = QStringLiteral("athletics");
        garbage.value = QStringLiteral("lots");
        bad.conditions.append(garbage);
        QVERIFY(!graph.addEdge(bad).accepted);
    }

    void enforcesOutDegreeCapacityPerRoom() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(0)).accepted);
        for (int index = 1; index <= TravelGraph::maximumEdgesPerRoom() + 1;
             ++index)
            QVERIFY(graph.addRoom(room(index)).accepted);

        for (int index = 1; index <= TravelGraph::maximumEdgesPerRoom(); ++index)
            QVERIFY(graph.addEdge(edge(0, index)).accepted);

        const auto overflow = graph.addEdge(
            edge(0, TravelGraph::maximumEdgesPerRoom() + 1));
        QVERIFY(!overflow.accepted);
        QCOMPARE(overflow.reason, TravelGraphReason::OutDegreeCapacity);
        QCOMPARE(graph.edgeCount(), TravelGraph::maximumEdgesPerRoom());
    }

    void enforcesRoomCapacity() {
        TravelGraph graph;
        for (qint64 id = 0; id < TravelGraph::maximumRoomCount(); ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);

        const auto overflow = graph.addRoom(
            room(TravelGraph::maximumRoomCount()));
        QVERIFY(!overflow.accepted);
        QCOMPARE(overflow.reason, TravelGraphReason::RoomCapacity);
        QCOMPARE(graph.roomCount(), TravelGraph::maximumRoomCount());
    }

    void enforcesTotalEdgeCapacity() {
        TravelGraph graph;
        const qint64 roomCount = 2050;
        for (qint64 id = 0; id < roomCount; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);

        qint64 accepted = 0;
        for (qint64 from = 0; from < roomCount &&
                              accepted < TravelGraph::maximumEdgeCount();
             ++from) {
            for (int offset = 1; offset <= TravelGraph::maximumEdgesPerRoom() &&
                                 accepted < TravelGraph::maximumEdgeCount();
                 ++offset) {
                QVERIFY(graph.addEdge(
                    edge(from, (from + offset) % roomCount)).accepted);
                ++accepted;
            }
        }
        QCOMPARE(accepted, qint64(TravelGraph::maximumEdgeCount()));

        const auto overflow = graph.addEdge(edge(2049, 0));
        QVERIFY(!overflow.accepted);
        QCOMPARE(overflow.reason, TravelGraphReason::EdgeCapacity);
        QCOMPARE(graph.edgeCount(), TravelGraph::maximumEdgeCount());
    }

    void resolvesExplicitRoomAndTagDestinations() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(4, QStringLiteral("Bank"),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(9, QStringLiteral("Gate"))).accepted);

        const auto byRoom = graph.resolveRoom(4);
        QVERIFY(byRoom.resolved);
        QCOMPARE(byRoom.reason, TravelDestinationReason::Resolved);
        QCOMPARE(byRoom.roomId, qint64(4));
        QCOMPARE(byRoom.generation, graph.generation());

        const auto missingRoom = graph.resolveRoom(5);
        QVERIFY(!missingRoom.resolved);
        QCOMPARE(missingRoom.reason, TravelDestinationReason::UnknownRoom);

        const auto invalidRoom = graph.resolveRoom(-1);
        QVERIFY(!invalidRoom.resolved);
        QCOMPARE(invalidRoom.reason, TravelDestinationReason::InvalidRequest);

        const auto byTag = graph.resolveTag(QStringLiteral("bank"));
        QVERIFY(byTag.resolved);
        QCOMPARE(byTag.reason, TravelDestinationReason::Resolved);
        QCOMPARE(byTag.roomId, qint64(4));

        const auto missingTag = graph.resolveTag(QStringLiteral("temple"));
        QVERIFY(!missingTag.resolved);
        QCOMPARE(missingTag.reason, TravelDestinationReason::UnknownTag);

        const auto emptyTag = graph.resolveTag(QString());
        QVERIFY(!emptyTag.resolved);
        QCOMPARE(emptyTag.reason, TravelDestinationReason::InvalidRequest);

        const auto oversizedTag = graph.resolveTag(
            QString(TravelGraph::maximumTagUtf8Bytes() + 1, QLatin1Char('x')));
        QVERIFY(!oversizedTag.resolved);
        QCOMPARE(oversizedTag.reason, TravelDestinationReason::InvalidRequest);
    }

    void ambiguousTagsReturnBoundedOrderedCandidates() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(31, QString(),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(3, QString(),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(17, QString(),
                                   {QStringLiteral("bank")})).accepted);

        const auto ambiguous = graph.resolveTag(QStringLiteral("bank"));
        QVERIFY(!ambiguous.resolved);
        QCOMPARE(ambiguous.reason, TravelDestinationReason::AmbiguousTag);
        QCOMPARE(ambiguous.roomId, qint64(-1));
        QCOMPARE(ambiguous.candidateRoomIds,
                 QList<qint64>({3, 17, 31}));
        QCOMPARE(ambiguous.totalCandidateCount, 3);

        TravelGraph crowded;
        const int candidateCount =
            TravelGraph::maximumDestinationCandidates() + 8;
        for (int index = 0; index < candidateCount; ++index)
            QVERIFY(crowded.addRoom(room(index, QString(),
                                         {QStringLiteral("guild")})).accepted);

        const auto bounded = crowded.resolveTag(QStringLiteral("guild"));
        QVERIFY(!bounded.resolved);
        QCOMPARE(bounded.reason, TravelDestinationReason::AmbiguousTag);
        QCOMPARE(bounded.candidateRoomIds.size(),
                 TravelGraph::maximumDestinationCandidates());
        QCOMPARE(bounded.candidateRoomIds.first(), qint64(0));
        QCOMPARE(bounded.candidateRoomIds.last(),
                 qint64(TravelGraph::maximumDestinationCandidates() - 1));
        QCOMPARE(bounded.totalCandidateCount, candidateCount);
    }

    void plansTheDeterministicLowestCostRoute() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 5; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);
        QVERIFY(graph.addEdge(
            edge(1, 2, directionAction(TravelDirection::North), 10)).accepted);
        QVERIFY(graph.addEdge(
            edge(2, 5, directionAction(TravelDirection::East), 10)).accepted);
        QVERIFY(graph.addEdge(
            edge(1, 3, directionAction(TravelDirection::South), 5)).accepted);
        QVERIFY(graph.addEdge(
            edge(3, 4, goAction(QStringLiteral("gate")), 5)).accepted);
        QVERIFY(graph.addEdge(
            edge(4, 5, directionAction(TravelDirection::West), 5)).accepted);

        const TravelRouteResult result = graph.planRoute(1, 5);
        QVERIFY(result.ok);
        QCOMPARE(result.reason, TravelRouteReason::RouteFound);
        QCOMPARE(result.generation, graph.generation());
        QCOMPARE(result.totalCostMs, qint64(15));
        QCOMPARE(result.steps.size(), 3);
        QCOMPARE(result.steps.at(0).fromRoomId, qint64(1));
        QCOMPARE(result.steps.at(0).toRoomId, qint64(3));
        QCOMPARE(result.steps.at(0).action.kind, TravelActionKind::Direction);
        QCOMPARE(result.steps.at(0).action.direction, TravelDirection::South);
        QCOMPARE(result.steps.at(0).cost.ms, qint64(5));
        QCOMPARE(result.steps.at(1).toRoomId, qint64(4));
        QCOMPARE(result.steps.at(1).action.kind, TravelActionKind::Go);
        QCOMPARE(result.steps.at(1).action.text, QStringLiteral("gate"));
        QCOMPARE(result.steps.at(2).toRoomId, qint64(5));
        QCOMPARE(result.steps.at(2).action.direction, TravelDirection::West);
    }

    void equalCostRoutesTieBreakDeterministicallyRegardlessOfInsertionOrder() {
        const QList<TravelEdge> forward = {
            edge(1, 2, directionAction(TravelDirection::North), 5),
            edge(2, 4, directionAction(TravelDirection::East), 5),
            edge(1, 3, directionAction(TravelDirection::South), 5),
            edge(3, 4, directionAction(TravelDirection::West), 5)};
        QList<TravelEdge> reversed = forward;
        std::reverse(reversed.begin(), reversed.end());

        TravelGraph first;
        TravelGraph second;
        for (qint64 id = 1; id <= 4; ++id) {
            QVERIFY(first.addRoom(room(id)).accepted);
            QVERIFY(second.addRoom(room(id)).accepted);
        }
        for (const TravelEdge& entry : forward)
            QVERIFY(first.addEdge(entry).accepted);
        for (const TravelEdge& entry : reversed)
            QVERIFY(second.addEdge(entry).accepted);

        const TravelRouteResult firstRoute = first.planRoute(1, 4);
        const TravelRouteResult secondRoute = second.planRoute(1, 4);
        QVERIFY(firstRoute.ok);
        QVERIFY(secondRoute.ok);
        QCOMPARE(firstRoute.totalCostMs, qint64(10));
        QCOMPARE(firstRoute.steps.size(), 2);

        // Equal-cost ties must prefer the smaller room ID, independent of
        // edge insertion order.
        QCOMPARE(firstRoute.steps.at(0).toRoomId, qint64(2));
        QCOMPARE(secondRoute.steps.size(), firstRoute.steps.size());
        for (int index = 0; index < firstRoute.steps.size(); ++index) {
            QCOMPARE(secondRoute.steps.at(index).fromRoomId,
                     firstRoute.steps.at(index).fromRoomId);
            QCOMPARE(secondRoute.steps.at(index).toRoomId,
                     firstRoute.steps.at(index).toRoomId);
            QCOMPARE(secondRoute.steps.at(index).action.direction,
                     firstRoute.steps.at(index).action.direction);
        }
    }

    void alreadyAtDestinationReturnsAnEmptyRoute() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(6)).accepted);

        const TravelRouteResult result = graph.planRoute(6, 6);
        QVERIFY(result.ok);
        QCOMPARE(result.reason, TravelRouteReason::AlreadyAtDestination);
        QVERIFY(result.steps.isEmpty());
        QCOMPARE(result.totalCostMs, qint64(0));
        QCOMPARE(result.generation, graph.generation());
    }

    void unreachableAndUnknownEndpointsAreDistinctOutcomes() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1)).accepted);
        QVERIFY(graph.addRoom(room(2)).accepted);
        QVERIFY(graph.addRoom(room(3)).accepted);
        QVERIFY(graph.addEdge(edge(1, 2)).accepted);

        const TravelRouteResult unknownStart = graph.planRoute(9, 2);
        QVERIFY(!unknownStart.ok);
        QCOMPARE(unknownStart.reason, TravelRouteReason::UnknownStartRoom);
        QVERIFY(unknownStart.steps.isEmpty());

        const TravelRouteResult unknownDestination = graph.planRoute(1, 9);
        QVERIFY(!unknownDestination.ok);
        QCOMPARE(unknownDestination.reason,
                 TravelRouteReason::UnknownDestinationRoom);

        const TravelRouteResult invalid = graph.planRoute(-1, 2);
        QVERIFY(!invalid.ok);
        QCOMPARE(invalid.reason, TravelRouteReason::InvalidRequest);

        const TravelRouteResult unreachable = graph.planRoute(1, 3);
        QVERIFY(!unreachable.ok);
        QCOMPARE(unreachable.reason, TravelRouteReason::Unreachable);
        QVERIFY(unreachable.steps.isEmpty());
    }

    void cancellationStopsRoutePlanningDeterministically() {
        TravelGraph graph;
        addLinearChain(graph, 100);

        const TravelRouteResult immediate = graph.planRoute(
            0, 99, [] { return true; });
        QVERIFY(!immediate.ok);
        QCOMPARE(immediate.reason, TravelRouteReason::Cancelled);
        QVERIFY(immediate.steps.isEmpty());

        int checks = 0;
        const TravelRouteResult midSearch = graph.planRoute(
            0, 99, [&checks] { return ++checks > 5; });
        QVERIFY(!midSearch.ok);
        QCOMPARE(midSearch.reason, TravelRouteReason::Cancelled);
        QVERIFY(midSearch.steps.isEmpty());
        QVERIFY(checks > 5);

        const TravelRouteResult unrestricted = graph.planRoute(0, 99);
        QVERIFY(unrestricted.ok);
        QCOMPARE(unrestricted.steps.size(), 99);
    }

    void routesLongerThanTheBoundFailExplicitly() {
        TravelGraph graph;
        const qint64 roomCount = TravelGraph::maximumRouteSteps() + 2;
        addLinearChain(graph, roomCount);

        const TravelRouteResult atBound = graph.planRoute(
            1, TravelGraph::maximumRouteSteps() + 1);
        QVERIFY(atBound.ok);
        QCOMPARE(atBound.steps.size(), TravelGraph::maximumRouteSteps());

        const TravelRouteResult overBound = graph.planRoute(0, roomCount - 1);
        QVERIFY(!overBound.ok);
        QCOMPARE(overBound.reason, TravelRouteReason::RouteTooLong);
        QVERIFY(overBound.steps.isEmpty());
    }

    void mutationsAdvanceTheGenerationAndInvalidateEarlierRoutes() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1)).accepted);
        QVERIFY(graph.addRoom(room(2)).accepted);
        QVERIFY(graph.addEdge(edge(1, 2)).accepted);

        const TravelRouteResult before = graph.planRoute(1, 2);
        QVERIFY(before.ok);
        QCOMPARE(before.generation, graph.generation());

        QVERIFY(graph.addRoom(room(3)).accepted);
        QVERIFY(before.generation != graph.generation());

        const TravelRouteResult after = graph.planRoute(1, 2);
        QVERIFY(after.ok);
        QCOMPARE(after.generation, graph.generation());
        QVERIFY(after.generation > before.generation);
    }

    // Distance-ranked destination search: reachable before unreachable,
    // curated tag matches before title-substring matches, then cost, then
    // room ID; truncation is reported, never silent.
    void searchesDestinationsRankedByClassAndDistance() {
        TravelGraph graph;
        QVERIFY(graph.addRoom(room(1, QStringLiteral("Town Green"))).accepted);
        QVERIFY(graph.addRoom(room(2, QStringLiteral("Teller Row"),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(3, QStringLiteral("Far Vault"),
                                   {QStringLiteral("Bank")})).accepted);
        QVERIFY(graph.addRoom(
            room(4, QStringLiteral("First Provincial Bank Lobby"))).accepted);
        QVERIFY(graph.addRoom(room(5, QStringLiteral("Island Vault"),
                                   {QStringLiteral("bank")})).accepted);
        QVERIFY(graph.addRoom(room(6, QStringLiteral("Weaponsmith"))).accepted);
        TravelRoom described = room(7, QStringLiteral("Quiet Corner"));
        described.descriptions = QStringList()
            << QStringLiteral("Locals trade rumors about the bank's vault.");
        QVERIFY(graph.addRoom(described).accepted);
        TravelRoom variantTitled = room(8, QStringLiteral("Plain Alley"));
        variantTitled.extraTitles =
            QStringList() << QStringLiteral("Bank Alley (night)");
        QVERIFY(graph.addRoom(variantTitled).accepted);
        QVERIFY(graph.addEdge(edge(1, 4, goAction(), 50)).accepted);
        QVERIFY(graph.addEdge(edge(1, 2, goAction(), 100)).accepted);
        QVERIFY(graph.addEdge(edge(2, 3, goAction(), 400)).accepted);
        QVERIFY(graph.addEdge(edge(1, 6, goAction(), 10)).accepted);
        QVERIFY(graph.addEdge(edge(1, 7, goAction(), 5)).accepted);
        QVERIFY(graph.addEdge(edge(1, 8, goAction(), 60)).accepted);
        // Room 5 has no inbound edge and stays unreachable.

        const TravelSearchResult result =
            graph.searchDestinations(QStringLiteral("bank"), 1, 10);
        QVERIFY(result.ok);
        QCOMPARE(result.reason, TravelSearchReason::Matched);
        QCOMPARE(result.totalMatchCount, 6);
        QCOMPARE(result.candidates.size(), 6);
        QCOMPARE(result.candidates.at(0).roomId, qint64(2));
        QCOMPARE(result.candidates.at(0).matchedTag, QStringLiteral("bank"));
        QCOMPARE(result.candidates.at(0).totalCostMs, qint64(100));
        QCOMPARE(result.candidates.at(0).stepCount, 1);
        QCOMPARE(result.candidates.at(1).roomId, qint64(3));
        QCOMPARE(result.candidates.at(1).matchedTag, QStringLiteral("Bank"));
        QCOMPARE(result.candidates.at(1).totalCostMs, qint64(500));
        QCOMPARE(result.candidates.at(1).stepCount, 2);
        // The cheaper title-only match still ranks after curated tags;
        // an extra-title variant counts as a title match.
        QCOMPARE(result.candidates.at(2).roomId, qint64(4));
        QVERIFY(result.candidates.at(2).matchedTag.isEmpty());
        QCOMPARE(result.candidates.at(2).matchKind,
                 GrayEngine::TravelSearchMatchKind::Title);
        QCOMPARE(result.candidates.at(2).totalCostMs, qint64(50));
        QCOMPARE(result.candidates.at(3).roomId, qint64(8));
        QCOMPARE(result.candidates.at(3).matchKind,
                 GrayEngine::TravelSearchMatchKind::Title);
        // Description matches are the lowest class even when nearest.
        QCOMPARE(result.candidates.at(4).roomId, qint64(7));
        QCOMPARE(result.candidates.at(4).matchKind,
                 GrayEngine::TravelSearchMatchKind::Description);
        QCOMPARE(result.candidates.at(4).totalCostMs, qint64(5));
        QCOMPARE(result.candidates.at(5).roomId, qint64(5));
        QVERIFY(!result.candidates.at(5).reachable);
        QCOMPARE(result.candidates.at(5).totalCostMs, qint64(-1));
        QCOMPARE(result.candidates.at(5).stepCount, -1);

        const TravelSearchResult limited =
            graph.searchDestinations(QStringLiteral("bank"), 1, 2);
        QCOMPARE(limited.candidates.size(), 2);
        QCOMPARE(limited.totalMatchCount, 6);

        const TravelSearchResult byTitle =
            graph.searchDestinations(QStringLiteral("weapon"), 1, 10);
        QVERIFY(byTitle.ok);
        QCOMPARE(byTitle.candidates.size(), 1);
        QCOMPARE(byTitle.candidates.at(0).roomId, qint64(6));

        QCOMPARE(graph.searchDestinations(QStringLiteral("   "), 1, 10).reason,
                 TravelSearchReason::InvalidRequest);
        QCOMPARE(graph.searchDestinations(QStringLiteral("bank"), 1, 0).reason,
                 TravelSearchReason::InvalidRequest);
        QCOMPARE(graph.searchDestinations(QStringLiteral("bank"), 99, 10).reason,
                 TravelSearchReason::UnknownStartRoom);
        QCOMPARE(graph.searchDestinations(QStringLiteral("zzz"), 1, 10).reason,
                 TravelSearchReason::NoMatches);
    }
};

QTEST_APPLESS_MAIN(EngineTravelGraphTest)

#include "tst_engine_travel_graph.moc"
