#ifndef SESSIONPROFILESTORE_H
#define SESSIONPROFILESTORE_H

#include <QList>
#include <QString>

// One saved character session: account credentials, character, and the
// per-account server choice. Stored under the EngineSessions/* settings
// keys (shared with the headless EngineHost, which reads the same
// store), passwords protected with SecureCredentialStore.
struct SessionProfile {
    QString id;
    QString authHost = "eaccess.play.net";
    quint16 authPort = 7910;
    QString user;
    QString password;
    QString game = "DR";
    QString character;
    // Per-account server: "DR" Prime, "DRT" Test, "DRF" Fallen.
    QString server = "DR";
};

namespace SessionProfileStore {

QList<SessionProfile> load();
void save(const SessionProfile& profile);
void remove(const QString& id);

} // namespace SessionProfileStore

#endif // SESSIONPROFILESTORE_H
