#ifndef GRAYDR_ENGINE_PROTOCOLREPLAY_H
#define GRAYDR_ENGINE_PROTOCOLREPLAY_H

#include <QByteArray>
#include <QList>
#include <QString>

class QIODevice;

namespace GrayEngine {

struct CaptureEvent {
    qint64 offsetMilliseconds = 0;
    QString direction;
    QByteArray payload;
    qint64 sequence = 0;
    qint64 connectionEpoch = 0;
    qint64 commandId = 0;
    int commandSource = -1;
    QString commandOwner;
    bool privateData = true;
    bool containsAuthenticationSecret = false;
    bool authenticationSecretRedacted = false;
    QString purpose;
};

struct CaptureFile {
    QString provenance;
    bool sanitized = false;
    QString description;
    QString sourceKind;
    QString sourceSha256;
    QString sanitizationPlanSha256;
    QString sanitizerVersion;
    bool reviewedSanitization = false;
    QList<CaptureEvent> events;
};

class ProtocolReplay {
public:
    enum class ChunkMode {
        Whole,
        Fixed,
        SeededRandom
    };

    static QList<QByteArray> chunks(const QByteArray& payload, ChunkMode mode,
                                    int maximumChunkSize = 1, quint32 seed = 1);
    static bool loadCapture(const QString& path, CaptureFile* capture, QString* error = nullptr);
    static bool saveCapture(const QString& path, const CaptureFile& capture, QString* error = nullptr);
    static bool writeCaptureHeader(QIODevice* device, const CaptureFile& capture,
                                   QString* error = nullptr);
    static bool appendCaptureEvent(QIODevice* device, const CaptureEvent& event,
                                   QString* error = nullptr);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_PROTOCOLREPLAY_H
