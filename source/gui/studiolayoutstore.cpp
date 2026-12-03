#include "studiolayoutstore.h"

#include "clientsettings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString storePath() {
    return QDir(ClientSettings::settingsDirectory())
        .filePath(QStringLiteral("studio-layout.json"));
}

QJsonObject loadStore() {
    QFile file(storePath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void saveStore(const QJsonObject& store) {
    QFile file(storePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    file.write(QJsonDocument(store).toJson(QJsonDocument::Indented));
}

// The shared layer is the store's top level; each character layer lives
// under "characters"/<name>. Section keys carry a scope prefix
// ("character:combat"), so the reserved "moves" and "characters" names
// can never collide with one.
QJsonObject layerObject(const QJsonObject& store, const QString& character) {
    if (character.isEmpty()) return store;
    return store.value(QStringLiteral("characters")).toObject()
        .value(character).toObject();
}

void writeLayer(QJsonObject& store, const QString& character,
                const QJsonObject& layer) {
    if (character.isEmpty()) {
        // Preserve the reserved keys the layer view does not carry.
        QJsonObject merged = layer;
        if (store.contains(QStringLiteral("characters")))
            merged.insert(QStringLiteral("characters"),
                          store.value(QStringLiteral("characters")));
        store = merged;
        return;
    }
    QJsonObject characters =
        store.value(QStringLiteral("characters")).toObject();
    if (layer.isEmpty()) characters.remove(character);
    else characters.insert(character, layer);
    if (characters.isEmpty()) store.remove(QStringLiteral("characters"));
    else store.insert(QStringLiteral("characters"), characters);
}

QStringList stringList(const QJsonObject& section, const QString& key) {
    QStringList result;
    const QJsonArray array = section.value(key).toArray();
    for (const QJsonValue& value : array) {
        const QString text = value.toString();
        if (!text.isEmpty() && !result.contains(text)) result.append(text);
    }
    return result;
}

QStringList sectionList(const QString& sectionKey, const QString& character,
                        const QString& key) {
    return stringList(
        layerObject(loadStore(), character).value(sectionKey).toObject(), key);
}

void writeSection(const QString& sectionKey, const QStringList& hidden,
                  const QStringList& order, const QString& character,
                  const QStringList& shown) {
    QJsonObject store = loadStore();
    QJsonObject layer = layerObject(store, character);
    if (character.isEmpty()) {
        // The shared top level also holds reserved keys; strip them from
        // the layer view so section edits cannot duplicate them.
        layer.remove(QStringLiteral("characters"));
    }
    if (hidden.isEmpty() && order.isEmpty() && shown.isEmpty()) {
        layer.remove(sectionKey);
    } else {
        QJsonObject section;
        if (!hidden.isEmpty())
            section.insert(QStringLiteral("hidden"),
                           QJsonArray::fromStringList(hidden));
        if (!shown.isEmpty())
            section.insert(QStringLiteral("shown"),
                           QJsonArray::fromStringList(shown));
        if (!order.isEmpty())
            section.insert(QStringLiteral("order"),
                           QJsonArray::fromStringList(order));
        layer.insert(sectionKey, section);
    }
    writeLayer(store, character, layer);
    saveStore(store);
}

} // namespace

QStringList StudioLayoutStore::hiddenFields(const QString& sectionKey,
                                            const QString& character) {
    return sectionList(sectionKey, character, QStringLiteral("hidden"));
}

QStringList StudioLayoutStore::shownFields(const QString& sectionKey,
                                           const QString& character) {
    if (character.isEmpty()) return {};
    return sectionList(sectionKey, character, QStringLiteral("shown"));
}

QStringList StudioLayoutStore::fieldOrder(const QString& sectionKey,
                                          const QString& character) {
    return sectionList(sectionKey, character, QStringLiteral("order"));
}

void StudioLayoutStore::setHidden(const QString& sectionKey,
                                  const QString& fieldId, bool hidden,
                                  const QString& character) {
    if (sectionKey.isEmpty() || fieldId.isEmpty()) return;
    QStringList hiddenIds = hiddenFields(sectionKey, character);
    QStringList shownIds = shownFields(sectionKey, character);
    if (hidden) {
        if (!hiddenIds.contains(fieldId)) hiddenIds.append(fieldId);
        shownIds.removeAll(fieldId);
    } else {
        hiddenIds.removeAll(fieldId);
    }
    writeSection(sectionKey, hiddenIds, fieldOrder(sectionKey, character),
                 character, shownIds);
}

void StudioLayoutStore::setShown(const QString& sectionKey,
                                 const QString& fieldId, bool shown,
                                 const QString& character) {
    if (sectionKey.isEmpty() || fieldId.isEmpty() || character.isEmpty())
        return;
    QStringList hiddenIds = hiddenFields(sectionKey, character);
    QStringList shownIds = shownFields(sectionKey, character);
    if (shown) {
        if (!shownIds.contains(fieldId)) shownIds.append(fieldId);
        hiddenIds.removeAll(fieldId);
    } else {
        shownIds.removeAll(fieldId);
    }
    writeSection(sectionKey, hiddenIds, fieldOrder(sectionKey, character),
                 character, shownIds);
}

void StudioLayoutStore::setLayout(const QString& sectionKey,
                                  const QStringList& hidden,
                                  const QStringList& order,
                                  const QString& character,
                                  const QStringList& shown) {
    if (sectionKey.isEmpty()) return;
    writeSection(sectionKey, hidden, order, character, shown);
}

QHash<QString, QString> StudioLayoutStore::sectionOverrides(
        const QString& character) {
    QHash<QString, QString> result;
    const QJsonObject moves = layerObject(loadStore(), character)
        .value(QStringLiteral("moves")).toObject();
    for (auto iterator = moves.constBegin(); iterator != moves.constEnd();
         ++iterator) {
        const QString section = iterator.value().toString();
        if (!section.isEmpty()) result.insert(iterator.key(), section);
    }
    return result;
}

void StudioLayoutStore::moveField(const QString& fieldId,
                                  const QString& sectionId,
                                  const QString& fromSectionKey,
                                  const QString& toSectionKey,
                                  const QString& character) {
    if (fieldId.isEmpty()) return;
    QJsonObject store = loadStore();
    QJsonObject layer = layerObject(store, character);
    QJsonObject moves = layer.value(QStringLiteral("moves")).toObject();
    if (sectionId.isEmpty()) moves.remove(fieldId);
    else moves.insert(fieldId, sectionId);
    if (moves.isEmpty()) layer.remove(QStringLiteral("moves"));
    else layer.insert(QStringLiteral("moves"), moves);
    writeLayer(store, character, layer);
    saveStore(store);

    // Hidden/shown/order state is per section; it follows the field to
    // its new page so a hidden field cannot resurface just by moving it.
    if (fromSectionKey == toSectionKey) return;
    QStringList fromHidden = hiddenFields(fromSectionKey, character);
    const bool wasHidden = fromHidden.removeAll(fieldId) > 0;
    QStringList fromShown = shownFields(fromSectionKey, character);
    const bool wasShown = fromShown.removeAll(fieldId) > 0;
    QStringList fromOrder = fieldOrder(fromSectionKey, character);
    fromOrder.removeAll(fieldId);
    writeSection(fromSectionKey, fromHidden, fromOrder, character, fromShown);
    if (wasHidden || wasShown) {
        QStringList toHidden = hiddenFields(toSectionKey, character);
        QStringList toShown = shownFields(toSectionKey, character);
        if (wasHidden && !toHidden.contains(fieldId)) toHidden.append(fieldId);
        if (wasShown && !toShown.contains(fieldId)) toShown.append(fieldId);
        writeSection(toSectionKey, toHidden,
                     fieldOrder(toSectionKey, character), character, toShown);
    }
}
