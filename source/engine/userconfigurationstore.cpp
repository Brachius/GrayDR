#include "userconfigurationstore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QSharedPointer>

#include <limits>

namespace GrayEngine {

UserConfigurationOperationResult::UserConfigurationOperationResult()
    : ok(false), changed(false), revision(0) {}

UserConfigurationStore::UserConfigurationStore(
        const QString &path,
        const UserYamlLimits &limits)
    : path_(QFileInfo(path).absoluteFilePath()),
      limits_(limits) {}

UserConfigurationOperationResult UserConfigurationStore::failure(
        const QString &code, const QString &message) const {
    UserConfigurationOperationResult result;
    result.revision = document_.revision;
    result.diagnostic.code = code;
    result.diagnostic.message = message;
    result.diagnostic.sourceName = path_;
    return result;
}

UserConfigurationOperationResult UserConfigurationStore::publish(
        const QJsonObject &document,
        const UserYamlParseStatistics &statistics) {
    ConfigurationDocument candidate;
    candidate.root = QSharedPointer<const QJsonObject>(
            new QJsonObject(document));
    candidate.provenance = path_;
    candidate.revision = document_.revision + 1;
    document_ = candidate;
    lastStats_ = statistics;

    UserConfigurationOperationResult result;
    result.ok = true;
    result.changed = true;
    result.revision = document_.revision;
    return result;
}

UserConfigurationOperationResult UserConfigurationStore::reload(
        const UserConfigurationValidator &validator) {
    QFile file(path_);
    if (!file.open(QIODevice::ReadOnly)) {
        return failure(QStringLiteral("open_failed"),
                       QStringLiteral("Could not open engine.yaml: %1")
                       .arg(file.errorString()));
    }
    if (file.size() < 0 ||
            static_cast<quint64>(file.size()) > limits_.maximumSourceBytes) {
        file.close();
        return failure(QStringLiteral("source_too_large"),
                       QStringLiteral("engine.yaml exceeds the configured size limit"));
    }

    const quint64 signedMaximum = static_cast<quint64>(
            std::numeric_limits<qint64>::max());
    const qint64 maximumRead = limits_.maximumSourceBytes >= signedMaximum
            ? std::numeric_limits<qint64>::max()
            : static_cast<qint64>(limits_.maximumSourceBytes + 1);
    const QByteArray source = file.read(maximumRead);
    if (file.error() != QFileDevice::NoError) {
        const QString error = file.errorString();
        file.close();
        return failure(QStringLiteral("read_failed"),
                       QStringLiteral("Could not read engine.yaml: %1").arg(error));
    }
    if (static_cast<quint64>(source.size()) > limits_.maximumSourceBytes ||
            !file.atEnd()) {
        file.close();
        return failure(QStringLiteral("source_too_large"),
                       QStringLiteral("engine.yaml exceeds the configured size limit"));
    }
    file.close();

    const UserYamlParseResult parsed = UserYamlAdapter::parse(
            source, path_, limits_);
    if (!parsed.ok) {
        UserConfigurationOperationResult result;
        result.revision = document_.revision;
        result.diagnostic = parsed.diagnostic;
        return result;
    }
    if (validator) {
        UserYamlDiagnostic diagnostic = validator(parsed.document);
        if (!diagnostic.code.isEmpty()) {
            if (diagnostic.sourceName.isEmpty())
                diagnostic.sourceName = path_;
            UserConfigurationOperationResult result;
            result.revision = document_.revision;
            result.diagnostic = diagnostic;
            return result;
        }
    }
    UserConfigurationOperationResult result = publish(parsed.document,
                                                       parsed.stats);
    sourceSha256_ = QCryptographicHash::hash(source,
                                             QCryptographicHash::Sha256);
    return result;
}

UserConfigurationOperationResult UserConfigurationStore::save(
        const QJsonObject &document,
        const UserConfigurationValidator &validator) {
    const UserYamlEmitResult emitted = UserYamlAdapter::emitYaml(document, limits_);
    if (!emitted.ok) {
        UserConfigurationOperationResult result;
        result.revision = document_.revision;
        result.diagnostic = emitted.diagnostic;
        result.diagnostic.sourceName = path_;
        return result;
    }

    // Reparse the exact bytes that will be written so parser bounds and the
    // in-memory revision cannot diverge from a successful restart.
    const UserYamlParseResult parsed = UserYamlAdapter::parse(
            emitted.yaml, path_, limits_);
    if (!parsed.ok) {
        UserConfigurationOperationResult result;
        result.revision = document_.revision;
        result.diagnostic = parsed.diagnostic;
        return result;
    }
    if (validator) {
        UserYamlDiagnostic diagnostic = validator(parsed.document);
        if (!diagnostic.code.isEmpty()) {
            if (diagnostic.sourceName.isEmpty())
                diagnostic.sourceName = path_;
            UserConfigurationOperationResult result;
            result.revision = document_.revision;
            result.diagnostic = diagnostic;
            return result;
        }
    }

    QLockFile lock(path_ + QStringLiteral(".lock"));
    lock.setStaleLockTime(30000);
    if (!lock.tryLock(5000)) {
        return failure(QStringLiteral("write_locked"),
                       QStringLiteral("Another GrayDR window is saving engine.yaml; try again."));
    }
    QFile current(path_);
    if (current.open(QIODevice::ReadOnly)) {
        const QByteArray currentHash = QCryptographicHash::hash(
            current.readAll(), QCryptographicHash::Sha256);
        current.close();
        if (!sourceSha256_.isEmpty() && currentHash != sourceSha256_) {
            return failure(QStringLiteral("external_change"),
                           QStringLiteral("engine.yaml changed in another GrayDR window; Reload before saving."));
        }
    }

    // Automatic settings backup (user, 2026-09-08): engine.yaml was in no
    // backup and a Studio save overwrote Tirax's buff sets with nothing to
    // restore from. Before every overwrite, copy the file as it is now to
    // the backup drive; keep the newest 200. A failed copy never blocks the
    // save, it only warns.
    backupCurrentFile();

    QSaveFile file(path_);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        return failure(QStringLiteral("write_open_failed"),
                       QStringLiteral("Could not open engine.yaml for atomic save: %1")
                       .arg(file.errorString()));
    }
    if (file.write(emitted.yaml) != emitted.yaml.size()) {
        const QString error = file.errorString();
        file.cancelWriting();
        return failure(QStringLiteral("write_failed"),
                       QStringLiteral("Could not write engine.yaml: %1").arg(error));
    }
    if (!file.commit()) {
        return failure(QStringLiteral("commit_failed"),
                       QStringLiteral("Could not atomically replace engine.yaml: %1")
                       .arg(file.errorString()));
    }
    sourceSha256_ = QCryptographicHash::hash(emitted.yaml,
                                             QCryptographicHash::Sha256);
    return publish(parsed.document, parsed.stats);
}

QString UserConfigurationStore::backupDirectory() {
    const QByteArray configured = qgetenv("GRAYDR_SETTINGS_BACKUP_DIR");
    if (!configured.isEmpty()) return QString::fromLocal8Bit(configured);
    // Developer machine only: no D:/LUABackup (a player's PC) = no backup.
    if (!QDir(QStringLiteral("D:/LUABackup")).exists()) return QString();
    return QStringLiteral("D:/LUABackup/engine-yaml");
}

void UserConfigurationStore::backupCurrentFile() const {
    QFileInfo current(path_);
    if (!current.exists() || current.size() == 0) return;
    const QString directory = backupDirectory();
    if (directory.isEmpty()) return;
    if (!QDir().mkpath(directory)) {
        qWarning("engine.yaml backup: cannot create %s",
                 qPrintable(directory));
        return;
    }
    const QString stamp = QDateTime::currentDateTime().toString(
        QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString target = QDir(directory).filePath(
        QStringLiteral("%1-%2.yaml").arg(current.completeBaseName(), stamp));
    if (!QFile::copy(path_, target)) {
        qWarning("engine.yaml backup: copy to %s failed", qPrintable(target));
        return;
    }
    // Rolling window: newest 200 stay.
    QDir folder(directory);
    QFileInfoList copies = folder.entryInfoList(
        QStringList() << current.completeBaseName() + QStringLiteral("-*.yaml"),
        QDir::Files, QDir::Name);
    while (copies.size() > 200) {
        QFile::remove(copies.first().absoluteFilePath());
        copies.removeFirst();
    }
}

} // namespace GrayEngine
