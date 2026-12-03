#include "configurationoverlay.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <utility>

namespace GrayEngine {

constexpr int ConfigurationOverlay::MaximumKeyUtf8Bytes;
constexpr int ConfigurationOverlay::MaximumValueDepth;
constexpr int ConfigurationOverlay::MaximumValueNodes;
constexpr int ConfigurationOverlay::MaximumValueSerializedBytes;
constexpr int ConfigurationOverlay::MaximumOverlayEntries;
constexpr int ConfigurationOverlay::MaximumOverlaySerializedBytes;

ConfigurationOverlay::ConfigurationOverlay(ConfigurationDocument document)
    : document_(std::move(document)) {
    if (document_.root.isNull()) {
        document_.root = QSharedPointer<const QJsonObject>(new QJsonObject());
    }
}

bool ConfigurationOverlay::contains(const QString& key) const {
    return overrides_.contains(key) || document_.root->contains(key);
}

QJsonValue ConfigurationOverlay::value(const QString& key) const {
    if (overrides_.contains(key)) return overrides_.value(key);
    return document_.root->value(key);
}

bool ConfigurationOverlay::hasOverride(const QString& key) const {
    return overrides_.contains(key);
}

ConfigurationWriteResult ConfigurationOverlay::setValue(
        const QString& key, const QJsonValue& value) {
    if (key.isEmpty()) {
        return reject(ConfigurationWriteReason::InvalidKey,
                      QStringLiteral("configuration key must not be empty"));
    }
    if (key.toUtf8().size() > MaximumKeyUtf8Bytes) {
        return reject(ConfigurationWriteReason::KeyTooLarge,
                      QStringLiteral("configuration key exceeds %1 UTF-8 bytes")
                          .arg(MaximumKeyUtf8Bytes));
    }
    if (value.isUndefined()) {
        return reject(ConfigurationWriteReason::InvalidValue,
                      QStringLiteral("undefined is not a retained configuration value"));
    }

    int nodes = 0;
    const ConfigurationWriteReason inspection = inspectValue(value, 0, &nodes);
    if (inspection == ConfigurationWriteReason::ValueTooDeep) {
        return reject(inspection,
                      QStringLiteral("configuration value exceeds depth %1")
                          .arg(MaximumValueDepth));
    }
    if (inspection == ConfigurationWriteReason::ValueTooManyNodes) {
        return reject(inspection,
                      QStringLiteral("configuration value exceeds %1 nodes")
                          .arg(MaximumValueNodes));
    }
    if (inspection == ConfigurationWriteReason::InvalidValue) {
        return reject(inspection,
                      QStringLiteral("configuration value contains undefined or non-finite data"));
    }
    if (serializedValueBytes(value) > MaximumValueSerializedBytes) {
        return reject(ConfigurationWriteReason::ValueTooLarge,
                      QStringLiteral("configuration value exceeds %1 serialized bytes")
                          .arg(MaximumValueSerializedBytes));
    }
    if (!overrides_.contains(key) && overrides_.size() >= MaximumOverlayEntries) {
        return reject(ConfigurationWriteReason::TooManyEntries,
                      QStringLiteral("configuration overlay exceeds %1 entries")
                          .arg(MaximumOverlayEntries));
    }

    QJsonObject candidate = overrides_;
    candidate.insert(key, value);
    const int candidateBytes = serializedObjectBytes(candidate);
    if (candidateBytes > MaximumOverlaySerializedBytes) {
        return reject(ConfigurationWriteReason::OverlayTooLarge,
                      QStringLiteral("configuration overlay exceeds %1 serialized bytes")
                          .arg(MaximumOverlaySerializedBytes));
    }

    overrides_ = candidate;
    overlayBytes_ = candidateBytes;
    return ConfigurationWriteResult();
}

bool ConfigurationOverlay::clearOverride(const QString& key) {
    if (!overrides_.contains(key)) return false;
    overrides_.remove(key);
    overlayBytes_ = serializedObjectBytes(overrides_);
    return true;
}

QJsonObject ConfigurationOverlay::snapshot() const {
    QJsonObject result = *document_.root;
    for (auto iterator = overrides_.constBegin();
         iterator != overrides_.constEnd(); ++iterator) {
        result.insert(iterator.key(), iterator.value());
    }
    return result;
}

ConfigurationWriteResult ConfigurationOverlay::reject(
        ConfigurationWriteReason reason, const QString& detail) {
    ConfigurationWriteResult result;
    result.reason = reason;
    result.detail = detail;
    return result;
}

ConfigurationWriteReason ConfigurationOverlay::inspectValue(
        const QJsonValue& value, int depth, int* nodes) {
    if (value.isUndefined() || (value.isDouble() && !qIsFinite(value.toDouble())))
        return ConfigurationWriteReason::InvalidValue;
    if (depth > MaximumValueDepth)
        return ConfigurationWriteReason::ValueTooDeep;
    ++(*nodes);
    if (*nodes > MaximumValueNodes)
        return ConfigurationWriteReason::ValueTooManyNodes;

    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        for (const QJsonValue& child : array) {
            const ConfigurationWriteReason reason = inspectValue(
                child, depth + 1, nodes);
            if (reason != ConfigurationWriteReason::None) return reason;
        }
    } else if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto iterator = object.constBegin();
             iterator != object.constEnd(); ++iterator) {
            const ConfigurationWriteReason reason = inspectValue(
                iterator.value(), depth + 1, nodes);
            if (reason != ConfigurationWriteReason::None) return reason;
        }
    }
    return ConfigurationWriteReason::None;
}

int ConfigurationOverlay::serializedValueBytes(const QJsonValue& value) {
    QJsonArray wrapper;
    wrapper.append(value);
    return QJsonDocument(wrapper).toJson(QJsonDocument::Compact).size();
}

int ConfigurationOverlay::serializedObjectBytes(const QJsonObject& object) {
    if (object.isEmpty()) return 0;
    return QJsonDocument(object).toJson(QJsonDocument::Compact).size();
}

} // namespace GrayEngine
