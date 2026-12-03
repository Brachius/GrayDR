#ifndef GRAYDR_ENGINE_SESSIONAUTHENTICATOR_H
#define GRAYDR_ENGINE_SESSIONAUTHENTICATOR_H

#include <QObject>
#include <QByteArray>
#include <QList>
#include <QSslCertificate>
#include <QSslError>
#include <QString>

class QSslSocket;

namespace GrayEngine {

class SessionAuthenticator : public QObject {
    Q_OBJECT

public:
    explicit SessionAuthenticator(QObject* parent = nullptr,
                                  QString certificatePath = QString());

    void start(QString authHost, quint16 authPort, QString username, QString password,
               QString gameCode, QString characterId);
    void stop();
    bool isRunning() const;
    bool tlsConfigured() const;
    QString tlsConfigurationError() const;
    QString certificatePath() const;
    QByteArray pinnedCertificateSha256() const;

signals:
    void sessionReady(QString gameHost, quint16 gamePort, QString sessionKey);
    void failed(QString message);

private slots:
    void startProtocol();
    void readResponse();
    void socketError();
    void handleSslErrors(const QList<QSslError>& errors);

private:
    void configureTls(QString certificatePath);
    bool peerCertificateIsPinned(const QSslCertificate& certificate) const;
    void send(QByteArray message);
    void process(QByteArray response);
    void fail(QString message);
    QByteArray encryptPassword(const QString& password, const QByteArray& challenge) const;
    QByteArray valueFor(const QByteArray& key, const QList<QByteArray>& fields) const;

    QSslSocket* socket_ = nullptr;
    QList<QSslCertificate> pinnedCertificates_;
    QString certificatePath_;
    QString tlsConfigurationError_;
    QByteArray buffer_;
    QString username_;
    QString password_;
    QString gameCode_;
    QString characterId_;
    bool running_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SESSIONAUTHENTICATOR_H
