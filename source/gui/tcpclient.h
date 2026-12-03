#ifndef TCPCLIENT_H
#define TCPCLIENT_H

#include <QtNetwork/QTcpSocket>
#include <QtNetwork/QNetworkProxy>
#include <QDebug>
#include <QElapsedTimer>
#include <session.h>
#include "../engine/ingressprovenance.h"

class ClientSettings;
class EAuthService;
class XmlParserThread;
class Lich;
class Session;

class TcpClient : public QObject {
    Q_OBJECT

public:
    TcpClient(QObject *parent = 0, Lich* lichClient = 0, bool loadMock = false,
              bool initializeServices = true);
    ~TcpClient();
    void init();

    void writeDispatchedCommand(QString cmd, qint64 commandId, int commandSource,
                                QString commandOwner);
    void logDebug(QByteArray buffer);
    void disconnectFromServer();
    // .testdc: close the socket WITHOUT sending quit and without the
    // "disconnect" purpose, so the drop reads as a line cut and the
    // automatic reconnect runs.
    void dropLink();
    void quitGame();
    bool isConnected() const {
        return tcpSocket != nullptr
            && tcpSocket->state() == QAbstractSocket::ConnectedState;
    }

    Session* getSession();
    // Read by the engine's dispatch snapshot, potentially from the engine
    // thread; written on the GUI thread per socket read. Atomic so the
    // cross-thread read is never torn.
    qint64 ingressSequence() const { return ingressSequence_.loadAcquire(); }

    void connectApi(QString host, QString port, QString user, QString password,
                    QString game, QString character, bool apiLich);

private:
    QTcpSocket *tcpSocket;
    QByteArray buffer;
    GrayEngine::IngressBatch ingressBuffer;
    QAtomicInteger<qint64> ingressSequence_{0};
    ClientSettings *settings;
    EAuthService *eAuth;
    QString sessionKey;
    QByteArray commandPrefix;
    Session* session;

    Lich* lich;

    void loadMockData();
    void writeTransport(QString cmd, qint64 commandId, int commandSource,
                        bool containsAuthenticationSecret, QString purpose,
                        QString commandOwner = {});

    QString game;
    QString character;
    bool api;
    bool apiLich;
    bool isCmgr = false;
    bool useMock = false;
    bool waitingForLich = false;
    QString lichSessionPort;
    QString lichSessionKey;
    QElapsedTimer lichConnectElapsed;
    
signals:
    void characterFound(QString, QString);
    void retrieveSessionKey(QString);
    void eAuthGameSelected(QString);
    void sessionRetrieved(QString, QString, QString);
    void eAuthError(QString);
    void addToQueue(GrayEngine::IngressBatch);
    void diconnected();
    void resetPassword();
    void enableGameSelect();
    void setGameList(QMap<QString, QString>);
    void connectAvailable(bool);
    void connectStarted();
    void connectSucceeded();
    void transportConnected();
    void transportDisconnected();
    void transportBytesRead(QByteArray payload);
    void transportBytesWritten(QByteArray payload, qint64 commandId,
                               int commandSource, bool containsAuthenticationSecret,
                               QString purpose, QString commandOwner);
    void showMessage(QString);
public slots:
    void setProxy(bool, QString, QString);
    void socketReadyRead();
    void socketError(QAbstractSocket::SocketError);
    bool connectToHost(QString host, QString port, QString sessionKey);
    void connectToHost(QString host, QString port);
    void connectToLocalPort(QString port);
    void connectToLich(QString sessionHost, QString sessionPort, QString sessionKey);
    void tryConnectToLich();
    void disconnectedFromHost();
    void connectedToHost();
    void initEauthSession(QString, QString, QString, QString);
    void selectGame(QMap<QString, QString>);
    void gameSelected(QString);
    void resetEauthSession();
    void addCharacter(QString, QString);
    void retrieveEauthSession(QString);
    void eAuthSessionRetrieved(QString, QString, QString);
    void connectWizardError(QString);
    void connectionWarning(QString warnMsg);
    void authError();
    void writeSettings();
    void writeDefaultSettings(QString);
    void writeModeSettings();
    void setGameModeCmgr(bool);
};


#endif // TCPCLIENT_H
