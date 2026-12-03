#include "captureworkflow.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

#include "fixturemanifest.h"
#include "protocolreplay.h"

namespace {

void setError(QString* error, const QString& value) {
    if (error) *error = value;
}

QString normalizedAbsolutePath(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool fixtureCorpusPath(const QString& path) {
    const QString normalized = QDir::fromNativeSeparators(
        normalizedAbsolutePath(path)).toLower();
    return normalized.contains(QStringLiteral("/tests/fixtures/")) ||
           normalized.endsWith(QStringLiteral("/tests/fixtures"));
}

bool safeRelativePath(const QString& path) {
    return !path.isEmpty() && !QDir::isAbsolutePath(path) &&
           !path.contains(QStringLiteral("..")) &&
           !path.contains(QLatin1Char('\\'));
}

QString fileSha256(const QString& path, QString* error = nullptr) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not read file for SHA-256: %1").arg(path));
        return {};
    }
    return QString::fromLatin1(
        QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex());
}

bool readJsonObject(const QString& path, QJsonObject* object, QByteArray* exactBytes,
                    QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("Could not open reviewed JSON file: %1").arg(path));
        return false;
    }
    const QByteArray bytes = file.readAll();
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setError(error, QStringLiteral("Reviewed JSON file is invalid: %1").arg(path));
        return false;
    }
    if (object) *object = document.object();
    if (exactBytes) *exactBytes = bytes;
    return true;
}

bool exactBase64(const QString& encoded, QByteArray* decoded) {
    const QByteArray latin = encoded.toLatin1();
    if (latin.isEmpty() || latin.size() % 4 != 0) return false;
    const QByteArray value = QByteArray::fromBase64(latin);
    if (value.toBase64() != latin) return false;
    if (decoded) *decoded = value;
    return true;
}

GrayEngine::CaptureEvent captureEvent(const GrayEngine::TransportEvent& event,
                                      qint64 offsetMs) {
    GrayEngine::CaptureEvent captured;
    captured.offsetMilliseconds = offsetMs;
    captured.direction = event.kind == GrayEngine::TransportEventKind::InboundBytes
        ? QStringLiteral("inbound") : QStringLiteral("outbound");
    captured.payload = event.payload;
    captured.sequence = event.sequence;
    captured.connectionEpoch = event.connectionEpoch;
    captured.commandId = event.commandId;
    captured.commandSource = event.commandSource;
    captured.commandOwner = event.commandOwner;
    captured.privateData = true;
    captured.containsAuthenticationSecret = event.containsAuthenticationSecret;
    captured.purpose = event.purpose;
    return captured;
}

bool isByteEvent(const GrayEngine::TransportEvent& event) {
    return event.kind == GrayEngine::TransportEventKind::InboundBytes ||
           event.kind == GrayEngine::TransportEventKind::OutboundBytes;
}

int replaceExact(QByteArray* payload, const QByteArray& find,
                 const QByteArray& replacement) {
    int count = 0;
    int position = 0;
    while ((position = payload->indexOf(find, position)) >= 0) {
        payload->replace(position, find.size(), replacement);
        position += replacement.size();
        ++count;
    }
    return count;
}

QByteArray directionStream(const GrayEngine::CaptureFile& capture,
                           const QString& direction) {
    QByteArray stream;
    for (const GrayEngine::CaptureEvent& event : capture.events) {
        if (event.direction == direction) stream.append(event.payload);
    }
    return stream;
}

void distributeDirectionStream(GrayEngine::CaptureFile* capture,
                               const QString& direction,
                               const QByteArray& stream) {
    int offset = 0;
    for (GrayEngine::CaptureEvent& event : capture->events) {
        if (event.direction != direction) continue;
        const int length = event.payload.size();
        event.payload = stream.mid(offset, length);
        offset += length;
    }
}

bool validAssertions(const QJsonArray& assertions) {
    if (assertions.isEmpty()) return false;
    for (const QJsonValue& value : assertions) {
        if (!value.isObject()) return false;
        const QJsonObject assertion = value.toObject();
        const QString operation = assertion.value(QStringLiteral("operation")).toString();
        if (assertion.value(QStringLiteral("path")).toString().isEmpty() ||
            (operation != QStringLiteral("equals") &&
             operation != QStringLiteral("contains")) ||
            !assertion.contains(QStringLiteral("value"))) return false;
    }
    return true;
}

bool restoreFile(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    if (file.write(bytes) != bytes.size()) return false;
    return file.commit();
}

} // namespace

namespace GrayEngine {

TransportCaptureRecorder::~TransportCaptureRecorder() {
    finish(nullptr);
}

bool TransportCaptureRecorder::start(const QString& outputPath,
                                     const QString& description,
                                     bool acknowledgePrivateCapture,
                                     QString* error) {
    if (active_) {
        setError(error, QStringLiteral("A private transport capture is already active."));
        return false;
    }
    if (!acknowledgePrivateCapture) {
        setError(error, QStringLiteral("Private capture requires explicit acknowledge-private-capture consent."));
        return false;
    }
    const QString absolute = normalizedAbsolutePath(outputPath);
    if (fixtureCorpusPath(absolute)) {
        setError(error, QStringLiteral("Unsanitized private captures cannot be written into tests/fixtures."));
        return false;
    }
    if (QFileInfo::exists(absolute)) {
        setError(error, QStringLiteral("Private capture output already exists: %1").arg(absolute));
        return false;
    }
    file_.setFileName(absolute);
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::NewOnly)) {
        setError(error, QStringLiteral("Could not create private capture: %1").arg(absolute));
        return false;
    }
    CaptureFile capture;
    capture.provenance = QStringLiteral("unverified-recorded");
    capture.sanitized = false;
    capture.description = description.isEmpty()
        ? QStringLiteral("private unsanitized transport capture") : description;
    capture.sourceKind = QStringLiteral("transport-ledger");
    if (!ProtocolReplay::writeCaptureHeader(&file_, capture, error) || !file_.flush()) {
        file_.close();
        QFile::remove(absolute);
        if (error && error->isEmpty())
            *error = QStringLiteral("Could not flush private capture header.");
        return false;
    }
    outputPath_ = absolute;
    firstTimestampMs_ = -1;
    lastOffsetMs_ = 0;
    active_ = true;
    return true;
}

bool TransportCaptureRecorder::record(const TransportEvent& event, QString* error) {
    if (!active_) {
        setError(error, QStringLiteral("Private transport capture is not active."));
        return false;
    }
    if (!isByteEvent(event)) return true;
    if (firstTimestampMs_ < 0) firstTimestampMs_ = event.timestampMs;
    const qint64 offset = qMax(lastOffsetMs_, event.timestampMs - firstTimestampMs_);
    const CaptureEvent captured = captureEvent(event, offset);
    if (!ProtocolReplay::appendCaptureEvent(&file_, captured, error) || !file_.flush()) {
        if (error && error->isEmpty())
            *error = QStringLiteral("Could not durably flush private transport event.");
        active_ = false;
        file_.close();
        return false;
    }
    lastOffsetMs_ = offset;
    return true;
}

bool TransportCaptureRecorder::recordTransportEvent(const TransportEvent& event,
                                                    QString* error) {
    return record(event, error);
}

bool TransportCaptureRecorder::finish(QString* error) {
    if (!active_) return true;
    const bool flushed = file_.flush();
    file_.close();
    active_ = false;
    if (!flushed) {
        setError(error, QStringLiteral("Could not flush private transport capture."));
        return false;
    }
    return true;
}

bool TransportCaptureRecorder::isActive() const {
    return active_;
}

QString TransportCaptureRecorder::outputPath() const {
    return outputPath_;
}

TransportLedgerCapture::~TransportLedgerCapture() {
    finish(nullptr);
}

bool TransportLedgerCapture::start(TransportLedger* ledger,
                                   const QString& outputPath,
                                   const QString& description,
                                   bool acknowledgePrivateCapture,
                                   QString* error) {
    if (!ledger) {
        setError(error, QStringLiteral("Transport ledger is required for durable capture."));
        return false;
    }
    if (ledger_ || ledger->eventObserver()) {
        setError(error, QStringLiteral("Transport ledger already has an active event observer."));
        return false;
    }
    if (!recorder_.start(outputPath, description, acknowledgePrivateCapture, error)) return false;
    ledger_ = ledger;
    ledger_->setEventObserver(&recorder_);
    return true;
}

bool TransportLedgerCapture::finish(QString* error) {
    if (!ledger_) return recorder_.finish(error);
    const QString observerError = ledger_->eventObserverError();
    if (ledger_->eventObserver() == &recorder_) ledger_->setEventObserver(nullptr);
    ledger_ = nullptr;
    const bool finished = recorder_.finish(error);
    if (!observerError.isEmpty()) {
        setError(error, observerError);
        return false;
    }
    return finished;
}

bool TransportLedgerCapture::isActive() const {
    return ledger_ != nullptr && recorder_.isActive();
}

QString TransportLedgerCapture::outputPath() const {
    return recorder_.outputPath();
}

bool CaptureWorkflow::exportPrivateLedger(const TransportLedger& ledger,
                                          qint64 afterSequence,
                                          const QString& outputPath,
                                          const QString& description,
                                          bool acknowledgePrivateCapture,
                                          CaptureWorkflowResult* result,
                                          QString* error) {
    if (!acknowledgePrivateCapture) {
        setError(error, QStringLiteral("Private ledger export requires explicit acknowledge-private-capture consent."));
        return false;
    }
    const QString absolute = normalizedAbsolutePath(outputPath);
    if (fixtureCorpusPath(absolute)) {
        setError(error, QStringLiteral("Unsanitized private exports cannot be written into tests/fixtures."));
        return false;
    }
    if (QFileInfo::exists(absolute)) {
        setError(error, QStringLiteral("Private export output already exists: %1").arg(absolute));
        return false;
    }
    if (ledger.hasDataLossAfter(afterSequence)) {
        setError(error, QStringLiteral("Transport ledger data loss prevents a complete export after sequence %1.")
                            .arg(afterSequence));
        return false;
    }

    CaptureFile capture;
    capture.provenance = QStringLiteral("unverified-recorded");
    capture.sanitized = false;
    capture.description = description.isEmpty()
        ? QStringLiteral("private unsanitized transport ledger export") : description;
    capture.sourceKind = QStringLiteral("transport-ledger");
    const QList<TransportEvent> events = ledger.eventsAfter(afterSequence);
    qint64 firstTimestamp = -1;
    qint64 lastOffset = 0;
    for (const TransportEvent& event : events) {
        if (!isByteEvent(event)) continue;
        if (firstTimestamp < 0) firstTimestamp = event.timestampMs;
        lastOffset = qMax(lastOffset, event.timestampMs - firstTimestamp);
        capture.events.append(captureEvent(event, lastOffset));
    }
    if (capture.events.isEmpty()) {
        setError(error, QStringLiteral("Transport ledger contains no byte events to export."));
        return false;
    }
    if (!ProtocolReplay::saveCapture(absolute, capture, error)) return false;
    const QString hash = fileSha256(absolute, error);
    if (hash.isEmpty()) return false;
    if (result) {
        result->outputPath = absolute;
        result->sha256 = hash;
        result->events = capture.events.size();
    }
    return true;
}

bool CaptureWorkflow::sanitizeCapture(const QString& inputPath,
                                      const QString& reviewPlanPath,
                                      const QString& outputPath,
                                      bool acknowledgeReviewedPlan,
                                      CaptureWorkflowResult* result,
                                      QString* error) {
    if (!acknowledgeReviewedPlan) {
        setError(error, QStringLiteral("Sanitization requires explicit acknowledge-reviewed-plan consent."));
        return false;
    }
    const QString inputAbsolute = normalizedAbsolutePath(inputPath);
    const QString outputAbsolute = normalizedAbsolutePath(outputPath);
    if (inputAbsolute == outputAbsolute) {
        setError(error, QStringLiteral("Sanitized output must not overwrite the private source capture."));
        return false;
    }
    if (fixtureCorpusPath(outputAbsolute)) {
        setError(error, QStringLiteral("Sanitized staging output cannot bypass reviewed fixture promotion."));
        return false;
    }
    if (QFileInfo::exists(outputAbsolute)) {
        setError(error, QStringLiteral("Sanitized output already exists: %1").arg(outputAbsolute));
        return false;
    }

    CaptureFile capture;
    if (!ProtocolReplay::loadCapture(inputAbsolute, &capture, error)) return false;
    if (capture.sanitized) {
        setError(error, QStringLiteral("Sanitizer input must be an unsanitized private capture."));
        return false;
    }

    QJsonObject plan;
    QByteArray planBytes;
    if (!readJsonObject(reviewPlanPath, &plan, &planBytes, error)) return false;
    if (plan.value(QStringLiteral("version")).toInt() != 1 ||
        !plan.value(QStringLiteral("reviewed")).toBool(false)) {
        setError(error, QStringLiteral("Sanitization plan must be version 1 and explicitly reviewed."));
        return false;
    }
    const QString provenance = plan.value(QStringLiteral("provenance")).toString();
    if (provenance != QStringLiteral("live-verbatim-sanitized") &&
        provenance != QStringLiteral("live-derived")) {
        setError(error, QStringLiteral("Sanitized live capture provenance must be live-verbatim-sanitized or live-derived."));
        return false;
    }
    const QString description = plan.value(QStringLiteral("description")).toString();
    const QJsonArray redactions = plan.value(QStringLiteral("redactions")).toArray();
    const QJsonArray requiredAbsent =
        plan.value(QStringLiteral("required_absent_base64")).toArray();
    if (description.isEmpty() || requiredAbsent.isEmpty()) {
        setError(error, QStringLiteral("Reviewed plan requires a description and required-absent values."));
        return false;
    }

    int redactionCount = 0;
    QHash<QString, QByteArray> streams;
    streams.insert(QStringLiteral("inbound"), directionStream(capture, QStringLiteral("inbound")));
    streams.insert(QStringLiteral("outbound"), directionStream(capture, QStringLiteral("outbound")));
    for (const QJsonValue& value : redactions) {
        const QJsonObject rule = value.toObject();
        const QString label = rule.value(QStringLiteral("label")).toString();
        const QString direction = rule.value(QStringLiteral("direction")).toString();
        QByteArray find;
        QByteArray replacement;
        const int minimum = rule.value(QStringLiteral("minimum_matches")).toInt(-1);
        const int maximum = rule.value(QStringLiteral("maximum_matches")).toInt(-1);
        if (!value.isObject() || label.isEmpty() ||
            (direction != QStringLiteral("inbound") &&
             direction != QStringLiteral("outbound")) ||
            !exactBase64(rule.value(QStringLiteral("find_base64")).toString(), &find) ||
            !exactBase64(rule.value(QStringLiteral("replacement_base64")).toString(), &replacement) ||
            find.size() != replacement.size() || minimum < 1 || maximum < minimum) {
            setError(error, QStringLiteral("Invalid same-length sanitization redaction rule: %1").arg(label));
            return false;
        }
        QByteArray stream = streams.value(direction);
        const int matches = replaceExact(&stream, find, replacement);
        if (matches < minimum || matches > maximum) {
            setError(error, QStringLiteral("Redaction %1 did not satisfy minimum/maximum matches (%2).")
                                .arg(label).arg(matches));
            return false;
        }
        streams.insert(direction, stream);
        redactionCount += matches;
    }
    distributeDirectionStream(&capture, QStringLiteral("inbound"),
                              streams.value(QStringLiteral("inbound")));
    distributeDirectionStream(&capture, QStringLiteral("outbound"),
                              streams.value(QStringLiteral("outbound")));

    for (CaptureEvent& event : capture.events) {
        if (event.containsAuthenticationSecret) {
            for (char& byte : event.payload) {
                if (byte != '\r' && byte != '\n') byte = 'X';
            }
            event.authenticationSecretRedacted = true;
            ++redactionCount;
        }
        event.privateData = false;
    }

    const QByteArray inbound = directionStream(capture, QStringLiteral("inbound"));
    const QByteArray outbound = directionStream(capture, QStringLiteral("outbound"));
    for (const QJsonValue& value : requiredAbsent) {
        QByteArray sensitive;
        if (!value.isString() || !exactBase64(value.toString(), &sensitive)) {
            setError(error, QStringLiteral("required_absent_base64 contains invalid data."));
            return false;
        }
        if (inbound.contains(sensitive) || outbound.contains(sensitive)) {
            setError(error, QStringLiteral("Reviewed sensitive value remains after sanitization."));
            return false;
        }
    }

    const QString sourceHash = fileSha256(inputAbsolute, error);
    if (sourceHash.isEmpty()) return false;
    const QString planHash = QString::fromLatin1(
        QCryptographicHash::hash(planBytes, QCryptographicHash::Sha256).toHex());
    capture.provenance = provenance;
    capture.sanitized = true;
    capture.description = description;
    capture.sourceSha256 = sourceHash;
    capture.sanitizationPlanSha256 = planHash;
    capture.sanitizerVersion = QStringLiteral("graydr-sanitizer-v1");
    capture.reviewedSanitization = true;
    if (!ProtocolReplay::saveCapture(outputAbsolute, capture, error)) return false;
    const QString outputHash = fileSha256(outputAbsolute, error);
    if (outputHash.isEmpty()) return false;
    if (result) {
        result->outputPath = outputAbsolute;
        result->sha256 = outputHash;
        result->sourceSha256 = sourceHash;
        result->sanitizationPlanSha256 = planHash;
        result->events = capture.events.size();
        result->redactions = redactionCount;
    }
    return true;
}

bool CaptureWorkflow::promoteCapture(const QString& capturePath,
                                     const QString& promotionReviewPath,
                                     const QString& manifestPath,
                                     bool acknowledgeReviewedPromotion,
                                     CaptureWorkflowResult* result,
                                     QString* error) {
    if (!acknowledgeReviewedPromotion) {
        setError(error, QStringLiteral("Fixture promotion requires explicit acknowledge-reviewed-promotion consent."));
        return false;
    }
    FixtureManifestData existing;
    if (!FixtureManifest::load(manifestPath, &existing, error)) return false;

    CaptureFile capture;
    if (!ProtocolReplay::loadCapture(capturePath, &capture, error)) return false;
    if (!capture.sanitized || !capture.reviewedSanitization ||
        capture.sourceSha256.isEmpty() || capture.sanitizationPlanSha256.isEmpty()) {
        setError(error, QStringLiteral("Only reviewed sanitized captures with provenance hashes can be promoted."));
        return false;
    }

    QJsonObject review;
    if (!readJsonObject(promotionReviewPath, &review, nullptr, error)) return false;
    const QString relative = review.value(QStringLiteral("fixture_path")).toString();
    const QString description = review.value(QStringLiteral("description")).toString();
    const QJsonArray assertions = review.value(QStringLiteral("assertions")).toArray();
    if (review.value(QStringLiteral("version")).toInt() != 1 ||
        !review.value(QStringLiteral("reviewed")).toBool(false) ||
        !safeRelativePath(relative) || !relative.endsWith(QStringLiteral(".jsonl")) ||
        description.isEmpty() || !validAssertions(assertions)) {
        setError(error, QStringLiteral("Promotion review must be reviewed version 1 with a safe .jsonl path, description, and assertions."));
        return false;
    }
    for (const FixtureRecord& record : existing.fixtures) {
        if (record.path == relative) {
            setError(error, QStringLiteral("Fixture manifest already contains duplicate path: %1").arg(relative));
            return false;
        }
    }

    QFile manifestFile(manifestPath);
    if (!manifestFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("Could not reopen fixture manifest for promotion."));
        return false;
    }
    const QByteArray originalManifest = manifestFile.readAll();
    manifestFile.close();
    QJsonParseError parseError;
    QJsonDocument manifestDocument = QJsonDocument::fromJson(originalManifest, &parseError);
    if (parseError.error != QJsonParseError::NoError || !manifestDocument.isObject()) {
        setError(error, QStringLiteral("Fixture manifest changed or became invalid during promotion."));
        return false;
    }

    const QDir fixtureDirectory = QFileInfo(manifestPath).dir();
    const QString destination = fixtureDirectory.absoluteFilePath(relative);
    if (QFileInfo::exists(destination)) {
        setError(error, QStringLiteral("Fixture destination already exists: %1").arg(destination));
        return false;
    }
    QFile source(capturePath);
    if (!source.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not read sanitized capture for promotion."));
        return false;
    }
    const QByteArray captureBytes = source.readAll();
    const QString captureHash = QString::fromLatin1(
        QCryptographicHash::hash(captureBytes, QCryptographicHash::Sha256).toHex());

    QJsonObject root = manifestDocument.object();
    QJsonArray fixtures = root.value(QStringLiteral("fixtures")).toArray();
    fixtures.append(QJsonObject{
        {QStringLiteral("path"), relative},
        {QStringLiteral("format"), QStringLiteral("capture-jsonl")},
        {QStringLiteral("provenance"), capture.provenance},
        {QStringLiteral("sanitized_for_repository"), true},
        {QStringLiteral("description"), description},
        {QStringLiteral("assertions"), assertions},
        {QStringLiteral("source_sha256"), capture.sourceSha256},
        {QStringLiteral("sanitization_plan_sha256"), capture.sanitizationPlanSha256},
        {QStringLiteral("sha256"), captureHash}
    });
    root.insert(QStringLiteral("fixtures"), fixtures);

    QSaveFile destinationFile(destination);
    if (!destinationFile.open(QIODevice::WriteOnly) ||
        destinationFile.write(captureBytes) != captureBytes.size() ||
        !destinationFile.commit()) {
        setError(error, QStringLiteral("Could not atomically write promoted fixture."));
        return false;
    }
    const QByteArray promotedManifest = QJsonDocument(root).toJson(QJsonDocument::Indented);
    QSaveFile manifestOutput(manifestPath);
    if (!manifestOutput.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        manifestOutput.write(promotedManifest) != promotedManifest.size() ||
        !manifestOutput.commit()) {
        QFile::remove(destination);
        setError(error, QStringLiteral("Could not atomically update fixture manifest."));
        return false;
    }

    QString validationError;
    if (!FixtureManifest::validate(manifestPath, nullptr, &validationError)) {
        restoreFile(manifestPath, originalManifest);
        QFile::remove(destination);
        setError(error, QStringLiteral("Promoted fixture failed manifest validation: %1")
                            .arg(validationError));
        return false;
    }
    if (result) {
        result->outputPath = destination;
        result->sha256 = captureHash;
        result->sourceSha256 = capture.sourceSha256;
        result->sanitizationPlanSha256 = capture.sanitizationPlanSha256;
        result->events = capture.events.size();
    }
    return true;
}

} // namespace GrayEngine
