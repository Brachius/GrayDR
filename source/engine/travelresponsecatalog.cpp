#include "travelresponsecatalog.h"

#include "useryamladapter.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace GrayEngine {

namespace {

bool categoryFromName(const QString& name, TravelResponseCategory* out)
{
    static const QMap<QString, TravelResponseCategory> table = {
        {QStringLiteral("hard_failure"), TravelResponseCategory::HardFailure},
        {QStringLiteral("conditional_block"), TravelResponseCategory::ConditionalBlock},
        {QStringLiteral("busy_wait"), TravelResponseCategory::BusyWait},
        {QStringLiteral("typeahead"), TravelResponseCategory::Typeahead},
        {QStringLiteral("stand_required"), TravelResponseCategory::StandRequired},
        {QStringLiteral("stand_blocked"), TravelResponseCategory::StandBlocked},
        {QStringLiteral("state_wait"), TravelResponseCategory::StateWait},
        {QStringLiteral("asleep"), TravelResponseCategory::Asleep},
        {QStringLiteral("engaged"), TravelResponseCategory::Engaged},
        {QStringLiteral("retreat_progress"), TravelResponseCategory::RetreatProgress},
        {QStringLiteral("retreat_complete"), TravelResponseCategory::RetreatComplete},
        {QStringLiteral("visibility"), TravelResponseCategory::Visibility},
        {QStringLiteral("closed_entrance"), TravelResponseCategory::ClosedEntrance},
        {QStringLiteral("hands_full"), TravelResponseCategory::HandsFull},
        {QStringLiteral("climb_retry"), TravelResponseCategory::ClimbRetry},
        {QStringLiteral("traversal_retry"), TravelResponseCategory::TraversalRetry},
        {QStringLiteral("knockdown"), TravelResponseCategory::Knockdown},
        {QStringLiteral("swim_retry"), TravelResponseCategory::SwimRetry},
        {QStringLiteral("darkness"), TravelResponseCategory::Darkness},
        {QStringLiteral("item_at_feet"), TravelResponseCategory::ItemAtFeet},
        {QStringLiteral("verb_correction"), TravelResponseCategory::VerbCorrection},
        {QStringLiteral("verb_correction_go"), TravelResponseCategory::VerbCorrectionGo},
        {QStringLiteral("injured_climb"), TravelResponseCategory::InjuredClimb},
        {QStringLiteral("performance_block"), TravelResponseCategory::PerformanceBlock},
        {QStringLiteral("frozen_world"), TravelResponseCategory::FrozenWorld},
        {QStringLiteral("guarded_entrance"), TravelResponseCategory::GuardedEntrance}
    };
    const auto it = table.constFind(name);
    if (it == table.constEnd())
        return false;
    *out = it.value();
    return true;
}

bool recoveryFromName(const QString& name, TravelResponseRecovery* out)
{
    static const QMap<QString, TravelResponseRecovery> table = {
        {QStringLiteral("abandon_move"), TravelResponseRecovery::AbandonMove},
        {QStringLiteral("seek_alternate"), TravelResponseRecovery::SeekAlternate},
        {QStringLiteral("wait_number_retry"), TravelResponseRecovery::WaitNumberRetry},
        {QStringLiteral("pause_retry"), TravelResponseRecovery::PauseRetry},
        {QStringLiteral("stand_retry"), TravelResponseRecovery::StandRetry},
        {QStringLiteral("pause_stand_retry"), TravelResponseRecovery::PauseStandRetry},
        {QStringLiteral("stop"), TravelResponseRecovery::Stop},
        {QStringLiteral("wait_state_retry"), TravelResponseRecovery::WaitStateRetry},
        {QStringLiteral("wake_retry"), TravelResponseRecovery::WakeRetry},
        {QStringLiteral("retreat_retry"), TravelResponseRecovery::RetreatRetry},
        {QStringLiteral("unhide_retry"), TravelResponseRecovery::UnhideRetry},
        {QStringLiteral("open_retry"), TravelResponseRecovery::OpenRetry},
        {QStringLiteral("empty_hands_retry"), TravelResponseRecovery::EmptyHandsRetry},
        {QStringLiteral("retry"), TravelResponseRecovery::Retry},
        {QStringLiteral("needs_light"), TravelResponseRecovery::NeedsLight},
        {QStringLiteral("stow_feet_retry"), TravelResponseRecovery::StowFeetRetry},
        {QStringLiteral("use_climb"), TravelResponseRecovery::UseClimb},
        {QStringLiteral("use_go"), TravelResponseRecovery::UseGo},
        {QStringLiteral("stop_play_retry"), TravelResponseRecovery::StopPlayRetry}
    };
    const auto it = table.constFind(name);
    if (it == table.constEnd())
        return false;
    *out = it.value();
    return true;
}

bool matcherKindFromName(const QString& name, TravelMatcherKind* out)
{
    if (name == QStringLiteral("exact")) { *out = TravelMatcherKind::Exact; return true; }
    if (name == QStringLiteral("prefix")) { *out = TravelMatcherKind::Prefix; return true; }
    if (name == QStringLiteral("suffix")) { *out = TravelMatcherKind::Suffix; return true; }
    if (name == QStringLiteral("fragment")) { *out = TravelMatcherKind::Fragment; return true; }
    return false;
}

bool readTiming(const QJsonObject& timings, const QString& key, qint64* out,
                QString* diagnostic)
{
    const QJsonValue value = timings.value(key);
    if (!value.isDouble() || value.toDouble() < 0) {
        *diagnostic = QStringLiteral("timing %1 must be a non-negative number").arg(key);
        return false;
    }
    *out = static_cast<qint64>(value.toDouble());
    return true;
}

int kindSpecificity(TravelMatcherKind kind)
{
    switch (kind) {
    case TravelMatcherKind::Exact: return 0;
    case TravelMatcherKind::Prefix: return 1;
    case TravelMatcherKind::Suffix: return 2;
    case TravelMatcherKind::Fragment: return 3;
    }
    return 3;
}

} // namespace

TravelResponseLoadResult TravelResponseCatalog::loadFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        TravelResponseLoadResult result;
        result.diagnostic = QStringLiteral("travel response catalog is unavailable");
        return result;
    }
    return loadBytes(file.readAll(), path);
}

TravelResponseLoadResult TravelResponseCatalog::loadBytes(
    const QByteArray& bytes, const QString& sourceName)
{
    TravelResponseLoadResult result;
    loaded_ = false;
    entries_.clear();
    timings_ = TravelResponseTimings();

    const UserYamlParseResult parsed =
        UserYamlAdapter::parse(bytes, sourceName, UserYamlLimits());
    if (!parsed.ok) {
        result.diagnostic = parsed.diagnostic.message;
        return result;
    }

    if (parsed.document.value(QStringLiteral("schema_version")).toInt() != 1) {
        result.diagnostic = QStringLiteral("unsupported travel response schema version");
        return result;
    }

    const QJsonValue timingsValue = parsed.document.value(QStringLiteral("timings"));
    if (!timingsValue.isObject()) {
        result.diagnostic = QStringLiteral("timings must be a mapping");
        return result;
    }
    const QJsonObject timings = timingsValue.toObject();
    qint64 lineBudget = 0;
    qint64 abandonFailures = 0;
    if (!readTiming(timings, QStringLiteral("ordinary_move_timeout_ms"),
                    &timings_.ordinaryMoveTimeoutMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("ordinary_move_line_budget"),
                    &lineBudget, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("command_response_allowance_ms"),
                    &timings_.commandResponseAllowanceMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("ordinary_wait_undershoot_ms"),
                    &timings_.ordinaryWaitUndershootMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("ordinary_wait_minimum_ms"),
                    &timings_.ordinaryWaitMinimumMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("command_wait_undershoot_ms"),
                    &timings_.commandWaitUndershootMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("typeahead_retry_delay_ms"),
                    &timings_.typeaheadRetryDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("restart_recalculate_delay_ms"),
                    &timings_.restartRecalculateDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("climb_retry_delay_ms"),
                    &timings_.climbRetryDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("drag_retry_delay_ms"),
                    &timings_.dragRetryDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("stand_settle_delay_ms"),
                    &timings_.standSettleDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("stand_roundtime_settle_delay_ms"),
                    &timings_.standRoundtimeSettleDelayMs, &result.diagnostic) ||
        !readTiming(timings, QStringLiteral("first_connection_abandon_failures"),
                    &abandonFailures, &result.diagnostic)) {
        return result;
    }
    timings_.ordinaryMoveLineBudget = static_cast<int>(lineBudget);
    timings_.firstConnectionAbandonFailures = static_cast<int>(abandonFailures);

    const QJsonValue responsesValue = parsed.document.value(QStringLiteral("responses"));
    if (!responsesValue.isArray()) {
        result.diagnostic = QStringLiteral("responses must be a sequence");
        return result;
    }
    QMap<QString, bool> seenCategories;
    for (const QJsonValue& groupValue : responsesValue.toArray()) {
        if (!groupValue.isObject()) {
            result.diagnostic = QStringLiteral("each response group must be a mapping");
            return result;
        }
        const QJsonObject group = groupValue.toObject();
        TravelResponseCategory category;
        TravelResponseRecovery recovery;
        const QString categoryName = group.value(QStringLiteral("category")).toString();
        if (!categoryFromName(categoryName, &category)) {
            result.diagnostic = QStringLiteral("unknown response category: %1")
                .arg(categoryName);
            return result;
        }
        if (!recoveryFromName(group.value(QStringLiteral("recovery")).toString(),
                              &recovery)) {
            result.diagnostic = QStringLiteral("category %1 has an unknown recovery")
                .arg(categoryName);
            return result;
        }
        if (seenCategories.contains(categoryName)) {
            result.diagnostic = QStringLiteral("duplicate response category: %1")
                .arg(categoryName);
            return result;
        }
        seenCategories.insert(categoryName, true);

        const QJsonValue matchersValue = group.value(QStringLiteral("matchers"));
        if (!matchersValue.isArray() || matchersValue.toArray().isEmpty()) {
            result.diagnostic = QStringLiteral("category %1 needs a matcher sequence")
                .arg(categoryName);
            return result;
        }
        for (const QJsonValue& matcherValue : matchersValue.toArray()) {
            if (!matcherValue.isObject()) {
                result.diagnostic = QStringLiteral("category %1 has a non-mapping matcher")
                    .arg(categoryName);
                return result;
            }
            const QJsonObject matcher = matcherValue.toObject();
            Entry entry;
            entry.category = category;
            entry.recovery = recovery;
            if (!matcherKindFromName(matcher.value(QStringLiteral("kind")).toString(),
                                     &entry.kind)) {
                result.diagnostic = QStringLiteral("category %1 has an unknown matcher kind")
                    .arg(categoryName);
                return result;
            }
            entry.text = matcher.value(QStringLiteral("text")).toString();
            if (entry.text.isEmpty() ||
                entry.text.toUtf8().size() > maximumMatcherUtf8Bytes()) {
                result.diagnostic = QStringLiteral(
                    "category %1 has an empty or oversized matcher").arg(categoryName);
                return result;
            }
            if (entries_.size() >= maximumMatchers()) {
                result.diagnostic = QStringLiteral("catalog exceeds %1 matchers")
                    .arg(maximumMatchers());
                return result;
            }
            entries_.append(entry);
        }
    }
    if (entries_.isEmpty()) {
        result.diagnostic = QStringLiteral("catalog contains no matchers");
        return result;
    }

    loaded_ = true;
    result.ok = true;
    result.categoryCount = seenCategories.size();
    result.matcherCount = entries_.size();
    return result;
}

int TravelResponseCatalog::matcherCount() const
{
    return entries_.size();
}

TravelResponseMatch TravelResponseCatalog::match(const QString& gameLine) const
{
    TravelResponseMatch best;
    int bestSpecificity = 4;
    const QString line = gameLine.trimmed();
    if (!loaded_ || line.isEmpty())
        return best;
    for (const Entry& entry : entries_) {
        const int specificity = kindSpecificity(entry.kind);
        if (specificity >= bestSpecificity)
            continue;
        bool matched = false;
        switch (entry.kind) {
        case TravelMatcherKind::Exact:
            matched = line == entry.text;
            break;
        case TravelMatcherKind::Prefix:
            matched = line.startsWith(entry.text);
            break;
        case TravelMatcherKind::Suffix:
            matched = line.endsWith(entry.text);
            break;
        case TravelMatcherKind::Fragment:
            matched = line.contains(entry.text);
            break;
        }
        if (!matched)
            continue;
        best.matched = true;
        best.category = entry.category;
        best.recovery = entry.recovery;
        best.matchedText = entry.text;
        bestSpecificity = specificity;
        if (bestSpecificity == 0)
            break;
    }
    return best;
}

} // namespace GrayEngine
