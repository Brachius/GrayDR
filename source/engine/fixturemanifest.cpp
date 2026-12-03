#include "fixturemanifest.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include "protocolreplay.h"

namespace {

void setError(QString* error, const QString& value) {
    if (error) *error = value;
}

bool safeRelativePath(const QString& value) {
    return !value.isEmpty() && !QDir::isAbsolutePath(value) &&
           !value.contains(QStringLiteral("..")) &&
           !value.contains(QLatin1Char('\\'));
}

} // namespace

namespace GrayEngine {

bool FixtureManifest::validate(const QString& manifestPath, QStringList* validatedFiles,
                               QString* error) {
    FixtureManifestData data;
    if (!load(manifestPath, &data, error)) return false;
    if (validatedFiles) {
        validatedFiles->clear();
        for (const FixtureRecord& record : data.fixtures) validatedFiles->append(record.path);
    }
    return true;
}

bool FixtureManifest::load(const QString& manifestPath, FixtureManifestData* data,
                           QString* error) {
    if (!data) {
        setError(error, QStringLiteral("Fixture manifest destination is required."));
        return false;
    }
    QFile manifest(manifestPath);
    if (!manifest.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("Could not open fixture manifest: %1").arg(manifestPath));
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(manifest.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setError(error, QStringLiteral("Fixture manifest is not valid JSON."));
        return false;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("version")).toInt() != 1 ||
        !root.value(QStringLiteral("fixtures")).isArray() ||
        !root.value(QStringLiteral("replay_plans")).isArray()) {
        setError(error, QStringLiteral("Fixture manifest must use version 1 and contain fixtures and replay_plans."));
        return false;
    }

    const QJsonArray replayPlans = root.value(QStringLiteral("replay_plans")).toArray();
    if (replayPlans.isEmpty()) {
        setError(error, QStringLiteral("Fixture replay plans must not be empty."));
        return false;
    }
    for (const QJsonValue& value : replayPlans) {
        const QJsonObject plan = value.toObject();
        const QString mode = plan.value(QStringLiteral("mode")).toString();
        if (!value.isObject() ||
            (mode != QStringLiteral("whole") && mode != QStringLiteral("fixed") &&
             mode != QStringLiteral("random")) ||
            ((mode == QStringLiteral("fixed") || mode == QStringLiteral("random")) &&
             plan.value(QStringLiteral("chunk_size")).toInt() < 1)) {
            setError(error, QStringLiteral("Fixture replay plan is invalid."));
            return false;
        }
    }

    const QSet<QString> provenances = {
        QStringLiteral("live-verbatim-sanitized"), QStringLiteral("live-derived"),
        QStringLiteral("synthetic"), QStringLiteral("malformed-regression"),
        QStringLiteral("protocol-assumption"), QStringLiteral("unverified-recorded")
    };
    const QDir baseDirectory = QFileInfo(manifestPath).dir();
    QSet<QString> seen;
    FixtureManifestData parsed;
    parsed.replayPlans = replayPlans;
    const QJsonArray fixtures = root.value(QStringLiteral("fixtures")).toArray();
    if (fixtures.isEmpty()) {
        setError(error, QStringLiteral("Fixture manifest must not be empty."));
        return false;
    }
    for (const QJsonValue& value : fixtures) {
        if (!value.isObject()) {
            setError(error, QStringLiteral("Every fixture manifest entry must be an object."));
            return false;
        }
        const QJsonObject entry = value.toObject();
        const QString relative = entry.value(QStringLiteral("path")).toString();
        const QString format = entry.value(QStringLiteral("format")).toString(
            QStringLiteral("raw"));
        const QString provenance = entry.value(QStringLiteral("provenance")).toString();
        const QString expectedHash = entry.value(QStringLiteral("sha256")).toString().toLower();
        const QJsonArray assertions = entry.value(QStringLiteral("assertions")).toArray();
        if (!safeRelativePath(relative) || seen.contains(relative) ||
            (format != QStringLiteral("raw") && format != QStringLiteral("capture-jsonl")) ||
            !provenances.contains(provenance) || expectedHash.size() != 64 ||
            !entry.value(QStringLiteral("sanitized_for_repository")).isBool() ||
            !entry.value(QStringLiteral("sanitized_for_repository")).toBool() ||
            entry.value(QStringLiteral("description")).toString().isEmpty() ||
            assertions.isEmpty()) {
            setError(error, QStringLiteral("Invalid fixture manifest entry: %1").arg(relative));
            return false;
        }
        for (const QJsonValue& assertionValue : assertions) {
            const QJsonObject assertion = assertionValue.toObject();
            const QString operation = assertion.value(QStringLiteral("operation")).toString();
            if (!assertionValue.isObject() || assertion.value(QStringLiteral("path")).toString().isEmpty() ||
                (operation != QStringLiteral("equals") && operation != QStringLiteral("contains") &&
                 operation != QStringLiteral("within")) ||
                !assertion.contains(QStringLiteral("value"))) {
                setError(error, QStringLiteral("Invalid fixture assertion: %1").arg(relative));
                return false;
            }
            if (operation == QStringLiteral("within") &&
                (!assertion.value(QStringLiteral("value")).isDouble() ||
                 !assertion.value(QStringLiteral("tolerance")).isDouble() ||
                 assertion.value(QStringLiteral("tolerance")).toDouble() < 0.0)) {
                setError(error, QStringLiteral("Invalid fixture assertion: %1").arg(relative));
                return false;
            }
        }
        const QString absolute = baseDirectory.absoluteFilePath(relative);
        QFile fixture(absolute);
        if (!fixture.open(QIODevice::ReadOnly)) {
            setError(error, QStringLiteral("Fixture is missing: %1").arg(relative));
            return false;
        }
        const QString actualHash = QString::fromLatin1(
            QCryptographicHash::hash(fixture.readAll(), QCryptographicHash::Sha256).toHex());
        if (actualHash != expectedHash) {
            setError(error, QStringLiteral("Fixture hash mismatch: %1").arg(relative));
            return false;
        }
        if (format == QStringLiteral("capture-jsonl")) {
            CaptureFile capture;
            QString captureError;
            if (!ProtocolReplay::loadCapture(absolute, &capture, &captureError)) {
                setError(error, QStringLiteral("Invalid capture fixture %1: %2")
                                    .arg(relative, captureError));
                return false;
            }
            if (!capture.sanitized || !capture.reviewedSanitization ||
                capture.provenance != provenance || capture.sourceSha256.isEmpty() ||
                capture.sanitizationPlanSha256.isEmpty()) {
                setError(error, QStringLiteral("Capture fixture lacks reviewed sanitization provenance: %1")
                                    .arg(relative));
                return false;
            }
            const QString sourceHash = entry.value(QStringLiteral("source_sha256")).toString().toLower();
            const QString planHash =
                entry.value(QStringLiteral("sanitization_plan_sha256")).toString().toLower();
            if (sourceHash != capture.sourceSha256 ||
                planHash != capture.sanitizationPlanSha256) {
                setError(error, QStringLiteral("Capture fixture provenance hash mismatch: %1")
                                    .arg(relative));
                return false;
            }
        }
        seen.insert(relative);
        FixtureRecord record;
        record.path = relative;
        record.format = format;
        record.provenance = provenance;
        record.assertions = assertions;
        parsed.fixtures.append(record);
    }
    *data = parsed;
    return true;
}

bool FixtureManifest::loadReplayPayload(const QString& manifestPath,
                                        const FixtureRecord& record,
                                        QByteArray* payload, int* outboundEvents,
                                        QString* error) {
    if (!payload) {
        setError(error, QStringLiteral("Replay payload destination is required."));
        return false;
    }
    payload->clear();
    if (outboundEvents) *outboundEvents = 0;
    const QString absolute = QFileInfo(manifestPath).dir().absoluteFilePath(record.path);
    if (record.format == QStringLiteral("capture-jsonl")) {
        CaptureFile capture;
        if (!ProtocolReplay::loadCapture(absolute, &capture, error)) return false;
        for (const CaptureEvent& event : capture.events) {
            if (event.direction == QStringLiteral("inbound")) payload->append(event.payload);
            else if (outboundEvents) ++*outboundEvents;
        }
        return true;
    }
    if (record.format != QStringLiteral("raw")) {
        setError(error, QStringLiteral("Unsupported fixture format: %1").arg(record.format));
        return false;
    }
    QFile fixture(absolute);
    if (!fixture.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not open fixture: %1").arg(record.path));
        return false;
    }
    *payload = fixture.readAll();
    payload->replace("\n", "\r\n");
    return true;
}

} // namespace GrayEngine
