#include "clientsettings.h"
#include <QGlobalStatic>
#include <QRegularExpression>

namespace {
QString configuredInstanceId = "default";
QString configuredProfilesRoot;

QString normalizedInstanceId(QString instanceId) {
    instanceId = instanceId.trimmed();
    instanceId.replace(QRegularExpression("[^A-Za-z0-9_-]"), "_");
    return instanceId.isEmpty() ? QString("default") : instanceId;
}

QString profilesRoot() {
    // A shared root (package root's profiles\) keeps logins and saved
    // sessions alive across package updates; the legacy per-package
    // location made every update silently forget them.
    if (!configuredProfilesRoot.isEmpty()) {
        return configuredProfilesRoot;
    }
    return QApplication::applicationDirPath() + "/profiles";
}

QString instanceSettingsPath() {
    const QString profileDir = profilesRoot() + "/" + configuredInstanceId;
    QDir().mkpath(profileDir);
    return profileDir + "/client.ini";
}
}

QString ClientSettings::settingsDirectory() {
    const QString profileDir = profilesRoot() + "/" + configuredInstanceId;
    QDir().mkpath(profileDir);
    return profileDir;
}

Q_GLOBAL_STATIC(ClientSettingsInstance, uniqueInstance)

ClientSettings* ClientSettings::getInstance() {
    return uniqueInstance;
}

void ClientSettings::configureInstance(QString instanceId) {
    configuredInstanceId = normalizedInstanceId(instanceId);
}

void ClientSettings::configureProfilesRoot(QString rootDir) {
    rootDir = QDir::cleanPath(rootDir.trimmed());
    configuredProfilesRoot = rootDir.isEmpty() ? QString() : rootDir;
}

void ClientSettings::flush() {
    sync();
}

QString ClientSettings::instanceId() {
    return configuredInstanceId;
}

ClientSettings::ClientSettings() : QSettings(instanceSettingsPath(), QSettings::IniFormat) {
    setValue("Profile/name", configuredInstanceId);
    setValue("Profile/type", "L");
}

void ClientSettings::setParameter(QString name, QVariant value) {
    setValue(name, value);
}

QString ClientSettings::getQStringNotBlank(QString name, QVariant defaultValue) {
    QString param = value(name, defaultValue).toString().trimmed();
    if(param.isEmpty()) return defaultValue.toString();
    return param;
}

QVariant ClientSettings::getParameter(QString name, QVariant defaultValue) {
    return value(name, defaultValue);
}

bool ClientSettings::hasValue(QString value) {
    return contains(value);
}

QString ClientSettings::profilePath() {
    QString profile = value("Profile/name", "").toString();
    QString type = value("Profile/type", "").toString();

    if(!profile.isEmpty()) {
        QDir dir;
        if(type == "H") {
            dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/profiles/" + profile);
        } else {
            dir = QDir(profilesRoot() + "/" + profile);
        }

        if(dir.exists()) {
            return dir.absolutePath() + "/";
        }
    }
    return "";
}

void ClientSettings::remove(QString name) {
    QSettings::remove(name);
}

ClientSettings::~ClientSettings() {        
}
