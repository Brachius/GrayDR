#ifndef GRAYDR_ENGINE_PARSERSIGNALBRIDGE_H
#define GRAYDR_ENGINE_PARSERSIGNALBRIDGE_H

#include <QAtomicInteger>
#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>

#include "sessionstate.h"

class XmlParserThread;
class GameDataContainer;

namespace GrayEngine {

class ParserSignalBridge : public QObject {
    Q_OBJECT

public:
    // connectTextSignal=false skips the automatic writeText->onText
    // connection so an owner (the GUI session) can feed text manually
    // in a fixed display-first order; onText is public for that call.
    explicit ParserSignalBridge(XmlParserThread* parser, GameDataContainer* dataContainer,
                                QObject* parent = nullptr);
    ParserSignalBridge(XmlParserThread* parser, GameDataContainer* dataContainer,
                       SessionState* state, QObject* parent = nullptr,
                       bool connectTextSignal = true);

    const SessionState& state() const;
    SessionState* mutableState();

    // Rooms the game sends with no number ("(**)", event islands): set
    // once per process by whoever loads the travel map. Answers the event
    // room's key (h12...) for a title + description, or -1 for none.
    using UnnumberedRoomResolver =
        std::function<qint64(const QString& title, const QString& description)>;
    static void setUnnumberedRoomResolver(UnnumberedRoomResolver resolver);
    // The same answer for a room as the parser holds it (title, raw
    // description with markup): the event room's key, or -1.
    static qint64 unnumberedRoomKey(const QString& title, const QString& rawDescription);
    // Whether the travel map has a room number; set with the resolver. A
    // number the map lacks also tries the event rooms: the game numbered
    // an island room the community map recorded without one (Pearl Road
    // 9000206 = h52, Brachius 2026-11-01).
    static void setKnownRoomCheck(std::function<bool(qint64)> check);
    // The room number to use: the game's, unless it is missing ("**") or
    // unknown to the map and an event room matches the title + description.
    static QString resolvedRoomNumber(const QString& roomNumber, const QString& title,
                                      const QString& rawDescription);

    // Monotonic count of rawText emissions, readable from any thread.
    // Consumers that must ignore text emitted before a moment in time
    // (the travel line fence) capture this value at that moment and
    // compare it with each rawText signal's sequence.
    qint64 emittedSequence() const { return emittedSequence_.loadAcquire(); }

signals:
    void rawText(QByteArray text, bool prompt, qint64 sequence);
    void rawTextWithProvenance(QByteArray text, bool prompt, qint64 sequence,
                               qint64 ingressSequence);
    void promptReceived();
    void promptReceivedWithProvenance(qint64 ingressSequence);
    void vitalChanged(QString id, QString value);
    void roundtimeChanged(int milliseconds);
    void castRoundtimeChanged(int milliseconds);
    void roomChanged(QString title);
    void roomUpdated();
    void roomUpdatedWithProvenance(qint64 ingressSequence);
    void statusChanged(QString id, QString value);
    void combatChanged(QString text);
    void inventoryChanged(QStringList items);
    void containerChanged(QStringList items);
    void handChanged(QString side, QString text, QString noun,
                     QString existId);
    void creaturesChanged(QStringList entries);
    void activeSpellsChanged(QStringList lines);
    void preparedSpellChanged(QString name);
    void skillChanged(QString name);
    // A skill's mind state rose by `change` from `from` (experience line).
    void skillGained(QString name, int change, int from);
    void skillRemoved(QString name);
    void skillsRefreshStarted();
    void skillsRefreshCompleted();
    void skillRejected(QString name, QString reason);

public slots:
    void onText(QByteArray text, bool prompt);
    void onTextWithProvenance(QByteArray text, bool prompt,
                              qint64 ingressSequence);

private slots:
    void onVitals(QString id, QString value);
    void onServerTime(qint64 epochSeconds);
    void onRoundtimeEndpoint(qint64 epochSeconds);
    void onServerTimeWithProvenance(qint64 epochSeconds, qint64 ingressSequence);
    void onRoundtimeEndpointWithProvenance(qint64 epochSeconds,
                                           qint64 ingressSequence);
    void onCastTimeEndpoint(qint64 epochSeconds);
    void onCastRoundtime(int milliseconds);
    void onRoomTitle(QString title);
    void onRoomUpdate(qint64 ingressSequence);
    void onStatus(QString id, QString value);
    void onWieldLeft(QString text, QString noun, QString existId);
    void onWieldRight(QString text, QString noun, QString existId);
    void onCreatures(QStringList entries);
    void onActiveSpells(QStringList lines);
    void onPreparedSpell(QString name);
    void onCombat(QString text);
    void onInventory(QStringList items);
    void onContainer(QStringList items);
    void onExperienceRefreshStarted();
    void onExperienceChanged(QString name, QString value, bool brief);
    void onExperienceRemoved(QString name);

private:
    // This is a GrayDR XML integration adapter, not part of core.pri. Tests may
    // use its owned state; production sessions inject EngineSession's state.
    SessionState ownedState_;
    SessionState* state_ = nullptr;
    GameDataContainer* dataContainer_ = nullptr;
    bool skillRefreshActive_ = false;
    QAtomicInteger<qint64> emittedSequence_{0};
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_PARSERSIGNALBRIDGE_H
