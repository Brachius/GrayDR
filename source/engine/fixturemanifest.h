#ifndef GRAYDR_ENGINE_FIXTUREMANIFEST_H
#define GRAYDR_ENGINE_FIXTUREMANIFEST_H

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace GrayEngine {

struct FixtureRecord {
    QString path;
    QString format = QStringLiteral("raw");
    QString provenance;
    QJsonArray assertions;
};

struct FixtureManifestData {
    QList<FixtureRecord> fixtures;
    QJsonArray replayPlans;
};

class FixtureManifest {
public:
    static bool load(const QString& manifestPath, FixtureManifestData* data,
                     QString* error = nullptr);
    static bool validate(const QString& manifestPath, QStringList* validatedFiles = nullptr,
                         QString* error = nullptr);
    static bool loadReplayPayload(const QString& manifestPath, const FixtureRecord& record,
                                  QByteArray* payload, int* outboundEvents = nullptr,
                                  QString* error = nullptr);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_FIXTUREMANIFEST_H
