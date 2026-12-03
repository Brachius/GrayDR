#include "transportledger.h"

#include <utility>

namespace GrayEngine {

TransportLedger::TransportLedger(EventSequence* sequence, int maximumEvents,
                                 qint64 maximumPayloadBytes)
    : sequence_(sequence != nullptr ? sequence : &ownedSequence_),
      maximumEvents_(qMax(1, maximumEvents)),
      maximumPayloadBytes_(qMax<qint64>(1, maximumPayloadBytes)) {}

qint64 TransportLedger::beginConnection(qint64 timestampMs) {
    ++connectionEpoch_;
    TransportEvent event;
    event.timestampMs = timestampMs;
    event.connectionEpoch = connectionEpoch_;
    event.kind = TransportEventKind::Connected;
    event.purpose = QStringLiteral("connection-opened");
    return append(std::move(event));
}

qint64 TransportLedger::appendInbound(QByteArray payload, qint64 timestampMs,
                                      QString purpose) {
    TransportEvent event;
    event.timestampMs = timestampMs;
    event.connectionEpoch = connectionEpoch_;
    event.kind = TransportEventKind::InboundBytes;
    event.payload = std::move(payload);
    event.purpose = std::move(purpose);
    return append(std::move(event));
}

qint64 TransportLedger::appendOutbound(QByteArray payload, qint64 timestampMs,
                                       qint64 commandId, int commandSource,
                                       bool containsAuthenticationSecret,
                                       QString purpose, QString commandOwner) {
    TransportEvent event;
    event.timestampMs = timestampMs;
    event.connectionEpoch = connectionEpoch_;
    event.kind = TransportEventKind::OutboundBytes;
    event.payload = std::move(payload);
    event.commandId = commandId;
    event.commandSource = commandSource;
    event.commandOwner = std::move(commandOwner);
    event.containsAuthenticationSecret = containsAuthenticationSecret;
    event.purpose = std::move(purpose);
    return append(std::move(event));
}

qint64 TransportLedger::endConnection(qint64 timestampMs) {
    TransportEvent event;
    event.timestampMs = timestampMs;
    event.connectionEpoch = connectionEpoch_;
    event.kind = TransportEventKind::Disconnected;
    event.purpose = QStringLiteral("connection-closed");
    return append(std::move(event));
}

qint64 TransportLedger::sequence() const {
    return sequence_->current();
}

qint64 TransportLedger::currentEpoch() const {
    return connectionEpoch_;
}

QList<TransportEvent> TransportLedger::eventsAfter(qint64 sequence) const {
    QList<TransportEvent> result;
    for (const TransportEvent& event : events_) {
        if (event.sequence > sequence) result.append(event);
    }
    return result;
}

int TransportLedger::size() const {
    return events_.size();
}

qint64 TransportLedger::retainedPayloadBytes() const {
    return retainedPayloadBytes_;
}

qint64 TransportLedger::discardedEvents() const {
    return discardedEvents_;
}

qint64 TransportLedger::discardedPayloadBytes() const {
    return discardedPayloadBytes_;
}

qint64 TransportLedger::discardedThroughSequence() const {
    return discardedThroughSequence_;
}

bool TransportLedger::hasDataLossAfter(qint64 sequence) const {
    return discardedThroughSequence_ > sequence;
}

void TransportLedger::setRetentionEnabled(bool enabled) {
    if (retentionEnabled_ == enabled)
        return;
    retentionEnabled_ = enabled;
    if (!retentionEnabled_) {
        QList<TransportEvent> empty;
        events_.swap(empty);
        retainedPayloadBytes_ = 0;
    }
}

bool TransportLedger::retentionEnabled() const {
    return retentionEnabled_;
}

void TransportLedger::setEventObserver(TransportEventObserver* observer) {
    eventObserver_ = observer;
    eventObserverError_.clear();
}

TransportEventObserver* TransportLedger::eventObserver() const {
    return eventObserver_;
}

QString TransportLedger::eventObserverError() const {
    return eventObserverError_;
}

qint64 TransportLedger::append(TransportEvent event) {
    event.sequence = sequence_->next();
    if (eventObserver_) {
        QString error;
        if (!eventObserver_->recordTransportEvent(event, &error)) {
            eventObserverError_ = error.isEmpty()
                ? QStringLiteral("Transport event observer failed without diagnostics.") : error;
            eventObserver_ = nullptr;
        }
    }
    const qint64 appendedSequence = event.sequence;
    if (!retentionEnabled_)
        return appendedSequence;
    retainedPayloadBytes_ += event.payload.size();
    events_.append(std::move(event));
    enforceRetention();
    return appendedSequence;
}

void TransportLedger::enforceRetention() {
    // Preserve the newest socket operation whole even if an unusually large
    // single read exceeds the byte target. Any older eviction is explicit.
    while (events_.size() > 1
           && (events_.size() > maximumEvents_
               || retainedPayloadBytes_ > maximumPayloadBytes_)) {
        const TransportEvent discarded = events_.takeFirst();
        retainedPayloadBytes_ -= discarded.payload.size();
        ++discardedEvents_;
        discardedPayloadBytes_ += discarded.payload.size();
        discardedThroughSequence_ = discarded.sequence;
    }
}

} // namespace GrayEngine
