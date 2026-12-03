#include "responsejournal.h"

#include <QRegularExpression>

namespace GrayEngine {

constexpr int ResponseWatchRegistry::MaximumEntries;
constexpr int ResponseWatchRegistry::MaximumPatterns;

ResponseJournal::ResponseJournal(int maximumEvents, EventSequence* sequence)
    : maximumEvents_(qMax(1, maximumEvents)),
      sequence_(sequence != nullptr ? sequence : &ownedSequence_) {}

QString ResponseJournal::normalizeRenderedText(QString text) {
    // Script text must equal the text the user SEES — Lich and Warlock
    // both match against the exact displayed line, and every entity
    // this decode misses is an invisible matching failure (the &apos;
    // bug, live 2026-08-16). Hence a COMPLETE decode: every named
    // entity the pipeline can produce plus all numeric forms, instead
    // of a hand-kept partial table.
    static const QRegularExpression breaks(QStringLiteral("<br\\s*/?>"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    text.replace(breaks, QStringLiteral("\n"));
    text.remove(tags);

    static const QRegularExpression entity(
        QStringLiteral("&(#x?[0-9a-fA-F]+|[a-zA-Z]+);"));
    QString result;
    result.reserve(text.size());
    int position = 0;
    QRegularExpressionMatchIterator iterator = entity.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        result += text.midRef(position, match.capturedStart() - position);
        position = match.capturedEnd();
        const QString name = match.captured(1);
        if (name.startsWith(QLatin1String("#x"), Qt::CaseInsensitive)) {
            bool ok = false;
            const uint code = name.midRef(2).toUInt(&ok, 16);
            result += ok && code > 0 ? QString(QChar(code))
                                     : match.captured(0);
        } else if (name.startsWith(QLatin1Char('#'))) {
            bool ok = false;
            const uint code = name.midRef(1).toUInt(&ok, 10);
            result += ok && code > 0 ? QString(QChar(code))
                                     : match.captured(0);
        } else if (name == QLatin1String("amp")) {
            result += QLatin1Char('&');
        } else if (name == QLatin1String("lt")) {
            result += QLatin1Char('<');
        } else if (name == QLatin1String("gt")) {
            result += QLatin1Char('>');
        } else if (name == QLatin1String("quot")) {
            result += QLatin1Char('"');
        } else if (name == QLatin1String("apos")) {
            result += QLatin1Char('\'');
        } else if (name == QLatin1String("nbsp")) {
            result += QLatin1Char(' ');
        } else {
            // Unknown named entity: keep it visible rather than guess.
            result += match.captured(0);
        }
    }
    result += text.midRef(position);
    return result;
}

qint64 ResponseJournal::appendText(QString renderedText, QString scriptText,
                                   bool lineComplete, qint64 timestampMs,
                                   qint64 ingressSequence) {
    ResponseEvent event;
    event.ingressSequence = ingressSequence;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Text;
    event.renderedText = std::move(renderedText);
    event.scriptText = std::move(scriptText);
    event.lineComplete = lineComplete;
    event.textStartsLine = nextTextStartsLine_;
    QString boundaryText = event.scriptText;
    boundaryText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    boundaryText.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    nextTextStartsLine_ = lineComplete || boundaryText.endsWith(QLatin1Char('\n'));
    return append(std::move(event));
}

qint64 ResponseJournal::appendRenderedText(QString renderedText, bool lineComplete,
                                           qint64 timestampMs,
                                           qint64 ingressSequence) {
    const QString scriptText = normalizeRenderedText(renderedText);
    return appendText(std::move(renderedText), scriptText, lineComplete,
                      timestampMs, ingressSequence);
}

qint64 ResponseJournal::appendPrompt(qint64 timestampMs, qint64 ingressSequence) {
    ResponseEvent event;
    event.ingressSequence = ingressSequence;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Prompt;
    return append(event);
}

qint64 ResponseJournal::appendRoom(qint64 timestampMs, qint64 ingressSequence) {
    ResponseEvent event;
    event.ingressSequence = ingressSequence;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Room;
    return append(event);
}

qint64 ResponseJournal::appendInventory(qint64 timestampMs) {
    ResponseEvent event;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Inventory;
    return append(event);
}

qint64 ResponseJournal::appendContainer(qint64 timestampMs) {
    ResponseEvent event;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Container;
    return append(event);
}

qint64 ResponseJournal::appendVital(QString id, QString value, qint64 timestampMs) {
    ResponseEvent event;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Vital;
    event.domainId = std::move(id);
    event.domainValue = std::move(value);
    return append(std::move(event));
}

qint64 ResponseJournal::appendStatus(QString id, QString value, qint64 timestampMs) {
    ResponseEvent event;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Status;
    event.domainId = std::move(id);
    event.domainValue = std::move(value);
    return append(std::move(event));
}

qint64 ResponseJournal::appendCommandDispatched(qint64 commandId, QString commandText,
                                                int commandSource, qint64 timestampMs,
                                                QString commandOwner,
                                                qint64 ingressFenceSequence) {
    ResponseEvent event;
    event.ingressSequence = ingressFenceSequence;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::CommandDispatched;
    event.commandId = commandId;
    event.commandText = std::move(commandText);
    event.commandSource = commandSource;
    event.commandOwner = std::move(commandOwner);
    return append(std::move(event));
}

qint64 ResponseJournal::appendDisconnected(qint64 timestampMs) {
    ResponseEvent event;
    event.timestampMs = timestampMs;
    event.kind = ResponseEventKind::Disconnected;
    return append(event);
}

qint64 ResponseJournal::append(ResponseEvent event) {
    event.sequence = sequence_->next();
    events_.append(std::move(event));
    while (events_.size() > maximumEvents_) {
        const ResponseEvent discarded = events_.takeFirst();
        discardedThroughSequence_ = discarded.sequence;
        if (discarded.kind == ResponseEventKind::Text) {
            discardedTextThroughSequence_ = discarded.sequence;
        }
    }
    return events_.last().sequence;
}

qint64 ResponseJournal::sequence() const { return sequence_->current(); }

QList<ResponseEvent> ResponseJournal::eventsAfter(qint64 sequence) const {
    QList<ResponseEvent> result;
    for (const ResponseEvent& event : events_) {
        if (event.sequence > sequence) result.append(event);
    }
    return result;
}

QString ResponseJournal::renderedTextBetween(qint64 startSequence, qint64 endSequence) const {
    // The parser delivers one line per event with the newline already
    // stripped. Restore the boundary (same lineComplete semantics as
    // queryTextHistory) — without it a multi-line listing collapses into
    // one unparseable run (live gear-detect finding 2026-08-15).
    QString text;
    for (const ResponseEvent& event : events_) {
        if (event.sequence > startSequence && event.sequence <= endSequence
                && event.kind == ResponseEventKind::Text) {
            text += event.renderedText;
            if (event.lineComplete) text += QLatin1Char('\n');
        }
    }
    return text;
}

int ResponseJournal::size() const { return events_.size(); }

qint64 ResponseJournal::retainedTextBytes() const {
    // QString stores UTF-16: two bytes per unit. Approximate — string
    // headers and allocator slack are not counted; comparable across
    // samples of the same build.
    qint64 bytes = 0;
    for (const ResponseEvent& event : events_) {
        bytes += 2 * (event.renderedText.size() + event.scriptText.size()
                      + event.commandText.size() + event.commandOwner.size()
                      + event.domainId.size() + event.domainValue.size());
    }
    return bytes;
}

qint64 ResponseJournal::discardedThroughSequence() const {
    return discardedThroughSequence_;
}

bool ResponseJournal::hasDataLossAfter(qint64 sequence) const {
    return discardedThroughSequence_ > sequence;
}

ResponseHistoryResult ResponseJournal::queryTextHistory(
        const ResponseHistoryOptions& options) const {
    ResponseHistoryResult result;
    result.maximumLines = options.maximumLines;
    result.discardedTextThroughSequence = discardedTextThroughSequence_;
    if (options.maximumLines < 0 || options.maximumLines > 1024) {
        result.reason = ResponseHistoryReason::InvalidRequest;
        result.error = QStringLiteral("history maximumLines must be between 0 and 1024");
        return result;
    }
    if (options.patterns.size() > 64) {
        result.reason = ResponseHistoryReason::InvalidRequest;
        result.error = QStringLiteral("history patterns must contain at most 64 expressions");
        return result;
    }

    NativeMatcher matcher;
    for (int index = 0; index < options.patterns.size(); ++index) {
        QString error;
        const ResponsePattern& pattern = options.patterns.at(index);
        if (!matcher.validate(pattern.pattern, pattern.options, &error)) {
            result.reason = ResponseHistoryReason::InvalidPattern;
            result.patternIndex = index;
            result.regexFailure = NativeMatchFailure::InvalidPattern;
            result.error = error;
            return result;
        }
    }

    struct HistoryLine {
        QString text;
        qint64 startSequence = 0;
        qint64 endSequence = 0;
    };
    QList<HistoryLine> available;
    QString lineBuffer;
    qint64 lineStartSequence = 0;
    bool discardLine = false;
    bool firstRetainedText = true;
    bool droppedPartialLine = false;
    for (const ResponseEvent& event : events_) {
        if (event.kind != ResponseEventKind::Text) continue;

        QString chunk = event.scriptText;
        chunk.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        chunk.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        if (firstRetainedText && !event.textStartsLine) {
            discardLine = true;
            droppedPartialLine = true;
        }
        firstRetainedText = false;

        const QStringList parts = chunk.split(QLatin1Char('\n'), QString::KeepEmptyParts);
        for (int index = 0; index < parts.size(); ++index) {
            if (lineStartSequence == 0) lineStartSequence = event.sequence;
            lineBuffer += parts.at(index);
            const bool newlineBoundary = index < parts.size() - 1;
            const bool finalBoundary = index == parts.size() - 1 && event.lineComplete;
            if (!newlineBoundary && !finalBoundary) continue;

            if (!discardLine && !lineBuffer.trimmed().isEmpty()) {
                HistoryLine line;
                line.text = lineBuffer;
                line.startSequence = lineStartSequence;
                line.endSequence = event.sequence;
                available.append(std::move(line));
            }
            lineBuffer.clear();
            lineStartSequence = 0;
            discardLine = false;
        }
    }

    result.availableLineCount = available.size();
    const int firstIndex = options.maximumLines > 0
        ? qMax(0, available.size() - options.maximumLines)
        : 0;
    result.scannedLineCount = available.size() - firstIndex;
    if (result.scannedLineCount > 0) {
        result.startSequence = available.at(firstIndex).startSequence;
        result.endSequence = available.last().endSequence;
    }

    const bool requestedEvictedHistory = discardedTextThroughSequence_ > 0
        && (options.maximumLines == 0 || available.size() < options.maximumLines);
    const bool requestedPartialHistory = droppedPartialLine
        && (options.maximumLines == 0 || available.size() < options.maximumLines);
    result.retentionTruncated = requestedPartialHistory || requestedEvictedHistory;

    for (int lineIndex = firstIndex; lineIndex < available.size(); ++lineIndex) {
        const HistoryLine& line = available.at(lineIndex);
        bool include = options.patterns.isEmpty();
        for (int patternIndex = 0; patternIndex < options.patterns.size(); ++patternIndex) {
            const ResponsePattern& pattern = options.patterns.at(patternIndex);
            const NativeMatchResult match = matcher.match(
                pattern.pattern, line.text, pattern.options);
            if (!match.valid) {
                result.reason = match.failure == NativeMatchFailure::InvalidPattern
                    || match.failure == NativeMatchFailure::PatternLength
                    ? ResponseHistoryReason::InvalidPattern
                    : ResponseHistoryReason::RegexError;
                result.patternIndex = patternIndex;
                result.regexFailure = match.failure;
                result.error = match.error;
                result.lines.clear();
                return result;
            }
            if (match.matched) {
                include = true;
                break;
            }
        }
        if (include) result.lines.append(line.text);
    }

    result.reason = result.retentionTruncated
        ? ResponseHistoryReason::DataLoss
        : ResponseHistoryReason::Complete;
    return result;
}

ResponseTransaction::ResponseTransaction(qint64 startSequence,
                                         QList<ResponsePattern> patterns,
                                         ResponseTransactionOptions options)
    : patterns_(std::move(patterns)), options_(options), cursor_(startSequence) {
    result_.startSequence = startSequence;
    options_.maximumBufferCharacters = qMax(1, options_.maximumBufferCharacters);
    options_.maximumDiagnosticLines = qMax(1, options_.maximumDiagnosticLines);
    options_.completeOnRoomOrdinal = qMax(1, options_.completeOnRoomOrdinal);
    validatePatterns();
}

void ResponseTransaction::activate(qint64 timestampMs) {
    activateAfter(result_.startSequence, timestampMs);
}

void ResponseTransaction::activateAfter(qint64 startSequence, qint64 timestampMs) {
    if (result_.complete()) return;
    if (active_) return;
    cursor_ = startSequence;
    result_.startSequence = startSequence;
    result_.endSequence = startSequence;
    startTimeoutClock(timestampMs);
    active_ = true;
}

void ResponseTransaction::startTimeoutClock(qint64 sendTimestampMs) {
    timeoutGraceEndMs_ = -1;
    if (options_.timeoutMs <= 0) {
        deadlineMs_ = -1;
        return;
    }
    if (options_.timeoutStartsOnGameActivity) {
        // The deadline waits for the game's first sign of life after the
        // grace (evaluate); text already in flight when the command left
        // cannot start it.
        static constexpr qint64 GameActivityGraceMs = 1000;
        deadlineMs_ = -1;
        timeoutGraceEndMs_ = sendTimestampMs + GameActivityGraceMs;
        return;
    }
    deadlineMs_ = sendTimestampMs + options_.timeoutMs;
}

bool ResponseTransaction::validatePatterns() {
    for (int index = 0; index < patterns_.size(); ++index) {
        QString error;
        if (!matcher_.validate(patterns_.at(index).pattern, patterns_.at(index).options, &error)) {
            result_.reason = ResponseReason::InvalidPattern;
            result_.patternIndex = index;
            result_.error = error;
            return false;
        }
    }
    if (!options_.promptAfterPattern.isEmpty()) {
        QString error;
        if (!matcher_.validate(options_.promptAfterPattern,
                               options_.promptAfterOptions, &error)) {
            result_.reason = ResponseReason::InvalidPattern;
            result_.patternIndex = -1;
            result_.error = QStringLiteral("prompt_after: ") + error;
            return false;
        }
    }
    return true;
}

ResponseTransactionResult ResponseTransaction::evaluate(const ResponseJournal& journal,
                                                        qint64 nowMs) {
    if (result_.complete()) return result_;
    if (!active_) return result_;

    const QList<ResponseEvent> events = journal.eventsAfter(cursor_);
    if (journal.hasDataLossAfter(cursor_)) {
        result_.diagnosticsTruncated = true;
        result_.error = QStringLiteral("response journal events were evicted before evaluation");
        complete(ResponseReason::DataLoss, journal.discardedThroughSequence());
        return result_;
    }
    for (const ResponseEvent& event : events) {
        cursor_ = event.sequence;
        result_.endSequence = event.sequence;
        if (timeoutGraceEndMs_ >= 0
                && event.kind != ResponseEventKind::CommandDispatched
                && event.kind != ResponseEventKind::Disconnected
                && event.timestampMs >= timeoutGraceEndMs_) {
            timeoutGraceEndMs_ = -1;
            deadlineMs_ = event.timestampMs + options_.timeoutMs;
        }
        const bool commandCompletionEvidence =
            event.kind == ResponseEventKind::Text
            || event.kind == ResponseEventKind::Prompt
            || event.kind == ResponseEventKind::Room;
        if (commandCompletionEvidence && ingressFenceSequence_ > 0
                && event.ingressSequence > 0
                && event.ingressSequence <= ingressFenceSequence_) {
            continue;
        }
        if (event.kind == ResponseEventKind::Disconnected) {
            complete(ResponseReason::Disconnected, event.sequence);
            break;
        }
        if (awaitingResendDispatch_) {
            if (event.kind == ResponseEventKind::CommandDispatched
                    && event.commandText == resendText_) {
                awaitingResendDispatch_ = false;
                if (event.ingressSequence > 0) setIngressFence(event.ingressSequence);
                lineBuffer_.clear();
                matchBuffer_.clear();
                // The wait's clock restarts on the resend (Lich's bput:
                // `timer = Time.now` after every recovery re-send). A stun
                // or web hold can outlast the 15 s budget many times over.
                startTimeoutClock(event.timestampMs);
                continue;
            }
            // The rebuffed send was DISCARDED: nothing before the resend
            // dispatches answers this command — not the rebuff line (a
            // catch-all or "...wait" arm would otherwise close the wait
            // on it), not ambient text, not a prompt, not a room.
            if (event.kind == ResponseEventKind::Text)
                appendDiagnostic(event.scriptText);
            continue;
        }
        if (event.kind == ResponseEventKind::Prompt) {
            if (!lineBuffer_.isEmpty() && evaluateInput(lineBuffer_, event.sequence)) break;
            lineBuffer_.clear();
            // A prompt_after read ignores every prompt until its start
            // line has been seen (Lich issue_command shape).
            if (options_.completeOnPrompt
                    && (options_.promptAfterPattern.isEmpty() || promptArmed_)) {
                complete(ResponseReason::Prompt, event.sequence);
                break;
            }
            continue;
        }
        if (event.kind == ResponseEventKind::Room) {
            if (options_.completeOnRoom) {
                ++roomEventsObserved_;
                if (roomEventsObserved_ >= options_.completeOnRoomOrdinal) {
                    complete(ResponseReason::Room, event.sequence);
                    break;
                }
            }
            continue;
        }
        if (event.kind != ResponseEventKind::Text) continue;

        appendDiagnostic(event.scriptText);
        if (options_.scope == ResponseMatchScope::Buffer) {
            matchBuffer_ += event.scriptText;
            if (matchBuffer_.size() > options_.maximumBufferCharacters) {
                matchBuffer_.remove(0, matchBuffer_.size() - options_.maximumBufferCharacters);
                result_.diagnosticsTruncated = true;
            }
            if (evaluateInput(matchBuffer_, event.sequence)) break;
        } else if (consumeLineChunk(event.scriptText, event.lineComplete, event.sequence)) {
            break;
        }
    }

    if (!result_.complete() && deadlineMs_ >= 0 && nowMs >= deadlineMs_) {
        complete(ResponseReason::Timeout, cursor_);
    }
    return result_;
}

const ResponseTransactionResult& ResponseTransaction::result() const { return result_; }

void ResponseTransaction::holdForResend(QString commandText) {
    awaitingResendDispatch_ = true;
    resendText_ = std::move(commandText);
}

void ResponseTransaction::fail(ResponseReason reason, QString decisiveLine,
                               QString error, qint64 sequence) {
    if (result_.complete()) return;
    result_.matchedText = decisiveLine;
    result_.input = std::move(decisiveLine);
    result_.error = std::move(error);
    result_.patternIndex = -1;
    awaitingResendDispatch_ = false;
    complete(reason, sequence);
}

void ResponseTransaction::setIngressFence(qint64 sequence) {
    ingressFenceSequence_ = qMax<qint64>(0, sequence);
    result_.ingressFenceSequence = ingressFenceSequence_;
}

bool ResponseTransaction::consumeLineChunk(QString chunk, bool lineComplete, qint64 sequence) {
    chunk.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    chunk.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList parts = chunk.split(QLatin1Char('\n'), QString::KeepEmptyParts);
    for (int index = 0; index < parts.size(); ++index) {
        lineBuffer_ += parts.at(index);
        const bool newlineBoundary = index < parts.size() - 1;
        const bool finalBoundary = index == parts.size() - 1 && lineComplete;
        if (newlineBoundary || finalBoundary) {
            const QString line = lineBuffer_;
            lineBuffer_.clear();
            if (evaluateInput(line, sequence)) return true;
        }
    }
    return false;
}

bool ResponseTransaction::evaluateInput(const QString& input, qint64 sequence) {
    if (!promptArmed_ && !options_.promptAfterPattern.isEmpty()) {
        const NativeMatchResult start = matcher_.match(
            options_.promptAfterPattern, input, options_.promptAfterOptions);
        if (start.valid && start.matched) promptArmed_ = true;
    }
    for (int index = 0; index < patterns_.size(); ++index) {
        const ResponsePattern& pattern = patterns_.at(index);
        const NativeMatchResult match = matcher_.match(pattern.pattern, input, pattern.options);
        if (!match.valid) {
            result_.reason = match.failure == NativeMatchFailure::PatternLength ||
                             match.failure == NativeMatchFailure::InvalidPattern
                ? ResponseReason::InvalidPattern
                : ResponseReason::RegexError;
            result_.patternIndex = index;
            result_.regexFailure = match.failure;
            result_.error = match.error;
            result_.endSequence = sequence;
            return true;
        }
        if (!match.matched) continue;

        result_.reason = ResponseReason::Match;
        result_.patternIndex = index;
        result_.input = input;
        result_.matchedText = match.captures.value(0);
        result_.captures = match.captures;
        result_.captureMatched = match.captureMatched;
        result_.namedCaptures = match.namedCaptures;
        result_.endSequence = sequence;
        return true;
    }
    return false;
}

void ResponseTransaction::appendDiagnostic(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = text.split(QLatin1Char('\n'), QString::SkipEmptyParts);
    for (const QString& line : lines) {
        result_.diagnosticLines.append(line);
        if (result_.diagnosticLines.size() > options_.maximumDiagnosticLines) {
            result_.diagnosticLines.removeFirst();
            result_.diagnosticsTruncated = true;
        }
    }
}

void ResponseTransaction::complete(ResponseReason reason, qint64 sequence) {
    result_.reason = reason;
    result_.endSequence = sequence;
}

bool ResponseWatchRegistry::add(QString name, QList<ResponsePattern> patterns,
                                const ResponseJournal& journal, qint64 nowMs,
                                ResponseTransactionResult* errorResult) {
    if (name.isEmpty() || patterns.isEmpty() || patterns.size() > 64) {
        if (errorResult != nullptr) {
            errorResult->reason = ResponseReason::InvalidPattern;
            errorResult->error = QStringLiteral(
                "response watches require a name and 1 through 64 patterns");
        }
        return false;
    }
    if (!entries_.contains(name) && entries_.size() >= MaximumEntries) {
        if (errorResult != nullptr) {
            errorResult->reason = ResponseReason::InvalidPattern;
            errorResult->error = QStringLiteral(
                "response watches support at most %1 active names")
                                     .arg(MaximumEntries);
        }
        return false;
    }
    const int replacedPatternCount = entries_.contains(name)
        ? entries_.value(name)->patterns.size() : 0;
    const int candidatePatternCount = patternCount_ - replacedPatternCount
        + patterns.size();
    if (candidatePatternCount > MaximumPatterns) {
        if (errorResult != nullptr) {
            errorResult->reason = ResponseReason::InvalidPattern;
            errorResult->error = QStringLiteral(
                "response watches support at most %1 active patterns")
                                     .arg(MaximumPatterns);
        }
        return false;
    }

    std::shared_ptr<Entry> entry(new Entry());
    entry->patterns = std::move(patterns);
    entry->transaction = createTransaction(journal.sequence(), entry->patterns, nowMs);
    const ResponseTransactionResult initial = entry->transaction->result();
    if (initial.reason == ResponseReason::InvalidPattern) {
        if (errorResult != nullptr) *errorResult = initial;
        return false;
    }
    entries_.insert(std::move(name), std::move(entry));
    patternCount_ = candidatePatternCount;
    return true;
}

bool ResponseWatchRegistry::contains(const QString& name) const {
    return entries_.contains(name);
}

bool ResponseWatchRegistry::reset(const QString& name,
                                  const ResponseJournal& journal, qint64 nowMs) {
    const auto iterator = entries_.find(name);
    if (iterator == entries_.end()) return false;
    const std::shared_ptr<Entry>& entry = iterator.value();
    entry->transaction = createTransaction(journal.sequence(), entry->patterns, nowMs);
    entry->manuallySet = false;
    entry->hasResult = false;
    entry->result = {};
    return true;
}

bool ResponseWatchRegistry::set(const QString& name, bool active,
                                const ResponseJournal& journal) {
    const auto iterator = entries_.find(name);
    if (iterator == entries_.end()) return false;
    if (!active) return reset(name, journal, 0);

    const std::shared_ptr<Entry>& entry = iterator.value();
    entry->manuallySet = true;
    entry->hasResult = true;
    entry->result = {};
    entry->result.reason = ResponseReason::Set;
    entry->result.startSequence = journal.sequence();
    entry->result.endSequence = journal.sequence();
    return true;
}

bool ResponseWatchRegistry::remove(const QString& name) {
    const auto iterator = entries_.find(name);
    if (iterator == entries_.end()) return false;
    patternCount_ -= iterator.value()->patterns.size();
    entries_.erase(iterator);
    return true;
}

void ResponseWatchRegistry::clear() {
    entries_.clear();
    patternCount_ = 0;
}

int ResponseWatchRegistry::size() const {
    return entries_.size();
}

ResponseTransactionResult ResponseWatchRegistry::poll(
        const QString& name, const ResponseJournal& journal, qint64 nowMs,
        bool* found) {
    const auto iterator = entries_.find(name);
    const bool exists = iterator != entries_.end();
    if (found != nullptr) *found = exists;
    if (!exists) return {};
    const std::shared_ptr<Entry>& entry = iterator.value();
    return evaluateEntry(*entry, journal, nowMs);
}

void ResponseWatchRegistry::evaluateAll(const ResponseJournal& journal, qint64 nowMs) {
    for (const std::shared_ptr<Entry>& entry : entries_) {
        evaluateEntry(*entry, journal, nowMs);
    }
}

ResponseTransactionResult ResponseWatchRegistry::evaluateEntry(
        Entry& entry, const ResponseJournal& journal, qint64 nowMs) {
    if (entry.manuallySet) return entry.result;

    for (;;) {
        const ResponseTransactionResult current = entry.transaction->evaluate(journal, nowMs);
        if (current.reason == ResponseReason::Pending) {
            return entry.hasResult ? entry.result : current;
        }

        entry.hasResult = true;
        entry.result = current;
        if (current.reason != ResponseReason::Match) return entry.result;

        entry.transaction = createTransaction(
            current.endSequence, entry.patterns, nowMs);
    }
}

std::unique_ptr<ResponseTransaction> ResponseWatchRegistry::createTransaction(
        qint64 startSequence, const QList<ResponsePattern>& patterns, qint64 nowMs) {
    ResponseTransactionOptions options;
    options.timeoutMs = 0;
    options.completeOnPrompt = false;
    options.maximumDiagnosticLines = 1;
    std::unique_ptr<ResponseTransaction> transaction(
        new ResponseTransaction(startSequence, patterns, options));
    transaction->activateAfter(startSequence, nowMs);
    return transaction;
}

CommandResponseTransaction::CommandResponseTransaction(
        qint64 transactionId, qint64 commandId, qint64 submissionSequence,
        qint64 submissionTimestampMs, QList<ResponsePattern> patterns,
        ResponseTransactionOptions options)
    : transactionId_(transactionId), commandId_(commandId),
      submissionSequence_(submissionSequence), submissionTimestampMs_(submissionTimestampMs),
      scanCursor_(submissionSequence), options_(options),
      response_(new ResponseTransaction(submissionSequence, std::move(patterns), options)) {
    result_ = response_->result();
    decorateResult();
}

ResponseTransactionResult CommandResponseTransaction::evaluate(const ResponseJournal& journal,
                                                                qint64 nowMs) {
    if (result_.complete()) return result_;

    if (dispatchSequence_ == 0) {
        const QList<ResponseEvent> events = journal.eventsAfter(scanCursor_);
        const bool cursorGap = journal.hasDataLossAfter(scanCursor_);
        qint64 disconnectSequence = 0;
        for (const ResponseEvent& event : events) {
            scanCursor_ = event.sequence;
            if (event.kind == ResponseEventKind::Disconnected) {
                disconnectSequence = event.sequence;
            }
            if (event.kind == ResponseEventKind::CommandDispatched
                    && event.commandId == commandId_) {
                dispatchSequence_ = event.sequence;
                dispatchTimestampMs_ = event.timestampMs;
                commandText_ = event.commandText;
                commandSource_ = event.commandSource;
                commandOwner_ = event.commandOwner;
                response_->activateAfter(dispatchSequence_, dispatchTimestampMs_);
                response_->setIngressFence(event.ingressSequence);
                break;
            }
        }

        if (dispatchSequence_ == 0) {
            if (cursorGap) {
                result_.diagnosticsTruncated = true;
                completeBeforeDispatch(
                    ResponseReason::DataLoss, journal.discardedThroughSequence(),
                    QStringLiteral("command dispatch journal events were evicted before evaluation"));
            } else if (disconnectSequence > 0) {
                completeBeforeDispatch(ResponseReason::Disconnected, disconnectSequence);
            }
            if (result_.complete()) return result_;
            if (options_.dispatchTimeoutMs > 0
                    && nowMs >= submissionTimestampMs_ + options_.dispatchTimeoutMs) {
                completeBeforeDispatch(ResponseReason::Timeout, scanCursor_,
                                       QStringLiteral("timed out waiting for command dispatch"));
            }
            return result_;
        }
    }

    result_ = response_->evaluate(journal, nowMs);
    decorateResult();
    return result_;
}

bool CommandResponseTransaction::holdForResend() {
    if (dispatchSequence_ == 0 || result_.complete()) return false;
    response_->holdForResend(commandText_);
    return true;
}

void CommandResponseTransaction::fail(ResponseReason reason, QString decisiveLine,
                                      QString error, qint64 sequence) {
    if (result_.complete()) return;
    if (dispatchSequence_ == 0) {
        completeBeforeDispatch(reason, sequence, std::move(error));
        result_.matchedText = decisiveLine;
        result_.input = std::move(decisiveLine);
        return;
    }
    response_->fail(reason, std::move(decisiveLine), std::move(error), sequence);
    result_ = response_->result();
    decorateResult();
}

const ResponseTransactionResult& CommandResponseTransaction::result() const {
    return result_;
}

void CommandResponseTransaction::decorateResult() {
    result_.transactionId = transactionId_;
    result_.commandId = commandId_;
    result_.submissionSequence = submissionSequence_;
    result_.submissionTimestampMs = submissionTimestampMs_;
    result_.dispatchSequence = dispatchSequence_;
    result_.ingressFenceSequence = response_
        ? response_->result().ingressFenceSequence : 0;
    result_.dispatchTimestampMs = dispatchTimestampMs_;
    result_.commandText = commandText_;
    result_.commandSource = commandSource_;
    result_.commandOwner = commandOwner_;
}

void CommandResponseTransaction::completeBeforeDispatch(ResponseReason reason, qint64 sequence,
                                                        QString error) {
    result_.reason = reason;
    result_.startSequence = submissionSequence_;
    result_.endSequence = sequence;
    result_.error = std::move(error);
    decorateResult();
}

} // namespace GrayEngine
