#ifndef GRAYDR_ENGINE_INGRESSPROVENANCE_H
#define GRAYDR_ENGINE_INGRESSPROVENANCE_H

#include <QByteArray>
#include <QMetaType>
#include <QVector>

#include <utility>

namespace GrayEngine {

struct IngressChunk {
    QByteArray data;
    qint64 sequence = 0;
};

// One parser submission can contain several socket reads.  Keep their
// boundaries so a line split across reads inherits the earliest contributing
// receive sequence without making an unrelated later line stale too.
struct IngressBatch {
    QVector<IngressChunk> chunks;
    // A flush request rides the same queue as data so it executes on the
    // parser worker, serialized after everything queued before it. The
    // GUI thread must never run flushStream directly against worker state.
    bool flushRequest = false;

    void append(QByteArray data, qint64 sequence) {
        if (data.isEmpty()) return;
        IngressChunk chunk;
        chunk.data = std::move(data);
        chunk.sequence = sequence;
        chunks.append(std::move(chunk));
    }

    bool isEmpty() const { return chunks.isEmpty(); }
    void clear() { chunks.clear(); }
};

} // namespace GrayEngine

Q_DECLARE_METATYPE(GrayEngine::IngressBatch)

#endif // GRAYDR_ENGINE_INGRESSPROVENANCE_H
