#ifndef GRAYDR_ENGINE_DOMAINSTATE_H
#define GRAYDR_ENGINE_DOMAINSTATE_H

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace GrayEngine {

constexpr int DomainStateSchemaVersion = 1;
constexpr int MaximumSkillRecords = 256;
constexpr int MaximumSkillNameUtf8Bytes = 128;
constexpr int MaximumSkillValueUtf8Bytes = 512;
constexpr int MaximumSkillRank = 100000;
constexpr int CappedSkillRank = 1750;
constexpr int CappedSkillMindstate = 34;

inline bool isCappedSkillRank(int rank) {
    return rank >= CappedSkillRank;
}

inline int normalizedSkillMindstate(int rank, int observedMindstate) {
    return isCappedSkillRank(rank) ? CappedSkillMindstate : observedMindstate;
}

struct DomainMetadata {
    int schemaVersion = DomainStateSchemaVersion;
    qint64 sourceSequence = 0;
    QString provenance = QStringLiteral("unobserved");
    bool complete = false;
};

struct RoomEntityRecord {
    QString displayName;
    QString noun;
    QString statusText;
    QString observedId;
    bool observedIdKnown = false;
    bool prone = false;
    bool sitting = false;
    bool dead = false;
    QStringList flags;
};

struct RoomRecord {
    DomainMetadata metadata;
    QString title;
    QString number;
    QString description;
    QString objects;
    QString players;
    QString exits;
    QStringList exitDirections;
    QString extra;
    QList<RoomEntityRecord> playerRoster;
    QList<RoomEntityRecord> npcRoster;
    QList<RoomEntityRecord> objectRoster;
    QStringList tags;
};

struct ItemRecord {
    DomainMetadata metadata;
    QString displayName;
    QString observedId;
    bool observedIdKnown = false;
    QString noun;
    bool nounKnown = false;
    int quantity = 0;
    bool quantityKnown = false;
    QString parentObservedId;
    bool parentObservedIdKnown = false;
    bool worn = false;
    bool wornKnown = false;
    bool held = false;
    bool heldKnown = false;
    int depth = 0;
    bool depthKnown = false;
    QString retrievalCommand;
    bool retrievalCommandKnown = false;
    bool closed = false;
    bool closedKnown = false;
};

struct ItemCollectionRecord {
    DomainMetadata metadata;
    QString kind;
    QList<ItemRecord> items;
};

struct VitalRecord {
    DomainMetadata metadata;
    QString id;
    QString value;
    double numericValue = 0.0;
    bool numericValueKnown = false;
};

struct StatusRecord {
    DomainMetadata metadata;
    QString id;
    QString value;
    bool active = false;
    bool activeKnown = false;
};

struct SkillRecord {
    DomainMetadata metadata;
    QString name;
    int rank = 0;
    int percent = 0;
    int mindstate = 0;
    int modifier = 0;
    bool modifierKnown = false;
};

// One upward step of a skill's mind state, as the game's experience line
// showed it. Drops are never recorded (the pool drains all the time).
constexpr int MaximumSkillGainRecords = 256;

struct SkillGainRecord {
    qint64 serial = 0;
    QString name;
    int change = 0;
    int from = 0;
};

struct SkillCollectionRecord {
    DomainMetadata metadata;
    QList<SkillRecord> skills;
};

class SessionState;

class DomainStateProjection {
public:
    static QJsonObject toJson(const SessionState& state);
    // One top-level section only ("room", "inventory", ...), built without
    // the rest (Brachius 2026-10-14: a room read must not copy the inventory
    // and skills). Returns false for a name toJson does not produce.
    static bool sectionJson(const SessionState& state, const QString& name,
                            QJsonValue* value);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_DOMAINSTATE_H
