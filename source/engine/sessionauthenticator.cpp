#include "sessionauthenticator.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QList>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QStringList>
#include <utility>

namespace GrayEngine {

SessionAuthenticator::SessionAuthenticator(QObject* parent, QString certificatePath)
    : QObject(parent), socket_(new QSslSocket(this)) {
    socket_->setProtocol(QSsl::AnyProtocol);
    socket_->setPeerVerifyMode(QSslSocket::VerifyPeer);

    connect(socket_, SIGNAL(encrypted()), this, SLOT(startProtocol()));
    connect(socket_, SIGNAL(readyRead()), this, SLOT(readResponse()));
    connect(socket_, SIGNAL(error(QAbstractSocket::SocketError)), this,
            SLOT(socketError()));
    connect(socket_, SIGNAL(sslErrors(QList<QSslError>)), this,
            SLOT(handleSslErrors(QList<QSslError>)));

    configureTls(std::move(certificatePath));
}

void SessionAuthenticator::start(QString authHost, quint16 authPort, QString username,
                                  QString password, QString gameCode, QString characterId) {
    stop();
    username_ = std::move(username);
    password_ = std::move(password);
    gameCode_ = std::move(gameCode);
    characterId_ = std::move(characterId);
    buffer_.clear();
    running_ = true;
    if (!QSslSocket::supportsSsl()) {
        fail("TLS support is unavailable; authentication was not attempted.");
        return;
    }
    if (!tlsConfigurationError_.isEmpty()) {
        fail(tlsConfigurationError_ + "; authentication was not attempted.");
        return;
    }

    socket_->setPeerVerifyName(authHost);
    socket_->connectToHostEncrypted(std::move(authHost), authPort);
}

void SessionAuthenticator::stop() {
    running_ = false;
    buffer_.clear();
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        socket_->abort();
    }
}

bool SessionAuthenticator::isRunning() const {
    return running_;
}

bool SessionAuthenticator::tlsConfigured() const {
    return tlsConfigurationError_.isEmpty() && !pinnedCertificates_.isEmpty();
}

QString SessionAuthenticator::tlsConfigurationError() const {
    return tlsConfigurationError_;
}

QString SessionAuthenticator::certificatePath() const {
    return certificatePath_;
}

QByteArray SessionAuthenticator::pinnedCertificateSha256() const {
    return pinnedCertificates_.isEmpty()
        ? QByteArray()
        : pinnedCertificates_.first().digest(QCryptographicHash::Sha256);
}

void SessionAuthenticator::startProtocol() {
    if (!running_) {
        return;
    }
    if (!peerCertificateIsPinned(socket_->peerCertificate())) {
        fail("TLS peer certificate did not match the packaged authentication certificate.");
        return;
    }
    send("K");
}

void SessionAuthenticator::readResponse() {
    if (!running_) {
        socket_->readAll();
        return;
    }

    buffer_.append(socket_->readAll());
    const QByteArray response = buffer_;
    buffer_.clear();
    if (!response.isEmpty()) {
        process(response);
    }
}

void SessionAuthenticator::socketError() {
    if (running_) {
        fail(socket_->errorString());
    }
}

void SessionAuthenticator::handleSslErrors(const QList<QSslError>& errors) {
    if (!running_) {
        return;
    }

    QStringList rejected;
    for (const QSslError& error : errors) {
        const bool pinnedHostnameMismatch = error.error() == QSslError::HostNameMismatch
            && peerCertificateIsPinned(error.certificate());
        if (!pinnedHostnameMismatch) {
            rejected.append(error.errorString());
        }
    }
    if (!rejected.isEmpty()) {
        fail("TLS certificate verification failed: " + rejected.join("; "));
        return;
    }

    // The legacy authentication endpoint presents the exact packaged,
    // self-signed Simutronics certificate without a DNS name. Ignore only
    // that hostname error after confirming an exact DER certificate match.
    socket_->ignoreSslErrors(errors);
}

void SessionAuthenticator::configureTls(QString certificatePath) {
    certificatePath = certificatePath.trimmed();
    if (certificatePath.isEmpty()) {
        certificatePath = QDir(QCoreApplication::applicationDirPath())
                              .filePath("security/auth-service.pem");
    }
    certificatePath_ = QDir::cleanPath(certificatePath);

    QFile certificateFile(certificatePath_);
    if (!certificateFile.open(QIODevice::ReadOnly)) {
        tlsConfigurationError_ = "Could not load authentication certificate: "
            + certificatePath_;
        return;
    }

    pinnedCertificates_ = QSslCertificate::fromData(certificateFile.readAll(), QSsl::Pem);
    if (pinnedCertificates_.isEmpty()) {
        tlsConfigurationError_ = "Authentication certificate is invalid: "
            + certificatePath_;
        return;
    }

    QSslConfiguration configuration = socket_->sslConfiguration();
    configuration.setCaCertificates(pinnedCertificates_);
    socket_->setSslConfiguration(configuration);
    tlsConfigurationError_.clear();
}

bool SessionAuthenticator::peerCertificateIsPinned(
        const QSslCertificate& certificate) const {
    if (certificate.isNull()) {
        return false;
    }
    const QByteArray peerDer = certificate.toDer();
    for (const QSslCertificate& pinned : pinnedCertificates_) {
        if (pinned.toDer() == peerDer) {
            return true;
        }
    }
    return false;
}

void SessionAuthenticator::send(QByteArray message) {
    if (running_) {
        socket_->write(message);
        socket_->flush();
    }
}

void SessionAuthenticator::process(QByteArray response) {
    response = response.trimmed();
    if (response.size() == 32 && !response.contains('\t')) {
        send("A\t" + username_.toUpper().toUtf8() + "\t"
             + encryptPassword(password_, response));
        return;
    }

    const QList<QByteArray> fields = response.split('\t');
    if (response.startsWith("A\t")) {
        const QByteArray action = fields.value(fields.size() - 1).trimmed();
        if (action == "REJECT") {
            fail("Subscription error.");
        } else if (action == "PASSWORD") {
            fail("Invalid user or password.");
        } else {
            send("M");
        }
    } else if (response.startsWith("M\t")) {
        send("F\t" + gameCode_.toUtf8());
    } else if (response.startsWith("F\t")) {
        const QByteArray message = fields.value(fields.size() - 1).trimmed();
        if (message == "NEW_TO_GAME" || message == "NEED_BILL") {
            fail("The account cannot access the selected game.");
        } else {
            send("G\t" + gameCode_.toUtf8());
        }
    } else if (response.startsWith("G\t")) {
        send("P\t" + gameCode_.toUtf8());
    } else if (response.startsWith("P\t")) {
        send("C");
    } else if (response.startsWith("C\t")) {
        bool matchedCharacter = false;
        const QString requested = characterId_.trimmed();
        for (int index = 5; index + 1 < fields.size(); index += 2) {
            const QString id = QString::fromUtf8(fields.at(index)).trimmed();
            const QString name = QString::fromUtf8(fields.at(index + 1)).trimmed();
            if (id.compare(requested, Qt::CaseInsensitive) == 0
                    || name.compare(requested, Qt::CaseInsensitive) == 0) {
                characterId_ = id;
                matchedCharacter = true;
                break;
            }
        }
        if (!matchedCharacter) {
            fail("Character was not found on the account.");
            return;
        }
        send("L\t" + characterId_.toUtf8() + "\tSTORM");
    } else if (response.startsWith("L\t")) {
        const QString gameHost = QString::fromUtf8(valueFor("GAMEHOST", fields));
        const quint16 gamePort = QString::fromUtf8(valueFor("GAMEPORT", fields)).toUShort();
        const QString sessionKey = QString::fromUtf8(valueFor("KEY", fields));
        if (gameHost.isEmpty() || gamePort == 0 || sessionKey.isEmpty()) {
            fail("Authentication returned an incomplete game session.");
            return;
        }

        running_ = false;
        socket_->disconnectFromHost();
        emit sessionReady(gameHost, gamePort, sessionKey);
    } else if (response.startsWith("X\t")) {
        fail("The authentication service rejected the request.");
    } else {
        fail("Unexpected authentication response.");
    }
}

void SessionAuthenticator::fail(QString message) {
    if (!running_) {
        return;
    }

    running_ = false;
    socket_->abort();
    emit failed(std::move(message));
}

QByteArray SessionAuthenticator::encryptPassword(const QString& password,
                                                  const QByteArray& challenge) const {
    QByteArray encrypted;
    const QByteArray plain = password.toLatin1();
    const int length = qMin(32, qMin(plain.size(), challenge.size()));
    for (int index = 0; index < length; ++index) {
        encrypted.append(static_cast<char>((challenge.at(index) ^ (plain.at(index) - 32)) + 32));
    }
    encrypted.append('\0');
    return encrypted;
}

QByteArray SessionAuthenticator::valueFor(const QByteArray& key,
                                           const QList<QByteArray>& fields) const {
    for (const QByteArray& field : fields) {
        if (field.startsWith(key)) {
            const int separator = field.indexOf('=');
            if (separator >= 0) {
                return field.mid(separator + 1).trimmed();
            }
        }
    }
    return QByteArray();
}

} // namespace GrayEngine
