#ifndef CLIENTSETTINGS_H
#define CLIENTSETTINGS_H

#include <QSettings>
#include <QApplication>
#include <QDockWidget>
#include <QDebug>
#include <QStandardPaths>

#include <QDir>

class ClientSettings : QSettings {
    friend class ClientSettingsInstance;

public:
    static void configureInstance(QString instanceId);
    // Profiles root shared by every package version (e.g. the package
    // root's profiles\ next to the launcher). Empty keeps the legacy
    // per-package location under applicationDirPath.
    static void configureProfilesRoot(QString rootDir);
    static ClientSettings* getInstance();
    static QString instanceId();
    // The active profile's directory under the shared profiles root —
    // where client.ini and every other update-surviving per-user file
    // (engine.yaml) belongs.
    static QString settingsDirectory();
    ~ClientSettings();

    // Writes settings to disk now. Call after saving anything the user
    // would hate to lose (logins, saved sessions) so an ungraceful exit
    // cannot discard them.
    void flush();

    void setParameter(QString name, QVariant value);
    QString getQStringNotBlank(QString name, QVariant defaultValue);
    QVariant getParameter(QString name, QVariant defaultValue);

    bool hasValue(QString);
    QString profilePath();

    void remove(QString name);

private:
    explicit ClientSettings();
};

class ClientSettingsInstance : public ClientSettings { };

#endif // CLIENTSETTINGS_H
