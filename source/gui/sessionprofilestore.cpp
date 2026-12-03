#include "sessionprofilestore.h"

#include "clientsettings.h"
#include "securecredentialstore.h"

namespace SessionProfileStore {

namespace {

const char* kCountKey = "EngineSessions/profileCount";

QString prefixFor(int index) {
    return QString("EngineSessions/profile%1/").arg(index);
}

void writeAt(int index, const SessionProfile& profile) {
    ClientSettings* settings = ClientSettings::getInstance();
    const QString prefix = prefixFor(index);
    settings->setParameter(prefix + "id", profile.id);
    settings->setParameter(prefix + "authHost", profile.authHost);
    settings->setParameter(prefix + "authPort", profile.authPort);
    settings->setParameter(prefix + "user", profile.user);
    settings->setParameter(prefix + "game", profile.game);
    settings->setParameter(prefix + "character", profile.character);
    settings->setParameter(prefix + "server", profile.server);
    const QString protectedPassword =
        SecureCredentialStore::protect(profile.password);
    if (!protectedPassword.isEmpty()) {
        settings->setParameter(prefix + "passwordProtected", protectedPassword);
    }
}

void clearAt(int index) {
    ClientSettings* settings = ClientSettings::getInstance();
    const QString prefix = prefixFor(index);
    const QStringList keys = {"id",       "host",     "port",
                              "key",      "authHost", "authPort",
                              "user",     "game",     "character",
                              "server",   "passwordProtected"};
    for (const QString& key : keys) {
        settings->remove(prefix + key);
    }
}

} // namespace

QList<SessionProfile> load() {
    ClientSettings* settings = ClientSettings::getInstance();
    const int count = settings->getParameter(kCountKey, 0).toInt();
    QList<SessionProfile> profiles;
    for (int i = 0; i < count; ++i) {
        const QString prefix = prefixFor(i);
        SessionProfile profile;
        profile.id =
            settings->getParameter(prefix + "id", "").toString().trimmed();
        if (profile.id.isEmpty()) continue;
        profile.authHost = settings->getParameter(
            prefix + "authHost", "eaccess.play.net").toString();
        profile.authPort = static_cast<quint16>(
            settings->getParameter(prefix + "authPort", 7910).toInt());
        profile.user = settings->getParameter(prefix + "user", "").toString();
        profile.password = SecureCredentialStore::unprotect(
            settings->getParameter(prefix + "passwordProtected", "")
                .toString());
        profile.game =
            settings->getParameter(prefix + "game", "DR").toString();
        profile.character =
            settings->getParameter(prefix + "character", "").toString();
        profile.server =
            settings->getParameter(prefix + "server", "DR").toString();
        // The same character may appear once from an old save; last
        // entry wins to match historical behavior.
        bool replaced = false;
        for (int existing = 0; existing < profiles.size(); ++existing) {
            if (profiles[existing].id == profile.id) {
                profiles[existing] = profile;
                replaced = true;
                break;
            }
        }
        if (!replaced) profiles.append(profile);
    }
    return profiles;
}

void save(const SessionProfile& profile) {
    if (profile.id.isEmpty()) return;
    QList<SessionProfile> profiles = load();
    bool replaced = false;
    for (int i = 0; i < profiles.size(); ++i) {
        if (profiles[i].id == profile.id) {
            profiles[i] = profile;
            replaced = true;
            break;
        }
    }
    if (!replaced) profiles.append(profile);

    ClientSettings* settings = ClientSettings::getInstance();
    for (int i = 0; i < profiles.size(); ++i) {
        writeAt(i, profiles.at(i));
    }
    settings->setParameter(kCountKey, profiles.size());
    // A saved session must survive any exit path, graceful or not.
    settings->flush();
}

void remove(const QString& id) {
    QList<SessionProfile> profiles = load();
    for (int i = profiles.size() - 1; i >= 0; --i) {
        if (profiles.at(i).id == id) profiles.removeAt(i);
    }

    ClientSettings* settings = ClientSettings::getInstance();
    const int oldCount = settings->getParameter(kCountKey, 0).toInt();
    for (int i = 0; i < oldCount; ++i) {
        clearAt(i);
    }
    for (int i = 0; i < profiles.size(); ++i) {
        writeAt(i, profiles.at(i));
    }
    settings->setParameter(kCountKey, profiles.size());
    settings->remove("SessionLauncher/checked-" + id);
    settings->flush();
}

} // namespace SessionProfileStore
