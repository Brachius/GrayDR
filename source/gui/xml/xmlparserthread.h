#ifndef XMLPARSERTHREAD_H
#define XMLPARSERTHREAD_H

#include <QDateTime>
#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QString>
#include <QVariant>
#include <QtXml/QDomNode>
#include <QAtomicInt>

#include "workqueuethread.h"
#include "../../engine/ingressprovenance.h"

class GameDataContainer;

typedef QList<QString> DirectionsList;

class XmlParserThread : public WorkQueueThread<GrayEngine::IngressBatch> {
    Q_OBJECT
    using Parent = WorkQueueThread<GrayEngine::IngressBatch>;
public:
    explicit XmlParserThread(QObject *parent, GameDataContainer* dataContainer);
    ~XmlParserThread() = default;
    void processReplayData(const QByteArray& data);
    void processReplayData(const GrayEngine::IngressBatch& data);
#ifndef QT_TESTLIB_LIB
private:
#else
public:
#endif
    static QString fixUnclosedStreamTags(QString data);
    static QString fixCmdUnescapedTags(QString data);

#ifndef QT_TESTLIB_LIB
protected:
#endif    
    void onProcess(const GrayEngine::IngressBatch& data) override;
    // Compatibility entry point for focused parser tests and replay callers
    // that intentionally have no transport provenance.
    void onProcess(const QByteArray& data);
private:
    struct IngressSpan {
        int length = 0;
        qint64 sequence = 0;
    };

    void process(QString, const QVector<IngressSpan>&);
    void appendStreamChunk(const QString& data, qint64 sequence);
    void insertIntoStreamCache(int position, const QString& text);
    void closeOpenStreamsAtPrompt();
    QVector<IngressSpan> takeStreamPrefix(int length);
    static qint64 ingressForRange(const QVector<IngressSpan>& spans,
                                  int start, int length);
    void publishText(QByteArray text, bool isPrompt);
    void publishRoomUpdate();
    void trackFeetItems(QString line);
    bool filterPlainText(QDomElement, QDomNode);
    bool filterDataTags(QDomElement, QDomNode);
    // Lich-replicated room-push sequencing (<nav/> then <compass>).
    // The nav's rm id is stamped into the push signal at emission so
    // the receiver never has to pair the push with separately-delivered
    // room state (two rooms in one network chunk shear that pairing —
    // live-proven 2026-08-14).
    bool navSeenForRoomPush = false;
    bool secondCompassPending = false;
    // A room arriving after <nav> is published once, whole, at its compass
    // (or the prompt that ends it): see publishRoomUpdate's callers.
    bool roomPublishDeferred = false;
    QString roomPushId;

    GameDataContainer* gameDataContainer;

    QString gameText;
    // crtrStatus is a semantic snapshot terminated by the following prompt,
    // not by a socket/process chunk. Keep it across onProcess calls so an
    // arbitrary network split cannot publish half a roster.
    QStringList pendingCreatures;
    bool pendingCreatureSnapshot = false;
    bool creatureBoundarySeen = false;
    QDateTime time;    
    QDateTime castTime;

    QString charName;

    QString activeSpells;
    QString group;

    QString stormfrontSettings;

    QHash<QString, QVariant> scheduled;

    bool bold;
    bool initCastTime;
    bool prompt;

    QString streamCache;
    QVector<IngressSpan> streamCacheIngress;
    qint64 currentIngressSequence = 0;

    bool mono;

    bool pushStream;

    void processGameData(QString);

    QString processMonoOutput(QString line);
    QString aggregateXml(QString tag, QList<QString> lines, int &i);

    void processPushStream(QString);
    void processDynaStream(QString);

    void warnUnknownEntity(QString ref, QString xml);
    void warnInvalidXml(QString ref, QString xml);

    void writeTextLines(QString text);

    QString parseTalk(QDomElement element);
    QString toString(QDomElement element);
    QString fixInputXml(QString);
    QString stripTags(QString);
    QString addTime(QString);        
    QString wrapRoot(QString data);
    QString wrapCdata(QString data);

    QString traverseXmlNode(QDomElement element, QString text);

    void runScheduledEvents();
    void runEvent(QString event, QVariant data);

    QRegExp rxDmg;


signals:
    // One socket/work-queue batch may publish several story lines. Receivers
    // use this fence to keep automated outbound commands behind all of them.
    void ingressBatchStarted();
    void ingressBatchFinished();
    // A room push finished arriving (nav-then-compass, Lich's rule):
    // the only event that frees a burst-walking slot. Carries the
    // <nav rm=...> id of THIS push (empty when the game sent a bare
    // <nav/>), so confirmation never depends on separately-queued
    // room-number state.
    void roomPushCompleted(QString roomId);
    // Canonical one-per-movement room receipt with its socket-read
    // provenance.  Engine response transactions use this instead of the
    // repeated room-window component updates.
    void roomPushCompletedWithProvenance(QString roomId,
                                         qint64 ingressSequence);
    void updateConversationsWindow(QString);

    void updateNavigationDisplay(DirectionsList);
    void updateRoomWindowTitle(QString);
    void updateExpWindow(QString, QString);
    void experienceRefreshStarted();
    void experienceChanged(QString, QString, bool);
    void experienceRemoved(QString);
    void updateRoomWindow();
    void updateMapWindow(QString);
    void updateDeathsWindow(QString);
    void updateThoughtsWindow(QString);
    void updateArrivalsWindow(QString);
    void updateFamiliarWindow(QString);
    void updateSpellWindow(QString);
    void updateAtmosphericsWindow(QString);
    void updateGroupWindow(QString);
    void updateCombatWindow(QString);
    void updateInventory(QStringList);
    void updateContainer(QStringList);

    void updateVitals(QString, QString);
    void updateStatus(QString, QString);
    void updateCreatures(QStringList entries);
    void updateWieldLeft(QString text, QString noun, QString existId);
    void updateWieldRight(QString text, QString noun, QString existId);
    void updateSpell(QString);
    void updateActiveSpells(QStringList);
    void clearActiveSpells();

    void setTimer(int);
    void setCastTimer(int);
    void serverTimeObserved(qint64 epochSeconds);
    void roundtimeEndpointChanged(qint64 epochSeconds);
    // The same values with the packet they arrived in (ingress sequence).
    // The engine anchors a roundtime on the prompt of the SAME packet as
    // its roundTime tag: that prompt was stamped right after the command
    // was processed, so its arrival plus (tag - stamp) seconds is the
    // roundtime's end to within one network hop, never early
    // (2026-09-17: the whole-second clock guess fired every assess early).
    void serverTimeObservedWithProvenance(qint64 epochSeconds,
                                          qint64 ingressSequence);
    void roundtimeEndpointChangedWithProvenance(qint64 epochSeconds,
                                                qint64 ingressSequence);
    // The castTime tag's server-epoch endpoint, emitted the moment the tag
    // is parsed (setCastTimer stays the prompt-anchored GUI meter value).
    void castTimeEndpointChanged(qint64 epochSeconds);

    void writeScriptMessage(QByteArray);
    void setMainTitle(QString);
    void writeText(QByteArray, bool);
    void writeEngineText(QByteArray, bool, qint64 ingressSequence);
    void updateEngineRoomWindow(qint64 ingressSequence);
    void writeSettings();
    void writeModeSettings();
    void writeDefaultSettings(QString);

    void registerStreamWindow(QString, QString);
    void writeStreamWindow(QString, QString);
    void clearStreamWindow(QString);

    void gameModeIsCmgr(bool);

public slots:
    void addData(QByteArray);
    void addDataWithProvenance(GrayEngine::IngressBatch);
    // Enqueues a flush marker; the flush itself runs on the parser worker
    // in queue order. Callers must use this, never flushStream directly:
    // the old direct-slot wiring ran flushStream on the GUI thread against
    // live worker state (pre-existing race, fixed 2026-08-29).
    void requestFlushStream();

private:
    void flushStream();
};

#endif // XMLPARSERTHREAD_H
