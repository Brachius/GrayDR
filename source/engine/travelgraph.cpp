#include "travelgraph.h"

#include <QChar>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <set>
#include <utility>

namespace GrayEngine {

namespace {

bool withinUtf8Bytes(const QString& value, int maximumBytes)
{
    return value.toUtf8().size() <= maximumBytes;
}

bool withinDirectionRange(TravelDirection direction)
{
    switch (direction) {
    case TravelDirection::North:
    case TravelDirection::South:
    case TravelDirection::East:
    case TravelDirection::West:
    case TravelDirection::Northeast:
    case TravelDirection::Northwest:
    case TravelDirection::Southeast:
    case TravelDirection::Southwest:
    case TravelDirection::Up:
    case TravelDirection::Down:
    case TravelDirection::Out:
    case TravelDirection::Aft:
    case TravelDirection::Forward:
    case TravelDirection::Port:
    case TravelDirection::Starboard:
        return true;
    }
    return false;
}

bool withinProvenanceRange(TravelCostProvenance provenance)
{
    switch (provenance) {
    case TravelCostProvenance::Unknown:
    case TravelCostProvenance::Estimated:
    case TravelCostProvenance::Measured:
        return true;
    }
    return false;
}

// Compound steps may not themselves be Compound: the legacy semicolon forms
// this models are always a flat sequence, and disallowing nesting keeps
// validation, storage, and any future executor bounded and simple.
bool isValidAction(const TravelAction& action, bool allowCompound = true)
{
    switch (action.kind) {
    case TravelActionKind::Unspecified:
        return false;
    case TravelActionKind::Direction:
        return withinDirectionRange(action.direction);
    case TravelActionKind::Go:
    case TravelActionKind::Climb:
    case TravelActionKind::Say:
    case TravelActionKind::Interact:
        return !action.text.isEmpty() &&
                withinUtf8Bytes(action.text, TravelAction::maximumTextUtf8Bytes());
    case TravelActionKind::Wait:
        return action.waitMs >= 0 && action.waitMs <= TravelAction::maximumWaitMs();
    case TravelActionKind::Unsupported:
        return withinUtf8Bytes(action.text, TravelAction::maximumTextUtf8Bytes());
    case TravelActionKind::Procedure:
        return !action.text.isEmpty() &&
                withinUtf8Bytes(action.text, TravelAction::maximumTextUtf8Bytes());
    case TravelActionKind::Compound: {
        if (!allowCompound)
            return false;
        if (action.steps.isEmpty() ||
                action.steps.size() > TravelAction::maximumCompoundSteps())
            return false;
        for (const TravelAction& step : action.steps) {
            if (!isValidAction(step, /*allowCompound=*/false))
                return false;
        }
        return true;
    }
    }
    return false;
}

// Quarantined actions are evidence, not routes: they stay in the graph
// for diagnostics, but no planner may cross one the executor will refuse
// (caught live 2026-08-13 â€” planRoute happily planned through benched
// edges and start failed with route_not_executable).
bool edgeIsRoutable(const TravelAction& action)
{
    if (action.kind == TravelActionKind::Unsupported)
        return false;
    if (action.kind == TravelActionKind::Compound) {
        for (const TravelAction& step : action.steps) {
            if (step.kind == TravelActionKind::Unsupported)
                return false;
        }
    }
    return true;
}

} // namespace

bool TravelGraph::conditionsSatisfied(
    const QList<TravelCondition>& conditions,
    const QHash<QString, QString>* travelerFacts)
{
    if (conditions.isEmpty())
        return true;
    if (travelerFacts == nullptr)
        return false;
    for (const TravelCondition& condition : conditions) {
        const auto fact = travelerFacts->constFind(condition.key);
        if (fact == travelerFacts->constEnd())
            return false;
        switch (condition.kind) {
        case TravelConditionKind::FactEquals:
            if (fact.value().compare(condition.value,
                                     Qt::CaseInsensitive) != 0)
                return false;
            break;
        case TravelConditionKind::FactAtLeast: {
            bool factParsed = false;
            bool valueParsed = false;
            const qint64 factNumber = fact.value().toLongLong(&factParsed);
            const qint64 required = condition.value.toLongLong(&valueParsed);
            if (!factParsed || !valueParsed || factNumber < required)
                return false;
            break;
        }
        }
    }
    return true;
}

TravelMutationResult TravelGraph::accept()
{
    ++generation_;
    TravelMutationResult result;
    result.accepted = true;
    result.reason = TravelGraphReason::Accepted;
    result.generation = generation_;
    return result;
}

TravelMutationResult TravelGraph::reject(TravelGraphReason reason) const
{
    TravelMutationResult result;
    result.accepted = false;
    result.reason = reason;
    result.generation = generation_;
    return result;
}

TravelMutationResult TravelGraph::addRoom(const TravelRoom& room)
{
    if (room.roomId < 0)
        return reject(TravelGraphReason::InvalidRoom);
    if (!withinUtf8Bytes(room.title, maximumTitleUtf8Bytes()))
        return reject(TravelGraphReason::InvalidRoom);
    if (room.extraTitles.size() > maximumTitleVariantsPerRoom())
        return reject(TravelGraphReason::InvalidRoom);
    for (int index = 0; index < room.extraTitles.size(); ++index) {
        const QString& title = room.extraTitles.at(index);
        if (title.isEmpty() || !withinUtf8Bytes(title, maximumTitleUtf8Bytes()))
            return reject(TravelGraphReason::InvalidRoom);
        if (room.extraTitles.indexOf(title) != index)
            return reject(TravelGraphReason::InvalidRoom);
    }
    if (room.descriptions.size() > maximumDescriptionsPerRoom())
        return reject(TravelGraphReason::InvalidRoom);
    for (int index = 0; index < room.descriptions.size(); ++index) {
        const QString& description = room.descriptions.at(index);
        if (description.isEmpty()
            || !withinUtf8Bytes(description, maximumDescriptionUtf8Bytes()))
            return reject(TravelGraphReason::InvalidRoom);
        if (room.descriptions.indexOf(description) != index)
            return reject(TravelGraphReason::InvalidRoom);
    }
    if (room.tags.size() > maximumTagsPerRoom())
        return reject(TravelGraphReason::InvalidRoom);
    for (int index = 0; index < room.tags.size(); ++index) {
        const QString& tag = room.tags.at(index);
        if (tag.isEmpty() || !withinUtf8Bytes(tag, maximumTagUtf8Bytes()))
            return reject(TravelGraphReason::InvalidRoom);
        if (room.tags.indexOf(tag) != index)
            return reject(TravelGraphReason::InvalidRoom);
    }
    if (rooms_.contains(room.roomId))
        return reject(TravelGraphReason::DuplicateRoom);
    if (rooms_.size() >= maximumRoomCount())
        return reject(TravelGraphReason::RoomCapacity);

    rooms_.insert(room.roomId, room);
    for (const QString& tag : room.tags) {
        QList<qint64>& taggedRooms = roomsByTag_[tag];
        const auto position = std::lower_bound(
            taggedRooms.begin(), taggedRooms.end(), room.roomId);
        taggedRooms.insert(position, room.roomId);
    }
    return accept();
}

TravelMutationResult TravelGraph::addEdge(const TravelEdge& edge)
{
    if (edge.fromRoomId < 0 || edge.toRoomId < 0)
        return reject(TravelGraphReason::InvalidEdge);
    if (edge.cost.ms < 0 || edge.cost.ms > maximumEdgeCostMs())
        return reject(TravelGraphReason::InvalidEdge);
    if (!withinProvenanceRange(edge.cost.provenance))
        return reject(TravelGraphReason::InvalidEdge);
    if (!isValidAction(edge.action))
        return reject(TravelGraphReason::InvalidEdge);
    if (edge.conditions.size() > maximumConditionsPerEdge())
        return reject(TravelGraphReason::InvalidEdge);
    for (const TravelCondition& condition : edge.conditions) {
        if (condition.key.isEmpty()
            || !withinUtf8Bytes(condition.key, maximumConditionTextUtf8Bytes())
            || condition.value.isEmpty()
            || !withinUtf8Bytes(condition.value,
                                maximumConditionTextUtf8Bytes()))
            return reject(TravelGraphReason::InvalidEdge);
        if (condition.kind == TravelConditionKind::FactAtLeast) {
            bool parsed = false;
            condition.value.toLongLong(&parsed);
            if (!parsed)
                return reject(TravelGraphReason::InvalidEdge);
        }
    }
    if (!rooms_.contains(edge.fromRoomId))
        return reject(TravelGraphReason::UnknownSourceRoom);
    if (!rooms_.contains(edge.toRoomId))
        return reject(TravelGraphReason::UnknownDestinationRoom);

    QMap<qint64, TravelEdge>& outgoing = edgesByRoom_[edge.fromRoomId];
    if (outgoing.contains(edge.toRoomId))
        return reject(TravelGraphReason::DuplicateEdge);
    if (outgoing.size() >= maximumEdgesPerRoom())
        return reject(TravelGraphReason::OutDegreeCapacity);
    if (edgeCount_ >= maximumEdgeCount())
        return reject(TravelGraphReason::EdgeCapacity);

    outgoing.insert(edge.toRoomId, edge);
    ++edgeCount_;
    return accept();
}

bool TravelGraph::containsRoom(qint64 roomId) const
{
    return rooms_.contains(roomId);
}

TravelRoom TravelGraph::room(qint64 roomId) const
{
    return rooms_.value(roomId);
}

QList<TravelEdge> TravelGraph::edgesFrom(qint64 roomId) const
{
    return edgesByRoom_.value(roomId).values();
}

TravelDestinationResult TravelGraph::resolveRoom(qint64 roomId) const
{
    TravelDestinationResult result;
    result.generation = generation_;
    if (roomId < 0) {
        result.reason = TravelDestinationReason::InvalidRequest;
        return result;
    }
    if (!rooms_.contains(roomId)) {
        result.reason = TravelDestinationReason::UnknownRoom;
        return result;
    }
    result.resolved = true;
    result.reason = TravelDestinationReason::Resolved;
    result.roomId = roomId;
    return result;
}

TravelDestinationResult TravelGraph::resolveTag(const QString& tag) const
{
    TravelDestinationResult result;
    result.generation = generation_;
    if (tag.isEmpty() || !withinUtf8Bytes(tag, maximumTagUtf8Bytes())) {
        result.reason = TravelDestinationReason::InvalidRequest;
        return result;
    }
    const QList<qint64> taggedRooms = roomsByTag_.value(tag);
    if (taggedRooms.isEmpty()) {
        result.reason = TravelDestinationReason::UnknownTag;
        return result;
    }
    if (taggedRooms.size() == 1) {
        result.resolved = true;
        result.reason = TravelDestinationReason::Resolved;
        result.roomId = taggedRooms.first();
        return result;
    }
    result.reason = TravelDestinationReason::AmbiguousTag;
    result.totalCandidateCount = taggedRooms.size();
    const int bounded = qMin(taggedRooms.size(),
                             maximumDestinationCandidates());
    result.candidateRoomIds = taggedRooms.mid(0, bounded);
    return result;
}

TravelRouteResult TravelGraph::planRoute(
    qint64 fromRoomId, qint64 toRoomId,
    const std::function<bool()>& shouldCancel,
    const QHash<QString, QString>* travelerFacts,
    const QSet<QPair<qint64, qint64>>* excludedEdges) const
{
    TravelRouteResult result;
    result.generation = generation_;
    if (fromRoomId < 0 || toRoomId < 0) {
        result.reason = TravelRouteReason::InvalidRequest;
        return result;
    }
    if (!rooms_.contains(fromRoomId)) {
        result.reason = TravelRouteReason::UnknownStartRoom;
        return result;
    }
    if (!rooms_.contains(toRoomId)) {
        result.reason = TravelRouteReason::UnknownDestinationRoom;
        return result;
    }
    if (fromRoomId == toRoomId) {
        result.ok = true;
        result.reason = TravelRouteReason::AlreadyAtDestination;
        return result;
    }

    struct Predecessor {
        qint64 roomId = -1;
        TravelEdge edge;
    };
    QMap<qint64, qint64> costs;
    QMap<qint64, Predecessor> predecessors;
    QSet<qint64> finalized;
    std::set<std::pair<qint64, qint64>> frontier;
    costs.insert(fromRoomId, 0);
    frontier.insert(std::make_pair(qint64(0), fromRoomId));

    while (!frontier.empty()) {
        if (shouldCancel && shouldCancel()) {
            result.reason = TravelRouteReason::Cancelled;
            return result;
        }
        const std::pair<qint64, qint64> current = *frontier.begin();
        frontier.erase(frontier.begin());
        const qint64 currentCost = current.first;
        const qint64 currentRoom = current.second;
        finalized.insert(currentRoom);
        if (currentRoom == toRoomId)
            break;

        const QMap<qint64, TravelEdge> outgoing =
            edgesByRoom_.value(currentRoom);
        for (auto it = outgoing.constBegin(); it != outgoing.constEnd(); ++it) {
            const TravelEdge& edge = it.value();
            if (!edgeIsRoutable(edge.action))
                continue;
            if (!conditionsSatisfied(edge.conditions, travelerFacts))
                continue;
            if (excludedEdges != nullptr &&
                excludedEdges->contains(
                    qMakePair(edge.fromRoomId, edge.toRoomId)))
                continue;
            if (finalized.contains(edge.toRoomId))
                continue;
            // Synthetic rooms cannot be verified live (their game rooms
            // answer with uids the pack never recorded), so every hop
            // through one risks a drift-then-desync replan. Prefer
            // verifiable streets when a real-uid parallel exists
            // (Riverhaven, live 2026-08-15); the penalty is plan-time
            // only and never stored.
            // Must match kSyntheticKeyFlag in travelpackbuilder.cpp.
            const qint64 syntheticPenaltyMs =
                (edge.toRoomId & (qint64(1) << 52)) != 0 ? 3000 : 0;
            const qint64 nextCost =
                currentCost + edge.cost.ms + syntheticPenaltyMs;
            const auto knownCost = costs.constFind(edge.toRoomId);
            if (knownCost == costs.constEnd() || nextCost < knownCost.value()) {
                if (knownCost != costs.constEnd())
                    frontier.erase(std::make_pair(knownCost.value(),
                                                  edge.toRoomId));
                costs.insert(edge.toRoomId, nextCost);
                Predecessor predecessor;
                predecessor.roomId = currentRoom;
                predecessor.edge = edge;
                predecessors.insert(edge.toRoomId, predecessor);
                frontier.insert(std::make_pair(nextCost, edge.toRoomId));
            } else if (nextCost == knownCost.value() &&
                       currentRoom < predecessors.value(edge.toRoomId).roomId) {
                Predecessor predecessor;
                predecessor.roomId = currentRoom;
                predecessor.edge = edge;
                predecessors.insert(edge.toRoomId, predecessor);
            }
        }
    }

    const auto destinationCost = costs.constFind(toRoomId);
    if (destinationCost == costs.constEnd()) {
        result.reason = TravelRouteReason::Unreachable;
        return result;
    }

    QList<TravelRouteStep> steps;
    qint64 cursor = toRoomId;
    while (cursor != fromRoomId) {
        const Predecessor predecessor = predecessors.value(cursor);
        if (steps.size() >= maximumRouteSteps()) {
            result.reason = TravelRouteReason::RouteTooLong;
            return result;
        }
        TravelRouteStep step;
        step.fromRoomId = predecessor.roomId;
        step.toRoomId = cursor;
        step.action = predecessor.edge.action;
        step.cost = predecessor.edge.cost;
        steps.prepend(step);
        cursor = predecessor.roomId;
    }

    result.ok = true;
    result.reason = TravelRouteReason::RouteFound;
    result.totalCostMs = destinationCost.value();
    result.steps = steps;
    return result;
}

TravelSearchResult TravelGraph::searchDestinations(
    const QString& text, qint64 fromRoomId, int limit,
    const std::function<bool()>& shouldCancel,
    const QHash<QString, QString>* travelerFacts,
    const QSet<QPair<qint64, qint64>>* excludedEdges) const
{
    TravelSearchResult result;
    result.generation = generation_;
    const QString needle = text.trimmed();
    if (needle.isEmpty()
        || needle.toUtf8().size() > maximumSearchTextUtf8Bytes()
        || limit < 1) {
        result.reason = TravelSearchReason::InvalidRequest;
        return result;
    }
    const int boundedLimit = qMin(limit, maximumSearchResults());
    if (fromRoomId < 0 || !rooms_.contains(fromRoomId)) {
        result.reason = TravelSearchReason::UnknownStartRoom;
        return result;
    }

    // One full lowest-cost sweep prices every room; equal-cost ties keep
    // the smaller predecessor like planRoute so step counts stay
    // deterministic.
    QMap<qint64, qint64> costs;
    QMap<qint64, int> stepCounts;
    QMap<qint64, qint64> predecessorRooms;
    QSet<qint64> finalized;
    std::set<std::pair<qint64, qint64>> frontier;
    costs.insert(fromRoomId, 0);
    stepCounts.insert(fromRoomId, 0);
    frontier.insert(std::make_pair(qint64(0), fromRoomId));
    while (!frontier.empty()) {
        if (shouldCancel && shouldCancel()) {
            result.reason = TravelSearchReason::Cancelled;
            return result;
        }
        const std::pair<qint64, qint64> current = *frontier.begin();
        frontier.erase(frontier.begin());
        finalized.insert(current.second);
        const QMap<qint64, TravelEdge> outgoing =
            edgesByRoom_.value(current.second);
        for (auto it = outgoing.constBegin(); it != outgoing.constEnd(); ++it) {
            const TravelEdge& edge = it.value();
            if (!edgeIsRoutable(edge.action))
                continue;
            if (!conditionsSatisfied(edge.conditions, travelerFacts))
                continue;
            if (excludedEdges != nullptr &&
                excludedEdges->contains(
                    qMakePair(edge.fromRoomId, edge.toRoomId)))
                continue;
            if (finalized.contains(edge.toRoomId))
                continue;
            const qint64 nextCost = current.first + edge.cost.ms;
            const auto knownCost = costs.constFind(edge.toRoomId);
            if (knownCost == costs.constEnd() || nextCost < knownCost.value()) {
                if (knownCost != costs.constEnd())
                    frontier.erase(std::make_pair(knownCost.value(),
                                                  edge.toRoomId));
                costs.insert(edge.toRoomId, nextCost);
                stepCounts.insert(edge.toRoomId,
                                  stepCounts.value(current.second) + 1);
                predecessorRooms.insert(edge.toRoomId, current.second);
                frontier.insert(std::make_pair(nextCost, edge.toRoomId));
            } else if (nextCost == knownCost.value()
                       && current.second
                              < predecessorRooms.value(edge.toRoomId)) {
                predecessorRooms.insert(edge.toRoomId, current.second);
                stepCounts.insert(edge.toRoomId,
                                  stepCounts.value(current.second) + 1);
            }
        }
    }

    QList<TravelSearchCandidate> matches;
    for (auto it = rooms_.constBegin(); it != rooms_.constEnd(); ++it) {
        const TravelRoom& room = it.value();
        QString matchedTag;
        for (const QString& tag : room.tags) {
            if (tag.compare(needle, Qt::CaseInsensitive) == 0) {
                matchedTag = tag;
                break;
            }
        }
        bool titleMatch = room.title.contains(needle, Qt::CaseInsensitive);
        if (!titleMatch) {
            for (const QString& title : room.extraTitles) {
                if (title.contains(needle, Qt::CaseInsensitive)) {
                    titleMatch = true;
                    break;
                }
            }
        }
        bool descriptionMatch = false;
        if (matchedTag.isEmpty() && !titleMatch) {
            for (const QString& description : room.descriptions) {
                if (description.contains(needle, Qt::CaseInsensitive)) {
                    descriptionMatch = true;
                    break;
                }
            }
            if (!descriptionMatch)
                continue;
        }
        TravelSearchCandidate candidate;
        candidate.roomId = room.roomId;
        candidate.title = room.title;
        candidate.matchedTag = matchedTag;
        candidate.matchKind = !matchedTag.isEmpty()
            ? TravelSearchMatchKind::Tag
            : (titleMatch ? TravelSearchMatchKind::Title
                          : TravelSearchMatchKind::Description);
        const auto cost = costs.constFind(room.roomId);
        if (cost != costs.constEnd()) {
            candidate.reachable = true;
            candidate.totalCostMs = cost.value();
            candidate.stepCount = stepCounts.value(room.roomId);
        }
        matches.append(candidate);
    }

    std::stable_sort(matches.begin(), matches.end(),
                     [](const TravelSearchCandidate& left,
                        const TravelSearchCandidate& right) {
        if (left.reachable != right.reachable)
            return left.reachable;
        if (left.matchKind != right.matchKind)
            return static_cast<int>(left.matchKind)
                   < static_cast<int>(right.matchKind);
        if (left.reachable && left.totalCostMs != right.totalCostMs)
            return left.totalCostMs < right.totalCostMs;
        return left.roomId < right.roomId;
    });

    result.totalMatchCount = matches.size();
    while (matches.size() > boundedLimit)
        matches.removeLast();
    result.candidates = matches;
    result.ok = !matches.isEmpty();
    result.reason = matches.isEmpty() ? TravelSearchReason::NoMatches
                                      : TravelSearchReason::Matched;
    return result;
}

namespace {
const qint64 kEventRoomFlags = (qint64(1) << 52) | (qint64(1) << 51);
const qint64 kEventNumberMask = (qint64(1) << 24) - 1;
} // namespace

qint64 eventRoomKey(QChar letter, int number)
{
    return kEventRoomFlags | (qint64(letter.toLower().unicode()) << 24) |
           (qint64(number) & kEventNumberMask);
}

bool eventRoomName(qint64 key, QString *name)
{
    if ((key & kEventRoomFlags) != kEventRoomFlags)
        return false;
    const qint64 letter = (key & ~kEventRoomFlags) >> 24;
    const qint64 number = key & kEventNumberMask;
    if (letter < 'a' || letter > 'z' || number <= 0)
        return false;
    if (name != nullptr)
        *name = QString(QChar(static_cast<ushort>(letter))) + QString::number(number);
    return true;
}

bool eventRoomKeyFromName(const QString &name, qint64 *key)
{
    static const QRegularExpression pattern(QStringLiteral("\\A([a-zA-Z])([1-9]\\d{0,6})\\z"));
    const QRegularExpressionMatch match = pattern.match(name.trimmed());
    if (!match.hasMatch())
        return false;
    const int number = match.captured(2).toInt();
    if (number > kEventNumberMask)
        return false;
    if (key != nullptr)
        *key = eventRoomKey(match.captured(1).at(0), number);
    return true;
}

QString roomLabel(qint64 key)
{
    QString name;
    return eventRoomName(key, &name) ? name : QString::number(key);
}

QString eventRoomIdentity(const QString &title, const QString &description)
{
    static const QRegularExpression leading(QStringLiteral("\\A\\[+"));
    static const QRegularExpression trailing(
            QStringLiteral("\\]*\\s*(?:\\([^)]*\\))?\\s*\\z"));
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    // Only the FIRST sentence of the description: the game rewrites later
    // sentences now and then (Andreshlew East Dock 2026-11-01: "by a couple
    // of still unmended holes..." became "a hole in the dock..."), and
    // one changed word must not make a room unknown.
    static const QRegularExpression sentenceEnd(QStringLiteral("[.!?](?=\\s|$)"));
    QString cleanTitle = title;
    cleanTitle.remove(leading);
    cleanTitle.remove(trailing);
    QString cleanDescription = description;
    cleanDescription = cleanDescription.replace(spaces, QStringLiteral(" ")).trimmed();
    const QRegularExpressionMatch end = sentenceEnd.match(cleanDescription);
    if (end.hasMatch())
        cleanDescription = cleanDescription.left(end.capturedEnd());
    return cleanTitle.replace(spaces, QStringLiteral(" ")).trimmed() + QLatin1Char('\n') +
           cleanDescription;
}

} // namespace GrayEngine
