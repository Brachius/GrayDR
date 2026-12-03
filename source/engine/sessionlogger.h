#ifndef GRAYDR_ENGINE_SESSIONLOGGER_H
#define GRAYDR_ENGINE_SESSIONLOGGER_H

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QObject>
#include <QString>

#include <functional>

namespace GrayEngine {

struct SessionLoggerSettings {
    bool normalEnabled = true;
    bool errorEnabled = false;
    bool debugEnabled = false;
    QString directory;
};

// Per-character, event-driven logging. Disabled modes own no open files and
// Error mode's bounded snapshot buffer is released when the mode is disabled.
class SessionLogger final : public QObject {
    Q_OBJECT

public:
    using Clock = std::function<QDateTime()>;

    explicit SessionLogger(QString characterId, QString configurationDirectory,
                           QObject* parent = nullptr);
    ~SessionLogger() override;

    void applySettings(const SessionLoggerSettings& settings);
    SessionLoggerSettings settings() const { return settings_; }
    QString rootDirectory() const;
    QString statusText() const;

    bool needsVisibleText() const;
    bool needsDebugTransport() const { return settings_.debugEnabled; }

    qint64 errorBufferBytes() const { return recentVisible_.size(); }
    bool normalFileOpen() const { return normalFile_.isOpen(); }
    bool warningFileOpen() const { return warningFile_.isOpen(); }
    bool errorFileOpen() const { return errorFile_.isOpen(); }
    bool debugFileOpen() const { return debugFile_.isOpen(); }

    void setClockForTesting(Clock clock);

public slots:
    void recordVisibleText(QString text);
    void recordTransportConnected();
    void recordTransportDisconnected();
    // One travel decision (TravelDebug journal line) as a TRAVEL record in
    // the debug log, always on (user law 2026-09-17).
    void recordTravelDebug(QString line);
    // One roundtime-clock decision (ClockDebug journal line) as a CLOCK
    // record in the debug log, always on.
    void recordClockDebug(QString line);
    void recordInboundBytes(QByteArray payload);
    void recordOutboundBytes(QByteArray payload, qint64 commandId,
                             int commandSource,
                             bool containsAuthenticationSecret,
                             QString purpose, QString commandOwner);
    // One TRANSACTION record per completed command response transaction
    // (submission/dispatch/completion times + what satisfied it).
    void recordCommandTransaction(QString metadata, QString payload);
    // One plain labelled line (e.g. RECONNECT) in the debug log.
    void recordNote(QString label, QString text);

signals:
    void requirementsChanged(bool needsVisibleText, bool needsDebugTransport);
    void modeFailed(QString mode, QString error);

private:
    enum class DiagnosticKind { None, Warning, Error };

    QDateTime now() const;
    QString safeCharacterId() const;
    QString modeDayDirectory(const QString& mode, const QDate& date) const;
    QString uniqueFilePath(const QString& directory, const QString& stem,
                           const QString& extension) const;
    bool openNormalFile();
    bool openDebugFile();
    bool openDiagnosticFile(DiagnosticKind kind);
    bool ensureCurrentDate();
    bool writeFile(QFile& file, const QByteArray& bytes, const QString& mode);
    void writeDebugRecord(const QString& label, const QByteArray& payload = {},
                          const QString& metadata = {});
    void writeDiagnosticTrigger(DiagnosticKind kind, const QString& text);
    void appendDiagnosticAfterText(const QString& text);
    DiagnosticKind classifyDiagnostic(const QString& text) const;
    void appendRecentVisible(const QString& text);
    // Debug logs are the big ones and are trimmed to the newest N days per
    // character; normal logs are the permanent record and are NEVER
    // trimmed (user law 2026-09-17 - it was backwards before).
    void cleanupDebugRetention();
    void closeNormal();
    void closeError();
    void closeDebug();
    void failMode(const QString& mode, const QString& error);
    void refreshRequirements(bool oldVisible, bool oldDebug);

    QString characterId_;
    QString configurationDirectory_;
    SessionLoggerSettings settings_;
    Clock clock_;
    QDate activeDate_;
    QString sessionStamp_;

    QFile normalFile_;
    QFile warningFile_;
    QFile errorFile_;
    QFile debugFile_;

    QByteArray recentVisible_;
    int warningAfterRecords_ = 0;
    int errorAfterRecords_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SESSIONLOGGER_H
