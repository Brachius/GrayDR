#include "securecredentialstore.h"

#include <QByteArray>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

namespace SecureCredentialStore {

QString protect(const QString& value) {
#ifdef _WIN32
    const QByteArray inputBytes = value.toUtf8();
    DATA_BLOB input;
    input.cbData = static_cast<DWORD>(inputBytes.size());
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(inputBytes.constData()));

    DATA_BLOB output;
    if (!CryptProtectData(&input, L"GrayDR EngineLab", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        return QString();
    }

    const QByteArray encoded(reinterpret_cast<const char*>(output.pbData),
                             static_cast<int>(output.cbData));
    LocalFree(output.pbData);
    return QString::fromLatin1(encoded.toBase64());
#else
    return QString();
#endif
}

QString unprotect(const QString& value) {
#ifdef _WIN32
    const QByteArray encoded = QByteArray::fromBase64(value.toLatin1());
    if (encoded.isEmpty()) {
        return QString();
    }

    DATA_BLOB input;
    input.cbData = static_cast<DWORD>(encoded.size());
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(encoded.constData()));

    DATA_BLOB output;
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        return QString();
    }

    const QString result = QString::fromUtf8(reinterpret_cast<const char*>(output.pbData),
                                              static_cast<int>(output.cbData));
    LocalFree(output.pbData);
    return result;
#else
    return QString();
#endif
}

} // namespace SecureCredentialStore
