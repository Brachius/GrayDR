#include <QtTest/QtTest>

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "captureworkflow.h"
#include "fixturemanifest.h"
#include "protocolreplay.h"
#include "transportledger.h"

class EngineCaptureWorkflowTest : public QObject {
    Q_OBJECT

private slots:
    void guardsPrivateLedgerExportAndPreservesProvenance() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        GrayEngine::TransportLedger ledger(nullptr, 16, 1024);
        ledger.beginConnection(100);
        ledger.appendOutbound(QByteArray("SESSION-SECRET\r\n"), 101, 0, -1, true,
                              QStringLiteral("session-key"));
        ledger.appendInbound(QByteArray("<prompt>&gt;</prompt>"), 102);
        ledger.appendOutbound(QByteArray("look\r\n"), 103, 9, 2, false,
                              QStringLiteral("command"), QStringLiteral("trainer"));

        GrayEngine::CaptureWorkflowResult result;
        QString error;
        const QString privatePath = temporary.filePath("private.jsonl");
        QVERIFY(!GrayEngine::CaptureWorkflow::exportPrivateLedger(
            ledger, 0, privatePath, QStringLiteral("synthetic private export"), false,
            &result, &error));
        QVERIFY(error.contains(QStringLiteral("acknowledge"), Qt::CaseInsensitive));

        error.clear();
        QVERIFY2(GrayEngine::CaptureWorkflow::exportPrivateLedger(
            ledger, 0, privatePath, QStringLiteral("synthetic private export"), true,
            &result, &error), qPrintable(error));
        QCOMPARE(result.events, 3);
        QVERIFY(!result.sha256.isEmpty());

        GrayEngine::CaptureFile capture;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(privatePath, &capture, &error),
                 qPrintable(error));
        QVERIFY(!capture.sanitized);
        QCOMPARE(capture.sourceKind, QStringLiteral("transport-ledger"));
        QCOMPARE(capture.events.at(0).sequence, qint64(2));
        QCOMPARE(capture.events.at(0).connectionEpoch, qint64(1));
        QVERIFY(capture.events.at(0).containsAuthenticationSecret);
        QCOMPARE(capture.events.at(2).commandId, qint64(9));
        QCOMPARE(capture.events.at(2).commandSource, 2);
        QCOMPARE(capture.events.at(2).commandOwner, QStringLiteral("trainer"));

        const QString fixturePath = temporary.filePath("tests/fixtures/private.jsonl");
        QDir().mkpath(QFileInfo(fixturePath).dir().absolutePath());
        error.clear();
        QVERIFY(!GrayEngine::CaptureWorkflow::exportPrivateLedger(
            ledger, 0, fixturePath, QStringLiteral("forbidden"), true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("fixtures"), Qt::CaseInsensitive));
    }

    void refusesLedgerExportAfterRetentionLoss() {
        QTemporaryDir temporary;
        GrayEngine::TransportLedger ledger(nullptr, 2, 8);
        ledger.beginConnection(1);
        ledger.appendInbound(QByteArray("1234"), 2);
        ledger.appendInbound(QByteArray("5678"), 3);
        ledger.appendInbound(QByteArray("90"), 4);
        QVERIFY(ledger.hasDataLossAfter(0));

        QString error;
        QVERIFY(!GrayEngine::CaptureWorkflow::exportPrivateLedger(
            ledger, 0, temporary.filePath("incomplete.jsonl"), QStringLiteral("loss"),
            true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("data loss"), Qt::CaseInsensitive));
    }

    void recordsLedgerEventsDurablyAsTheyArrive() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("durable.jsonl");
        GrayEngine::TransportLedger ledger(nullptr, 16, 1024);
        GrayEngine::TransportLedgerCapture recorder;
        QString error;
        QVERIFY(!recorder.start(&ledger, path, QStringLiteral("durable"), false, &error));
        QVERIFY(error.contains(QStringLiteral("acknowledge"), Qt::CaseInsensitive));
        error.clear();
        QVERIFY2(recorder.start(&ledger, path, QStringLiteral("durable"), true, &error),
                 qPrintable(error));

        ledger.beginConnection(249);
        const QByteArray first("first\0bytes", 11);
        ledger.appendInbound(first, 250);

        // The event must already be durable and readable before finish().
        GrayEngine::CaptureFile active;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(path, &active, &error), qPrintable(error));
        QCOMPARE(active.events.size(), 1);
        QCOMPARE(active.events.first().payload, first);

        ledger.appendOutbound(QByteArray("second\r\n"), 275);
        QVERIFY2(recorder.finish(&error), qPrintable(error));

        GrayEngine::CaptureFile complete;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(path, &complete, &error), qPrintable(error));
        QCOMPARE(complete.events.size(), 2);
        QCOMPARE(complete.events.at(1).offsetMilliseconds, qint64(25));
    }

    void postPromptAttachmentNeverBackfillsAuthenticationBytes() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath("post-prompt.jsonl");
        GrayEngine::TransportLedger ledger(nullptr, 16, 1024);
        ledger.beginConnection(100);
        ledger.appendOutbound(QByteArray("SESSION-SECRET\r\n"), 101, 0, -1, true,
                              QStringLiteral("session-key"));
        ledger.appendInbound(QByteArray("<prompt>&gt;</prompt>"), 102);

        GrayEngine::TransportLedgerCapture recorder;
        QString error;
        QVERIFY2(recorder.start(&ledger, path, QStringLiteral("post-prompt"), true,
                                &error), qPrintable(error));
        ledger.appendOutbound(QByteArray("exp\r\n"), 103, 9, 2, false,
                              QStringLiteral("command"));
        ledger.appendInbound(
            QByteArray("<clearStream id='experience'/><component id='exp Test'>"
                       "Test: 1 2% learning</component><prompt>&gt;</prompt>"), 104);
        QVERIFY2(recorder.finish(&error), qPrintable(error));

        GrayEngine::CaptureFile capture;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(path, &capture, &error),
                 qPrintable(error));
        QCOMPARE(capture.events.size(), 2);
        QCOMPARE(capture.events.at(0).payload, QByteArray("exp\r\n"));
        QVERIFY(!capture.events.at(0).containsAuthenticationSecret);
        const QByteArray exact = capture.events.at(0).payload + capture.events.at(1).payload;
        QVERIFY(!exact.contains("SESSION-SECRET"));
        QVERIFY(exact.contains("<clearStream id='experience'/>"));
    }

    void sanitizesReviewedCaptureAcrossEventBoundaries() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString input = temporary.filePath("private.jsonl");
        const QString plan = temporary.filePath("review-plan.json");
        const QString output = temporary.filePath("sanitized.jsonl");

        GrayEngine::CaptureFile capture;
        capture.provenance = QStringLiteral("unverified-recorded");
        capture.description = QStringLiteral("private synthetic secret fixture");
        capture.sourceKind = QStringLiteral("transport-ledger");
        GrayEngine::CaptureEvent authentication;
        authentication.offsetMilliseconds = 0;
        authentication.direction = QStringLiteral("outbound");
        authentication.payload = QByteArray("SESSION-SECRET\r\n");
        authentication.containsAuthenticationSecret = true;
        capture.events.append(authentication);
        GrayEngine::CaptureEvent inboundA;
        inboundA.offsetMilliseconds = 1;
        inboundA.direction = QStringLiteral("inbound");
        inboundA.payload = QByteArray("Welcome Alice token AB");
        capture.events.append(inboundA);
        GrayEngine::CaptureEvent inboundB;
        inboundB.offsetMilliseconds = 2;
        inboundB.direction = QStringLiteral("inbound");
        inboundB.payload = QByteArray("CD<prompt>&gt;</prompt>");
        capture.events.append(inboundB);
        QString error;
        QVERIFY2(GrayEngine::ProtocolReplay::saveCapture(input, capture, &error), qPrintable(error));

        QJsonArray redactions;
        redactions.append(redaction(QStringLiteral("character"), QStringLiteral("inbound"),
                                    QByteArray("Alice"), QByteArray("USERX"), 1));
        redactions.append(redaction(QStringLiteral("split-token"), QStringLiteral("inbound"),
                                    QByteArray("ABCD"), QByteArray("XXXX"), 1));
        QJsonArray requiredAbsent;
        requiredAbsent.append(QString::fromLatin1(QByteArray("Alice").toBase64()));
        requiredAbsent.append(QString::fromLatin1(QByteArray("ABCD").toBase64()));
        requiredAbsent.append(QString::fromLatin1(QByteArray("SESSION-SECRET").toBase64()));
        QJsonObject planObject{
            {QStringLiteral("version"), 1},
            {QStringLiteral("reviewed"), true},
            {QStringLiteral("provenance"), QStringLiteral("live-verbatim-sanitized")},
            {QStringLiteral("description"), QStringLiteral("reviewed synthetic sanitizer test")},
            {QStringLiteral("redactions"), redactions},
            {QStringLiteral("required_absent_base64"), requiredAbsent}
        };
        writeJson(plan, planObject);

        GrayEngine::CaptureWorkflowResult result;
        const QString fixtureOutput = temporary.filePath("tests/fixtures/bypass.jsonl");
        QVERIFY(QDir().mkpath(QFileInfo(fixtureOutput).dir().absolutePath()));
        QVERIFY(!GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, fixtureOutput, true, &result, &error));
        QVERIFY(error.contains(QStringLiteral("promotion"), Qt::CaseInsensitive));
        error.clear();
        QVERIFY(!GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, output, false, &result, &error));
        QVERIFY(error.contains(QStringLiteral("acknowledge"), Qt::CaseInsensitive));
        error.clear();
        QVERIFY2(GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, output, true, &result, &error), qPrintable(error));
        QCOMPARE(result.redactions, 3); // two reviewed replacements plus one auth event
        QVERIFY(!result.sourceSha256.isEmpty());
        QVERIFY(!result.sanitizationPlanSha256.isEmpty());

        GrayEngine::CaptureFile sanitized;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(output, &sanitized, &error), qPrintable(error));
        QVERIFY(sanitized.sanitized);
        QVERIFY(sanitized.reviewedSanitization);
        QCOMPARE(sanitized.sourceSha256, result.sourceSha256);
        QCOMPARE(sanitized.sanitizationPlanSha256, result.sanitizationPlanSha256);
        QVERIFY(sanitized.events.first().authenticationSecretRedacted);
        QCOMPARE(sanitized.events.at(1).payload.size(), inboundA.payload.size());
        QCOMPARE(sanitized.events.at(2).payload.size(), inboundB.payload.size());
        const QByteArray all = allPayloads(sanitized);
        QVERIFY(!all.contains("Alice"));
        QVERIFY(!all.contains("ABCD"));
        QVERIFY(!all.contains("SESSION-SECRET"));
        QVERIFY(all.contains("USERX"));
        QVERIFY(all.contains("XXXX"));
    }

    void rejectsUnreviewedOrIncompleteSanitizationPlans() {
        QTemporaryDir temporary;
        GrayEngine::CaptureFile capture;
        capture.provenance = QStringLiteral("unverified-recorded");
        capture.description = QStringLiteral("private");
        GrayEngine::CaptureEvent event;
        event.direction = QStringLiteral("inbound");
        event.payload = QByteArray("Alice");
        capture.events.append(event);
        QString error;
        const QString input = temporary.filePath("private.jsonl");
        QVERIFY(GrayEngine::ProtocolReplay::saveCapture(input, capture, &error));

        QJsonObject planObject{
            {QStringLiteral("version"), 1},
            {QStringLiteral("reviewed"), false},
            {QStringLiteral("provenance"), QStringLiteral("live-derived")},
            {QStringLiteral("description"), QStringLiteral("not reviewed")},
            {QStringLiteral("redactions"), QJsonArray{
                redaction(QStringLiteral("missing"), QStringLiteral("inbound"),
                          QByteArray("Bob"), QByteArray("XXX"), 1)}},
            {QStringLiteral("required_absent_base64"), QJsonArray{
                QString::fromLatin1(QByteArray("Alice").toBase64())}}
        };
        const QString plan = temporary.filePath("plan.json");
        writeJson(plan, planObject);
        QVERIFY(!GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, temporary.filePath("out.jsonl"), true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("reviewed"), Qt::CaseInsensitive));

        planObject.insert(QStringLiteral("reviewed"), true);
        writeJson(plan, planObject);
        error.clear();
        QVERIFY(!GrayEngine::CaptureWorkflow::sanitizeCapture(
            input, plan, temporary.filePath("out.jsonl"), true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("minimum"), Qt::CaseInsensitive));
    }

    void promotesOnlyReviewedSanitizedCapturesAtomically() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString fixtureRoot = temporary.filePath("tests/fixtures");
        QVERIFY(QDir().mkpath(fixtureRoot));
        const QString existingPath = QDir(fixtureRoot).filePath("existing.xml");
        writeBytes(existingPath, QByteArray("<prompt>&gt;</prompt>"));
        const QString manifestPath = QDir(fixtureRoot).filePath("manifest.json");
        writeManifest(manifestPath, existingPath);

        GrayEngine::CaptureFile sanitized;
        sanitized.provenance = QStringLiteral("live-verbatim-sanitized");
        sanitized.sanitized = true;
        sanitized.reviewedSanitization = true;
        sanitized.description = QStringLiteral("reviewed capture");
        sanitized.sourceSha256 = QString(64, QLatin1Char('a'));
        sanitized.sanitizationPlanSha256 = QString(64, QLatin1Char('b'));
        GrayEngine::CaptureEvent outbound;
        outbound.direction = QStringLiteral("outbound");
        outbound.payload = QByteArray("look\r\n");
        sanitized.events.append(outbound);
        GrayEngine::CaptureEvent inbound;
        inbound.offsetMilliseconds = 1;
        inbound.direction = QStringLiteral("inbound");
        inbound.payload = QByteArray("<prompt>&gt;</prompt>");
        sanitized.events.append(inbound);
        const QString staged = temporary.filePath("sanitized.jsonl");
        QString error;
        QVERIFY2(GrayEngine::ProtocolReplay::saveCapture(staged, sanitized, &error), qPrintable(error));

        QJsonObject review{
            {QStringLiteral("version"), 1},
            {QStringLiteral("reviewed"), true},
            {QStringLiteral("fixture_path"), QStringLiteral("reviewed-capture.jsonl")},
            {QStringLiteral("description"), QStringLiteral("reviewed promotion fixture")},
            {QStringLiteral("assertions"), QJsonArray{
                QJsonObject{{QStringLiteral("path"), QStringLiteral("prompt_visible")},
                            {QStringLiteral("operation"), QStringLiteral("equals")},
                            {QStringLiteral("value"), true}}}}
        };
        const QString reviewPath = temporary.filePath("promotion-review.json");
        writeJson(reviewPath, review);

        GrayEngine::CaptureWorkflowResult result;
        QVERIFY(!GrayEngine::CaptureWorkflow::promoteCapture(
            staged, reviewPath, manifestPath, false, &result, &error));
        QVERIFY(error.contains(QStringLiteral("acknowledge"), Qt::CaseInsensitive));
        error.clear();
        QVERIFY2(GrayEngine::CaptureWorkflow::promoteCapture(
            staged, reviewPath, manifestPath, true, &result, &error), qPrintable(error));
        QCOMPARE(result.outputPath, QDir(fixtureRoot).filePath("reviewed-capture.jsonl"));

        GrayEngine::FixtureManifestData manifest;
        QVERIFY2(GrayEngine::FixtureManifest::load(manifestPath, &manifest, &error), qPrintable(error));
        QCOMPARE(manifest.fixtures.size(), 2);
        QCOMPARE(manifest.fixtures.last().format, QStringLiteral("capture-jsonl"));
        QByteArray replayPayload;
        int outboundIgnored = 0;
        QVERIFY2(GrayEngine::FixtureManifest::loadReplayPayload(
            manifestPath, manifest.fixtures.last(), &replayPayload, &outboundIgnored, &error),
            qPrintable(error));
        QCOMPARE(replayPayload, inbound.payload);
        QCOMPARE(outboundIgnored, 1);

        error.clear();
        QVERIFY(!GrayEngine::CaptureWorkflow::promoteCapture(
            staged, reviewPath, manifestPath, true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("exists"), Qt::CaseInsensitive) ||
                error.contains(QStringLiteral("duplicate"), Qt::CaseInsensitive));
    }

    void rejectsUnsafePromotionInputs() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString fixtureRoot = temporary.filePath("tests/fixtures");
        QVERIFY(QDir().mkpath(fixtureRoot));
        const QString existingPath = QDir(fixtureRoot).filePath("existing.xml");
        writeBytes(existingPath, QByteArray("<prompt>&gt;</prompt>"));
        const QString manifestPath = QDir(fixtureRoot).filePath("manifest.json");
        writeManifest(manifestPath, existingPath);

        GrayEngine::CaptureFile capture;
        capture.provenance = QStringLiteral("unverified-recorded");
        capture.description = QStringLiteral("private");
        GrayEngine::CaptureEvent event;
        event.direction = QStringLiteral("inbound");
        event.payload = QByteArray("<prompt>&gt;</prompt>");
        capture.events.append(event);
        const QString staged = temporary.filePath("capture.jsonl");
        QString error;
        QVERIFY(GrayEngine::ProtocolReplay::saveCapture(staged, capture, &error));

        QJsonObject review{
            {QStringLiteral("version"), 1},
            {QStringLiteral("reviewed"), true},
            {QStringLiteral("fixture_path"), QStringLiteral("reviewed.jsonl")},
            {QStringLiteral("description"), QStringLiteral("review")},
            {QStringLiteral("assertions"), QJsonArray{
                QJsonObject{{QStringLiteral("path"), QStringLiteral("prompt_visible")},
                            {QStringLiteral("operation"), QStringLiteral("equals")},
                            {QStringLiteral("value"), true}}}}
        };
        const QString reviewPath = temporary.filePath("review.json");
        writeJson(reviewPath, review);
        QVERIFY(!GrayEngine::CaptureWorkflow::promoteCapture(
            staged, reviewPath, manifestPath, true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("sanitized"), Qt::CaseInsensitive));

        capture.provenance = QStringLiteral("live-derived");
        capture.sanitized = true;
        capture.reviewedSanitization = true;
        capture.sourceSha256 = QString(64, QLatin1Char('a'));
        capture.sanitizationPlanSha256 = QString(64, QLatin1Char('b'));
        QVERIFY(GrayEngine::ProtocolReplay::saveCapture(staged, capture, &error));
        review.insert(QStringLiteral("fixture_path"), QStringLiteral("../escape.jsonl"));
        writeJson(reviewPath, review);
        error.clear();
        QVERIFY(!GrayEngine::CaptureWorkflow::promoteCapture(
            staged, reviewPath, manifestPath, true, nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("safe"), Qt::CaseInsensitive));
        QVERIFY(!QFileInfo::exists(temporary.filePath("tests/escape.jsonl")));
    }

private:
    static QJsonObject redaction(const QString& label, const QString& direction,
                                 const QByteArray& find, const QByteArray& replacement,
                                 int minimum) {
        return QJsonObject{
            {QStringLiteral("label"), label},
            {QStringLiteral("direction"), direction},
            {QStringLiteral("find_base64"), QString::fromLatin1(find.toBase64())},
            {QStringLiteral("replacement_base64"), QString::fromLatin1(replacement.toBase64())},
            {QStringLiteral("minimum_matches"), minimum},
            {QStringLiteral("maximum_matches"), minimum}
        };
    }

    static void writeJson(const QString& path, const QJsonObject& object) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) > 0, true);
    }

    static void writeBytes(const QString& path, const QByteArray& bytes) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
    }

    static QByteArray sha256(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
    }

    static void writeManifest(const QString& path, const QString& existingFixture) {
        QJsonObject fixture{
            {QStringLiteral("path"), QStringLiteral("existing.xml")},
            {QStringLiteral("format"), QStringLiteral("raw")},
            {QStringLiteral("provenance"), QStringLiteral("synthetic")},
            {QStringLiteral("sanitized_for_repository"), true},
            {QStringLiteral("description"), QStringLiteral("existing synthetic fixture")},
            {QStringLiteral("assertions"), QJsonArray{
                QJsonObject{{QStringLiteral("path"), QStringLiteral("prompt_visible")},
                            {QStringLiteral("operation"), QStringLiteral("equals")},
                            {QStringLiteral("value"), true}}}},
            {QStringLiteral("sha256"), QString::fromLatin1(sha256(existingFixture))}
        };
        QJsonObject root{
            {QStringLiteral("version"), 1},
            {QStringLiteral("replay_plans"), QJsonArray{
                QJsonObject{{QStringLiteral("mode"), QStringLiteral("whole")}}}},
            {QStringLiteral("fixtures"), QJsonArray{fixture}}
        };
        writeJson(path, root);
    }

    static QByteArray allPayloads(const GrayEngine::CaptureFile& capture) {
        QByteArray result;
        for (const GrayEngine::CaptureEvent& event : capture.events) result.append(event.payload);
        return result;
    }
};

QTEST_MAIN(EngineCaptureWorkflowTest)
#include "tst_engine_capture_workflow.moc"
