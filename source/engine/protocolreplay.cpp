#include "protocolreplay.h"

#include <QFile>
#include <QIODevice>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>

namespace {

void setError(QString* error, const QString& value) {
    if (error) *error = value;
}

bool validDirection(const QString& direction) {
    return direction == QStringLiteral("inbound") ||
           direction == QStringLiteral("outbound");
}

bool validBase64(const QByteArray& encoded) {
    if (encoded.isEmpty()) return true;
    for (char value : encoded) {
        const bool alphaNumeric = (value >= 'A' && value <= 'Z') ||
                                  (value >= 'a' && value <= 'z') ||
                                  (value >= '0' && value <= '9');
        if (!alphaNumeric && value != '+' && value != '/' && value != '=') return false;
    }
    return encoded.size() % 4 == 0;
}

bool validSha256(const QString& value) {
    if (value.isEmpty()) return true;
    if (value.size() != 64) return false;
    for (const QChar character : value) {
        const ushort code = character.unicode();
        if (!((code >= '0' && code <= '9') || (code >= 'a' && code <= 'f'))) return false;
    }
    return true;
}

bool writeLine(QIODevice* device, const QJsonObject& object, QString* error) {
    if (!device || !device->isWritable()) {
        setError(error, QStringLiteral("Capture output device is not writable."));
        return false;
    }
    QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact);
    line.append('\n');
    if (device->write(line) != line.size()) {
        setError(error, QStringLiteral("Could not write complete capture record."));
        return false;
    }
    return true;
}

QJsonObject captureHeader(const GrayEngine::CaptureFile& capture) {
    QJsonObject header;
    header.insert(QStringLiteral("format"), QStringLiteral("graydr-capture-v1"));
    header.insert(QStringLiteral("provenance"), capture.provenance);
    header.insert(QStringLiteral("sanitized"), capture.sanitized);
    header.insert(QStringLiteral("description"), capture.description);
    if (!capture.sourceKind.isEmpty())
        header.insert(QStringLiteral("source_kind"), capture.sourceKind);
    if (!capture.sourceSha256.isEmpty())
        header.insert(QStringLiteral("source_sha256"), capture.sourceSha256);
    if (!capture.sanitizationPlanSha256.isEmpty())
        header.insert(QStringLiteral("sanitization_plan_sha256"), capture.sanitizationPlanSha256);
    if (!capture.sanitizerVersion.isEmpty())
        header.insert(QStringLiteral("sanitizer_version"), capture.sanitizerVersion);
    if (capture.reviewedSanitization)
        header.insert(QStringLiteral("reviewed_sanitization"), true);
    return header;
}

QJsonObject captureEventObject(const GrayEngine::CaptureEvent& event) {
    QJsonObject object;
    object.insert(QStringLiteral("offset_ms"), static_cast<double>(event.offsetMilliseconds));
    object.insert(QStringLiteral("direction"), event.direction);
    object.insert(QStringLiteral("payload_base64"), QString::fromLatin1(event.payload.toBase64()));
    if (event.sequence > 0) object.insert(QStringLiteral("sequence"), static_cast<double>(event.sequence));
    if (event.connectionEpoch > 0)
        object.insert(QStringLiteral("connection_epoch"), static_cast<double>(event.connectionEpoch));
    if (event.commandId > 0)
        object.insert(QStringLiteral("command_id"), static_cast<double>(event.commandId));
    if (event.commandSource >= 0) object.insert(QStringLiteral("command_source"), event.commandSource);
    if (!event.commandOwner.isEmpty()) object.insert(QStringLiteral("command_owner"), event.commandOwner);
    if (!event.privateData) object.insert(QStringLiteral("private_data"), false);
    if (event.containsAuthenticationSecret)
        object.insert(QStringLiteral("contains_authentication_secret"), true);
    if (event.authenticationSecretRedacted)
        object.insert(QStringLiteral("authentication_secret_redacted"), true);
    if (!event.purpose.isEmpty()) object.insert(QStringLiteral("purpose"), event.purpose);
    return object;
}

} // namespace

namespace GrayEngine {

QList<QByteArray> ProtocolReplay::chunks(const QByteArray& payload, ChunkMode mode,
                                         int maximumChunkSize, quint32 seed) {
    QList<QByteArray> result;
    if (payload.isEmpty()) return result;
    if (mode == ChunkMode::Whole) {
        result.append(payload);
        return result;
    }

    maximumChunkSize = qMax(1, maximumChunkSize);
    QRandomGenerator generator(seed);
    int offset = 0;
    while (offset < payload.size()) {
        int length = maximumChunkSize;
        if (mode == ChunkMode::SeededRandom) {
            length = 1 + static_cast<int>(generator.bounded(static_cast<quint32>(maximumChunkSize)));
        }
        length = qMin(length, payload.size() - offset);
        result.append(payload.mid(offset, length));
        offset += length;
    }
    return result;
}

bool ProtocolReplay::loadCapture(const QString& path, CaptureFile* capture, QString* error) {
    if (!capture) {
        setError(error, QStringLiteral("Capture destination is required."));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("Could not open capture: %1").arg(path));
        return false;
    }

    CaptureFile parsed;
    qint64 previousOffset = -1;
    int lineNumber = 0;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        ++lineNumber;
        if (line.isEmpty()) continue;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            setError(error, QStringLiteral("Invalid JSON on capture line %1.").arg(lineNumber));
            return false;
        }
        const QJsonObject object = document.object();
        if (parsed.events.isEmpty() && parsed.provenance.isEmpty()) {
            if (object.value(QStringLiteral("format")).toString() !=
                QStringLiteral("graydr-capture-v1")) {
                setError(error, QStringLiteral("Capture header is missing graydr-capture-v1."));
                return false;
            }
            parsed.provenance = object.value(QStringLiteral("provenance")).toString();
            parsed.sanitized = object.value(QStringLiteral("sanitized")).toBool(false);
            parsed.description = object.value(QStringLiteral("description")).toString();
            parsed.sourceKind = object.value(QStringLiteral("source_kind")).toString();
            parsed.sourceSha256 = object.value(QStringLiteral("source_sha256")).toString().toLower();
            parsed.sanitizationPlanSha256 =
                object.value(QStringLiteral("sanitization_plan_sha256")).toString().toLower();
            parsed.sanitizerVersion = object.value(QStringLiteral("sanitizer_version")).toString();
            parsed.reviewedSanitization =
                object.value(QStringLiteral("reviewed_sanitization")).toBool(false);
            if (parsed.provenance.isEmpty()) {
                setError(error, QStringLiteral("Capture provenance is required."));
                return false;
            }
            if (!validSha256(parsed.sourceSha256) ||
                !validSha256(parsed.sanitizationPlanSha256)) {
                setError(error, QStringLiteral("Capture provenance hashes must be lowercase SHA-256 values."));
                return false;
            }
            continue;
        }

        CaptureEvent event;
        event.offsetMilliseconds = static_cast<qint64>(object.value(QStringLiteral("offset_ms")).toDouble(-1));
        event.direction = object.value(QStringLiteral("direction")).toString();
        const QByteArray encoded = object.value(QStringLiteral("payload_base64")).toString().toLatin1();
        if (event.offsetMilliseconds < 0 || event.offsetMilliseconds < previousOffset) {
            setError(error, QStringLiteral("Capture offsets must be non-negative and monotonic (line %1).").arg(lineNumber));
            return false;
        }
        if (!validDirection(event.direction) || !validBase64(encoded)) {
            setError(error, QStringLiteral("Invalid capture event on line %1.").arg(lineNumber));
            return false;
        }
        event.payload = QByteArray::fromBase64(encoded);
        event.sequence = static_cast<qint64>(object.value(QStringLiteral("sequence")).toDouble(0));
        event.connectionEpoch = static_cast<qint64>(
            object.value(QStringLiteral("connection_epoch")).toDouble(0));
        event.commandId = static_cast<qint64>(object.value(QStringLiteral("command_id")).toDouble(0));
        event.commandSource = object.contains(QStringLiteral("command_source"))
            ? object.value(QStringLiteral("command_source")).toInt(-1) : -1;
        event.commandOwner = object.value(QStringLiteral("command_owner")).toString();
        event.privateData = object.value(QStringLiteral("private_data")).toBool(true);
        event.containsAuthenticationSecret =
            object.value(QStringLiteral("contains_authentication_secret")).toBool(false);
        event.authenticationSecretRedacted =
            object.value(QStringLiteral("authentication_secret_redacted")).toBool(false);
        event.purpose = object.value(QStringLiteral("purpose")).toString();
        parsed.events.append(event);
        previousOffset = event.offsetMilliseconds;
    }
    if (parsed.provenance.isEmpty()) {
        setError(error, QStringLiteral("Capture is empty or has no header."));
        return false;
    }
    *capture = parsed;
    return true;
}

bool ProtocolReplay::saveCapture(const QString& path, const CaptureFile& capture, QString* error) {
    if (capture.provenance.isEmpty()) {
        setError(error, QStringLiteral("Capture provenance is required."));
        return false;
    }
    if (!validSha256(capture.sourceSha256) ||
        !validSha256(capture.sanitizationPlanSha256)) {
        setError(error, QStringLiteral("Capture provenance hashes must be lowercase SHA-256 values."));
        return false;
    }
    qint64 previousOffset = -1;
    for (const CaptureEvent& event : capture.events) {
        if (!validDirection(event.direction) || event.offsetMilliseconds < 0 ||
            event.offsetMilliseconds < previousOffset) {
            setError(error, QStringLiteral("Capture events must have valid directions and monotonic offsets."));
            return false;
        }
        previousOffset = event.offsetMilliseconds;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        setError(error, QStringLiteral("Could not write capture: %1").arg(path));
        return false;
    }
    if (!writeCaptureHeader(&file, capture, error)) return false;
    for (const CaptureEvent& event : capture.events) {
        if (!appendCaptureEvent(&file, event, error)) return false;
    }
    return true;
}

bool ProtocolReplay::writeCaptureHeader(QIODevice* device, const CaptureFile& capture,
                                        QString* error) {
    if (capture.provenance.isEmpty()) {
        setError(error, QStringLiteral("Capture provenance is required."));
        return false;
    }
    if (!validSha256(capture.sourceSha256) ||
        !validSha256(capture.sanitizationPlanSha256)) {
        setError(error, QStringLiteral("Capture provenance hashes must be lowercase SHA-256 values."));
        return false;
    }
    return writeLine(device, captureHeader(capture), error);
}

bool ProtocolReplay::appendCaptureEvent(QIODevice* device, const CaptureEvent& event,
                                        QString* error) {
    if (!validDirection(event.direction) || event.offsetMilliseconds < 0) {
        setError(error, QStringLiteral("Capture event direction or offset is invalid."));
        return false;
    }
    return writeLine(device, captureEventObject(event), error);
}

} // namespace GrayEngine
