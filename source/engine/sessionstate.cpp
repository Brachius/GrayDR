#include "sessionstate.h"

#include <QDateTime>
#include <QMap>
#include <QRegularExpression>
#include <QtGlobal>

#include <cmath>
#include <algorithm>
#include <limits>
#include <utility>

#include "clockdebug.h"
#include "skillstateparser.h"

namespace GrayEngine {

namespace {

void observe(DomainMetadata* metadata, qint64 sequence, QString provenance,
             bool complete) {
    metadata->schemaVersion = DomainStateSchemaVersion;
    metadata->sourceSequence = sequence;
    metadata->provenance = provenance.isEmpty() ? QStringLiteral("parser") : std::move(provenance);
    metadata->complete = complete;
}

void touchParser(DomainMetadata* metadata) {
    if (metadata->provenance == QStringLiteral("unobserved"))
        metadata->provenance = QStringLiteral("parser");
}

ItemCollectionRecord collection(QString kind, const QStringList& values) {
    ItemCollectionRecord result;
    result.kind = std::move(kind);
    touchParser(&result.metadata);
    result.metadata.complete = true;
    bool wornItems = false;
    bool sawItem = false;
    QMap<int, QString> parentsByDepth;
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression command(
        QStringLiteral("<span\\s+class=\"link\"\\s+cmd=\"([^\"]*)\""));
    static const QRegularExpression ids(QStringLiteral("#(\\d+)"));
    for (const QString& value : values) {
        QString plain = value;
        plain.remove(tags);
        plain.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
        plain.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        plain.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
        plain.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
        plain.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
        int spaces = 0;
        while (spaces < plain.size() && plain.at(spaces).isSpace()) ++spaces;
        const int depth = spaces / 3;
        QString displayName = plain.trimmed();
        if (displayName.startsWith(QStringLiteral("- ")))
            displayName.remove(0, 2);
        if (displayName.isEmpty()) continue;
        if (!sawItem && result.kind == QStringLiteral("inventory")
                && displayName == QStringLiteral("Your worn items are:")) {
            wornItems = true;
            continue;
        }
        if (!sawItem && result.kind == QStringLiteral("container")
                && displayName.startsWith(QStringLiteral("In the "))
                && displayName.endsWith(QLatin1Char(':'))) {
            continue;
        }

        ItemRecord item;
        item.displayName = displayName;
        item.metadata.provenance = QStringLiteral("parser");
        item.depth = depth;
        item.depthKnown = true;
        const QRegularExpressionMatch commandMatch = command.match(value);
        if (commandMatch.hasMatch()) {
            item.retrievalCommand = commandMatch.captured(1);
            item.retrievalCommand.replace(QStringLiteral("&quot;"),
                                          QStringLiteral("\""));
            item.retrievalCommand.replace(QStringLiteral("&amp;"),
                                          QStringLiteral("&"));
            item.retrievalCommandKnown = true;
            QRegularExpressionMatchIterator idMatches =
                ids.globalMatch(item.retrievalCommand);
            QStringList observedIds;
            while (idMatches.hasNext())
                observedIds.append(idMatches.next().captured(1));
            if (!observedIds.isEmpty()) {
                item.observedId = observedIds.first();
                item.observedIdKnown = true;
                item.quantity = 1;
                item.quantityKnown = true;
            }
            if (observedIds.size() > 1) {
                item.parentObservedId = observedIds.at(1);
                item.parentObservedIdKnown = true;
            }
            if (item.retrievalCommand.startsWith(
                    QStringLiteral("remove "), Qt::CaseInsensitive)) {
                item.worn = true;
                item.wornKnown = true;
            }
        }
        if (!item.parentObservedIdKnown && depth > 0
                && parentsByDepth.contains(depth - 1)) {
            item.parentObservedId = parentsByDepth.value(depth - 1);
            item.parentObservedIdKnown = !item.parentObservedId.isEmpty();
        }
        if (item.observedIdKnown) {
            parentsByDepth.insert(depth, item.observedId);
            for (auto it = parentsByDepth.begin(); it != parentsByDepth.end();) {
                if (it.key() > depth) it = parentsByDepth.erase(it);
                else ++it;
            }
        }
        item.closed = displayName.endsWith(QStringLiteral("(closed)"),
                                           Qt::CaseInsensitive);
        item.closedKnown = item.observedIdKnown || item.retrievalCommandKnown;
        item.metadata.complete = item.observedIdKnown;
        if (wornItems) {
            item.worn = true;
            item.wornKnown = true;
        }
        result.items.append(item);
        sawItem = true;
    }
    return result;
}

QString normalizedSkillName(const QString& name) {
    return name.toCaseFolded();
}

} // namespace

SessionState::SessionState() {
    inventory_.kind = QStringLiteral("inventory");
    container_.kind = QStringLiteral("container");
}

void SessionState::setPromptVisible(bool visible) {
    promptVisible_ = visible;
}

bool SessionState::promptVisible() const {
    return promptVisible_;
}

void SessionState::setVital(QString id, QString value) {
    VitalRecord record = vitals_.value(id);
    record.id = id;
    record.value = std::move(value);
    bool numericValueKnown = false;
    const double numericValue = record.value.toDouble(&numericValueKnown);
    record.numericValueKnown = numericValueKnown && std::isfinite(numericValue);
    record.numericValue = record.numericValueKnown ? numericValue : 0.0;
    touchParser(&record.metadata);
    record.metadata.complete = true;
    vitals_.insert(std::move(id), std::move(record));
}

QString SessionState::vital(QString id) const {
    return vitals_.value(id).value;
}

QHash<QString, QString> SessionState::vitals() const {
    QHash<QString, QString> result;
    for (auto iterator = vitals_.constBegin(); iterator != vitals_.constEnd(); ++iterator)
        result.insert(iterator.key(), iterator.value().value);
    return result;
}

void SessionState::setRoundtime(int milliseconds) {
    const qint64 localNowMs = QDateTime::currentMSecsSinceEpoch();
    roundtimeAnchorLocalMs_ = milliseconds > 0 ? localNowMs + milliseconds : 0;
    roundtimeEstimateServerMs_ = 0;
    pendingRoundtimeEndSeconds_ = 0;
    pendingRoundtimeIngress_ = 0;
    roundtimeAnchorIngress_ = 0;
    printedRoundtimeIngress_ = 0;
}

void SessionState::setRoundtimeEndpoint(qint64 epochSeconds, qint64 ingressSequence) {
    if (epochSeconds <= 0) {
        roundtimeEstimateServerMs_ = 0;
        roundtimeAnchorLocalMs_ = 0;
        pendingRoundtimeEndSeconds_ = 0;
        pendingRoundtimeIngress_ = 0;
        roundtimeAnchorIngress_ = 0;
        printedRoundtimeIngress_ = 0;
        return;
    }
    const qint64 localNowMs = QDateTime::currentMSecsSinceEpoch();
    // Server-clock estimate until the tag's own prompt anchors it (the live
    // GUI path always anchors, same packet). A later tag may extend an
    // active roundtime; an older endpoint must not shorten it if delayed
    // input is ever delivered out of order.
    const qint64 endpointServerMs = epochSeconds * 1000;
    if (endpointServerMs > roundtimeEstimateServerMs_)
        roundtimeEstimateServerMs_ = endpointServerMs;
    pendingRoundtimeEndSeconds_ = epochSeconds;
    pendingRoundtimeIngress_ = ingressSequence > 0 ? ingressSequence : 0;
    ClockDebug::log("rt-end", QStringLiteral(
        "end=%1 remaining=%2ms est=%3 offset=%4ms packet=%5")
        .arg(epochSeconds).arg(roundtimeWithSafetyAt(localNowMs, 0))
        .arg(ClockDebug::serverStamp(localNowMs + serverTimeOffsetMs_))
        .arg(serverTimeOffsetMs_).arg(ingressSequence));
}

void SessionState::observeServerTime(qint64 epochSeconds) {
    observeServerTime(epochSeconds, QDateTime::currentMSecsSinceEpoch(), 0);
}

void SessionState::observeServerTime(qint64 epochSeconds, qint64 localNowMs) {
    observeServerTime(epochSeconds, localNowMs, 0);
}

void SessionState::observeServerTime(qint64 epochSeconds, qint64 localNowMs,
                                     qint64 ingressSequence) {
    if (epochSeconds <= 0 || localNowMs <= 0)
        return;
    serverTimeObserved_ = true;

    // The roundTime tag's own prompt just arrived; anchor the end on its
    // LOCAL arrival so no server-clock guess is needed. The roundtime ends
    // in second `tag`, so the whole seconds from this prompt's second to the
    // END of the tag second is (tag - stamp + 1): the +1 is the truncated
    // second the tag hides, not a safety margin (Dehaka 2026-09-17: tag 845,
    // prompt 841, true end ~845.5, so a 5s wait, never 4). Never early,
    // over-waits under a second.
    // The packet's printed count already anchored: the seconds arithmetic
    // is not needed (and its +1 would be wrong; 2026-09-20).
    if (pendingRoundtimeEndSeconds_ > 0 && pendingRoundtimeIngress_ > 0
            && ingressSequence == pendingRoundtimeIngress_
            && printedRoundtimeIngress_ != ingressSequence) {
        const qint64 durationMs =
            (qMax<qint64>(0, pendingRoundtimeEndSeconds_ - epochSeconds) + 1) * 1000;
        const qint64 estimateRemainingMs =
            roundtimeEstimateServerMs_ - (localNowMs + serverTimeOffsetMs_);
        roundtimeAnchorLocalMs_ = localNowMs + durationMs;
        roundtimeAnchorIngress_ = ingressSequence;
        roundtimeEstimateServerMs_ = 0;
        ClockDebug::log("anchor", QStringLiteral(
            "end=%1 stamp=%2 duration=%3ms remaining=%4ms estimate-was=%5ms packet=%6")
            .arg(pendingRoundtimeEndSeconds_).arg(epochSeconds).arg(durationMs)
            .arg(roundtimeWithSafetyAt(localNowMs, 0))
            .arg(estimateRemainingMs).arg(ingressSequence));
        pendingRoundtimeEndSeconds_ = 0;
        pendingRoundtimeIngress_ = 0;
    }

    // Warlock's whole-second alignment: retain the current fractional phase
    // while it still lands in the observed server second. If it has crossed a
    // boundary, align to the beginning/end of that observed second.
    const qint64 adjustedSecond = (localNowMs + serverTimeOffsetMs_) / 1000;
    const qint64 previousOffsetMs = serverTimeOffsetMs_;
    const char* moved = nullptr;
    if (epochSeconds > adjustedSecond) {
        serverTimeOffsetMs_ = epochSeconds * 1000 - localNowMs;
        moved = "behind->start";
    } else if (epochSeconds < adjustedSecond) {
        serverTimeOffsetMs_ = (epochSeconds + 1) * 1000 - localNowMs;
        moved = "ahead->end";
    }
    if (moved != nullptr) {
        ClockDebug::log("prompt", QStringLiteral(
            "stamp=%1 was=%2 %3 est=%4 offset=%5ms shift=%6ms rt-end=%7 remaining=%8ms")
            .arg(epochSeconds)
            .arg(ClockDebug::serverStamp(localNowMs + previousOffsetMs))
            .arg(QLatin1String(moved))
            .arg(ClockDebug::serverStamp(localNowMs + serverTimeOffsetMs_))
            .arg(serverTimeOffsetMs_)
            .arg(serverTimeOffsetMs_ - previousOffsetMs)
            .arg(roundtimeEndpointSeconds())
            .arg(roundtimeWithSafetyAt(localNowMs, 0)));
    }
}

void SessionState::observePrintedRoundtime(int seconds, qint64 localNowMs,
                                           qint64 ingressSequence) {
    if (seconds <= 0 || localNowMs <= 0 || ingressSequence <= 0)
        return;
    // Only the tag's own packet: the tag may still be waiting for its
    // prompt, or the prompt may have anchored first (either order).
    const bool tagPending = pendingRoundtimeEndSeconds_ > 0
        && pendingRoundtimeIngress_ == ingressSequence;
    const bool tagAnchored = roundtimeAnchorLocalMs_ > 0
        && roundtimeAnchorIngress_ == ingressSequence;
    if (!tagPending && !tagAnchored)
        return;
    const qint64 durationMs = static_cast<qint64>(seconds) * 1000;
    const qint64 previousRemainingMs = roundtimeWithSafetyAt(localNowMs, 0);
    // A second count in the SAME packet stacks on the first (Tirax
    // 2026-09-25: "Roundtime: 2 sec." then "Roundtime: 1 sec." with tags
    // 402 and 403 = 3 s; anchoring the last count alone sent the next
    // command 2 s early into "...wait 1 seconds.").
    if (printedRoundtimeIngress_ == ingressSequence && roundtimeAnchorLocalMs_ > localNowMs) {
        roundtimeAnchorLocalMs_ += durationMs;
    } else {
        roundtimeAnchorLocalMs_ = localNowMs + durationMs;
    }
    roundtimeAnchorIngress_ = ingressSequence;
    printedRoundtimeIngress_ = ingressSequence;
    roundtimeEstimateServerMs_ = 0;
    pendingRoundtimeEndSeconds_ = 0;
    pendingRoundtimeIngress_ = 0;
    ClockDebug::log("printed", QStringLiteral(
        "count=%1s duration=%2ms was=%3ms packet=%4")
        .arg(seconds).arg(durationMs).arg(previousRemainingMs).arg(ingressSequence));
}

int SessionState::roundtime() const {
    return roundtimeAt(QDateTime::currentMSecsSinceEpoch());
}

int SessionState::roundtimeAt(qint64 localNowMs) const {
    return roundtimeWithSafetyAt(localNowMs, 0);
}

int SessionState::roundtimeWithSafety(int safetyMilliseconds) const {
    return roundtimeWithSafetyAt(QDateTime::currentMSecsSinceEpoch(),
                                 safetyMilliseconds);
}

int SessionState::roundtimeWithSafetyAt(qint64 localNowMs,
                                        int safetyMilliseconds) const {
    if (roundtimeEstimateServerMs_ <= 0 && roundtimeAnchorLocalMs_ <= 0)
        return 0;
    qint64 remaining = std::numeric_limits<qint64>::min();
    if (roundtimeEstimateServerMs_ > 0)
        remaining = qMax(remaining, roundtimeEstimateServerMs_
                                    - (localNowMs + serverTimeOffsetMs_));
    if (roundtimeAnchorLocalMs_ > 0)
        remaining = qMax(remaining, roundtimeAnchorLocalMs_ - localNowMs);
    remaining += qMax(0, safetyMilliseconds);
    if (remaining <= 0) return 0;
    return static_cast<int>(qMin<qint64>(
        remaining, std::numeric_limits<int>::max()));
}

qint64 SessionState::roundtimeEndpointSeconds() const {
    qint64 endServerMs = roundtimeEstimateServerMs_;
    if (roundtimeAnchorLocalMs_ > 0)
        endServerMs = qMax(endServerMs, roundtimeAnchorLocalMs_ + serverTimeOffsetMs_);
    return endServerMs > 0 ? endServerMs / 1000 : 0;
}

qint64 SessionState::serverTimeOffsetMs() const {
    return serverTimeOffsetMs_;
}

qint64 SessionState::serverTimeEpochSeconds() const {
    if (!serverTimeObserved_) return 0;
    return (QDateTime::currentMSecsSinceEpoch() + serverTimeOffsetMs_) / 1000;
}

bool SessionState::serverTimeObserved() const {
    return serverTimeObserved_;
}

void SessionState::setWorldTimePeriod(QString period, bool daylight) {
    worldTimePeriod_ = std::move(period);
    daylight_ = daylight;
    daylightKnown_ = true;
}

QString SessionState::worldTimePeriod() const { return worldTimePeriod_; }
bool SessionState::daylightKnown() const { return daylightKnown_; }
bool SessionState::daylight() const { return daylight_; }

void SessionState::setCastRoundtime(int milliseconds) {
    castRoundtimeExpiryMs_ = milliseconds > 0
        ? QDateTime::currentMSecsSinceEpoch() + milliseconds
        : 0;
}

void SessionState::setCastRoundtimeEndpoint(qint64 epochSeconds) {
    if (epochSeconds <= 0) {
        castRoundtimeExpiryMs_ = 0;
        return;
    }
    if (!serverTimeObserved_) return;
    // Server endpoint -> local clock through the same offset roundtime uses.
    // The tag names a whole second and the game says "fully prepared" when
    // its clock REACHES that second, so the countdown runs to the end of
    // that second (Tirax 2026-09-14: touch orb went out ~1 s before the
    // prep line and the prep line was mistaken for the cast answer).
    castRoundtimeExpiryMs_ = (epochSeconds + 1) * 1000 - serverTimeOffsetMs_;
}

int SessionState::castRoundtime() const {
    return castRoundtimeAt(QDateTime::currentMSecsSinceEpoch());
}

int SessionState::castRoundtimeAt(qint64 localNowMs) const {
    if (castRoundtimeExpiryMs_ <= 0) return 0;
    const qint64 remaining = castRoundtimeExpiryMs_ - localNowMs;
    if (remaining <= 0) return 0;
    return static_cast<int>(qMin<qint64>(
        remaining, std::numeric_limits<int>::max()));
}

void SessionState::setRoomTitle(QString title) {
    room_.title = std::move(title);
    touchParser(&room_.metadata);
}

QString SessionState::roomTitle() const {
    return room_.title;
}

void SessionState::setRoomNumber(QString number) {
    if (room_.number != number) {
        ++roomObservationGeneration_;
        creatureStatuses_.clear();
        creatures_.clear();
    }
    room_.number = std::move(number);
    touchParser(&room_.metadata);
}

QString SessionState::roomNumber() const {
    return room_.number;
}

void SessionState::setRoomDescription(QString description) {
    room_.description = std::move(description);
    touchParser(&room_.metadata);
}

QString SessionState::roomDescription() const {
    return room_.description;
}

void SessionState::setRoomObjects(QString objects) {
    room_.objects = std::move(objects);
    touchParser(&room_.metadata);
}

QString SessionState::roomObjects() const {
    return room_.objects;
}

void SessionState::setRoomPlayers(QString players) {
    room_.players = std::move(players);
    touchParser(&room_.metadata);
}

QString SessionState::roomPlayers() const {
    return room_.players;
}

void SessionState::setRoomExits(QString exits) {
    room_.exits = std::move(exits);
    touchParser(&room_.metadata);
}

QString SessionState::roomExits() const {
    return room_.exits;
}

void SessionState::setRoomExitDirections(QStringList exits) {
    room_.exitDirections = std::move(exits);
    touchParser(&room_.metadata);
}

QStringList SessionState::roomExitDirections() const {
    return room_.exitDirections;
}

void SessionState::setRoomExtra(QString extra) {
    room_.extra = std::move(extra);
    touchParser(&room_.metadata);
}

QString SessionState::roomExtra() const {
    return room_.extra;
}

void SessionState::setRoomRosters(QList<RoomEntityRecord> players,
                                  QList<RoomEntityRecord> npcs,
                                  QList<RoomEntityRecord> objects) {
    room_.playerRoster = std::move(players);
    room_.npcRoster = std::move(npcs);
    room_.objectRoster = std::move(objects);
    rebuildCreatureProjection();
    touchParser(&room_.metadata);
}

void SessionState::setRoomTags(QStringList tags) {
    room_.tags = std::move(tags);
    touchParser(&room_.metadata);
}

void SessionState::setStatus(QString id, QString value) {
    StatusRecord record = statuses_.value(id);
    record.id = id;
    record.value = std::move(value);
    record.activeKnown = record.value == QStringLiteral("y")
        || record.value == QStringLiteral("n");
    record.active = record.value == QStringLiteral("y");
    touchParser(&record.metadata);
    record.metadata.complete = true;
    statuses_.insert(std::move(id), std::move(record));
}

QString SessionState::status(QString id) const {
    return statuses_.value(id).value;
}

QHash<QString, QString> SessionState::statuses() const {
    QHash<QString, QString> result;
    for (auto iterator = statuses_.constBegin(); iterator != statuses_.constEnd(); ++iterator)
        result.insert(iterator.key(), iterator.value().value);
    return result;
}

void SessionState::setCombatText(QString text) {
    combatText_ = std::move(text);
}

QString SessionState::combatText() const {
    return combatText_;
}

void SessionState::setHand(QString side, QString text, QString noun,
                           QString existId) {
    HandRecord record;
    record.text = std::move(text);
    record.noun = std::move(noun);
    record.existId = std::move(existId);
    hands_.insert(side.toLower(), std::move(record));
}

SessionState::HandRecord SessionState::hand(QString side) const {
    return hands_.value(side.toLower());
}

void SessionState::replaceCreatures(QList<CreatureRecord> creatures) {
    creatureStatuses_ = std::move(creatures);
    rebuildCreatureProjection();
}

void SessionState::clearCreatures() {
    creatureStatuses_.clear();
    creatures_.clear();
}

QList<SessionState::CreatureRecord> SessionState::creatures() const {
    return creatures_;
}

void SessionState::rebuildCreatureProjection() {
    creatures_.clear();
    const bool joined = !room_.npcRoster.isEmpty()
        && room_.npcRoster.size() == creatureStatuses_.size();
    if (!joined) {
        creatures_ = creatureStatuses_;
        for (CreatureRecord& record : creatures_) {
            record.roomUid = room_.number;
            record.observationGeneration = roomObservationGeneration_;
            record.identityKnown = false;
        }
        return;
    }

    creatures_.reserve(room_.npcRoster.size());
    for (int index = 0; index < room_.npcRoster.size(); ++index) {
        RoomEntityRecord& roomNpc = room_.npcRoster[index];
        const CreatureRecord& status = creatureStatuses_.at(index);
        CreatureRecord record = status;
        record.displayName = roomNpc.displayName;
        record.noun = roomNpc.noun;
        record.roomUid = room_.number;
        record.observationGeneration = roomObservationGeneration_;
        record.identityKnown = !record.existId.isEmpty();
        roomNpc.observedId = record.existId;
        roomNpc.observedIdKnown = record.identityKnown;
        roomNpc.flags = record.flags;
        roomNpc.dead = record.flag(QStringLiteral("dead"));
        roomNpc.prone = record.flag(QStringLiteral("prone"));
        creatures_.append(std::move(record));
    }
}

void SessionState::setCharacterIdentity(QString race, QString guild) {
    characterInfo_.race = std::move(race);
    characterInfo_.guild = std::move(guild);
    characterInfo_.observed = true;
}

void SessionState::setCharacterDemographics(QString gender, int age,
                                            int circle) {
    characterInfo_.gender = std::move(gender);
    characterInfo_.age = age;
    characterInfo_.circle = circle;
    characterInfo_.observed = true;
}

bool SessionState::setCharacterStat(const QString& name, int value) {
    int* field = nullptr;
    if (name == QStringLiteral("strength")) field = &characterInfo_.strength;
    else if (name == QStringLiteral("stamina")) field = &characterInfo_.stamina;
    else if (name == QStringLiteral("reflex")) field = &characterInfo_.reflex;
    else if (name == QStringLiteral("agility")) field = &characterInfo_.agility;
    else if (name == QStringLiteral("intelligence"))
        field = &characterInfo_.intelligence;
    else if (name == QStringLiteral("wisdom")) field = &characterInfo_.wisdom;
    else if (name == QStringLiteral("discipline"))
        field = &characterInfo_.discipline;
    else if (name == QStringLiteral("charisma")) field = &characterInfo_.charisma;
    else if (name == QStringLiteral("favors")) field = &characterInfo_.favors;
    else if (name == QStringLiteral("tdps")) field = &characterInfo_.tdps;
    if (!field) return false;
    *field = value;
    characterInfo_.observed = true;
    return true;
}

void SessionState::setCharacterLuck(int value) {
    characterInfo_.luck = value;
    characterInfo_.observed = true;
}

SessionState::CharacterInfoRecord SessionState::characterInfo() const {
    return characterInfo_;
}

void SessionState::setActiveSpells(QStringList lines) {
    activeSpells_ = std::move(lines);
}

QStringList SessionState::activeSpells() const {
    return activeSpells_;
}

void SessionState::setPreparedSpell(QString name) {
    preparedSpell_ = std::move(name);
}

QString SessionState::preparedSpell() const {
    return preparedSpell_;
}

void SessionState::replaceKnownAbilities(QStringList abilities,
                                         QStringList feats) {
    abilities.removeDuplicates();
    feats.removeDuplicates();
    knownAbilities_.abilities = std::move(abilities);
    knownAbilities_.feats = std::move(feats);
    knownAbilities_.observed = true;
}

void SessionState::clearKnownAbilities() {
    knownAbilities_ = KnownAbilitiesRecord();
}

SessionState::KnownAbilitiesRecord SessionState::knownAbilities() const {
    return knownAbilities_;
}

void SessionState::setInventory(QStringList items) {
    inventory_ = collection(QStringLiteral("inventory"), items);
    inventoryText_.clear();
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    for (QString item : items) {
        item.remove(tags);
        item.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        item.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
        item.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
        inventoryText_.append(item);
    }
}

QStringList SessionState::inventory() const {
    return inventoryText_;
}

void SessionState::setContainer(QStringList items) {
    container_ = collection(QStringLiteral("container"), items);
    containerText_.clear();
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    for (QString item : items) {
        item.remove(tags);
        item.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        item.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
        item.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
        containerText_.append(item);
    }
}

QStringList SessionState::container() const {
    return containerText_;
}

bool SessionState::upsertSkill(SkillRecord record, qint64 sequence,
                               QString provenance) {
    record.mindstate = normalizedSkillMindstate(record.rank, record.mindstate);
    if (!SkillStateParser::isValidRecord(record))
        return false;
    const QString key = normalizedSkillName(record.name);
    if (!record.modifierKnown && skills_.contains(key)) {
        record.modifier = skills_.value(key).modifier;
        record.modifierKnown = skills_.value(key).modifierKnown;
    }
    if (!skills_.contains(key) && skills_.size() >= MaximumSkillRecords)
        return false;

    observe(&record.metadata, sequence, provenance, true);
    skills_.insert(key, std::move(record));
    const bool complete = skillCollectionMetadata_.complete;
    observe(&skillCollectionMetadata_, sequence, std::move(provenance), complete);
    return true;
}

bool SessionState::replaceSkills(QList<SkillRecord> records, qint64 sequence,
                                 QString provenance) {
    if (records.isEmpty() || records.size() > MaximumSkillRecords)
        return false;
    QHash<QString, SkillRecord> replacement;
    for (SkillRecord& record : records) {
        record.mindstate = normalizedSkillMindstate(record.rank,
                                                    record.mindstate);
        if (!SkillStateParser::isValidRecord(record))
            return false;
        const QString key = normalizedSkillName(record.name);
        if (replacement.contains(key))
            return false;
        observe(&record.metadata, sequence, provenance, true);
        replacement.insert(key, std::move(record));
    }
    skills_ = std::move(replacement);
    observe(&skillCollectionMetadata_, sequence, std::move(provenance), true);
    return true;
}

bool SessionState::clearSkillMindstate(QString name, qint64 sequence,
                                       QString provenance) {
    const auto iterator = skills_.find(normalizedSkillName(name));
    if (iterator == skills_.end())
        return false;
    iterator->mindstate = normalizedSkillMindstate(iterator->rank, 0);
    observe(&iterator->metadata, sequence, provenance, true);
    const bool complete = skillCollectionMetadata_.complete;
    observe(&skillCollectionMetadata_, sequence, std::move(provenance), complete);
    return true;
}

int SessionState::clearSkillMindstates(qint64 sequence, QString provenance) {
    for (auto iterator = skills_.begin(); iterator != skills_.end(); ++iterator) {
        iterator->mindstate = normalizedSkillMindstate(iterator->rank, 0);
        observe(&iterator->metadata, sequence, provenance, true);
    }
    if (!skills_.isEmpty()) {
        const bool complete = skillCollectionMetadata_.complete;
        observe(&skillCollectionMetadata_, sequence, std::move(provenance), complete);
    }
    return skills_.size();
}

bool SessionState::removeSkill(QString name, qint64 sequence,
                               QString provenance) {
    const bool removed = skills_.remove(normalizedSkillName(name)) != 0;
    if (removed && (sequence != 0 || !provenance.isEmpty())) {
        const bool complete = skillCollectionMetadata_.complete;
        observe(&skillCollectionMetadata_, sequence, std::move(provenance), complete);
    }
    return removed;
}

bool SessionState::observeSkillMindstate(QString name, int mindstate,
                                         bool knownBefore, int mindstateBefore,
                                         SkillGainRecord* gain) {
    const QString key = normalizedSkillName(name);
    const auto baseline = skillGainBaselines_.constFind(key);
    int before = 0;
    if (baseline != skillGainBaselines_.constEnd()) {
        before = baseline.value();
    } else if (knownBefore) {
        before = mindstateBefore;
    } else {
        skillGainBaselines_.insert(key, mindstate);
        return false;
    }
    skillGainBaselines_.insert(key, mindstate);
    if (mindstate <= before)
        return false;

    SkillGainRecord record;
    record.serial = ++skillGainSerial_;
    record.name = std::move(name);
    record.change = mindstate - before;
    record.from = before;
    if (skillGains_.size() >= MaximumSkillGainRecords)
        skillGains_.removeFirst();
    skillGains_.append(record);
    if (gain != nullptr)
        *gain = record;
    return true;
}

void SessionState::syncSkillGainBaselines() {
    for (auto iterator = skills_.constBegin(); iterator != skills_.constEnd();
         ++iterator) {
        skillGainBaselines_.insert(iterator.key(), iterator->mindstate);
    }
}

QList<SkillGainRecord> SessionState::skillGainsSince(qint64 serial) const {
    QList<SkillGainRecord> result;
    for (const SkillGainRecord& record : skillGains_) {
        if (record.serial > serial)
            result.append(record);
    }
    return result;
}

qint64 SessionState::latestSkillGainSerial() const {
    return skillGainSerial_;
}

void SessionState::beginSkillRefresh(qint64 sequence, QString provenance) {
    skills_.clear();
    observe(&skillCollectionMetadata_, sequence, std::move(provenance), false);
}

void SessionState::completeSkillRefresh(qint64 sequence, QString provenance) {
    observe(&skillCollectionMetadata_, sequence, std::move(provenance), true);
}

SkillRecord SessionState::skillRecord(QString name, bool* found) const {
    const auto iterator = skills_.constFind(normalizedSkillName(name));
    const bool exists = iterator != skills_.constEnd();
    if (found != nullptr)
        *found = exists;
    return exists ? iterator.value() : SkillRecord();
}

QList<SkillRecord> SessionState::skillRecords() const {
    QList<SkillRecord> result = skills_.values();
    std::sort(result.begin(), result.end(),
              [](const SkillRecord& left, const SkillRecord& right) {
        return left.name.compare(right.name, Qt::CaseInsensitive) < 0;
    });
    return result;
}

SkillCollectionRecord SessionState::skillCollectionRecord() const {
    SkillCollectionRecord result;
    result.metadata = skillCollectionMetadata_;
    result.skills = skillRecords();
    return result;
}

DomainMetadata SessionState::skillCollectionMetadata() const {
    return skillCollectionMetadata_;
}

int SessionState::skillCount() const {
    return skills_.size();
}

bool SessionState::setSkillModifier(QString name, int modifier,
                                    qint64 sequence, QString provenance) {
    const auto iterator = skills_.find(normalizedSkillName(name));
    if (iterator == skills_.end()) return false;
    iterator->modifier = modifier;
    iterator->modifierKnown = true;
    observe(&iterator->metadata, sequence, provenance, true);
    observe(&skillCollectionMetadata_, sequence, std::move(provenance),
            skillCollectionMetadata_.complete);
    return true;
}

void SessionState::clearSkillModifiers(qint64 sequence, QString provenance) {
    for (auto iterator = skills_.begin(); iterator != skills_.end(); ++iterator) {
        iterator->modifier = 0;
        iterator->modifierKnown = true;
        observe(&iterator->metadata, sequence, provenance, true);
    }
    observe(&skillCollectionMetadata_, sequence, std::move(provenance),
            skillCollectionMetadata_.complete);
}

void SessionState::markRoomObserved(qint64 sequence, QString provenance, bool complete) {
    observe(&room_.metadata, sequence, std::move(provenance), complete);
}

void SessionState::markInventoryObserved(qint64 sequence, QString provenance, bool complete) {
    observe(&inventory_.metadata, sequence, provenance, complete);
    for (ItemRecord& item : inventory_.items)
        observe(&item.metadata, sequence, provenance, item.metadata.complete);
}

void SessionState::markContainerObserved(qint64 sequence, QString provenance, bool complete) {
    observe(&container_.metadata, sequence, provenance, complete);
    for (ItemRecord& item : container_.items)
        observe(&item.metadata, sequence, provenance, item.metadata.complete);
}

void SessionState::markVitalObserved(QString id, qint64 sequence, QString provenance) {
    VitalRecord record = vitals_.value(id);
    record.id = id;
    observe(&record.metadata, sequence, std::move(provenance), true);
    vitals_.insert(std::move(id), std::move(record));
}

void SessionState::markStatusObserved(QString id, qint64 sequence, QString provenance) {
    StatusRecord record = statuses_.value(id);
    record.id = id;
    observe(&record.metadata, sequence, std::move(provenance), true);
    statuses_.insert(std::move(id), std::move(record));
}

RoomRecord SessionState::roomRecord() const {
    return room_;
}

ItemCollectionRecord SessionState::inventoryRecord() const {
    return inventory_;
}

ItemCollectionRecord SessionState::containerRecord() const {
    return container_;
}

VitalRecord SessionState::vitalRecord(QString id) const {
    return vitals_.value(id);
}

StatusRecord SessionState::statusRecord(QString id) const {
    return statuses_.value(id);
}

QList<VitalRecord> SessionState::vitalRecords() const {
    return vitals_.values();
}

QList<StatusRecord> SessionState::statusRecords() const {
    return statuses_.values();
}

qint64 SessionState::latestDomainSequence() const {
    qint64 result = qMax(room_.metadata.sourceSequence,
                         qMax(inventory_.metadata.sourceSequence,
                              container_.metadata.sourceSequence));
    for (const VitalRecord& vital : vitals_)
        result = qMax(result, vital.metadata.sourceSequence);
    for (const StatusRecord& status : statuses_)
        result = qMax(result, status.metadata.sourceSequence);
    result = qMax(result, skillCollectionMetadata_.sourceSequence);
    for (const SkillRecord& skill : skills_)
        result = qMax(result, skill.metadata.sourceSequence);
    return result;
}

} // namespace GrayEngine
