#ifndef GRAYDR_ENGINE_CAPTUREWORKFLOW_H
#define GRAYDR_ENGINE_CAPTUREWORKFLOW_H

#include <QFile>
#include <QString>

#include "transportledger.h"

namespace GrayEngine {

struct CaptureWorkflowResult {
    QString outputPath;
    QString sha256;
    QString sourceSha256;
    QString sanitizationPlanSha256;
    int events = 0;
    int redactions = 0;
};

// Explicitly enabled append-only writer for exact private transport bytes.
// The file is flushed after every event and is never written beneath the
// repository fixture corpus.
class TransportCaptureRecorder : public TransportEventObserver {
public:
    TransportCaptureRecorder() = default;
    ~TransportCaptureRecorder();

    bool start(const QString& outputPath, const QString& description,
               bool acknowledgePrivateCapture, QString* error = nullptr);
    bool record(const TransportEvent& event, QString* error = nullptr);
    bool recordTransportEvent(const TransportEvent& event,
                              QString* error = nullptr) override;
    bool finish(QString* error = nullptr);
    bool isActive() const;
    QString outputPath() const;

private:
    QFile file_;
    QString outputPath_;
    qint64 firstTimestampMs_ = -1;
    qint64 lastOffsetMs_ = 0;
    bool active_ = false;
};

// RAII attachment that makes the recorder observe every future ledger event.
// It never backfills bounded history; use exportPrivateLedger for snapshots.
// The attachment must be destroyed or finished before its ledger is destroyed.
class TransportLedgerCapture {
public:
    TransportLedgerCapture() = default;
    ~TransportLedgerCapture();

    bool start(TransportLedger* ledger, const QString& outputPath,
               const QString& description, bool acknowledgePrivateCapture,
               QString* error = nullptr);
    bool finish(QString* error = nullptr);
    bool isActive() const;
    QString outputPath() const;

private:
    TransportLedger* ledger_ = nullptr;
    TransportCaptureRecorder recorder_;
};

class CaptureWorkflow {
public:
    static bool exportPrivateLedger(const TransportLedger& ledger, qint64 afterSequence,
                                    const QString& outputPath, const QString& description,
                                    bool acknowledgePrivateCapture,
                                    CaptureWorkflowResult* result = nullptr,
                                    QString* error = nullptr);
    static bool sanitizeCapture(const QString& inputPath, const QString& reviewPlanPath,
                                const QString& outputPath, bool acknowledgeReviewedPlan,
                                CaptureWorkflowResult* result = nullptr,
                                QString* error = nullptr);
    static bool promoteCapture(const QString& capturePath,
                               const QString& promotionReviewPath,
                               const QString& manifestPath,
                               bool acknowledgeReviewedPromotion,
                               CaptureWorkflowResult* result = nullptr,
                               QString* error = nullptr);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CAPTUREWORKFLOW_H
