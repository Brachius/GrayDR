#include "responsepresentationqueue.h"

#include <utility>

QList<ResponsePresentationQueue::Line>
ResponsePresentationQueue::begin(qint64 commandId) {
    QList<Line> visible = flush();
    if (commandId > 0) commandId_ = commandId;
    return visible;
}

QList<ResponsePresentationQueue::Line>
ResponsePresentationQueue::accept(QByteArray text, bool prompt) {
    Line line;
    line.text = std::move(text);
    line.prompt = prompt;
    if (!active() || bypass_) return {line};

    if (held_.size() >= MaximumHeldLines
            || heldBytes_ + line.text.size() > MaximumHeldBytes) {
        // Capacity is a deterministic safety boundary, not pacing.  Once it
        // is reached, publish everything in original order and remain
        // fail-open until this response transaction ends.
        QList<Line> visible;
        if (hasEcho_) {
            visible.append(echo_);
            hasEcho_ = false;
            echo_ = Line();
        }
        visible.append(held_);
        visible.append(line);
        held_.clear();
        heldBytes_ = 0;
        bypass_ = true;
        return visible;
    }

    heldBytes_ += line.text.size();
    held_.append(std::move(line));
    return {};
}

QList<ResponsePresentationQueue::Line>
ResponsePresentationQueue::deferEcho(qint64 commandId, QByteArray text) {
    Line line;
    line.text = std::move(text);
    line.echoWindow = true;
    if (!active() || bypass_ || commandId != commandId_) return {line};
    hasEcho_ = true;
    echo_ = std::move(line);
    return {};
}

void ResponsePresentationQueue::journalText(qint64 sequence) {
    if (!active() || bypass_ || sequence <= 0) return;
    for (Line& line : held_) {
        // EngineSession journals every non-empty published text line in the
        // same FIFO order in which XmlParserThread offers it for display.
        if (line.journalSequence == 0 && !line.text.isEmpty()) {
            line.journalSequence = sequence;
            return;
        }
    }
}

QList<ResponsePresentationQueue::Line>
ResponsePresentationQueue::finish(qint64 commandId,
                                  qint64 matchedTextSequence) {
    Q_UNUSED(matchedTextSequence);
    if (!active() || commandId != commandId_) return {};
    if (bypass_) {
        reset();
        return {};
    }

    // Publish in ORIGINAL stream order. The queue's job is grouping (hold
    // the window's lines until the response settles), never reordering:
    // promoting the matched receipt to the front inverted multi-line
    // responses whose receipt is their LAST line — melee attacks match
    // "Roundtime", so every jab painted its roundtime before the swing
    // text (live 2026-08-26, and present since 0.5.66; ranged commands
    // masked it because their receipt is the response's first line).
    // Lich paints pure stream order; so do we — the deferred command
    // ECHO (our own annotation, not game text) leads the group so the
    // command and its result read as one paragraph.
    QList<Line> visible;
    if (hasEcho_) visible.append(echo_);
    visible.append(held_);
    reset();
    return visible;
}

QList<ResponsePresentationQueue::Line> ResponsePresentationQueue::flush() {
    QList<Line> visible;
    if (hasEcho_) visible.append(echo_);
    visible.append(held_);
    reset();
    return visible;
}

void ResponsePresentationQueue::reset() {
    commandId_ = 0;
    held_.clear();
    heldBytes_ = 0;
    bypass_ = false;
    hasEcho_ = false;
    echo_ = Line();
}
