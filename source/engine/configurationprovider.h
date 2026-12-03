#ifndef GRAYDR_ENGINE_CONFIGURATIONPROVIDER_H
#define GRAYDR_ENGINE_CONFIGURATIONPROVIDER_H

#include <QJsonObject>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace GrayEngine {

struct ConfigurationDocument {
    QSharedPointer<const QJsonObject> root;
    QString provenance;
    quint64 revision = 0;

    bool valid() const { return !root.isNull(); }
};

// Frontend-neutral source boundary. Implementations own path selection,
// parsing, caching, invalidation, and any durable I/O; consumers request only
// logical character/suffix or data-type identities.
class ConfigurationProvider {
public:
    virtual ~ConfigurationProvider() = default;

    virtual ConfigurationDocument profile(
        const QString& characterId, const QStringList& suffixes,
        QString* error = nullptr) = 0;
    virtual ConfigurationDocument data(
        const QString& type, QString* error = nullptr) = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CONFIGURATIONPROVIDER_H
