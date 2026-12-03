#ifndef OBSERVEDGUILDSTORE_H
#define OBSERVEDGUILDSTORE_H

#include <QString>
#include <QStringList>

// Last guild the engine DETECTED for each character (INFO bootstrap),
// persisted per profile so a standalone Configuration Studio can honor
// guild-gated fields without a live session. This is cached observation,
// not configuration: it never lives in engine.yaml (guild is never a
// setting — user rule 2026-08-22).
class ObservedGuildStore {
public:
    static QString guild(const QString& character);
    static void remember(const QString& character, const QString& guild);
    static QStringList knownGuilds();
};

#endif // OBSERVEDGUILDSTORE_H
