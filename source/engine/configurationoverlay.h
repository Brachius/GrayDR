#ifndef GRAYDR_ENGINE_CONFIGURATIONOVERLAY_H
#define GRAYDR_ENGINE_CONFIGURATIONOVERLAY_H

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include "configurationprovider.h"

namespace GrayEngine {

enum class ConfigurationWriteReason {
    None,
    InvalidKey,
    KeyTooLarge,
    InvalidValue,
    ValueTooDeep,
    ValueTooManyNodes,
    ValueTooLarge,
    TooManyEntries,
    OverlayTooLarge
};

struct ConfigurationWriteResult {
    ConfigurationWriteReason reason = ConfigurationWriteReason::None;
    QString detail;

    bool accepted() const { return reason == ConfigurationWriteReason::None; }
};

// Sparse character/workflow-local changes over a shared immutable document.
// Reads never populate the overlay. A merged object is materialized only when
// snapshot() is explicitly requested.
class ConfigurationOverlay {
public:
    static constexpr int MaximumKeyUtf8Bytes = 128;
    static constexpr int MaximumValueDepth = 32;
    static constexpr int MaximumValueNodes = 4096;
    static constexpr int MaximumValueSerializedBytes = 256 * 1024;
    static constexpr int MaximumOverlayEntries = 2048;
    static constexpr int MaximumOverlaySerializedBytes = 1024 * 1024;

    explicit ConfigurationOverlay(
        ConfigurationDocument document = ConfigurationDocument());

    const ConfigurationDocument& baseDocument() const { return document_; }
    bool contains(const QString& key) const;
    QJsonValue value(const QString& key) const;
    bool hasOverride(const QString& key) const;
    ConfigurationWriteResult setValue(const QString& key,
                                      const QJsonValue& value);
    bool clearOverride(const QString& key);
    int overrideCount() const { return overrides_.size(); }
    int overlayBytes() const { return overlayBytes_; }
    QJsonObject snapshot() const;

private:
    static ConfigurationWriteResult reject(ConfigurationWriteReason reason,
                                           const QString& detail);
    static ConfigurationWriteReason inspectValue(const QJsonValue& value,
                                                 int depth, int* nodes);
    static int serializedValueBytes(const QJsonValue& value);
    static int serializedObjectBytes(const QJsonObject& object);

    ConfigurationDocument document_;
    QJsonObject overrides_;
    int overlayBytes_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CONFIGURATIONOVERLAY_H
