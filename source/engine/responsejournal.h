#ifndef GRAYDR_ENGINE_RESPONSEJOURNAL_H
#define GRAYDR_ENGINE_RESPONSEJOURNAL_H

#include "nativematcher.h"
#include "eventsequence.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

namespace GrayEngine {

enum class ResponseEventKind {
    Text,
    Prompt,
    Room,
    Inventory,
    Container,
    Vital,
    Status,
    CommandDispatched,
    Disconnected
};

struct ResponseEvent {
    qint64 sequence = 0;
    qint64 ingressSequence = 0;
    qint64 timestampMs = 0;
    ResponseEventKind kind = ResponseEventKind::Text;
    QString renderedText;
    QString scriptText;
    bool lineComplete = true;
    bool textStartsLine = true;
    qint64 commandId = 0;
    QString commandText;
    int commandSource = -1;
    QString commandOwner;
    QString domainId;
    QString domainValue;
};

struct ResponseHistoryOptions;
struct ResponseHistoryResult;

class ResponseJournal {
public:
    static constexpr int DefaultMaximumEvents = 2048;

    explicit ResponseJournal(int maximumEvents = DefaultMaximumEvents,
                             EventSequence* sequence = nullptr);

    static QString normalizeRenderedText(QString renderedText);

    qint64 appendText(QString renderedText, QString scriptText, bool lineComplete,
                      qint64 timestampMs, qint64 ingressSequence = 0);
    qint64 appendRenderedText(QString renderedText, bool lineComplete,
                              qint64 timestampMs, qint64 ingressSequence = 0);
    qint64 appendPrompt(qint64 timestampMs, qint64 ingressSequence = 0);
    qint64 appendRoom(qint64 timestampMs, qint64 ingressSequence = 0);
    qint64 appendInventory(qint64 timestampMs);
    qint64 appendContainer(qint64 timestampMs);
    qint64 appendVital(QString id, QString value, qint64 timestampMs);
    qint64 appendStatus(QString id, QString value, qint64 timestampMs);
    qint64 appendCommandDispatched(qint64 commandId, QString commandText,
                                   int commandSource, qint64 timestampMs,
                                   QString commandOwner = {},
                                   qint64 ingressFenceSequence = 0);
    qint64 appendDisconnected(qint64 timestampMs);
    qint64 sequence() const;
    QList<ResponseEvent> eventsAfter(qint64 sequence) const;
    QString renderedTextBetween(qint64 startSequence, qint64 endSequence) const;
    int size() const;
    // Diagnostic: approximate retained string bytes across all events
    // (memory-growth attribution, 2026-08-27; .memory report
    // 2026-08-31). Not a precise allocator measure; comparable across
    // samples of the same build.
    qint64 retainedTextBytes() const;
    qint64 discardedThroughSequence() const;
    bool hasDataLossAfter(qint64 sequence) const;
    ResponseHistoryResult queryTextHistory(
        const ResponseHistoryOptions& options) const;

private:
    qint64 append(ResponseEvent event);

    int maximumEvents_ = DefaultMaximumEvents;
    EventSequence ownedSequence_;
    EventSequence* sequence_ = nullptr;
    qint64 discardedThroughSequence_ = 0;
    qint64 discardedTextThroughSequence_ = 0;
    bool nextTextStartsLine_ = true;
    QList<ResponseEvent> events_;
};

struct ResponsePattern {
    QString pattern;
    NativeRegexOptions options;
};

enum class ResponseHistoryReason {
    Complete,
    DataLoss,
    RegexError,
    InvalidPattern,
    InvalidRequest
};

struct ResponseHistoryOptions {
    int maximumLines = 0;
    QList<ResponsePattern> patterns;
};

struct ResponseHistoryResult {
    ResponseHistoryReason reason = ResponseHistoryReason::Complete;
    QStringList lines;
    int maximumLines = 0;
    int availableLineCount = 0;
    int scannedLineCount = 0;
    bool retentionTruncated = false;
    qint64 discardedTextThroughSequence = 0;
    qint64 startSequence = 0;
    qint64 endSequence = 0;
    int patternIndex = -1;
    NativeMatchFailure regexFailure = NativeMatchFailure::None;
    QString error;
};

enum class ResponseMatchScope {
    Line,
    Buffer
};

enum class ResponseReason {
    Pending,
    Set,
    Match,
    Prompt,
    Room,
    Disconnected,
    DataLoss,
    Timeout,
    RegexError,
    InvalidPattern,
    // The engine's blocker recovery (stun/web/posture/performing) gave up:
    // the game refused the recovery outright or the wall wait expired.
    // matchedText carries the decisive game line, error the explanation.
    Blocked
};

struct ResponseTransactionOptions {
    ResponseMatchScope scope = ResponseMatchScope::Line;
    int timeoutMs = 15000;
    int dispatchTimeoutMs = 15000;
    bool completeOnPrompt = false;
    bool completeOnRoom = false;
    // The submitter owns the "...wait N seconds"/typeahead retry for this
    // command (travel: its step, burst and recovery bookkeeping re-send a
    // rebuffed move). Everything else leaves the retry to the engine's
    // send layer — the ONE actor that reacts to a rebuff (user law
    // 2026-09-15).
    bool callerOwnsRebuff = false;
    // A pipelined command remains response-tracked but does not occupy the
    // router's single serial response lane. This is reserved for bounded
    // protocols (travel typeahead) that own their own ordered confirmation
    // window. Ordinary script commands must retain the default false.
    bool allowPipelinedDispatch = false;
    // Pipelined room transactions all dispatch before the first room arrives.
    // Their ordinal keeps command N open until room event N instead of letting
    // the first room falsely complete every command in the window.
    int completeOnRoomOrdinal = 1;
    // Lich::Util.issue_command(command, start, /<prompt/) shape (2026-09-17):
    // when set, a prompt completes the transaction ONLY after some line has
    // matched this pattern. Prompts before that (the game's periodic
    // spell-window refresh carries one; ambient traffic; a late answer to
    // the previous command) no longer close a prompt-completed read empty
    // — Alaint's TOUCH read closed on the refresh's prompt and an injured
    // Dehaka was skipped. Empty = the plain complete-on-prompt behavior.
    QString promptAfterPattern;
    NativeRegexOptions promptAfterOptions;
    // Game-lag guard (Brachius 2026-10-01): the timeoutMs clock does not run
    // while the game is silent. After a one-second grace from the send,
    // the first thing the game sends at all (text, prompt, room, any
    // status) starts it. Alaint's appraisal: the game froze ~18 s right
    // after "put my suede pouch in my haversack", the 15 s wait expired,
    // and the answer arrived 0.6 s later. No backstop by design: a game
    // that never speaks again leaves the wait open (a disconnect still
    // ends it). Script commands only; travel keeps its own clock.
    bool timeoutStartsOnGameActivity = false;
    int maximumBufferCharacters = 8192;
    int maximumDiagnosticLines = 40;
};

struct ResponseTransactionResult {
    ResponseReason reason = ResponseReason::Pending;
    int patternIndex = -1;
    QString input;
    QString matchedText;
    QStringList captures;
    QVector<bool> captureMatched;
    QHash<QString, QString> namedCaptures;
    NativeMatchFailure regexFailure = NativeMatchFailure::None;
    QString error;
    qint64 transactionId = 0;
    qint64 commandId = 0;
    qint64 submissionSequence = 0;
    qint64 submissionTimestampMs = 0;
    qint64 dispatchSequence = 0;
    qint64 ingressFenceSequence = 0;
    qint64 dispatchTimestampMs = 0;
    QString commandText;
    int commandSource = -1;
    QString commandOwner;
    qint64 startSequence = 0;
    qint64 endSequence = 0;
    QStringList diagnosticLines;
    bool diagnosticsTruncated = false;

    bool complete() const { return reason != ResponseReason::Pending; }
};

class ResponseTransaction {
public:
    ResponseTransaction(qint64 startSequence, QList<ResponsePattern> patterns,
                        ResponseTransactionOptions options = {});

    void activate(qint64 timestampMs);
    void activateAfter(qint64 startSequence, qint64 timestampMs);
    void setIngressFence(qint64 sequence);
    ResponseTransactionResult evaluate(const ResponseJournal& journal, qint64 nowMs);
    const ResponseTransactionResult& result() const;
    // A roundtime rebuff ("...wait N seconds") discarded this command and
    // the engine is resending it: stay open, ignore every prompt until the
    // resend is dispatched, then re-fence on that dispatch so only the
    // resend's answer can complete the wait (Lich's fput retries inside
    // the same call; the script never moves on in between).
    void holdForResend(QString commandText);
    bool holdingForResend() const { return awaitingResendDispatch_; }
    // Ends the wait now with `reason`, carrying the decisive game line and
    // an explanation (engine blocker recovery that could not complete).
    void fail(ResponseReason reason, QString decisiveLine, QString error,
              qint64 sequence);

private:
    bool validatePatterns();
    bool evaluateInput(const QString& input, qint64 sequence);
    void startTimeoutClock(qint64 sendTimestampMs);
    bool consumeLineChunk(QString chunk, bool lineComplete, qint64 sequence);
    void appendDiagnostic(QString text);
    void complete(ResponseReason reason, qint64 sequence);

    QList<ResponsePattern> patterns_;
    ResponseTransactionOptions options_;
    NativeMatcher matcher_;
    ResponseTransactionResult result_;
    qint64 cursor_ = 0;
    qint64 deadlineMs_ = -1;
    // timeoutStartsOnGameActivity: game traffic at or after this moment
    // starts the deadline; -1 = not waiting to start it.
    qint64 timeoutGraceEndMs_ = -1;
    qint64 ingressFenceSequence_ = 0;
    bool active_ = false;
    QString lineBuffer_;
    QString matchBuffer_;
    int roomEventsObserved_ = 0;
    bool awaitingResendDispatch_ = false;
    QString resendText_;
    // Set once a line matched options_.promptAfterPattern.
    bool promptArmed_ = false;
};

class ResponseWatchRegistry {
public:
    static constexpr int MaximumEntries = 256;
    static constexpr int MaximumPatterns = 512;

    bool add(QString name, QList<ResponsePattern> patterns,
             const ResponseJournal& journal, qint64 nowMs,
             ResponseTransactionResult* errorResult = nullptr);
    bool contains(const QString& name) const;
    bool reset(const QString& name, const ResponseJournal& journal, qint64 nowMs);
    bool set(const QString& name, bool active, const ResponseJournal& journal);
    bool remove(const QString& name);
    void clear();
    int size() const;
    ResponseTransactionResult poll(const QString& name,
                                   const ResponseJournal& journal, qint64 nowMs,
                                   bool* found = nullptr);
    void evaluateAll(const ResponseJournal& journal, qint64 nowMs);

private:
    struct Entry {
        QList<ResponsePattern> patterns;
        std::unique_ptr<ResponseTransaction> transaction;
        bool manuallySet = false;
        bool hasResult = false;
        ResponseTransactionResult result;
    };

    static ResponseTransactionResult evaluateEntry(
        Entry& entry, const ResponseJournal& journal, qint64 nowMs);
    static std::unique_ptr<ResponseTransaction> createTransaction(
        qint64 startSequence, const QList<ResponsePattern>& patterns, qint64 nowMs);

    QHash<QString, std::shared_ptr<Entry>> entries_;
    int patternCount_ = 0;
};

class CommandResponseTransaction {
public:
    CommandResponseTransaction(qint64 transactionId, qint64 commandId,
                               qint64 submissionSequence, qint64 submissionTimestampMs,
                               QList<ResponsePattern> patterns,
                               ResponseTransactionOptions options = {});

    ResponseTransactionResult evaluate(const ResponseJournal& journal, qint64 nowMs);
    const ResponseTransactionResult& result() const;
    bool completesOnRoom() const { return options_.completeOnRoom; }
    bool completesOnPrompt() const { return options_.completeOnPrompt; }
    bool callerOwnsRebuff() const { return options_.callerOwnsRebuff; }
    const QString& commandText() const { return commandText_; }
    // False when the command has not dispatched yet (nothing to resend).
    bool holdForResend();
    // Ends the wait now (see ResponseTransaction::fail).
    void fail(ResponseReason reason, QString decisiveLine, QString error,
              qint64 sequence);

private:
    void decorateResult();
    void completeBeforeDispatch(ResponseReason reason, qint64 sequence, QString error = {});

    qint64 transactionId_ = 0;
    qint64 commandId_ = 0;
    qint64 submissionSequence_ = 0;
    qint64 submissionTimestampMs_ = 0;
    qint64 scanCursor_ = 0;
    qint64 dispatchSequence_ = 0;
    qint64 dispatchTimestampMs_ = 0;
    QString commandText_;
    int commandSource_ = -1;
    QString commandOwner_;
    ResponseTransactionOptions options_;
    std::unique_ptr<ResponseTransaction> response_;
    ResponseTransactionResult result_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RESPONSEJOURNAL_H
