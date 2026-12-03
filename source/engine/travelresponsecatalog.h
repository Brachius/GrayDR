#ifndef GRAYDR_ENGINE_TRAVELRESPONSECATALOG_H
#define GRAYDR_ENGINE_TRAVELRESPONSECATALOG_H

#include <QList>
#include <QMap>
#include <QString>
#include <QtGlobal>

namespace GrayEngine {

// Editable game-message catalog for travel (data/travel-responses.yaml).
// The engine owns only the closed category/recovery vocabulary and the
// matching mechanics; every game string lives in the data file so game
// churn is a data edit, never an engine change. Loading is fail-closed:
// unknown categories, recoveries, matcher kinds, empty/oversized text, or
// broken timings reject the file with a diagnostic instead of silently
// dropping coverage.

enum class TravelResponseCategory {
    HardFailure,
    ConditionalBlock,
    BusyWait,
    Typeahead,
    StandRequired,
    StandBlocked,
    StateWait,
    Asleep,
    Engaged,
    RetreatProgress,
    RetreatComplete,
    Visibility,
    ClosedEntrance,
    HandsFull,
    ClimbRetry,
    TraversalRetry,
    Knockdown,
    SwimRetry,
    Darkness,
    ItemAtFeet,
    VerbCorrection,
    VerbCorrectionGo,
    InjuredClimb,
    PerformanceBlock,
    FrozenWorld,
    // A guard in the way right now (Saemus at the Shard Channel Bank
    // opening, live 2026-09-25): route around it for THIS trip only; the
    // next trip tries the way again. Never a login-long bench.
    GuardedEntrance
};

enum class TravelResponseRecovery {
    AbandonMove,
    SeekAlternate,
    WaitNumberRetry,
    PauseRetry,
    StandRetry,
    PauseStandRetry,
    Stop,
    WaitStateRetry,
    WakeRetry,
    RetreatRetry,
    UnhideRetry,
    OpenRetry,
    EmptyHandsRetry,
    Retry,
    NeedsLight,
    StowFeetRetry,
    UseClimb,
    UseGo,
    StopPlayRetry
};

enum class TravelMatcherKind {
    Exact,
    Prefix,
    Suffix,
    Fragment
};

struct TravelResponseTimings {
    qint64 ordinaryMoveTimeoutMs = 0;
    int ordinaryMoveLineBudget = 0;
    qint64 commandResponseAllowanceMs = 0;
    qint64 ordinaryWaitUndershootMs = 0;
    qint64 ordinaryWaitMinimumMs = 0;
    qint64 commandWaitUndershootMs = 0;
    qint64 typeaheadRetryDelayMs = 0;
    qint64 restartRecalculateDelayMs = 0;
    qint64 climbRetryDelayMs = 0;
    qint64 dragRetryDelayMs = 0;
    qint64 standSettleDelayMs = 0;
    qint64 standRoundtimeSettleDelayMs = 0;
    int firstConnectionAbandonFailures = 0;
};

// Header-inline names so consumers of match results (session evidence, Lua
// projections, diagnostics) need no link dependency on the loader.
inline const char* travelResponseCategoryName(TravelResponseCategory category) {
    switch (category) {
    case TravelResponseCategory::HardFailure: return "hard_failure";
    case TravelResponseCategory::ConditionalBlock: return "conditional_block";
    case TravelResponseCategory::BusyWait: return "busy_wait";
    case TravelResponseCategory::Typeahead: return "typeahead";
    case TravelResponseCategory::StandRequired: return "stand_required";
    case TravelResponseCategory::StandBlocked: return "stand_blocked";
    case TravelResponseCategory::StateWait: return "state_wait";
    case TravelResponseCategory::Asleep: return "asleep";
    case TravelResponseCategory::Engaged: return "engaged";
    case TravelResponseCategory::RetreatProgress: return "retreat_progress";
    case TravelResponseCategory::RetreatComplete: return "retreat_complete";
    case TravelResponseCategory::Visibility: return "visibility";
    case TravelResponseCategory::ClosedEntrance: return "closed_entrance";
    case TravelResponseCategory::HandsFull: return "hands_full";
    case TravelResponseCategory::ClimbRetry: return "climb_retry";
    case TravelResponseCategory::TraversalRetry: return "traversal_retry";
    case TravelResponseCategory::Knockdown: return "knockdown";
    case TravelResponseCategory::SwimRetry: return "swim_retry";
    case TravelResponseCategory::Darkness: return "darkness";
    case TravelResponseCategory::ItemAtFeet: return "item_at_feet";
    case TravelResponseCategory::VerbCorrection: return "verb_correction";
    case TravelResponseCategory::VerbCorrectionGo: return "verb_correction_go";
    case TravelResponseCategory::InjuredClimb: return "injured_climb";
    case TravelResponseCategory::PerformanceBlock: return "performance_block";
    case TravelResponseCategory::FrozenWorld: return "frozen_world";
    case TravelResponseCategory::GuardedEntrance: return "guarded_entrance";
    }
    return "hard_failure";
}

inline const char* travelResponseRecoveryName(TravelResponseRecovery recovery) {
    switch (recovery) {
    case TravelResponseRecovery::AbandonMove: return "abandon_move";
    case TravelResponseRecovery::SeekAlternate: return "seek_alternate";
    case TravelResponseRecovery::WaitNumberRetry: return "wait_number_retry";
    case TravelResponseRecovery::PauseRetry: return "pause_retry";
    case TravelResponseRecovery::StandRetry: return "stand_retry";
    case TravelResponseRecovery::PauseStandRetry: return "pause_stand_retry";
    case TravelResponseRecovery::Stop: return "stop";
    case TravelResponseRecovery::WaitStateRetry: return "wait_state_retry";
    case TravelResponseRecovery::WakeRetry: return "wake_retry";
    case TravelResponseRecovery::RetreatRetry: return "retreat_retry";
    case TravelResponseRecovery::UnhideRetry: return "unhide_retry";
    case TravelResponseRecovery::OpenRetry: return "open_retry";
    case TravelResponseRecovery::EmptyHandsRetry: return "empty_hands_retry";
    case TravelResponseRecovery::Retry: return "retry";
    case TravelResponseRecovery::NeedsLight: return "needs_light";
    case TravelResponseRecovery::StowFeetRetry: return "stow_feet_retry";
    case TravelResponseRecovery::UseClimb: return "use_climb";
    case TravelResponseRecovery::UseGo: return "use_go";
    case TravelResponseRecovery::StopPlayRetry: return "stop_play_retry";
    }
    return "abandon_move";
}

struct TravelResponseMatch {
    bool matched = false;
    TravelResponseCategory category = TravelResponseCategory::HardFailure;
    TravelResponseRecovery recovery = TravelResponseRecovery::AbandonMove;
    QString matchedText; // the matcher text, not the game line
};

struct TravelResponseLoadResult {
    bool ok = false;
    QString diagnostic;
    int categoryCount = 0;
    int matcherCount = 0;
};

class TravelResponseCatalog {
public:
    static int maximumMatchers() { return 512; }
    static int maximumMatcherUtf8Bytes() { return 512; }

    TravelResponseLoadResult loadFile(const QString& path);
    TravelResponseLoadResult loadBytes(const QByteArray& bytes,
                                       const QString& sourceName);

    bool isLoaded() const { return loaded_; }
    int matcherCount() const;
    TravelResponseTimings timings() const { return timings_; }

    // First match wins within a kind; exact beats prefix beats suffix
    // beats fragment across kinds so the most specific evidence decides.
    TravelResponseMatch match(const QString& gameLine) const;

private:
    struct Entry {
        TravelResponseCategory category;
        TravelResponseRecovery recovery;
        TravelMatcherKind kind;
        QString text;
    };

    bool loaded_ = false;
    TravelResponseTimings timings_;
    QList<Entry> entries_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRAVELRESPONSECATALOG_H
