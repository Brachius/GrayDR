#include "weaponskilldetector.h"

#include "enginesession.h"
#include "weaponskillparse.h"

#include <QTimer>

namespace GrayEngine {

namespace {

// After the appraisal's ~3 second roundtime; generous rather than clever.
const int kAppraisalDelayMs = 4000;
const int kHandlingDelayMs = 600;

} // namespace

WeaponSkillDetector::WeaponSkillDetector(EngineSession *session,
                                         QObject *parent)
    : QObject(parent), session_(session) {
    // finished() carries the training map across threads (queued).
    qRegisterMetaType<QMap<QString, QString>>("QMap<QString,QString>");
    connect(session_, &EngineSession::responseTransactionFinished, this,
            &WeaponSkillDetector::onTransactionFinished);
}

void WeaponSkillDetector::startAsync(const QList<Weapon> &weapons) {
    QString error;
    if (!start(weapons, &error)) emit failed(error);
}

bool WeaponSkillDetector::start(const QList<Weapon> &weapons,
                                QString *error) {
    if (running_) {
        if (error) *error = QStringLiteral("appraisal is already running");
        return false;
    }
    if (weapons.isEmpty()) {
        if (error) *error = QStringLiteral("gear lists no weapons");
        return false;
    }
    weapons_ = weapons;
    steps_.clear();
    training_.clear();
    notes_.clear();
    auto addStep = [this](const QString &command, bool appraisal,
                          int weaponIndex) {
        Step step;
        step.command = command;
        step.appraisal = appraisal;
        step.weaponIndex = weaponIndex;
        steps_.append(step);
    };
    for (int index = 0; index < weapons_.size(); ++index) {
        const Weapon &weapon = weapons_.at(index);
        addStep(QStringLiteral("get my %1").arg(weapon.name), false, index);
        addStep(QStringLiteral("appraise my %1 quick").arg(weapon.name),
                true, index);
        if (weapon.swappable) {
            addStep(QStringLiteral("swap my %1").arg(weapon.name),
                    false, index);
            addStep(QStringLiteral("appraise my %1 quick").arg(weapon.name),
                    true, index);
        }
        addStep(QStringLiteral("stow my %1").arg(weapon.name), false, index);
    }
    running_ = true;
    stepIndex_ = -1;
    submitNextStep();
    return running_;
}

void WeaponSkillDetector::submitNextStep() {
    if (!running_) return;
    ++stepIndex_;
    if (stepIndex_ >= steps_.size()) {
        running_ = false;
        // Offhand trains with whatever Small Edged uses (user rule).
        if (training_.contains(QStringLiteral("Small Edged"))) {
            training_.insert(QStringLiteral("Offhand Weapon"),
                             training_.value(QStringLiteral("Small Edged")));
        }
        emit finished(training_, notes_);
        return;
    }
    const Step &step = steps_.at(stepIndex_);
    emit progress(step.command);

    QList<ResponsePattern> patterns;
    ResponseTransactionOptions options;
    options.timeoutMs = 15000;
    if (step.appraisal) {
        ResponsePattern pattern;
        pattern.pattern = QStringLiteral("trains the .+? skills?\\.");
        patterns.append(pattern);
        options.scope = ResponseMatchScope::Buffer;
        options.maximumBufferCharacters = 65536;
    } else {
        options.completeOnPrompt = true;
    }
    QString error;
    transactionId_ = session_->submitCommandResponse(
        step.command, patterns, options, &error, CommandSource::Script);
    if (transactionId_ <= 0) {
        running_ = false;
        emit failed(QStringLiteral("%1: %2").arg(step.command, error));
    }
}

void WeaponSkillDetector::onTransactionFinished(qint64 transactionId) {
    if (!running_ || transactionId != transactionId_) return;
    ResponseTransactionResult result;
    if (!session_->takeResponseTransactionResult(transactionId, &result))
        return;

    const Step &step = steps_.at(stepIndex_);
    if (step.appraisal) {
        if (result.reason == ResponseReason::Match) {
            const QStringList skills =
                canonicalWeaponSkills(result.matchedText);
            const QString name = weapons_.at(step.weaponIndex).name;
            for (const QString &skill : skills) {
                if (!training_.contains(skill))
                    training_.insert(skill, name);
            }
            if (skills.isEmpty()) {
                notes_.append(QStringLiteral(
                    "%1: could not read a skill from '%2'")
                        .arg(name, result.matchedText.trimmed()));
            }
        } else {
            notes_.append(QStringLiteral("%1: appraisal got no answer")
                              .arg(weapons_.at(step.weaponIndex).name));
        }
    }
    QTimer::singleShot(step.appraisal ? kAppraisalDelayMs
                                      : kHandlingDelayMs,
                       this, [this]() { submitNextStep(); });
}

} // namespace GrayEngine
