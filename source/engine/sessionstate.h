#ifndef GRAYDR_ENGINE_SESSIONSTATE_H
#define GRAYDR_ENGINE_SESSIONSTATE_H

#include <QHash>
#include <QString>
#include <QStringList>

#include "domainstate.h"

namespace GrayEngine {

class SessionState {
public:
    SessionState();

    void setPromptVisible(bool visible);
    bool promptVisible() const;

    void setVital(QString id, QString value);
    QString vital(QString id) const;
    QHash<QString, QString> vitals() const;

    void setRoundtime(int milliseconds);
    // The roundTime tag. With an ingress sequence, the prompt of the SAME
    // packet anchors the end: prompt arrival + (tag - stamp) seconds, the
    // protocol's own measure of when the roundtime began (2026-09-17).
    // Until that prompt arrives (or with ingress 0) the end is the
    // server-clock estimate.
    void setRoundtimeEndpoint(qint64 epochSeconds, qint64 ingressSequence = 0);
    void observeServerTime(qint64 epochSeconds);
    void observeServerTime(qint64 epochSeconds, qint64 localNowMs);
    void observeServerTime(qint64 epochSeconds, qint64 localNowMs,
                           qint64 ingressSequence);
    // The printed "Roundtime: N sec." of the tag's own packet (2026-09-20,
    // Brachius: Wrayth's way). N is the game's exact count and the roundtime
    // began before the packet left the server, so N from the line's LOCAL
    // arrival is never early and late only by the network trip. It replaces
    // the (tag - stamp + 1) anchor, which over-waited a whole second on 35 of
    // 38 live samples (a 1 s swim step waited 2 s). Ignored without a tag
    // from the same packet.
    void observePrintedRoundtime(int seconds, qint64 localNowMs,
                                 qint64 ingressSequence);
    int roundtime() const;
    int roundtimeAt(qint64 localNowMs) const;
    // Default 0 (2026-08-19, user decision): wait to the EXACT roundtime
    // endpoint using the server-clock offset, exactly like Lich's checkrt.
    // The Warlock-derived +1s margin was retired — over a 100-command
    // crafting order it cost more than a minute versus Lich; the "...wait"
    // rebuff recovery in lich_compat.bput is the safety net for clock skew.
    int roundtimeWithSafety(int safetyMilliseconds = 0) const;
    int roundtimeWithSafetyAt(qint64 localNowMs,
                              int safetyMilliseconds = 1000) const;
    qint64 roundtimeEndpointSeconds() const;
    qint64 serverTimeOffsetMs() const;
    qint64 serverTimeEpochSeconds() const;
    bool serverTimeObserved() const;
    void setWorldTimePeriod(QString period, bool daylight);
    QString worldTimePeriod() const;
    bool daylightKnown() const;
    bool daylight() const;

    // Spell-preparation countdown (the castTime tag), stored as an
    // expiry like roundtime: the game announces it only when prep
    // starts, so remaining time must decay by the clock.
    void setCastRoundtime(int milliseconds);
    // The castTime tag as the game sends it: the server-epoch second when
    // preparation completes. Recorded the moment the tag is parsed (Lich's
    // shape) using the server-clock offset, so the countdown exists before
    // the answer line that follows it in the same packet can resume a
    // script; ignored until a prompt has established the offset.
    void setCastRoundtimeEndpoint(qint64 epochSeconds);
    int castRoundtime() const;
    int castRoundtimeAt(qint64 localNowMs) const;

    void setRoomTitle(QString title);
    QString roomTitle() const;

    void setRoomNumber(QString number);
    QString roomNumber() const;

    void setRoomDescription(QString description);
    QString roomDescription() const;

    void setRoomObjects(QString objects);
    QString roomObjects() const;

    void setRoomPlayers(QString players);
    QString roomPlayers() const;

    void setRoomExits(QString exits);
    QString roomExits() const;

    void setRoomExitDirections(QStringList exits);
    QStringList roomExitDirections() const;

    void setRoomExtra(QString extra);
    QString roomExtra() const;
    void setRoomRosters(QList<RoomEntityRecord> players,
                        QList<RoomEntityRecord> npcs,
                        QList<RoomEntityRecord> objects);
    void setRoomTags(QStringList tags);

    void setStatus(QString id, QString value);
    QString status(QString id) const;
    QHash<QString, QString> statuses() const;

    void setCombatText(QString text);
    QString combatText() const;

    // Hands from the parsed <left>/<right> tags: display text ("Empty"
    // when empty), the parser noun, and the exist id (empty when the
    // hand is empty). Ground truth for held-item verification.
    struct HandRecord {
        QString text;
        QString noun;
        QString existId;
        bool empty() const {
            return existId.isEmpty() &&
                   (text.isEmpty() ||
                    text.compare(QStringLiteral("Empty"),
                                 Qt::CaseInsensitive) == 0);
        }
    };
    void setHand(QString side, QString text, QString noun, QString existId);
    HandRecord hand(QString side) const;

    // Creature roster from crtrStatus snapshots: exist id + the flags
    // present with value "1" (hostile, dead, stunned, ...). The roster
    // is replaced atomically per snapshot and cleared on room change.
    struct CreatureRecord {
        QString existId;
        QString displayName;
        QString noun;
        QStringList flags;
        QString roomUid;
        qint64 observationGeneration = 0;
        bool identityKnown = false;
        bool flag(const QString &name) const {
            return flags.contains(name, Qt::CaseInsensitive);
        }
    };
    void replaceCreatures(QList<CreatureRecord> creatures);
    void clearCreatures();
    QList<CreatureRecord> creatures() const;

    // Character info from the INFO command, parsed passively from the
    // rendered text stream exactly like Lich's drinfomon (no parse mode:
    // a manual INFO refreshes the same fields the connect-time bootstrap
    // fills). Numeric fields default 0, strings empty; observed flips on
    // the first parsed INFO field this session.
    struct CharacterInfoRecord {
        QString race;
        QString guild;
        QString gender;
        int age = 0;
        int circle = 0;
        int strength = 0;
        int stamina = 0;
        int reflex = 0;
        int agility = 0;
        int intelligence = 0;
        int wisdom = 0;
        int discipline = 0;
        int charisma = 0;
        int favors = 0;
        int tdps = 0;
        int luck = 0;
        bool observed = false;
    };
    void setCharacterIdentity(QString race, QString guild);
    void setCharacterDemographics(QString gender, int age, int circle);
    // Lowercase stat name per Lich's DRStats.send("#{stat.downcase}=").
    bool setCharacterStat(const QString& name, int value);
    void setCharacterLuck(int value);
    CharacterInfoRecord characterInfo() const;

    // Active spells (percWindow lines, e.g. "Khri Sagacity (12 roisaen)")
    // and the currently prepared spell ("None" when none).
    void setActiveSpells(QStringList lines);
    QStringList activeSpells() const;
    void setPreparedSpell(QString name);
    QString preparedSpell() const;

    // Known spells/abilities and magical feats from the ABILITY command.
    // This is session state learned from the game, never user configuration.
    struct KnownAbilitiesRecord {
        QStringList abilities;
        QStringList feats;
        bool observed = false;
    };
    void replaceKnownAbilities(QStringList abilities, QStringList feats);
    void clearKnownAbilities();
    KnownAbilitiesRecord knownAbilities() const;

    void setInventory(QStringList items);
    QStringList inventory() const;

    void setContainer(QStringList items);
    QStringList container() const;

    bool upsertSkill(SkillRecord record, qint64 sequence,
                     QString provenance);
    bool replaceSkills(QList<SkillRecord> records, qint64 sequence,
                       QString provenance);
    bool clearSkillMindstate(QString name, qint64 sequence = 0,
                             QString provenance = QString());
    int clearSkillMindstates(qint64 sequence = 0,
                             QString provenance = QString());
    bool removeSkill(QString name, qint64 sequence = 0,
                     QString provenance = QString());
    void beginSkillRefresh(qint64 sequence, QString provenance);
    void completeSkillRefresh(qint64 sequence, QString provenance);
    SkillRecord skillRecord(QString name, bool* found = nullptr) const;
    QList<SkillRecord> skillRecords() const;
    SkillCollectionRecord skillCollectionRecord() const;
    DomainMetadata skillCollectionMetadata() const;
    int skillCount() const;
    bool setSkillModifier(QString name, int modifier, qint64 sequence = 0,
                          QString provenance = QString());
    void clearSkillModifiers(qint64 sequence = 0,
                             QString provenance = QString());

    // Experience gains. The experience component path reports every mind
    // state it sees; a rise over the last one seen for that skill is one
    // gain record. The first sight of a skill sets its baseline only
    // (`knownBefore` supplies one from the skill record when there is any).
    // Returns true and fills `gain` when a rise was recorded.
    bool observeSkillMindstate(QString name, int mindstate,
                               bool knownBefore, int mindstateBefore,
                               SkillGainRecord* gain = nullptr);
    // After the game resent the whole experience list: skills it left out
    // are at clear, so the baselines follow the skill records.
    void syncSkillGainBaselines();
    QList<SkillGainRecord> skillGainsSince(qint64 serial) const;
    qint64 latestSkillGainSerial() const;

    void markRoomObserved(qint64 sequence, QString provenance, bool complete = true);
    void markInventoryObserved(qint64 sequence, QString provenance, bool complete = true);
    void markContainerObserved(qint64 sequence, QString provenance, bool complete = true);
    void markVitalObserved(QString id, qint64 sequence, QString provenance);
    void markStatusObserved(QString id, qint64 sequence, QString provenance);

    RoomRecord roomRecord() const;
    ItemCollectionRecord inventoryRecord() const;
    ItemCollectionRecord containerRecord() const;
    VitalRecord vitalRecord(QString id) const;
    StatusRecord statusRecord(QString id) const;
    QList<VitalRecord> vitalRecords() const;
    QList<StatusRecord> statusRecords() const;
    qint64 latestDomainSequence() const;

private:
    void rebuildCreatureProjection();
    bool promptVisible_ = false;
    QHash<QString, VitalRecord> vitals_;
    // Two roundtime ends; the later one rules. The estimate is the tag's
    // server second read through the (whole-second) clock offset, so it
    // follows the offset as prompts realign it. The anchor is on the LOCAL
    // clock: arrival of the tag packet's own prompt + (tag - stamp), or a
    // "...wait N" rebuff's arrival + N. Anchoring a tag clears its estimate.
    qint64 roundtimeEstimateServerMs_ = 0;
    qint64 roundtimeAnchorLocalMs_ = 0;
    // The tag waiting for its packet's prompt (0 = none).
    qint64 pendingRoundtimeEndSeconds_ = 0;
    qint64 pendingRoundtimeIngress_ = 0;
    // The packet that set the current anchor, and whether its printed
    // count already did (then its prompt must not re-anchor).
    qint64 roundtimeAnchorIngress_ = 0;
    qint64 printedRoundtimeIngress_ = 0;
    qint64 serverTimeOffsetMs_ = 0;
    bool serverTimeObserved_ = false;
    QString worldTimePeriod_;
    bool daylightKnown_ = false;
    bool daylight_ = false;
    qint64 castRoundtimeExpiryMs_ = 0;
    RoomRecord room_;
    QHash<QString, StatusRecord> statuses_;
    QString combatText_;
    QHash<QString, HandRecord> hands_;
    QList<CreatureRecord> creatures_;
    QList<CreatureRecord> creatureStatuses_;
    qint64 roomObservationGeneration_ = 0;
    CharacterInfoRecord characterInfo_;
    QStringList activeSpells_;
    QString preparedSpell_;
    KnownAbilitiesRecord knownAbilities_;
    QStringList inventoryText_;
    QStringList containerText_;
    ItemCollectionRecord inventory_;
    ItemCollectionRecord container_;
    QHash<QString, SkillRecord> skills_;
    DomainMetadata skillCollectionMetadata_;
    QHash<QString, int> skillGainBaselines_;
    QList<SkillGainRecord> skillGains_;
    qint64 skillGainSerial_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SESSIONSTATE_H
