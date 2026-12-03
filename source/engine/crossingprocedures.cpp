#include "crossingprocedures.h"

#include "traveldebug.h"
#include "useryamladapter.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QVariant>
#include <QVector>

namespace GrayEngine {

namespace {

bool matcherKindFromName(const QString& name, TravelMatcherKind* out)
{
    if (name == QStringLiteral("exact")) { *out = TravelMatcherKind::Exact; return true; }
    if (name == QStringLiteral("prefix")) { *out = TravelMatcherKind::Prefix; return true; }
    if (name == QStringLiteral("suffix")) { *out = TravelMatcherKind::Suffix; return true; }
    if (name == QStringLiteral("fragment")) { *out = TravelMatcherKind::Fragment; return true; }
    return false;
}

bool matcherMatches(const CrossingMatcher& matcher, const QString& line)
{
    switch (matcher.kind) {
    case TravelMatcherKind::Exact: return line == matcher.text;
    case TravelMatcherKind::Prefix: return line.startsWith(matcher.text);
    case TravelMatcherKind::Suffix: return line.endsWith(matcher.text);
    case TravelMatcherKind::Fragment: return line.contains(matcher.text);
    }
    return false;
}

// Resolves ${name} tokens in a send command from the traveler facts.
// A missing or empty fact reports the name so the caller can skip the
// step (a character with no footwear configured skips "remove
// ${footwear}" instead of sending a broken command).
bool substituteFactTokens(const QHash<QString, QString>& facts,
                          QString* text, QString* missingKey)
{
    static const QRegularExpression token(
        QStringLiteral("\\$\\{([A-Za-z0-9_]+)\\}"));
    QString result;
    int last = 0;
    QRegularExpressionMatchIterator it = token.globalMatch(*text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString key = match.captured(1);
        const QString value = facts.value(key);
        if (value.trimmed().isEmpty()) {
            *missingKey = key;
            return false;
        }
        result += text->midRef(last, match.capturedStart() - last);
        result += value;
        last = match.capturedEnd();
    }
    result += text->midRef(last);
    *text = result;
    return true;
}

// Wander's compass: bescort's condense_direction keeps only the eight
// compass exits ("northeast" -> "ne"); up/down/out never join the maze map.
QString shortDirection(const QString& word)
{
    static const QHash<QString, QString> shortNames = {
        {QStringLiteral("north"), QStringLiteral("n")},
        {QStringLiteral("south"), QStringLiteral("s")},
        {QStringLiteral("east"), QStringLiteral("e")},
        {QStringLiteral("west"), QStringLiteral("w")},
        {QStringLiteral("northeast"), QStringLiteral("ne")},
        {QStringLiteral("northwest"), QStringLiteral("nw")},
        {QStringLiteral("southeast"), QStringLiteral("se")},
        {QStringLiteral("southwest"), QStringLiteral("sw")}};
    return shortNames.value(word.trimmed().toLower());
}

QString longDirection(const QString& shortName)
{
    static const QHash<QString, QString> longNames = {
        {QStringLiteral("n"), QStringLiteral("north")},
        {QStringLiteral("s"), QStringLiteral("south")},
        {QStringLiteral("e"), QStringLiteral("east")},
        {QStringLiteral("w"), QStringLiteral("west")},
        {QStringLiteral("ne"), QStringLiteral("northeast")},
        {QStringLiteral("nw"), QStringLiteral("northwest")},
        {QStringLiteral("se"), QStringLiteral("southeast")},
        {QStringLiteral("sw"), QStringLiteral("southwest")}};
    return longNames.value(shortName);
}

QString oppositeDirection(const QString& shortName)
{
    static const QHash<QString, QString> opposites = {
        {QStringLiteral("n"), QStringLiteral("s")},
        {QStringLiteral("s"), QStringLiteral("n")},
        {QStringLiteral("e"), QStringLiteral("w")},
        {QStringLiteral("w"), QStringLiteral("e")},
        {QStringLiteral("ne"), QStringLiteral("sw")},
        {QStringLiteral("sw"), QStringLiteral("ne")},
        {QStringLiteral("nw"), QStringLiteral("se")},
        {QStringLiteral("se"), QStringLiteral("nw")}};
    return opposites.value(shortName);
}

void directionOffset(const QString& shortName, int* dx, int* dy)
{
    *dx = shortName.contains(QLatin1Char('e')) ? 1
        : shortName.contains(QLatin1Char('w')) ? -1 : 0;
    *dy = shortName.startsWith(QLatin1Char('n')) ? 1
        : shortName.startsWith(QLatin1Char('s')) ? -1 : 0;
}

bool textWithinBounds(const QString& text)
{
    return !text.isEmpty() &&
           text.toUtf8().size() <=
               CrossingProcedureCatalog::maximumTextUtf8Bytes();
}

bool readMatcher(const QJsonObject& object, CrossingMatcher* out,
                 QString* diagnostic, const QString& where)
{
    if (!matcherKindFromName(object.value(QStringLiteral("kind")).toString(),
                             &out->kind)) {
        *diagnostic = QStringLiteral("%1 has an unknown matcher kind").arg(where);
        return false;
    }
    out->text = object.value(QStringLiteral("text")).toString();
    if (!textWithinBounds(out->text)) {
        *diagnostic =
            QStringLiteral("%1 has an empty or oversized matcher text").arg(where);
        return false;
    }
    return true;
}

bool readSteps(const QJsonValue& stepsValue, QList<CrossingStep>* out,
               QString* diagnostic, const QString& where);

bool readOutcome(const QJsonObject& entryObject, CrossingExpectEntry* entry,
                 QString* diagnostic, const QString& where)
{
    const QString outcome =
        entryObject.value(QStringLiteral("outcome")).toString();
    if (outcome == QStringLiteral("proceed")) {
        entry->outcome = CrossingOutcomeKind::Proceed;
    } else if (outcome == QStringLiteral("branch")) {
        entry->outcome = CrossingOutcomeKind::Branch;
        entry->branchName =
            entryObject.value(QStringLiteral("branch")).toString();
        if (entry->branchName.isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 branch outcome needs a branch name")
                    .arg(where);
            return false;
        }
    } else if (outcome == QStringLiteral("unavailable")) {
        entry->outcome = CrossingOutcomeKind::Unavailable;
        entry->reason =
            entryObject.value(QStringLiteral("reason")).toString();
        if (entry->reason.isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 unavailable outcome needs a reason")
                    .arg(where);
            return false;
        }
    } else if (outcome == QStringLiteral("restart")) {
        entry->outcome = CrossingOutcomeKind::Restart;
    } else {
        *diagnostic = QStringLiteral("%1 has an unknown expect outcome: %2")
                          .arg(where, outcome);
        return false;
    }
    return true;
}

bool readStep(const QJsonObject& object, CrossingStep* out,
              QString* diagnostic, const QString& where)
{
    if (object.contains(QStringLiteral("send"))) {
        out->kind = CrossingStepKind::Send;
        out->command = object.value(QStringLiteral("send")).toString();
        if (!textWithinBounds(out->command)) {
            *diagnostic = QStringLiteral("%1 send needs a command").arg(where);
            return false;
        }
        return true;
    }
    if (object.contains(QStringLiteral("expect"))) {
        out->kind = CrossingStepKind::Expect;
        const QJsonValue entries = object.value(QStringLiteral("expect"));
        if (!entries.isArray() || entries.toArray().isEmpty()) {
            *diagnostic = QStringLiteral("%1 expect needs entries").arg(where);
            return false;
        }
        for (const QJsonValue& entryValue : entries.toArray()) {
            const QJsonObject entryObject = entryValue.toObject();
            CrossingExpectEntry entry;
            if (!readMatcher(entryObject, &entry.matcher, diagnostic, where))
                return false;
            if (!readOutcome(entryObject, &entry, diagnostic, where))
                return false;
            out->expect.append(entry);
        }
        out->expectRoomChangeProceeds =
            object.value(QStringLiteral("on_room_change")).toString() ==
            QStringLiteral("proceed");
        const QJsonValue timeoutValue =
            object.value(QStringLiteral("on_timeout"));
        if (timeoutValue.isObject()) {
            out->hasTimeoutOutcome = true;
            if (!readOutcome(timeoutValue.toObject(), &out->timeoutOutcome,
                             diagnostic,
                             QStringLiteral("%1 on_timeout").arg(where)))
                return false;
        }
        return true;
    }
    if (object.contains(QStringLiteral("traverse"))) {
        out->kind = CrossingStepKind::Traverse;
        const QJsonObject traverseObject =
            object.value(QStringLiteral("traverse")).toObject();
        const QJsonValue movesValue =
            traverseObject.value(QStringLiteral("moves"));
        if (!movesValue.isArray() || movesValue.toArray().isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 traverse needs a moves list").arg(where);
            return false;
        }
        if (movesValue.toArray().size() >
            CrossingProcedureCatalog::maximumTraverseMoves()) {
            *diagnostic = QStringLiteral(
                              "%1 traverse exceeds the move bound").arg(where);
            return false;
        }
        for (const QJsonValue& moveValue : movesValue.toArray()) {
            const QString move = moveValue.toString();
            if (!textWithinBounds(move)) {
                *diagnostic = QStringLiteral(
                                  "%1 traverse has an empty or oversized move")
                                  .arg(where);
                return false;
            }
            out->traverseMoves.append(move);
        }
        out->traverseMoveTimeoutMs = static_cast<qint64>(
            traverseObject.value(QStringLiteral("move_timeout_ms"))
                .toDouble(0));
        out->traverseMoveDelayMs = static_cast<qint64>(
            traverseObject.value(QStringLiteral("move_delay_ms"))
                .toDouble(0));
        out->traverseCarefulDelayMs = static_cast<qint64>(
            traverseObject.value(QStringLiteral("careful_move_delay_ms"))
                .toDouble(0));
        out->traverseStartCareful =
            traverseObject.value(QStringLiteral("start_careful"))
                .toBool(false);
        out->traverseRepeat =
            traverseObject.value(QStringLiteral("repeat")).toBool(false);
        const QJsonValue repeatEndValue =
            traverseObject.value(QStringLiteral("repeat_end"));
        if (repeatEndValue.isArray()) {
            for (const QJsonValue& matcherValue : repeatEndValue.toArray()) {
                CrossingMatcher matcher;
                if (!readMatcher(matcherValue.toObject(), &matcher,
                                 diagnostic, where))
                    return false;
                out->traverseRepeatEnd.append(matcher);
            }
        }
        if (out->traverseRepeat && out->traverseRepeatEnd.isEmpty()) {
            *diagnostic = QStringLiteral(
                "%1 repeat traverse needs repeat_end matchers").arg(where);
            return false;
        }
        const QJsonValue ritualValue =
            traverseObject.value(QStringLiteral("careful_commands"));
        if (ritualValue.isArray()) {
            for (const QJsonValue& commandValue : ritualValue.toArray()) {
                const QString command = commandValue.toString();
                if (!textWithinBounds(command)) {
                    *diagnostic = QStringLiteral(
                        "%1 traverse has an empty or oversized careful "
                        "command").arg(where);
                    return false;
                }
                out->traverseCarefulCommands.append(command);
            }
        }
        const QJsonValue triggersValue =
            traverseObject.value(QStringLiteral("careful_triggers"));
        if (triggersValue.isArray()) {
            for (const QJsonValue& matcherValue : triggersValue.toArray()) {
                CrossingMatcher matcher;
                if (!readMatcher(matcherValue.toObject(), &matcher,
                                 diagnostic, where))
                    return false;
                out->traverseCarefulTriggers.append(matcher);
            }
        }
        return true;
    }
    if (object.contains(QStringLiteral("goto"))) {
        out->kind = CrossingStepKind::Jump;
        out->jumpBranch = object.value(QStringLiteral("goto")).toString();
        if (out->jumpBranch.isEmpty()) {
            *diagnostic = QStringLiteral("%1 goto needs a branch name").arg(where);
            return false;
        }
        return true;
    }
    if (object.contains(QStringLiteral("wait_for"))) {
        out->kind = CrossingStepKind::WaitFor;
        const QJsonObject waitObject =
            object.value(QStringLiteral("wait_for")).toObject();
        const QJsonValue anyValue = waitObject.value(QStringLiteral("any"));
        if (!anyValue.isArray() || anyValue.toArray().isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 wait_for needs an 'any' matcher list")
                    .arg(where);
            return false;
        }
        for (const QJsonValue& matcherValue : anyValue.toArray()) {
            CrossingMatcher matcher;
            if (!readMatcher(matcherValue.toObject(), &matcher, diagnostic,
                             where))
                return false;
            out->waitFor.append(matcher);
        }
        const double timeout =
            waitObject.value(QStringLiteral("timeout_ms")).toDouble(-1);
        if (timeout <= 0 ||
            timeout > CrossingProcedureCatalog::maximumWaitTimeoutMs()) {
            *diagnostic = QStringLiteral(
                              "%1 wait_for needs a bounded timeout_ms")
                              .arg(where);
            return false;
        }
        out->waitTimeoutMs = static_cast<qint64>(timeout);
        return true;
    }
    if (object.contains(QStringLiteral("arrive"))) {
        out->kind = CrossingStepKind::Arrive;
        const QJsonObject arriveObject =
            object.value(QStringLiteral("arrive")).toObject();
        out->arriveTimeoutMs = static_cast<qint64>(
            arriveObject.value(QStringLiteral("timeout_ms")).toDouble(0));
        out->arriveAutoDisembark =
            arriveObject.value(QStringLiteral("auto_disembark")).toBool(false);
        out->arriveManualExit =
            arriveObject.value(QStringLiteral("manual_exit")).toString();
        out->arriveFresh =
            arriveObject.value(QStringLiteral("fresh")).toBool(false);
        return true;
    }
    if (object.contains(QStringLiteral("restart"))) {
        out->kind = CrossingStepKind::Restart;
        return true;
    }
    if (object.contains(QStringLiteral("wander"))) {
        out->kind = CrossingStepKind::Wander;
        const QJsonObject wanderObject =
            object.value(QStringLiteral("wander")).toObject();
        const QJsonValue untilValue =
            wanderObject.value(QStringLiteral("until"));
        if (!untilValue.isArray() || untilValue.toArray().isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 wander needs an 'until' matcher list")
                    .arg(where);
            return false;
        }
        for (const QJsonValue& matcherValue : untilValue.toArray()) {
            CrossingMatcher matcher;
            if (!readMatcher(matcherValue.toObject(), &matcher, diagnostic,
                             where))
                return false;
            out->wanderUntil.append(matcher);
        }
        const QJsonValue resetValue =
            wanderObject.value(QStringLiteral("reset"));
        if (resetValue.isArray()) {
            for (const QJsonValue& matcherValue : resetValue.toArray()) {
                CrossingMatcher matcher;
                if (!readMatcher(matcherValue.toObject(), &matcher,
                                 diagnostic, where))
                    return false;
                out->wanderReset.append(matcher);
            }
        }
        out->wanderMoveTimeoutMs = static_cast<qint64>(
            wanderObject.value(QStringLiteral("move_timeout_ms")).toDouble(0));
        out->wanderMaximumMoves =
            wanderObject.value(QStringLiteral("max_moves")).toInt(0);
        out->wanderLookFirst =
            wanderObject.value(QStringLiteral("look_first")).toBool(false);
        return true;
    }
    *diagnostic = QStringLiteral(
                      "%1 step needs send/expect/wait_for/arrive/restart/"
                      "traverse/wander/goto")
                      .arg(where);
    return false;
}

bool readSteps(const QJsonValue& stepsValue, QList<CrossingStep>* out,
               QString* diagnostic, const QString& where)
{
    if (!stepsValue.isArray() || stepsValue.toArray().isEmpty()) {
        *diagnostic = QStringLiteral("%1 needs a step sequence").arg(where);
        return false;
    }
    const QJsonArray steps = stepsValue.toArray();
    if (steps.size() > CrossingProcedureCatalog::maximumStepsPerList()) {
        *diagnostic = QStringLiteral("%1 exceeds the step bound").arg(where);
        return false;
    }
    for (int index = 0; index < steps.size(); ++index) {
        CrossingStep step;
        if (!readStep(steps.at(index).toObject(), &step, diagnostic,
                      QStringLiteral("%1 step %2").arg(where).arg(index + 1)))
            return false;
        out->append(step);
    }
    return true;
}

bool readConditions(const QJsonValue& value, QList<TravelCondition>* out,
                    QString* diagnostic, const QString& where)
{
    if (value.isUndefined() || value.isNull())
        return true;
    if (!value.isArray()) {
        *diagnostic = QStringLiteral("%1 requires must be a sequence").arg(where);
        return false;
    }
    for (const QJsonValue& conditionValue : value.toArray()) {
        const QJsonObject object = conditionValue.toObject();
        const QString kindName = object.value(QStringLiteral("kind")).toString();
        TravelCondition condition;
        if (kindName == QStringLiteral("at_least")) {
            condition.kind = TravelConditionKind::FactAtLeast;
        } else if (kindName == QStringLiteral("equals")) {
            condition.kind = TravelConditionKind::FactEquals;
        } else {
            *diagnostic = QStringLiteral(
                              "%1 condition kind must be equals or at_least")
                              .arg(where);
            return false;
        }
        condition.key = object.value(QStringLiteral("key")).toString();
        condition.value =
            object.value(QStringLiteral("value")).toVariant().toString();
        if (condition.key.isEmpty() || condition.value.isEmpty()) {
            *diagnostic =
                QStringLiteral("%1 condition needs key and value").arg(where);
            return false;
        }
        out->append(condition);
    }
    return true;
}

} // namespace

CrossingCatalogLoadResult CrossingProcedureCatalog::loadFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        CrossingCatalogLoadResult result;
        result.diagnostic = QStringLiteral("crossing catalog is unavailable");
        return result;
    }
    return loadBytes(file.readAll(), path);
}

CrossingCatalogLoadResult CrossingProcedureCatalog::loadBytes(
    const QByteArray& bytes, const QString& sourceName)
{
    CrossingCatalogLoadResult result;
    loaded_ = false;
    procedures_.clear();

    const UserYamlParseResult parsed =
        UserYamlAdapter::parse(bytes, sourceName, UserYamlLimits());
    if (!parsed.ok) {
        result.diagnostic = parsed.diagnostic.message;
        return result;
    }
    if (parsed.document.value(QStringLiteral("schema_version")).toInt() != 1) {
        result.diagnostic =
            QStringLiteral("unsupported crossing catalog schema version");
        return result;
    }
    const QJsonValue proceduresValue =
        parsed.document.value(QStringLiteral("procedures"));
    if (!proceduresValue.isArray() || proceduresValue.toArray().isEmpty()) {
        result.diagnostic = QStringLiteral("procedures must be a sequence");
        return result;
    }
    for (const QJsonValue& procedureValue : proceduresValue.toArray()) {
        const QJsonObject object = procedureValue.toObject();
        CrossingProcedure procedure;
        procedure.name = object.value(QStringLiteral("name")).toString();
        if (!textWithinBounds(procedure.name)) {
            result.diagnostic = QStringLiteral("a procedure needs a name");
            return result;
        }
        if (procedures_.contains(procedure.name)) {
            result.diagnostic =
                QStringLiteral("duplicate procedure: %1").arg(procedure.name);
            return result;
        }
        if (procedures_.size() >= maximumProcedures()) {
            result.diagnostic = QStringLiteral("too many procedures");
            return result;
        }
        if (object.contains(QStringLiteral("maximum_restarts"))) {
            const double restarts =
                object.value(QStringLiteral("maximum_restarts")).toDouble(-1);
            if (restarts < 0 || restarts > 20) {
                result.diagnostic =
                    QStringLiteral("%1 maximum_restarts must be 0..20")
                        .arg(procedure.name);
                return result;
            }
            procedure.maximumRestarts = static_cast<int>(restarts);
        }
        if (object.contains(QStringLiteral("maximum_jumps"))) {
            const double jumps =
                object.value(QStringLiteral("maximum_jumps")).toDouble(-1);
            if (jumps < 1 || jumps > 500) {
                result.diagnostic =
                    QStringLiteral("%1 maximum_jumps must be 1..500")
                        .arg(procedure.name);
                return result;
            }
            procedure.maximumJumps = static_cast<int>(jumps);
        }
        if (object.contains(QStringLiteral("fare"))) {
            const QJsonValue fareValue = object.value(QStringLiteral("fare"));
            if (!fareValue.isObject()) {
                result.diagnostic =
                    QStringLiteral("%1 fare must be a mapping").arg(procedure.name);
                return result;
            }
            const QJsonObject fare = fareValue.toObject();
            procedure.fare.currency =
                fare.value(QStringLiteral("currency")).toString().trimmed().toLower();
            const double copper = fare.value(QStringLiteral("copper")).toDouble(-1);
            if (procedure.fare.currency.isEmpty() || copper < 1 || copper > 1000000
                    || copper != static_cast<double>(static_cast<int>(copper))) {
                result.diagnostic = QStringLiteral(
                    "%1 fare needs a currency and a whole copper amount 1..1000000")
                    .arg(procedure.name);
                return result;
            }
            procedure.fare.copper = static_cast<int>(copper);
            procedure.fare.roundTrip =
                fare.value(QStringLiteral("round_trip")).toBool(true);
            const QJsonValue exchangeValue = fare.value(QStringLiteral("exchange"));
            if (exchangeValue.isObject()) {
                const QJsonObject exchange = exchangeValue.toObject();
                procedure.fare.exchangeSpend =
                    exchange.value(QStringLiteral("spend")).toString().trimmed();
                procedure.fare.exchangeWithdraw =
                    exchange.value(QStringLiteral("withdraw")).toString().trimmed();
                const double minimum =
                    exchange.value(QStringLiteral("minimum_copper")).toDouble(0);
                if (procedure.fare.exchangeSpend.isEmpty() || minimum < 0
                        || minimum > 1000000) {
                    result.diagnostic = QStringLiteral(
                        "%1 fare exchange needs spend and minimum_copper 0..1000000")
                        .arg(procedure.name);
                    return result;
                }
                procedure.fare.exchangeMinimumCopper = static_cast<int>(minimum);
            } else if (!exchangeValue.isUndefined() && !exchangeValue.isNull()) {
                result.diagnostic =
                    QStringLiteral("%1 fare exchange must be a mapping").arg(procedure.name);
                return result;
            }
        }
        if (!readSteps(object.value(QStringLiteral("steps")), &procedure.steps,
                       &result.diagnostic, procedure.name))
            return result;
        const QJsonValue branchesValue =
            object.value(QStringLiteral("branches"));
        if (branchesValue.isObject()) {
            const QJsonObject branches = branchesValue.toObject();
            for (auto it = branches.constBegin(); it != branches.constEnd();
                 ++it) {
                const QJsonObject branchObject = it.value().toObject();
                CrossingBranch branch;
                const QString where =
                    QStringLiteral("%1 branch %2").arg(procedure.name, it.key());
                if (!readConditions(
                        branchObject.value(QStringLiteral("requires")),
                        &branch.requires, &result.diagnostic, where))
                    return result;
                branch.unavailableReason =
                    branchObject.value(QStringLiteral("reason")).toString();
                if (!branch.requires.isEmpty() &&
                    branch.unavailableReason.isEmpty()) {
                    result.diagnostic = QStringLiteral(
                                            "%1 needs a reason for its requires")
                                            .arg(where);
                    return result;
                }
                if (!readSteps(branchObject.value(QStringLiteral("steps")),
                               &branch.steps, &result.diagnostic, where))
                    return result;
                procedure.branches.insert(it.key(), branch);
            }
        }
        // Fail-closed cross-checks: every referenced branch must exist.
        const auto checkBranches = [&](const QList<CrossingStep>& steps) {
            for (const CrossingStep& step : steps) {
                for (const CrossingExpectEntry& entry : step.expect) {
                    if (entry.outcome == CrossingOutcomeKind::Branch &&
                        !procedure.branches.contains(entry.branchName))
                        return entry.branchName;
                }
                if (step.hasTimeoutOutcome &&
                    step.timeoutOutcome.outcome ==
                        CrossingOutcomeKind::Branch &&
                    !procedure.branches.contains(
                        step.timeoutOutcome.branchName))
                    return step.timeoutOutcome.branchName;
                if (step.kind == CrossingStepKind::Jump &&
                    !procedure.branches.contains(step.jumpBranch))
                    return step.jumpBranch;
            }
            return QString();
        };
        QString missing = checkBranches(procedure.steps);
        for (auto it = procedure.branches.constBegin();
             missing.isEmpty() && it != procedure.branches.constEnd(); ++it)
            missing = checkBranches(it.value().steps);
        if (!missing.isEmpty()) {
            result.diagnostic =
                QStringLiteral("%1 references unknown branch: %2")
                    .arg(procedure.name, missing);
            return result;
        }
        procedures_.insert(procedure.name, procedure);
    }

    loaded_ = true;
    result.ok = true;
    result.procedureCount = procedures_.size();
    return result;
}

bool CrossingProcedureCatalog::contains(const QString& name) const
{
    return procedures_.contains(name);
}

CrossingProcedure CrossingProcedureCatalog::procedure(const QString& name) const
{
    return procedures_.value(name);
}

void CrossingProcedureRunner::begin(
    const CrossingProcedure& procedure,
    const QHash<QString, QString>& travelerFacts)
{
    procedure_ = procedure;
    facts_ = travelerFacts;
    activeSteps_ = procedure_.steps;
    restarts_ = 0;
    jumps_ = 0;
    roomChangePending_ = false;
    resendDelayRemainingMs_ = 0;
    traverseIndex_ = -1;
    traverseAwaitingRoom_ = false;
    traverseRitualIndex_ = -1;
    traverseDelayRemainingMs_ = 0;
    traverseCareful_ = false;
    wanderRooms_.clear();
    wanderCurrent_ = -1;
    wanderPendingMove_.clear();
    wanderNextMove_.clear();
    wanderAwaitingDisplay_ = false;
    wanderNeedLook_ = false;
    wanderObjects_.clear();
    wanderMoves_ = 0;
    succeededAutoDisembark_ = false;
    succeededArriveTimeoutMs_ = 0;
    resendPending_ = false;
    lastSentCommand_.clear();
    status_ = CrossingRunStatus::InProgress;
    reason_.clear();
    journal_.clear();
    note(QStringLiteral("crossing '%1' started").arg(procedure_.name));
    enterStep(0);
}

QString CrossingProcedureRunner::pendingCommand() const
{
    if (!active())
        return QString();
    if (resendPending_)
        return resendDelayRemainingMs_ > 0 ? QString() : lastSentCommand_;
    const CrossingStep* step = currentStep();
    if (step == nullptr)
        return QString();
    if (step->kind == CrossingStepKind::Traverse) {
        // Traverse paces itself: nothing is due during the deliberate
        // pause or while a move's room change is still owed.
        if (traverseDelayRemainingMs_ > 0)
            return QString();
        if (traverseRitualIndex_ >= 0 &&
            traverseRitualIndex_ < step->traverseCarefulCommands.size())
            return step->traverseCarefulCommands.at(traverseRitualIndex_);
        if (!traverseAwaitingRoom_ &&
            traverseIndex_ >= 0 &&
            traverseIndex_ < step->traverseMoves.size())
            return step->traverseMoves.at(traverseIndex_);
        return QString();
    }
    if (step->kind == CrossingStepKind::Wander) {
        if (wanderAwaitingDisplay_)
            return QString();
        if (wanderNeedLook_)
            return QStringLiteral("look");
        return longDirection(wanderNextMove_);
    }
    if (!awaitingDispatch_)
        return QString();
    if (step->kind == CrossingStepKind::Send)
        return step->command;
    if (step->kind == CrossingStepKind::Arrive && manualExitSent_)
        return step->arriveManualExit;
    return QString();
}

void CrossingProcedureRunner::commandDispatched()
{
    if (!active())
        return;
    if (resendPending_) {
        resendPending_ = false;
        stepElapsedMs_ = 0;
        note(QStringLiteral("resent: %1").arg(lastSentCommand_));
        return;
    }
    const CrossingStep* step = currentStep();
    if (step == nullptr)
        return;
    if (step->kind == CrossingStepKind::Traverse) {
        if (traverseRitualIndex_ >= 0 &&
            traverseRitualIndex_ < step->traverseCarefulCommands.size()) {
            lastSentCommand_ =
                step->traverseCarefulCommands.at(traverseRitualIndex_);
            note(QStringLiteral("careful: %1").arg(lastSentCommand_));
            ++traverseRitualIndex_;
            if (traverseRitualIndex_ >=
                step->traverseCarefulCommands.size()) {
                traverseRitualIndex_ = -1;
                traverseDelayRemainingMs_ = step->traverseCarefulDelayMs;
            }
            return;
        }
        if (!traverseAwaitingRoom_ &&
            traverseIndex_ < step->traverseMoves.size()) {
            if (++traverseSends_ >
                CrossingProcedureCatalog::maximumTraverseMoves()) {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("the passage never ended"));
                return;
            }
            lastSentCommand_ = step->traverseMoves.at(traverseIndex_);
            traverseAwaitingRoom_ = true;
            stepElapsedMs_ = 0;
            // Screen shows just the command ("[travel] south") — the
            // stage bookkeeping lives in the debug journal (user,
            // 2026-08-14).
            note(lastSentCommand_);
        }
        return;
    }
    if (step->kind == CrossingStepKind::Wander) {
        if (wanderAwaitingDisplay_)
            return;
        if (wanderNeedLook_) {
            wanderNeedLook_ = false;
            wanderPendingMove_.clear();
            lastSentCommand_ = QStringLiteral("look");
        } else if (!wanderNextMove_.isEmpty()) {
            const int bound = step->wanderMaximumMoves > 0
                ? step->wanderMaximumMoves : defaultWanderMaximumMoves();
            if (++wanderMoves_ > bound) {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("wandered %1 moves without finding "
                                      "the way").arg(bound));
                return;
            }
            wanderPendingMove_ = wanderNextMove_;
            wanderNextMove_.clear();
            lastSentCommand_ = longDirection(wanderPendingMove_);
        } else {
            return;
        }
        wanderAwaitingDisplay_ = true;
        wanderObjects_.clear();
        stepElapsedMs_ = 0;
        note(lastSentCommand_);
        return;
    }
    if (!awaitingDispatch_)
        return;
    awaitingDispatch_ = false;
    if (step->kind == CrossingStepKind::Send) {
        lastSentCommand_ = step->command;
        note(QStringLiteral("sent: %1").arg(step->command));
        enterStep(stepIndex_ + 1);
    } else if (step->kind == CrossingStepKind::Arrive) {
        lastSentCommand_ = step->arriveManualExit;
        note(QStringLiteral("sent manual exit: %1").arg(step->arriveManualExit));
        stepElapsedMs_ = 0;
    }
}

void CrossingProcedureRunner::lineReceived(const QString& rawLine)
{
    const CrossingStep* step = currentStep();
    if (!active() || step == nullptr)
        return;
    const QString line = rawLine.trimmed();
    if (line.isEmpty())
        return;
    // A "...wait N"/typeahead rebuff of the last send is NOT read here:
    // the engine's send layer is the one actor that re-sends it (user law
    // 2026-09-15 — this runner and that layer each re-sent one Segoltha
    // stroke and beached Alaint under Tiger Clan).
    if (step->kind == CrossingStepKind::Expect) {
        for (const CrossingExpectEntry& entry : step->expect) {
            if (!matcherMatches(entry.matcher, line))
                continue;
            note(QStringLiteral("game: \"%1\" (matched \"%2\")")
                     .arg(line.left(120), entry.matcher.text));
            applyOutcome(entry);
            return;
        }
    } else if (step->kind == CrossingStepKind::WaitFor) {
        for (const CrossingMatcher& matcher : step->waitFor) {
            if (!matcherMatches(matcher, line))
                continue;
            note(QStringLiteral("awaited text arrived: \"%1\"")
                     .arg(matcher.text));
            enterStep(stepIndex_ + 1);
            return;
        }
    } else if (step->kind == CrossingStepKind::Wander) {
        wanderLine(*step, line);
    } else if (step->kind == CrossingStepKind::Traverse) {
        if (step->traverseRepeat) {
            for (const CrossingMatcher& matcher :
                 step->traverseRepeatEnd) {
                if (!matcherMatches(matcher, line))
                    continue;
                // This stroke has run out of water; next stage, or done.
                traverseAwaitingRoom_ = false;
                stepElapsedMs_ = 0;
                ++traverseIndex_;
                if (traverseIndex_ >= step->traverseMoves.size()) {
                    note(QStringLiteral("passage complete"));
                    enterStep(stepIndex_ + 1);
                } else {
                    note(QStringLiteral("switching stroke to %1")
                             .arg(step->traverseMoves.at(traverseIndex_)));
                }
                return;
            }
        }
        if (traverseCareful_)
            return;
        for (const CrossingMatcher& matcher :
             step->traverseCarefulTriggers) {
            if (!matcherMatches(matcher, line))
                continue;
            traverseCareful_ = true;
            note(QStringLiteral(
                "the game warns to slow down; crawling the rest of the "
                "way"));
            return;
        }
    }
}

void CrossingProcedureRunner::roomChanged()
{
    roomChangePending_ = true;
    const CrossingStep* step = currentStep();
    if (!active() || step == nullptr)
        return;
    if (step->kind == CrossingStepKind::Traverse) {
        if (!traverseAwaitingRoom_)
            return;  // ambient re-push, not a move confirmation
        traverseAwaitingRoom_ = false;
        stepElapsedMs_ = 0;
        if (step->traverseRepeat) {
            // Repeat mode: the same stroke keeps going until the game
            // refuses it (lineReceived advances the stage).
            roomChangePending_ = false;
            traverseDelayRemainingMs_ = traverseCareful_
                ? step->traverseCarefulDelayMs
                : step->traverseMoveDelayMs;
            return;
        }
        ++traverseIndex_;
        if (traverseIndex_ >= step->traverseMoves.size()) {
            // The final move's room change stays pending: it is the
            // arrival evidence a following arrive step completes on.
            note(QStringLiteral("passage complete"));
            enterStep(stepIndex_ + 1);
            return;
        }
        roomChangePending_ = false;
        if (traverseCareful_ && !step->traverseCarefulCommands.isEmpty())
            traverseRitualIndex_ = 0;
        else
            traverseDelayRemainingMs_ = traverseCareful_
                ? step->traverseCarefulDelayMs
                : step->traverseMoveDelayMs;
        return;
    }
    if (step->kind == CrossingStepKind::Expect &&
        step->expectRoomChangeProceeds) {
        note(QStringLiteral("the move worked (room changed)"));
        enterStep(stepIndex_ + 1);
        // This change was the expect's own evidence. An arrive entered
        // just now has already completed on it; anything else must not
        // inherit it. kilam-entry (Matza 2026-09-22): the change INTO the
        // shop was consumed here, four sends followed, and the final
        // arrive completed on that stale change while the executor still
        // saw the shop room -> "off-route room", crossing benched, though
        // the real push landed 5 ms later. (A traverse's final move keeps
        // its change pending on purpose; that path is untouched.)
        roomChangePending_ = false;
        return;
    }
    if (step->kind == CrossingStepKind::Arrive) {
        roomChangePending_ = false;
        note(QStringLiteral("arrived (room changed)"));
        succeededAutoDisembark_ = step->arriveAutoDisembark;
        succeededArriveTimeoutMs_ = step->arriveTimeoutMs;
        if (stepIndex_ + 1 < activeSteps_.size())
            enterStep(stepIndex_ + 1);
        else
            finish(CrossingRunStatus::Succeeded, QStringLiteral("arrived"));
    }
}

void CrossingProcedureRunner::requestResend()
{
    if (!active() || lastSentCommand_.isEmpty() || resendPending_)
        return;
    resendPending_ = true;
    note(QStringLiteral("condition cleared; repeating: %1")
             .arg(lastSentCommand_));
}

void CrossingProcedureRunner::destinationReached()
{
    const CrossingStep* step = currentStep();
    if (!active() || step == nullptr ||
        step->kind != CrossingStepKind::Traverse)
        return;
    note(QStringLiteral("destination reached; passage complete"));
    traverseAwaitingRoom_ = false;
    roomChangePending_ = true;  // the arrival evidence for arrive steps
    enterStep(stepIndex_ + 1);
}

void CrossingProcedureRunner::advanceTime(qint64 elapsedMs)
{
    const CrossingStep* step = currentStep();
    if (!active() || step == nullptr || elapsedMs <= 0)
        return;
    if (resendPending_ && resendDelayRemainingMs_ > 0) {
        resendDelayRemainingMs_ -= elapsedMs;
        if (resendDelayRemainingMs_ < 0)
            resendDelayRemainingMs_ = 0;
    }
    stepElapsedMs_ += elapsedMs;
    switch (step->kind) {
    case CrossingStepKind::Expect:
        if (stepElapsedMs_ >= defaultExpectAllowanceMs()) {
            if (step->hasTimeoutOutcome) {
                note(QStringLiteral(
                    "no recognized reply; taking the timeout path"));
                applyOutcome(step->timeoutOutcome);
            } else {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("no recognized reply"));
            }
        }
        break;
    case CrossingStepKind::Traverse:
        if (traverseDelayRemainingMs_ > 0) {
            traverseDelayRemainingMs_ -= elapsedMs;
            if (traverseDelayRemainingMs_ < 0)
                traverseDelayRemainingMs_ = 0;
            break;
        }
        if (traverseAwaitingRoom_) {
            const qint64 bound = step->traverseMoveTimeoutMs > 0
                ? step->traverseMoveTimeoutMs
                : defaultTraverseMoveTimeoutMs();
            if (stepElapsedMs_ >= bound) {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("the passage stalled at move %1")
                           .arg(traverseIndex_ + 1));
            }
        }
        break;
    case CrossingStepKind::Wander:
        if (wanderAwaitingDisplay_) {
            const qint64 bound = step->wanderMoveTimeoutMs > 0
                ? step->wanderMoveTimeoutMs
                : defaultWanderMoveTimeoutMs();
            if (stepElapsedMs_ >= bound) {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("no room came back after '%1'")
                           .arg(lastSentCommand_));
            }
        }
        break;
    case CrossingStepKind::WaitFor:
        if (stepElapsedMs_ >= step->waitTimeoutMs) {
            finish(CrossingRunStatus::TimedOut,
                   QStringLiteral("awaited text never arrived"));
        }
        break;
    case CrossingStepKind::Arrive: {
        const qint64 bound = step->arriveTimeoutMs > 0 ? step->arriveTimeoutMs
                                                       : defaultArriveTimeoutMs();
        if (stepElapsedMs_ >= bound) {
            if (!step->arriveManualExit.isEmpty() && !manualExitSent_) {
                manualExitSent_ = true;
                awaitingDispatch_ = true;
                note(QStringLiteral(
                    "no automatic arrival; using the manual exit"));
            } else {
                finish(CrossingRunStatus::TimedOut,
                       QStringLiteral("never arrived"));
            }
        }
        break;
    }
    case CrossingStepKind::Send:
    case CrossingStepKind::Restart:
    case CrossingStepKind::Jump:
        break;
    }
}

void CrossingProcedureRunner::enterStep(int index)
{
    if (index >= activeSteps_.size()) {
        finish(CrossingRunStatus::Succeeded, QStringLiteral("completed"));
        return;
    }
    // Resolve ${fact} tokens before anything references the step; a
    // send whose fact is not configured is skipped, not sent broken.
    if (activeSteps_.at(index).kind == CrossingStepKind::Send &&
        activeSteps_.at(index).command.contains(QStringLiteral("${"))) {
        QString resolved = activeSteps_.at(index).command;
        QString missing;
        if (!substituteFactTokens(facts_, &resolved, &missing)) {
            note(QStringLiteral("skipping '%1' (no %2 configured)")
                     .arg(activeSteps_.at(index).command, missing));
            enterStep(index + 1);
            return;
        }
        activeSteps_[index].command = resolved;
    }
    stepIndex_ = index;
    stepElapsedMs_ = 0;
    manualExitSent_ = false;
    const CrossingStep& step = activeSteps_.at(index);
    awaitingDispatch_ = step.kind == CrossingStepKind::Send;
    if (step.kind == CrossingStepKind::Traverse) {
        traverseIndex_ = 0;
        traverseAwaitingRoom_ = false;
        traverseRitualIndex_ = -1;
        traverseDelayRemainingMs_ = 0;
        traverseSends_ = 0;
        traverseCareful_ = step.traverseStartCareful;
        roomChangePending_ = false;  // stale changes are not move confirms
        note(QStringLiteral("crossing %1 rooms (%2)")
                 .arg(step.traverseMoves.size())
                 .arg(traverseCareful_ ? QStringLiteral("careful pace")
                                       : QStringLiteral("fast")));
    }
    if (step.kind == CrossingStepKind::Wander) {
        wanderRooms_.clear();
        wanderCurrent_ = -1;
        wanderPendingMove_.clear();
        wanderNextMove_.clear();
        wanderObjects_.clear();
        wanderMoves_ = 0;
        // The previous command (the move into the maze) shows the first
        // room; look_first asks for it instead.
        wanderNeedLook_ = step.wanderLookFirst;
        wanderAwaitingDisplay_ = !step.wanderLookFirst;
        roomChangePending_ = false;
        QStringList targets;
        for (const CrossingMatcher& matcher : step.wanderUntil)
            targets << matcher.text;
        note(QStringLiteral("wandering the maze until: %1")
                 .arg(targets.join(QStringLiteral(" / "))));
    }
    if (step.kind == CrossingStepKind::Restart) {
        restartProcedure();
        return;
    }
    if (step.kind == CrossingStepKind::Jump) {
        ++jumps_;
        if (jumps_ > procedure_.maximumJumps) {
            finish(CrossingRunStatus::Failed,
                   QStringLiteral("gave up after going round %1 times")
                       .arg(jumps_ - 1));
            return;
        }
        enterBranch(step.jumpBranch);
        return;
    }
    if (step.kind == CrossingStepKind::WaitFor) {
        note(QStringLiteral("waiting (up to %1 s)")
                 .arg(step.waitTimeoutMs / 1000));
    }
    if (step.kind == CrossingStepKind::Arrive && roomChangePending_) {
        if (step.arriveFresh) {
            // The pending change belongs to boarding; the ride's own
            // move is still to come.
            roomChangePending_ = false;
            return;
        }
        roomChangePending_ = false;
        note(QStringLiteral("arrived (room changed)"));
        succeededAutoDisembark_ = step.arriveAutoDisembark;
        succeededArriveTimeoutMs_ = step.arriveTimeoutMs;
        if (index + 1 < activeSteps_.size())
            enterStep(index + 1);
        else
            finish(CrossingRunStatus::Succeeded, QStringLiteral("arrived"));
    }
}

// One line of the room display while wandering. The objects line ("You
// also see ...", often the tail of the description line) is kept until
// the exits line ends the display; a reset line forgets the map.
void CrossingProcedureRunner::wanderLine(const CrossingStep& step,
                                         const QString& line)
{
    for (const CrossingMatcher& matcher : step.wanderReset) {
        if (!matcherMatches(matcher, line))
            continue;
        note(QStringLiteral("the maze shifted (\"%1\"); looking again")
                 .arg(line.left(120)));
        wanderRooms_.clear();
        wanderCurrent_ = -1;
        wanderPendingMove_.clear();
        wanderNextMove_.clear();
        wanderObjects_.clear();
        wanderAwaitingDisplay_ = false;
        wanderNeedLook_ = true;
        stepElapsedMs_ = 0;
        return;
    }
    if (!wanderAwaitingDisplay_)
        return;
    const int seeAt = line.indexOf(QStringLiteral("You also see"));
    if (seeAt >= 0)
        wanderObjects_ = line.mid(seeAt);
    if (!line.startsWith(QStringLiteral("Obvious paths:")) &&
        !line.startsWith(QStringLiteral("Obvious exits:")))
        return;
    QString list = line.mid(line.indexOf(QLatin1Char(':')) + 1).trimmed();
    if (list.endsWith(QLatin1Char('.')))
        list.chop(1);
    QStringList exits;
    for (const QString& word : list.split(QLatin1Char(','))) {
        const QString shortName = shortDirection(word);
        if (!shortName.isEmpty() && !exits.contains(shortName))
            exits << shortName;
    }
    wanderRoomRead(step, exits);
}

// bescort's MazeRoom bookkeeping: a move into a known exit returns to that
// room; otherwise the room at the new compass position is reused or a new
// one is recorded, and both sides of the move are linked.
void CrossingProcedureRunner::wanderRoomRead(const CrossingStep& step,
                                             const QStringList& exits)
{
    wanderAwaitingDisplay_ = false;
    stepElapsedMs_ = 0;
    const QString moved = wanderPendingMove_;
    wanderPendingMove_.clear();
    if (wanderCurrent_ < 0 || moved.isEmpty()) {
        wanderRooms_.clear();
        WanderRoom origin;
        for (const QString& exit : exits)
            origin.exits.insert(exit, -1);
        wanderRooms_.append(origin);
        wanderCurrent_ = 0;
    } else {
        int next = wanderRooms_.at(wanderCurrent_).exits.value(moved, -1);
        if (next < 0) {
            int dx = 0;
            int dy = 0;
            directionOffset(moved, &dx, &dy);
            const int x = wanderRooms_.at(wanderCurrent_).x + dx;
            const int y = wanderRooms_.at(wanderCurrent_).y + dy;
            for (int index = 0; index < wanderRooms_.size(); ++index) {
                if (wanderRooms_.at(index).x == x &&
                    wanderRooms_.at(index).y == y) {
                    next = index;
                    break;
                }
            }
            if (next < 0) {
                WanderRoom room;
                room.x = x;
                room.y = y;
                for (const QString& exit : exits)
                    room.exits.insert(exit, -1);
                wanderRooms_.append(room);
                next = wanderRooms_.size() - 1;
            }
            wanderRooms_[wanderCurrent_].exits.insert(moved, next);
            wanderRooms_[next].exits.insert(oppositeDirection(moved),
                                            wanderCurrent_);
        }
        wanderCurrent_ = next;
    }
    for (const CrossingMatcher& matcher : step.wanderUntil) {
        if (wanderObjects_.isEmpty() || !matcherMatches(matcher, wanderObjects_))
            continue;
        note(QStringLiteral("found \"%1\" after %2 moves")
                 .arg(matcher.text).arg(wanderMoves_));
        roomChangePending_ = false;
        enterStep(stepIndex_ + 1);
        return;
    }
    wanderNextMove_ = wanderChooseExit();
    if (wanderNextMove_.isEmpty())
        finish(CrossingRunStatus::Failed,
               QStringLiteral("the maze has no way left to try"));
}

// One exit -> take it; else an exit not tried yet; else the first step
// toward the nearest remembered room that still has one (best_path).
QString CrossingProcedureRunner::wanderChooseExit() const
{
    if (wanderCurrent_ < 0 || wanderCurrent_ >= wanderRooms_.size())
        return QString();
    const WanderRoom& here = wanderRooms_.at(wanderCurrent_);
    if (here.exits.size() == 1)
        return here.exits.firstKey();
    for (auto it = here.exits.constBegin(); it != here.exits.constEnd(); ++it) {
        if (it.value() < 0)
            return it.key();
    }
    QVector<bool> seen(wanderRooms_.size(), false);
    QVector<QString> firstMove(wanderRooms_.size());
    QList<int> queue;
    seen[wanderCurrent_] = true;
    queue << wanderCurrent_;
    while (!queue.isEmpty()) {
        const int room = queue.takeFirst();
        const WanderRoom& node = wanderRooms_.at(room);
        for (auto it = node.exits.constBegin(); it != node.exits.constEnd(); ++it) {
            const QString viaHere =
                firstMove.at(room).isEmpty() ? it.key() : firstMove.at(room);
            if (it.value() < 0)
                return viaHere;
            if (seen.at(it.value()))
                continue;
            seen[it.value()] = true;
            firstMove[it.value()] = viaHere;
            queue << it.value();
        }
    }
    return QString();
}

void CrossingProcedureRunner::applyOutcome(const CrossingExpectEntry& entry)
{
    switch (entry.outcome) {
    case CrossingOutcomeKind::Proceed:
        enterStep(stepIndex_ + 1);
        break;
    case CrossingOutcomeKind::Branch:
        enterBranch(entry.branchName);
        break;
    case CrossingOutcomeKind::Unavailable:
        finish(CrossingRunStatus::Unavailable, entry.reason);
        break;
    case CrossingOutcomeKind::Restart:
        restartProcedure();
        break;
    }
}

void CrossingProcedureRunner::enterBranch(const QString& name)
{
    const auto it = procedure_.branches.constFind(name);
    if (it == procedure_.branches.constEnd()) {
        finish(CrossingRunStatus::Failed,
               QStringLiteral("unknown branch %1").arg(name));
        return;
    }
    if (!TravelGraph::conditionsSatisfied(it.value().requires, &facts_)) {
        note(QStringLiteral(
                 "cannot take the '%1' path: this character does not "
                 "qualify (%2)")
                 .arg(name, it.value().unavailableReason));
        finish(CrossingRunStatus::Unavailable, it.value().unavailableReason);
        return;
    }
    note(QStringLiteral("taking the '%1' path").arg(name));
    activeSteps_ = it.value().steps;
    enterStep(0);
}

void CrossingProcedureRunner::restartProcedure()
{
    ++restarts_;
    if (restarts_ > procedure_.maximumRestarts) {
        finish(CrossingRunStatus::Failed,
               QStringLiteral("gave up after %1 attempts").arg(restarts_));
        return;
    }
    note(QStringLiteral("starting over (attempt %1)").arg(restarts_ + 1));
    activeSteps_ = procedure_.steps;
    enterStep(0);
}

void CrossingProcedureRunner::finish(CrossingRunStatus status,
                                     const QString& reason)
{
    status_ = status;
    reason_ = reason;
    awaitingDispatch_ = false;
    switch (status) {
    case CrossingRunStatus::Succeeded:
        note(QStringLiteral("crossing complete"));
        break;
    case CrossingRunStatus::Unavailable:
        note(QStringLiteral("crossing unavailable: %1").arg(reason));
        break;
    case CrossingRunStatus::TimedOut:
        note(QStringLiteral("crossing timed out: %1").arg(reason));
        break;
    case CrossingRunStatus::Failed:
        note(QStringLiteral("crossing failed: %1").arg(reason));
        break;
    case CrossingRunStatus::Idle:
    case CrossingRunStatus::InProgress:
        break;
    }
}

void CrossingProcedureRunner::note(const QString& line)
{
    TravelDebug::log("crossing", line);
    if (journal_.size() < maximumJournalLines())
        journal_.append(line);
}

const CrossingStep* CrossingProcedureRunner::currentStep() const
{
    if (stepIndex_ < 0 || stepIndex_ >= activeSteps_.size())
        return nullptr;
    return &activeSteps_.at(stepIndex_);
}

} // namespace GrayEngine
