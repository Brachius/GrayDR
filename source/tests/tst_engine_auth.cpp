#include <QtTest>

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTemporaryDir>

#include "../engine/sessionauthenticator.h"

using GrayEngine::SessionAuthenticator;

class EngineAuthTest : public QObject {
    Q_OBJECT

private slots:
    void loadsPackagedPinnedCertificate();
    void missingCertificateFailsClosed();
    void invalidCertificateFailsClosed();
};

void EngineAuthTest::loadsPackagedPinnedCertificate() {
    const QString certificatePath = QFINDTESTDATA(
        "../deploy/common/security/auth-service.pem");
    QVERIFY2(!certificatePath.isEmpty(), "Packaged auth certificate fixture was not found");

    SessionAuthenticator authenticator(nullptr, certificatePath);
    QVERIFY(authenticator.tlsConfigured());
    QCOMPARE(authenticator.tlsConfigurationError(), QString());
    QCOMPARE(authenticator.pinnedCertificateSha256().toHex(),
             QByteArray("10b737e661987d15bc5c8245e3f8b78291d41ed8abc76672ecb02fe78ed0218a"));

    QSslSocket* socket = authenticator.findChild<QSslSocket*>();
    QVERIFY(socket != nullptr);
    QCOMPARE(socket->peerVerifyMode(), QSslSocket::VerifyPeer);
    QCOMPARE(socket->sslConfiguration().caCertificates().size(), 1);
}

void EngineAuthTest::missingCertificateFailsClosed() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString missingPath = QDir(directory.path()).filePath("missing.pem");

    SessionAuthenticator authenticator(nullptr, missingPath);
    QVERIFY(!authenticator.tlsConfigured());
    QSignalSpy failures(&authenticator, SIGNAL(failed(QString)));

    authenticator.start("127.0.0.1", 9, "example", "password", "DR", "Example");

    QCOMPARE(failures.count(), 1);
    QVERIFY(failures.takeFirst().at(0).toString().contains(
        "Could not load authentication certificate"));
    QVERIFY(!authenticator.isRunning());
}

void EngineAuthTest::invalidCertificateFailsClosed() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString invalidPath = QDir(directory.path()).filePath("invalid.pem");
    QFile invalidFile(invalidPath);
    QVERIFY(invalidFile.open(QIODevice::WriteOnly));
    QCOMPARE(invalidFile.write("not a certificate\n"), qint64(18));
    invalidFile.close();

    SessionAuthenticator authenticator(nullptr, invalidPath);
    QVERIFY(!authenticator.tlsConfigured());
    QSignalSpy failures(&authenticator, SIGNAL(failed(QString)));

    authenticator.start("127.0.0.1", 9, "example", "password", "DR", "Example");

    QCOMPARE(failures.count(), 1);
    QVERIFY(failures.takeFirst().at(0).toString().contains(
        "Authentication certificate is invalid"));
    QVERIFY(!authenticator.isRunning());
}

QTEST_MAIN(EngineAuthTest)
#include "tst_engine_auth.moc"
