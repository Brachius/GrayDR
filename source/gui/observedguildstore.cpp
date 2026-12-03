#include "observedguildstore.h"

#include "clientsettings.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString storePath() {
    return QDir(ClientSettings::settingsDirectory())
        .filePath(QStringLiteral("observed-guilds.json"));
}

QJsonObject loadStore() {
    QFile file(storePath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

} // namespace

QString ObservedGuildStore::guild(const QString& character) {
    if (character.trimmed().isEmpty()) return {};
    const QJsonObject store = loadStore();
    // Case-insensitive character match: yaml ids and live names agree on
    // spelling but not always on the user's typing.
    for (auto iterator = store.constBegin(); iterator != store.constEnd();
         ++iterator) {
        if (iterator.key().compare(character, Qt::CaseInsensitive) == 0)
            return iterator.value().toString();
    }
    return {};
}

void ObservedGuildStore::remember(const QString& character,
                                  const QString& guild) {
    const QString name = character.trimmed();
    const QString value = guild.trimmed();
    if (name.isEmpty() || value.isEmpty()) return;
    QJsonObject store = loadStore();
    if (store.value(name).toString() == value) return;
    store.insert(name, value);
    QFile file(storePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    file.write(QJsonDocument(store).toJson(QJsonDocument::Indented));
}

QStringList ObservedGuildStore::knownGuilds() {
    return { QStringLiteral("Barbarian"), QStringLiteral("Bard"),
             QStringLiteral("Cleric"), QStringLiteral("Commoner"),
             QStringLiteral("Empath"), QStringLiteral("Moon Mage"),
             QStringLiteral("Necromancer"), QStringLiteral("Paladin"),
             QStringLiteral("Ranger"), QStringLiteral("Thief"),
             QStringLiteral("Trader"), QStringLiteral("Warrior Mage") };
}
