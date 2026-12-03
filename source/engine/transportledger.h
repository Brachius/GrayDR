#ifndef GRAYDR_ENGINE_TRANSPORTLEDGER_H
#define GRAYDR_ENGINE_TRANSPORTLEDGER_H

#include "eventsequence.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace GrayEngine {

enum class TransportEventKind {
    Connected,
    InboundBytes,
    OutboundBytes,
    Disconnected
};

struct TransportEvent {
    qint64 sequence = 0;
    qint64 timestampMs = 0;
    qint64 connectionEpoch = 0;
    TransportEventKind kind = TransportEventKind::Connected;
    QByteArray payload;
    qint64 commandId = 0;
    int commandSource = -1;
    QString commandOwner;
    bool privateData = true;
    bool containsAuthenticationSecret = false;
    QString purpose;
};

class TransportEventObserver {
public:
    virtual ~TransportEventObserver() = default;
    virtual bool recordTransportEvent(const TransportEvent& event,
                                      QString* error = nullptr) = 0;
};

// Bounded in-memory ledger of exact socket bytes. Records are private by
// default and are not a persistence or fixture-promotion API.
class TransportLedger {
public:
    explicit TransportLedger(EventSequence* sequence = nullptr,
                             int maximumEvents = 4096,
                             qint64 maximumPayloadBytes = 8 * 1024 * 1024);

    qint64 beginConnection(qint64 timestampMs);
    qint64 appendInbound(QByteArray payload, qint64 timestampMs,
                         QString purpose = QStringLiteral("socket-read"));
    qint64 appendOutbound(QByteArray payload, qint64 timestampMs,
                          qint64 commandId = 0, int commandSource = -1,
                          bool containsAuthenticationSecret = false,
                          QString purpose = QStringLiteral("socket-write"),
                          QString commandOwner = {});
    qint64 endConnection(qint64 timestampMs);

    qint64 sequence() const;
    qint64 currentEpoch() const;
    QList<TransportEvent> eventsAfter(qint64 sequence) const;
    int size() const;
    qint64 retainedPayloadBytes() const;
    qint64 discardedEvents() const;
    qint64 discardedPayloadBytes() const;
    qint64 discardedThroughSequence() const;
    bool hasDataLossAfter(qint64 sequence) const;
    void setRetentionEnabled(bool enabled);
    bool retentionEnabled() const;
    void setEventObserver(TransportEventObserver* observer);
    TransportEventObserver* eventObserver() const;
    QString eventObserverError() const;

private:
    qint64 append(TransportEvent event);
    void enforceRetention();

    EventSequence ownedSequence_;
    EventSequence* sequence_ = nullptr;
    int maximumEvents_ = 4096;
    qint64 maximumPayloadBytes_ = 8 * 1024 * 1024;
    qint64 connectionEpoch_ = 0;
    qint64 retainedPayloadBytes_ = 0;
    qint64 discardedEvents_ = 0;
    qint64 discardedPayloadBytes_ = 0;
    qint64 discardedThroughSequence_ = 0;
    bool retentionEnabled_ = true;
    QList<TransportEvent> events_;
    TransportEventObserver* eventObserver_ = nullptr;
    QString eventObserverError_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRANSPORTLEDGER_H
