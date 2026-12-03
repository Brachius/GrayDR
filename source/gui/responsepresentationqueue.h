#ifndef RESPONSEPRESENTATIONQUEUE_H
#define RESPONSEPRESENTATIONQUEUE_H

#include <QByteArray>
#include <QList>

// RETIRED from the live GUI (2026-08-26): the story window is a pure
// pass-through (see Session::dispatchGameText). Lich session logs, the
// Warlock 3 source, and Frostbite all paint every line at arrival in
// stream order with the echo at dispatch; the game itself delivers each
// command's response as one atomic chunk, so nothing needs grouping —
// and every grouping/promotion/deferral variant of this queue manufactured
// a new ordering bug. Kept only for its unit tests until a future need.
//
// Display-only command/receipt grouping.  The engine and scripts consume game
// events immediately; this queue only decides when the main window paints
// them.  There is deliberately no clock or settle delay in this class.
class ResponsePresentationQueue {
public:
    struct Line {
        QByteArray text;
        bool prompt = false;
        qint64 journalSequence = 0;
        // Command echoes are OUR annotation, not game text; they route to
        // the raw window write and are painted directly above their own
        // response so command and result read as one paragraph while the
        // game's lines keep pure stream order (user directive 2026-08-26:
        // "the game is a story").
        bool echoWindow = false;
        // Ingress-chunk stamp: the game delivers a command's response as
        // one network chunk, so the chunk containing the matched receipt
        // IS the response paragraph — the echo is inserted at its start.
        qint64 ingressBatch = 0;
    };

    QList<Line> begin(qint64 commandId);
    QList<Line> accept(QByteArray text, bool prompt);
    // Defer this command's echo until its response settles. Returns the
    // echo for immediate paint when no group is active (or the group is
    // fail-open), so an echo can never be lost.
    QList<Line> deferEcho(qint64 commandId, QByteArray text);
    // Called at every parser ingress-batch boundary so held lines carry
    // their chunk identity.
    void noteIngressBatch() { ++ingressBatchCounter_; }
    void journalText(qint64 sequence);
    QList<Line> finish(qint64 commandId, qint64 matchedTextSequence);
    QList<Line> flush();

    bool active() const { return commandId_ > 0; }
    qint64 commandId() const { return commandId_; }

private:
    void reset();

    static constexpr int MaximumHeldLines = 512;
    static constexpr int MaximumHeldBytes = 1024 * 1024;
    qint64 commandId_ = 0;
    QList<Line> held_;
    int heldBytes_ = 0;
    bool bypass_ = false;
    bool hasEcho_ = false;
    Line echo_;
    qint64 ingressBatchCounter_ = 0;
};

#endif // RESPONSEPRESENTATIONQUEUE_H
