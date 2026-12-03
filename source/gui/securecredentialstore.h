#ifndef SECURECREDENTIALSTORE_H
#define SECURECREDENTIALSTORE_H

#include <QString>

namespace SecureCredentialStore {

QString protect(const QString& value);
QString unprotect(const QString& value);

} // namespace SecureCredentialStore

#endif // SECURECREDENTIALSTORE_H
