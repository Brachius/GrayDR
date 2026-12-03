#include "modulestatusregistry.h"

namespace GrayEngine {

ModuleStatusRegistry::ModuleStatusRegistry(QObject* parent)
    : QObject(parent) {}

bool ModuleStatusRegistry::validState(const QString& state) {
    static const QStringList kStates = {
        QStringLiteral("active"),   QStringLiteral("ready"),
        QStringLiteral("waiting"),  QStringLiteral("cooldown"),
        QStringLiteral("idle"),     QStringLiteral("disabled"),
        QStringLiteral("stopping"), QStringLiteral("failed"),
    };
    return kStates.contains(state);
}

void ModuleStatusRegistry::publish(ModuleStatusRecord record, qint64 nowMs) {
    for (ModuleStatusRecord& existing : records_) {
        if (existing.ownerScriptId == record.ownerScriptId
                && existing.moduleId == record.moduleId) {
            const bool stateChanged = existing.state != record.state;
            // The row's clock restarts when the label changes (user
            // 2026-09-15: a reused row such as "Current activity: hunt" must
            // show how long THIS activity has run, not when the row was
            // born) or on an explicit restart. State and detail changes keep
            // it running: the handoff row relies on that to read "time
            // since the last handoff" across a timed-out attempt.
            const bool labelChanged = existing.label != record.label;
            record.activatedAtMs =
                (record.restartClock || labelChanged)
                    ? nowMs : existing.activatedAtMs;
            record.stateChangedAtMs =
                stateChanged ? nowMs : existing.stateChangedAtMs;
            existing = record;
            emit changed();
            return;
        }
    }
    record.activatedAtMs = nowMs;
    record.stateChangedAtMs = nowMs;
    records_.append(record);
    emit changed();
}

bool ModuleStatusRegistry::clear(qint64 ownerScriptId, const QString& moduleId) {
    for (int i = 0; i < records_.size(); ++i) {
        if (records_[i].ownerScriptId == ownerScriptId
                && records_[i].moduleId == moduleId) {
            records_.removeAt(i);
            // Orphaned children of the removed module are removed too so a
            // partial cleanup cannot leave stale grandchildren behind.
            for (int j = records_.size() - 1; j >= 0; --j) {
                if (records_[j].ownerScriptId == ownerScriptId
                        && records_[j].parentModuleId == moduleId) {
                    clear(ownerScriptId, records_[j].moduleId);
                }
            }
            emit changed();
            return true;
        }
    }
    return false;
}

void ModuleStatusRegistry::clearScript(qint64 ownerScriptId) {
    bool removed = false;
    for (int i = records_.size() - 1; i >= 0; --i) {
        if (records_[i].ownerScriptId == ownerScriptId) {
            records_.removeAt(i);
            removed = true;
        }
    }
    if (removed) emit changed();
}

QList<ModuleStatusRecord> ModuleStatusRegistry::recordsForScript(
        qint64 ownerScriptId) const {
    QList<ModuleStatusRecord> result;
    for (const ModuleStatusRecord& record : records_) {
        if (record.ownerScriptId == ownerScriptId) result.append(record);
    }
    return result;
}

QList<ModuleStatusRecord> ModuleStatusRegistry::records() const {
    return records_;
}

} // namespace GrayEngine
