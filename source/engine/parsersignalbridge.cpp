#include "parsersignalbridge.h"

#include "clockdebug.h"

#include "gamedatacontainer.h"
#include "skillstateparser.h"
#include "xml/xmlparserthread.h"

#include <QRegularExpression>

namespace {

GrayEngine::ParserSignalBridge::UnnumberedRoomResolver& unnumberedRoomResolver() {
    static GrayEngine::ParserSignalBridge::UnnumberedRoomResolver resolver;
    return resolver;
}

std::function<bool(qint64)>& knownRoomCheck() {
    static std::function<bool(qint64)> check;
    return check;
}

QString plainRoomText(QString value) {
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    value.remove(tags);
    value.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    value.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    value.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    value.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    value.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    value.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    value.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    return value;
}

QStringList roomExitDirections(QString value) {
    value = plainRoomText(std::move(value)).trimmed();
    const int separator = value.indexOf(':');
    if (separator < 0) {
        return {};
    }
    value = value.mid(separator + 1).trimmed();
    if (value.endsWith('.')) {
        value.chop(1);
    }
    if (value.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) {
        return {};
    }
    QStringList exits;
    for (const QString& part : value.split(',', QString::SkipEmptyParts)) {
        const QString exit = part.trimmed();
        if (!exit.isEmpty()) {
            exits.append(exit);
        }
    }
    return exits;
}

QList<GrayEngine::RoomEntityRecord> roomPlayers(QString value) {
    QList<GrayEngine::RoomEntityRecord> result;
    value = plainRoomText(std::move(value)).trimmed();
    value.remove(QRegularExpression(QStringLiteral("^Also here:\\s*"),
                                    QRegularExpression::CaseInsensitiveOption));
    value.replace(QRegularExpression(QStringLiteral(",?\\s+and\\s+(?=[A-Z])")),
                  QStringLiteral(", "));
    for (QString entry : value.split(QStringLiteral(", "),
                                     QString::SkipEmptyParts)) {
        entry = entry.trimmed();
        if (entry.isEmpty()) continue;
        GrayEngine::RoomEntityRecord record;
        record.statusText = entry;
        record.prone = entry.contains(QStringLiteral("who is lying down"),
                                      Qt::CaseInsensitive)
            || entry.contains(QStringLiteral("(prone)"), Qt::CaseInsensitive);
        record.sitting = entry.contains(QStringLiteral("who is sitting"),
                                        Qt::CaseInsensitive)
            || entry.contains(QStringLiteral("(sitting)"), Qt::CaseInsensitive);
        QString name = entry;
        const int who = name.indexOf(QRegularExpression(
            QStringLiteral("\\s+(?:who|whose body)?\\s*(?:has|is|appears|glows)\\s+"),
            QRegularExpression::CaseInsensitiveOption));
        if (who >= 0) name.truncate(who);
        name.remove(QRegularExpression(
            QStringLiteral("\\s*\\([^)]*\\)[\\s.]*$")));
        const QStringList words = name.split(QRegularExpression(QStringLiteral("\\s+")),
                                             QString::SkipEmptyParts);
        if (words.isEmpty()) continue;
        QString playerName = words.last();
        playerName.remove(QRegularExpression(QStringLiteral("[^\\p{L}'-]+$")));
        if (playerName.isEmpty() || !playerName.at(0).isUpper()) continue;
        record.displayName = playerName;
        result.append(record);
    }
    return result;
}

QList<GrayEngine::RoomEntityRecord> roomNpcs(
        const QStringList& boldNames, const QString& renderedObjects) {
    QList<GrayEngine::RoomEntityRecord> result;
    int searchOffset = 0;
    static const QRegularExpression nounPattern(
        QStringLiteral("([\\p{L}'-]+)\\s*$"));
    for (QString name : boldNames) {
        name = plainRoomText(std::move(name)).trimmed();
        if (name.isEmpty()) continue;
        GrayEngine::RoomEntityRecord record;
        record.displayName = name;
        const QRegularExpressionMatch nounMatch = nounPattern.match(name);
        if (nounMatch.hasMatch()) record.noun = nounMatch.captured(1);
        const QString marker = QStringLiteral("<span class=\"bold\">%1</span>")
                                   .arg(name.toHtmlEscaped());
        const int position = renderedObjects.indexOf(marker, searchOffset,
                                                       Qt::CaseInsensitive);
        if (position >= 0) {
            const int suffixStart = position + marker.size();
            searchOffset = suffixStart;
            int suffixEnd = renderedObjects.indexOf(
                QStringLiteral("<span class=\"bold\">"), suffixStart,
                Qt::CaseInsensitive);
            if (suffixEnd < 0 || suffixEnd > suffixStart + 160)
                suffixEnd = suffixStart + 160;
            const QString suffix = plainRoomText(renderedObjects.mid(
                suffixStart, suffixEnd - suffixStart));
            record.dead = suffix.contains(QStringLiteral("appears dead"),
                                          Qt::CaseInsensitive)
                || suffix.contains(QStringLiteral("(dead)"),
                                   Qt::CaseInsensitive);
            record.statusText = suffix.section(QLatin1Char(','), 0, 0).trimmed();
        }
        result.append(record);
    }
    return result;
}

QList<GrayEngine::RoomEntityRecord> roomObjects(
        QString value, const QStringList& npcNames) {
    QList<GrayEngine::RoomEntityRecord> result;
    value = plainRoomText(std::move(value)).trimmed();
    value.remove(QRegularExpression(QStringLiteral("^You also see\\s*"),
                                    QRegularExpression::CaseInsensitiveOption));
    value.replace(QRegularExpression(QStringLiteral(",?\\s+and\\s+")),
                  QStringLiteral(", "));
    for (QString entry : value.split(QLatin1Char(','), QString::SkipEmptyParts)) {
        entry = entry.trimmed();
        if (entry.endsWith(QLatin1Char('.'))) entry.chop(1);
        if (entry.isEmpty()) continue;
        bool npc = false;
        for (const QString& name : npcNames) {
            if (entry.contains(name, Qt::CaseInsensitive)) {
                npc = true;
                break;
            }
        }
        if (npc) continue;
        GrayEngine::RoomEntityRecord record;
        record.displayName = entry;
        result.append(record);
    }
    return result;
}

} // namespace

namespace GrayEngine {

ParserSignalBridge::ParserSignalBridge(XmlParserThread* parser, GameDataContainer* dataContainer,
                                       QObject* parent)
    : ParserSignalBridge(parser, dataContainer, nullptr, parent) {}

ParserSignalBridge::ParserSignalBridge(XmlParserThread* parser,
                                       GameDataContainer* dataContainer,
                                       SessionState* state, QObject* parent,
                                       bool connectTextSignal)
    : QObject(parent), state_(state != nullptr ? state : &ownedState_),
      dataContainer_(dataContainer) {
    Q_ASSERT(parser != nullptr);
    Q_ASSERT(dataContainer_ != nullptr);

    if (connectTextSignal) {
        connect(parser, SIGNAL(writeEngineText(QByteArray, bool, qint64)), this,
                SLOT(onTextWithProvenance(QByteArray, bool, qint64)));
    }
    connect(parser, SIGNAL(updateVitals(QString, QString)), this,
            SLOT(onVitals(QString, QString)));
    // The provenance forms carry the packet: the clock anchors a roundtime
    // on the prompt of the same packet as its roundTime tag (2026-09-17).
    connect(parser, SIGNAL(serverTimeObservedWithProvenance(qint64, qint64)), this,
            SLOT(onServerTimeWithProvenance(qint64, qint64)));
    connect(parser, SIGNAL(roundtimeEndpointChangedWithProvenance(qint64, qint64)), this,
            SLOT(onRoundtimeEndpointWithProvenance(qint64, qint64)));
    connect(parser, SIGNAL(castTimeEndpointChanged(qint64)), this,
            SLOT(onCastTimeEndpoint(qint64)));
    connect(parser, SIGNAL(setCastTimer(int)), this,
            SLOT(onCastRoundtime(int)));
    connect(parser, SIGNAL(updateRoomWindowTitle(QString)), this,
            SLOT(onRoomTitle(QString)));
    connect(parser, SIGNAL(updateEngineRoomWindow(qint64)), this,
            SLOT(onRoomUpdate(qint64)));
    connect(parser, SIGNAL(updateStatus(QString, QString)), this,
            SLOT(onStatus(QString, QString)));
    connect(parser, SIGNAL(updateWieldLeft(QString, QString, QString)), this,
            SLOT(onWieldLeft(QString, QString, QString)));
    connect(parser, SIGNAL(updateWieldRight(QString, QString, QString)), this,
            SLOT(onWieldRight(QString, QString, QString)));
    connect(parser, SIGNAL(updateCreatures(QStringList)), this,
            SLOT(onCreatures(QStringList)));
    connect(parser, SIGNAL(updateActiveSpells(QStringList)), this,
            SLOT(onActiveSpells(QStringList)));
    connect(parser, SIGNAL(updateSpell(QString)), this,
            SLOT(onPreparedSpell(QString)));
    connect(parser, SIGNAL(updateCombatWindow(QString)), this,
            SLOT(onCombat(QString)));
    connect(parser, SIGNAL(updateInventory(QStringList)), this,
            SLOT(onInventory(QStringList)));
    connect(parser, SIGNAL(updateContainer(QStringList)), this,
            SLOT(onContainer(QStringList)));
    connect(parser, SIGNAL(experienceRefreshStarted()), this,
            SLOT(onExperienceRefreshStarted()));
    connect(parser, SIGNAL(experienceChanged(QString, QString, bool)), this,
            SLOT(onExperienceChanged(QString, QString, bool)));
    connect(parser, SIGNAL(experienceRemoved(QString)), this,
            SLOT(onExperienceRemoved(QString)));
}

const SessionState& ParserSignalBridge::state() const {
    return *state_;
}

SessionState* ParserSignalBridge::mutableState() {
    return state_;
}

void ParserSignalBridge::onText(QByteArray text, bool prompt) {
    onTextWithProvenance(std::move(text), prompt, 0);
}

// "Roundtime: N sec." / "Roundtime: N seconds." at the start of a game
// line (a player's speech never starts with it). The count is exact and
// the wait runs from this line's arrival (2026-09-20, Brachius: Wrayth's way).
static int printedRoundtimeSeconds(const QByteArray& text) {
    if (!text.contains("Roundtime")) return 0;
    static const QRegularExpression pattern(
        QStringLiteral("^\\W*Roundtime:\\s*(\\d+)\\s*sec"));
    const QRegularExpressionMatch match =
        pattern.match(QString::fromUtf8(text));
    if (!match.hasMatch()) return 0;
    return match.captured(1).toInt();
}

void ParserSignalBridge::onTextWithProvenance(QByteArray text, bool prompt,
                                              qint64 ingressSequence) {
    state_->setPromptVisible(prompt);
    if (!prompt) {
        const int printed = printedRoundtimeSeconds(text);
        if (printed > 0) {
            state_->observePrintedRoundtime(
                printed, QDateTime::currentMSecsSinceEpoch(), ingressSequence);
            emit roundtimeChanged(state_->roundtime());
        }
    }
    const qint64 emissionSequence = emittedSequence_.fetchAndAddRelease(1) + 1;
    emit rawText(text, prompt, emissionSequence);
    emit rawTextWithProvenance(std::move(text), prompt, emissionSequence,
                               ingressSequence);
    if (prompt) {
        if (skillRefreshActive_) {
            skillRefreshActive_ = false;
            state_->syncSkillGainBaselines();
            emit skillsRefreshCompleted();
        }
        emit promptReceivedWithProvenance(ingressSequence);
        // Preserve the established session ordering: response/prompt state is
        // settled before the legacy game-ready signal can release bootstrap
        // commands queued for a newly connected character.
        emit promptReceived();
    }
}

void ParserSignalBridge::onVitals(QString id, QString value) {
    state_->setVital(id, value);
    emit vitalChanged(id, value);
}

void ParserSignalBridge::onServerTime(qint64 epochSeconds) {
    onServerTimeWithProvenance(epochSeconds, 0);
}

void ParserSignalBridge::onRoundtimeEndpoint(qint64 epochSeconds) {
    onRoundtimeEndpointWithProvenance(epochSeconds, 0);
}

void ParserSignalBridge::onServerTimeWithProvenance(qint64 epochSeconds,
                                                    qint64 ingressSequence) {
    ClockDebug::log("probe", QStringLiteral(
        "bridge-servertime stamp=%1 packet=%2").arg(epochSeconds).arg(ingressSequence));
    state_->observeServerTime(epochSeconds, QDateTime::currentMSecsSinceEpoch(),
                              ingressSequence);
    if (state_->roundtimeEndpointSeconds() > 0)
        emit roundtimeChanged(state_->roundtime());
}

void ParserSignalBridge::onRoundtimeEndpointWithProvenance(qint64 epochSeconds,
                                                           qint64 ingressSequence) {
    ClockDebug::log("probe", QStringLiteral(
        "bridge-roundtime end=%1 packet=%2").arg(epochSeconds).arg(ingressSequence));
    state_->setRoundtimeEndpoint(epochSeconds, ingressSequence);
    emit roundtimeChanged(state_->roundtime());
}

void ParserSignalBridge::onCastTimeEndpoint(qint64 epochSeconds) {
    state_->setCastRoundtimeEndpoint(epochSeconds);
    emit castRoundtimeChanged(state_->castRoundtime());
}

void ParserSignalBridge::onCastRoundtime(int milliseconds) {
    state_->setCastRoundtime(milliseconds);
    emit castRoundtimeChanged(milliseconds);
}

void ParserSignalBridge::onRoomTitle(QString title) {
    state_->setRoomTitle(title);
    emit roomChanged(title);
}

void ParserSignalBridge::setUnnumberedRoomResolver(UnnumberedRoomResolver resolver) {
    unnumberedRoomResolver() = std::move(resolver);
}

qint64 ParserSignalBridge::unnumberedRoomKey(const QString& title,
                                             const QString& rawDescription) {
    if (!unnumberedRoomResolver()) return -1;
    return unnumberedRoomResolver()(title, plainRoomText(rawDescription));
}

void ParserSignalBridge::setKnownRoomCheck(std::function<bool(qint64)> check) {
    knownRoomCheck() = std::move(check);
}

QString ParserSignalBridge::resolvedRoomNumber(const QString& roomNumber, const QString& title,
                                               const QString& rawDescription) {
    bool numbered = false;
    const qint64 number = roomNumber.toLongLong(&numbered);
    if (numbered && (!knownRoomCheck() || knownRoomCheck()(number))) return roomNumber;
    const qint64 key = unnumberedRoomKey(title, rawDescription);
    return key > 0 ? QString::number(key) : roomNumber;
}

void ParserSignalBridge::onRoomUpdate(qint64 ingressSequence) {
    const QString roomTitle = dataContainer_->getRoomName();
    QString roomNumber = dataContainer_->getRoomNumber();
    if (roomNumber.isEmpty()) {
        const int close = roomTitle.lastIndexOf(')');
        const int open = roomTitle.lastIndexOf('(', close);
        if (open >= 0 && close > open + 1) {
            roomNumber = roomTitle.mid(open + 1, close - open - 1);
        }
    }

    const QString roomDescription = plainRoomText(dataContainer_->getRoomDesc());
    // No number from the game ("(**)" on an event island), or one the map
    // lacks: the event room with this title + description, if exactly one
    // (Brachius 2026-11-01).
    roomNumber = resolvedRoomNumber(roomNumber, roomTitle, dataContainer_->getRoomDesc());

    static const QRegularExpression roomNumberSuffix(QStringLiteral("\\s*\\(\\d+\\)$"));
    const QString cleanRoomTitle = roomTitle.left(roomTitle.indexOf(roomNumberSuffix));
    state_->setRoomTitle(cleanRoomTitle.isEmpty() ? roomTitle : cleanRoomTitle);
    state_->setRoomNumber(roomNumber);
    state_->setRoomDescription(roomDescription);
    state_->setRoomObjects(plainRoomText(dataContainer_->getRoomObjs()));
    state_->setRoomPlayers(plainRoomText(dataContainer_->getRoomPlayers()));
    const QStringList npcNames = dataContainer_->getRoomMonstersBold();
    state_->setRoomRosters(
        roomPlayers(dataContainer_->getRoomPlayers()),
        roomNpcs(npcNames, dataContainer_->getRoomObjsData()),
        roomObjects(dataContainer_->getRoomObjs(), npcNames));
    const QString exits = plainRoomText(dataContainer_->getRoomExits());
    state_->setRoomExits(exits);
    state_->setRoomExitDirections(roomExitDirections(exits));
    state_->setRoomExtra(plainRoomText(dataContainer_->getRoomExtra()));
    state_->markRoomObserved(0, QStringLiteral("parser"), true);
    emit roomChanged(state_->roomTitle());
    emit roomUpdated();
    emit roomUpdatedWithProvenance(ingressSequence);
}

void ParserSignalBridge::onStatus(QString visible, QString id) {
    state_->setStatus(id, visible);
    emit statusChanged(id, visible);
}

void ParserSignalBridge::onWieldLeft(QString text, QString noun,
                                     QString existId) {
    state_->setHand(QStringLiteral("left"), text, noun, existId);
    emit handChanged(QStringLiteral("left"), std::move(text),
                     std::move(noun), std::move(existId));
}

void ParserSignalBridge::onWieldRight(QString text, QString noun,
                                      QString existId) {
    state_->setHand(QStringLiteral("right"), text, noun, existId);
    emit handChanged(QStringLiteral("right"), std::move(text),
                     std::move(noun), std::move(existId));
}

void ParserSignalBridge::onCreatures(QStringList entries) {
    QList<SessionState::CreatureRecord> creatures;
    for (const QString& entry : entries) {
        QStringList parts = entry.split(QLatin1Char(' '),
                                        QString::SkipEmptyParts);
        if (parts.isEmpty()) continue;
        SessionState::CreatureRecord record;
        record.existId = parts.takeFirst();
        record.flags = parts;
        creatures.append(record);
    }
    state_->replaceCreatures(std::move(creatures));
    emit creaturesChanged(std::move(entries));
}

void ParserSignalBridge::onActiveSpells(QStringList lines) {
    state_->setActiveSpells(lines);
    emit activeSpellsChanged(std::move(lines));
}

void ParserSignalBridge::onPreparedSpell(QString name) {
    state_->setPreparedSpell(name);
    emit preparedSpellChanged(std::move(name));
}

void ParserSignalBridge::onCombat(QString text) {
    state_->setCombatText(text);
    emit combatChanged(text);
}

void ParserSignalBridge::onInventory(QStringList items) {
    state_->setInventory(items);
    state_->markInventoryObserved(0, QStringLiteral("parser"), true);
    emit inventoryChanged(state_->inventory());
}

void ParserSignalBridge::onContainer(QStringList items) {
    state_->setContainer(items);
    state_->markContainerObserved(0, QStringLiteral("parser"), true);
    emit containerChanged(items);
}

void ParserSignalBridge::onExperienceRefreshStarted() {
    // The experience stream is an activity projection. Empty components mean
    // "clear mindstate", not "unknown rank" or "remove this skill".
    state_->clearSkillMindstates(0, QStringLiteral("experience-component"));
    skillRefreshActive_ = true;
    emit skillsRefreshStarted();
}

void ParserSignalBridge::onExperienceChanged(QString name, QString value,
                                             bool brief) {
    const SkillParseResult parsed = SkillStateParser::parse(name, value, brief);
    if (!parsed.valid) {
        emit skillRejected(name, parsed.error);
        return;
    }
    // The record as it stood before this line, for a skill the experience
    // component has not reported yet. During a full resend every mind state
    // was just cleared, so that record says nothing about the last value.
    bool knownBefore = false;
    const SkillRecord before = state_->skillRecord(name, &knownBefore);
    if (!state_->upsertSkill(parsed.record, 0,
                             QStringLiteral("experience-component"))) {
        emit skillRejected(name, QStringLiteral("state_rejected"));
        return;
    }
    const SkillRecord stored = state_->skillRecord(name);
    SkillGainRecord gain;
    if (state_->observeSkillMindstate(stored.name, stored.mindstate,
                                      knownBefore && !skillRefreshActive_,
                                      before.mindstate, &gain)) {
        emit skillGained(gain.name, gain.change, gain.from);
    }
    emit skillChanged(name);
}

void ParserSignalBridge::onExperienceRemoved(QString name) {
    if (state_->clearSkillMindstate(name, 0,
                                    QStringLiteral("experience-component"))) {
        const SkillRecord stored = state_->skillRecord(name);
        state_->observeSkillMindstate(stored.name, stored.mindstate, true,
                                      stored.mindstate);
        emit skillChanged(name);
    }
}

} // namespace GrayEngine
