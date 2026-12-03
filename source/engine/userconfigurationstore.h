#ifndef GRAYENGINE_USERCONFIGURATIONSTORE_H
#define GRAYENGINE_USERCONFIGURATIONSTORE_H

#include "configurationprovider.h"
#include "useryamladapter.h"

#include <QByteArray>
#include <functional>

namespace GrayEngine {

struct UserConfigurationOperationResult {
    bool ok;
    bool changed;
    quint64 revision;
    UserYamlDiagnostic diagnostic;

    UserConfigurationOperationResult();
};

using UserConfigurationValidator =
        std::function<UserYamlDiagnostic(const QJsonObject &)>;

// Owns the one canonical user-settings YAML document. It performs I/O only
// when reload() or save() is explicitly called; there is no watcher or poller.
class UserConfigurationStore {
public:
    explicit UserConfigurationStore(
            const QString &path,
            const UserYamlLimits &limits = UserYamlLimits());

    UserConfigurationOperationResult reload(
            const UserConfigurationValidator &validator =
                UserConfigurationValidator());
    UserConfigurationOperationResult save(
            const QJsonObject &document,
            const UserConfigurationValidator &validator =
                UserConfigurationValidator());

    ConfigurationDocument document() const { return document_; }
    quint64 revision() const { return document_.revision; }
    QString path() const { return path_; }
    UserYamlParseStatistics lastParseStatistics() const { return lastStats_; }

    static bool usesAutomaticFileWatching() { return false; }

    // Where pre-save copies of the settings file go: GRAYDR_SETTINGS_BACKUP_DIR
    // when set (tests), else D:/LUABackup/engine-yaml (the only backup place,
    // per the project's backup topology).
    static QString backupDirectory();

private:
    void backupCurrentFile() const;
    UserConfigurationOperationResult failure(
            const QString &code, const QString &message) const;
    UserConfigurationOperationResult publish(
            const QJsonObject &document,
            const UserYamlParseStatistics &statistics);

    QString path_;
    UserYamlLimits limits_;
    ConfigurationDocument document_;
    UserYamlParseStatistics lastStats_;
    QByteArray sourceSha256_;
};

} // namespace GrayEngine

#endif
