#include "sessionlogger.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#include <utility>

namespace GrayEngine {

namespace {
constexpr int kErrorBufferBytes = 64 * 1024;
constexpr int kAfterSnapshotRecords = 20;
// Debug logs are trimmed to this many day-folders per character. Normal
// logs are the permanent record and are never trimmed (user law
// 2026-09-17: the old code trimmed normal and kept debug, which is
// backwards - Tirax's Osrel Meraud first cast survived only in debug).
constexpr int kDebugRetentionDays = 8;

bool sameSettings(const SessionLoggerSettings& left,
                  const SessionLoggerSettings& right) {
    return left.normalEnabled == right.normalEnabled
        && left.errorEnabled == right.errorEnabled
        && left.debugEnabled == right.debugEnabled
        && QDir::cleanPath(left.directory) == QDir::cleanPath(right.directory);
}

QByteArray terminatedUtf8(const QString& text) {
    QByteArray bytes = text.toUtf8();
    if (!bytes.endsWith('\n'))
        bytes.append('\n');
    return bytes;
}
}

SessionLogger::SessionLogger(QString characterId,
                             QString configurationDirectory,
                             QObject* parent)
    : QObject(parent), characterId_(std::move(characterId)),
      configurationDirectory_(QDir::cleanPath(configurationDirectory)),
      clock_([]() { return QDateTime::currentDateTime(); }) {
    // The first applySettings call must perform the transition and open the
    // default Normal log; SessionLoggerSettings itself defaults Normal on.
    settings_.normalEnabled = false;
}

SessionLogger::~SessionLogger() {
    closeNormal();
    closeError();
    closeDebug();
}

void SessionLogger::setClockForTesting(Clock clock) {
    if (clock)
        clock_ = std::move(clock);
}

QDateTime SessionLogger::now() const {
    return clock_ ? clock_() : QDateTime::currentDateTime();
}

QString SessionLogger::rootDirectory() const {
    const QString configured = settings_.directory.trimmed();
    if (configured.isEmpty())
        return QDir(configurationDirectory_).filePath(QStringLiteral("logs"));
    if (QDir::isAbsolutePath(configured))
        return QDir::cleanPath(configured);
    return QDir(configurationDirectory_).absoluteFilePath(configured);
}

QString SessionLogger::statusText() const {
    return QStringLiteral(
        "Logger: Normal %1, Error %2, Debug %3\nDirectory: %4")
        .arg(settings_.normalEnabled ? QStringLiteral("on") : QStringLiteral("off"),
             settings_.errorEnabled ? QStringLiteral("on") : QStringLiteral("off"),
             settings_.debugEnabled ? QStringLiteral("on") : QStringLiteral("off"),
             QDir::toNativeSeparators(rootDirectory()));
}

bool SessionLogger::needsVisibleText() const {
    return settings_.normalEnabled || settings_.errorEnabled
        || settings_.debugEnabled;
}

void SessionLogger::applySettings(const SessionLoggerSettings& requested) {
    if (sameSettings(settings_, requested))
        return;

    const bool oldVisible = needsVisibleText();
    const bool oldDebug = needsDebugTransport();
    const QString oldRoot = rootDirectory();
    const bool rootChanged = QDir::cleanPath(oldRoot)
        != QDir::cleanPath([&requested, this]() {
            const QString configured = requested.directory.trimmed();
            if (configured.isEmpty())
                return QDir(configurationDirectory_).filePath(QStringLiteral("logs"));
            if (QDir::isAbsolutePath(configured))
                return QDir::cleanPath(configured);
            return QDir(configurationDirectory_).absoluteFilePath(configured);
        }());

    const SessionLoggerSettings previous = settings_;
    settings_ = requested;

    if (!settings_.normalEnabled || rootChanged)
        closeNormal();
    if (!settings_.errorEnabled) {
        closeError();
    } else if (!previous.errorEnabled) {
        QByteArray empty;
        recentVisible_.swap(empty);
        warningAfterRecords_ = 0;
        errorAfterRecords_ = 0;
    } else if (rootChanged) {
        warningFile_.close();
        errorFile_.close();
    }
    if (!settings_.debugEnabled || rootChanged)
        closeDebug();

    if (rootChanged || !activeDate_.isValid()) {
        const QDateTime started = now();
        activeDate_ = started.date();
        sessionStamp_ = started.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz"));
    }

    if (settings_.normalEnabled && !normalFile_.isOpen())
        openNormalFile();
    if (settings_.debugEnabled && !debugFile_.isOpen())
        openDebugFile();

    refreshRequirements(oldVisible, oldDebug);
}

void SessionLogger::refreshRequirements(bool oldVisible, bool oldDebug) {
    if (oldVisible != needsVisibleText() || oldDebug != needsDebugTransport())
        emit requirementsChanged(needsVisibleText(), needsDebugTransport());
}

QString SessionLogger::safeCharacterId() const {
    QString safe = characterId_.trimmed();
    if (safe.isEmpty())
        safe = QStringLiteral("session");
    safe.replace(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*]")),
                 QStringLiteral("_"));
    return safe;
}

QString SessionLogger::modeDayDirectory(const QString& mode,
                                        const QDate& date) const {
    return QDir(rootDirectory()).filePath(
        QStringLiteral("%1/DR-%2/%3")
            .arg(mode, safeCharacterId(),
                 date.toString(QStringLiteral("yyyy-MM-dd"))));
}

QString SessionLogger::uniqueFilePath(const QString& directory,
                                      const QString& stem,
                                      const QString& extension) const {
    QString path = QDir(directory).filePath(stem + extension);
    for (int suffix = 2; QFileInfo::exists(path); ++suffix) {
        path = QDir(directory).filePath(
            QStringLiteral("%1-%2%3").arg(stem).arg(suffix).arg(extension));
    }
    return path;
}

bool SessionLogger::openNormalFile() {
    const QString directory = modeDayDirectory(QStringLiteral("normal"), activeDate_);
    if (!QDir().mkpath(directory)) {
        failMode(QStringLiteral("normal"),
                 QStringLiteral("Could not create %1").arg(directory));
        return false;
    }
    normalFile_.setFileName(uniqueFilePath(
        directory, QStringLiteral("session-") + sessionStamp_,
        QStringLiteral(".txt")));
    if (!normalFile_.open(QIODevice::WriteOnly)) {
        failMode(QStringLiteral("normal"), normalFile_.errorString());
        return false;
    }
    return true;
}

bool SessionLogger::openDebugFile() {
    const QString directory = modeDayDirectory(QStringLiteral("debug"), activeDate_);
    if (!QDir().mkpath(directory)) {
        failMode(QStringLiteral("debug"),
                 QStringLiteral("Could not create %1").arg(directory));
        return false;
    }
    cleanupDebugRetention();
    debugFile_.setFileName(uniqueFilePath(
        directory, QStringLiteral("debug-") + sessionStamp_,
        QStringLiteral(".log")));
    if (!debugFile_.open(QIODevice::WriteOnly)) {
        failMode(QStringLiteral("debug"), debugFile_.errorString());
        return false;
    }
    const QByteArray header = QStringLiteral(
        "GrayDR debug transport log\nCharacter: %1\nStarted: %2\n"
        "Authentication payloads are redacted.\n\n")
        .arg(characterId_, now().toString(Qt::ISODateWithMs)).toUtf8();
    return writeFile(debugFile_, header, QStringLiteral("debug"));
}

bool SessionLogger::openDiagnosticFile(DiagnosticKind kind) {
    QFile& file = kind == DiagnosticKind::Warning ? warningFile_ : errorFile_;
    if (file.isOpen())
        return true;
    const QString directory = modeDayDirectory(QStringLiteral("errors"), activeDate_);
    if (!QDir().mkpath(directory)) {
        failMode(QStringLiteral("errors"),
                 QStringLiteral("Could not create %1").arg(directory));
        return false;
    }
    const QString label = kind == DiagnosticKind::Warning
        ? QStringLiteral("warnings-") : QStringLiteral("errors-");
    file.setFileName(uniqueFilePath(directory, label + sessionStamp_,
                                    QStringLiteral(".log")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        failMode(QStringLiteral("errors"), file.errorString());
        return false;
    }
    return true;
}

bool SessionLogger::ensureCurrentDate() {
    const QDateTime current = now();
    const QDate date = current.date();
    if (activeDate_ == date)
        return true;

    closeNormal();
    warningFile_.close();
    errorFile_.close();
    closeDebug();
    activeDate_ = date;
    sessionStamp_ = current.toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz"));

    bool ok = true;
    if (settings_.normalEnabled)
        ok = openNormalFile() && ok;
    if (settings_.debugEnabled)
        ok = openDebugFile() && ok;
    return ok;
}

bool SessionLogger::writeFile(QFile& file, const QByteArray& bytes,
                              const QString& mode) {
    if (!file.isOpen() || file.write(bytes) != bytes.size()
        || !file.flush()) {
        const QString error = file.errorString().isEmpty()
            ? QStringLiteral("Log write failed.") : file.errorString();
        failMode(mode, error);
        return false;
    }
    return true;
}

void SessionLogger::recordVisibleText(QString text) {
    if (!needsVisibleText() || text.isEmpty())
        return;
    ensureCurrentDate();
    const QByteArray visible = terminatedUtf8(text);

    if (settings_.normalEnabled && normalFile_.isOpen())
        writeFile(normalFile_, visible, QStringLiteral("normal"));

    if (settings_.errorEnabled) {
        appendDiagnosticAfterText(text);
        // A diagnostic write can disable Error mode. Never recreate its
        // bounded buffer, or open another file, after that failure.
        if (settings_.errorEnabled) {
            const DiagnosticKind kind = classifyDiagnostic(text);
            if (kind != DiagnosticKind::None)
                writeDiagnosticTrigger(kind, text);
        }
        if (settings_.errorEnabled)
            appendRecentVisible(text);
    }

    // Debug log (Brachius 2026-09-28, counted on a 49 MB / 5 h log): game text
    // was written twice, raw in INBOUND (40%) and again here (13%). Only
    // what did NOT come from the game keeps a VISIBLE record: script
    // output ("[master-train] ...", "[Lua] ..."), typed echoes (">look"),
    // and engine notices ("Engine Lua finished"). Script output carries a
    // one-word name in brackets ("[Lua]", "[master-train]"); a game line in
    // brackets has spaces ("[You're nimbly balanced ...]", room titles) and
    // is game text, already in INBOUND.
    if (settings_.debugEnabled && debugFile_.isOpen()) {
        static const QRegularExpression scriptPrefix(
            QStringLiteral("^\\[[A-Za-z][A-Za-z0-9_.-]*\\]"));
        QStringList kept;
        for (const QString& line : text.split(QLatin1Char('\n'))) {
            if (scriptPrefix.match(line).hasMatch() || line.startsWith(QLatin1Char('>'))
                    || line.startsWith(QStringLiteral("Engine Lua")))
                kept.append(line);
        }
        if (!kept.isEmpty())
            writeDebugRecord(QStringLiteral("VISIBLE"),
                             terminatedUtf8(kept.join(QLatin1Char('\n'))));
    }
}

void SessionLogger::recordTransportConnected() {
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("CONNECTED"));
}

void SessionLogger::recordTransportDisconnected() {
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("DISCONNECTED"));
}

void SessionLogger::recordTravelDebug(QString line) {
    // The room-window parser's "component 'room players' -> updateRoomWindow"
    // chatter was 24% of a debug log (106,000 records in 5 h) and answers
    // nothing any more (Brachius 2026-09-28). Every other TRAVEL line stays.
    if (line.contains(QStringLiteral("parser | component '")))
        return;
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("TRAVEL"), line.toUtf8());
}

void SessionLogger::recordClockDebug(QString line) {
    // "CLOCK probe" was the roundtime/clock instrument; its job is done and
    // it was 12% of a debug log (one line per packet). CLOCK wait and the
    // estimate lines stay.
    if (line.startsWith(QStringLiteral("probe")))
        return;
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("CLOCK"), {}, line);
}

void SessionLogger::recordInboundBytes(QByteArray payload) {
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("INBOUND"), payload,
                         QStringLiteral("%1 bytes").arg(payload.size()));
}

void SessionLogger::recordOutboundBytes(
        QByteArray payload, qint64 commandId, int commandSource,
        bool containsAuthenticationSecret, QString purpose,
        QString commandOwner) {
    if (!settings_.debugEnabled || !ensureCurrentDate())
        return;
    QString metadata = QStringLiteral(
        "%1 bytes; command=%2; source=%3; purpose=%4; owner=%5")
        .arg(payload.size()).arg(commandId).arg(commandSource)
        .arg(purpose, commandOwner);
    if (containsAuthenticationSecret) {
        payload = QByteArray("[REDACTED AUTHENTICATION PAYLOAD]");
        metadata += QStringLiteral("; authentication-secret=true");
    }
    writeDebugRecord(QStringLiteral("OUTBOUND"), payload, metadata);
}

void SessionLogger::recordCommandTransaction(QString metadata, QString payload) {
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(QStringLiteral("TRANSACTION"), payload.toUtf8(),
                         metadata);
}

void SessionLogger::recordNote(QString label, QString text) {
    if (settings_.debugEnabled && ensureCurrentDate())
        writeDebugRecord(label, {}, text);
}

void SessionLogger::writeDebugRecord(const QString& label,
                                     const QByteArray& payload,
                                     const QString& metadata) {
    if (!debugFile_.isOpen())
        return;
    QByteArray record = QStringLiteral("[%1] %2")
        .arg(now().toString(Qt::ISODateWithMs), label).toUtf8();
    if (!metadata.isEmpty())
        record += QByteArray(" ") + metadata.toUtf8();
    record += '\n';
    if (!payload.isEmpty()) {
        record += payload;
        if (!payload.endsWith('\n'))
            record += '\n';
    }
    record += '\n';
    writeFile(debugFile_, record, QStringLiteral("debug"));
}

SessionLogger::DiagnosticKind SessionLogger::classifyDiagnostic(
        const QString& text) const {
    static const QRegularExpression error(
        QStringLiteral("(\\*\\*\\*\\s*(?:ERROR|FATAL)\\s*\\*\\*\\*|"
                       "Engine Lua FAILED:|\\b(?:error|fatal):)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression warning(
        QStringLiteral("(\\*\\*\\*\\s*WARNING\\s*\\*\\*\\*|\\bwarning:)"),
        QRegularExpression::CaseInsensitiveOption);
    if (error.match(text).hasMatch())
        return DiagnosticKind::Error;
    if (warning.match(text).hasMatch())
        return DiagnosticKind::Warning;
    return DiagnosticKind::None;
}

void SessionLogger::writeDiagnosticTrigger(DiagnosticKind kind,
                                           const QString& text) {
    if (!openDiagnosticFile(kind))
        return;
    QFile& file = kind == DiagnosticKind::Warning ? warningFile_ : errorFile_;
    const QString label = kind == DiagnosticKind::Warning
        ? QStringLiteral("WARNING") : QStringLiteral("ERROR");
    QByteArray record = QStringLiteral(
        "\n************************************************************\n"
        "%1 SNAPSHOT - %2\n"
        "************************ BEFORE ****************************\n")
        .arg(label, now().toString(Qt::ISODateWithMs)).toUtf8();
    record += recentVisible_;
    if (!record.endsWith('\n'))
        record += '\n';
    record += QByteArray(
        "************************ TRIGGER ***************************\n");
    record += terminatedUtf8(text);
    record += QByteArray(
        "************************ AFTER *****************************\n");
    if (!writeFile(file, record, QStringLiteral("errors")))
        return;
    if (kind == DiagnosticKind::Warning)
        warningAfterRecords_ = kAfterSnapshotRecords;
    else
        errorAfterRecords_ = kAfterSnapshotRecords;
}

void SessionLogger::appendDiagnosticAfterText(const QString& text) {
    const QByteArray bytes = terminatedUtf8(text);
    if (warningAfterRecords_ > 0 && warningFile_.isOpen()) {
        if (writeFile(warningFile_, bytes, QStringLiteral("errors"))
            && --warningAfterRecords_ == 0) {
            writeFile(warningFile_, QByteArray(
                "********************** END SNAPSHOT ***********************\n"),
                QStringLiteral("errors"));
        }
    }
    if (errorAfterRecords_ > 0 && errorFile_.isOpen()) {
        if (writeFile(errorFile_, bytes, QStringLiteral("errors"))
            && --errorAfterRecords_ == 0) {
            writeFile(errorFile_, QByteArray(
                "********************** END SNAPSHOT ***********************\n"),
                QStringLiteral("errors"));
        }
    }
}

void SessionLogger::appendRecentVisible(const QString& text) {
    recentVisible_.append(terminatedUtf8(text));
    if (recentVisible_.size() <= kErrorBufferBytes)
        return;
    recentVisible_.remove(0, recentVisible_.size() - kErrorBufferBytes);
    while (!recentVisible_.isEmpty()
           && (static_cast<unsigned char>(recentVisible_.at(0)) & 0xc0) == 0x80) {
        recentVisible_.remove(0, 1);
    }
}

void SessionLogger::cleanupDebugRetention() {
    QDir characterDirectory(QDir(rootDirectory()).filePath(
        QStringLiteral("debug/DR-%1").arg(safeCharacterId())));
    const QStringList days = characterDirectory.entryList(
        {QStringLiteral("????" "-??" "-??")}, QDir::Dirs | QDir::NoDotAndDotDot,
        QDir::Name);
    int removeCount = days.size() - kDebugRetentionDays;
    for (const QString& day : days) {
        if (removeCount-- <= 0)
            break;
        QDir(characterDirectory.filePath(day)).removeRecursively();
    }
}

void SessionLogger::closeNormal() {
    normalFile_.close();
    normalFile_.setFileName(QString());
}

void SessionLogger::closeError() {
    warningFile_.close();
    warningFile_.setFileName(QString());
    errorFile_.close();
    errorFile_.setFileName(QString());
    warningAfterRecords_ = 0;
    errorAfterRecords_ = 0;
    QByteArray empty;
    recentVisible_.swap(empty);
}

void SessionLogger::closeDebug() {
    debugFile_.close();
    debugFile_.setFileName(QString());
}

void SessionLogger::failMode(const QString& mode, const QString& error) {
    const bool oldVisible = needsVisibleText();
    const bool oldDebug = needsDebugTransport();
    if (mode == QStringLiteral("normal")) {
        closeNormal();
        settings_.normalEnabled = false;
    } else if (mode == QStringLiteral("errors")) {
        closeError();
        settings_.errorEnabled = false;
    } else if (mode == QStringLiteral("debug")) {
        closeDebug();
        settings_.debugEnabled = false;
    }
    refreshRequirements(oldVisible, oldDebug);
    emit modeFailed(mode, error);
}

} // namespace GrayEngine
