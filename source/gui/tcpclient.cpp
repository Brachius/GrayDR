#include "tcpclient.h"

#include <QTimer>
#include <QTime>

#include <utility>

#include "clientsettings.h"
#include "eauthservice.h"
#include "lich/lich.h"
#include "environment.h"

TcpClient::TcpClient(QObject* parent, Lich* lichClient, bool loadMock,
                     bool initializeServices)
    : QObject(parent), lich(lichClient), useMock(loadMock) {
    tcpSocket = new QTcpSocket(this);
    eAuth = nullptr;
    settings = nullptr;

    session = (Session*)parent;

    if(session != nullptr) {
        connect(this, SIGNAL(connectAvailable(bool)), session, SLOT(connectAvailable(bool)));
        connect(this, SIGNAL(connectStarted()), session, SLOT(connectStarted()));
        connect(this, SIGNAL(connectSucceeded()), session, SLOT(connectSucceeded()));
        connect(this, SIGNAL(showMessage(QString)), session, SLOT(writeMessage(QString)));
    }

    if(initializeServices) {
        eAuth = new EAuthService(this);
        settings = ClientSettings::getInstance();
    }
    api = false;
    apiLich = false;

    commandPrefix = "<c>";

    connect(tcpSocket, SIGNAL(readyRead()), this, SLOT(socketReadyRead()));
    connect(tcpSocket, SIGNAL(error(QAbstractSocket::SocketError)), this,
            SLOT(socketError(QAbstractSocket::SocketError)));
    connect(tcpSocket, SIGNAL(disconnected()), this, SLOT(disconnectedFromHost()));
    connect(tcpSocket, SIGNAL(connected()), this, SLOT(connectedToHost()));

    tcpSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    tcpSocket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
}

void TcpClient::init() {
    if(useMock) {
        this->loadMockData();
    }
}

void TcpClient::loadMockData() {
    QFile file(MOCK_DATA_PATH);
    if(!file.open(QIODevice::ReadOnly)) {
        qDebug() << "Unable to open mock data file!";
        return;
    }
    GrayEngine::IngressBatch batch;
    batch.append(file.readAll(), 0);
    emit addToQueue(batch);
}

void TcpClient::initEauthSession(QString host, QString port, QString user, QString password) {
    eAuth->init(user, password);
    eAuth->initSession(host, port);
}

void TcpClient::selectGame(QMap<QString, QString> gameList) {
    if(api) {
        this->gameSelected(this->game);
    } else {
        // eAuth -> connectWizard
        emit setGameList(gameList);
        emit enableGameSelect();
    }
}

void TcpClient::gameSelected(QString id) {
    // connectWizard -> eAuth
    emit eAuthGameSelected(id);
}

void TcpClient::resetEauthSession() {
    eAuth->resetSession();
}

void TcpClient::addCharacter(QString id, QString name) {
    if(api) {
        if(this->character == name) {
            this->retrieveEauthSession(id);
        } else {
            this->connectWizardError("Character not found.");
            this->resetEauthSession();
        }
    } else {
        emit characterFound(id, name);
    }
}

void TcpClient::retrieveEauthSession(QString id) {
    emit retrieveSessionKey(id);
}

void TcpClient::eAuthSessionRetrieved(QString host, QString port, QString sessionKey) {
    if(api) {
        if(apiLich) {
            this->connectToLich(host, port, sessionKey);
        } else {
            this->connectToHost(host, port, sessionKey);
        }
    } else {
        emit sessionRetrieved(host, port, sessionKey);
    }
}

void TcpClient::connectWizardError(QString errorMsg) {
    this->api = false;
    emit eAuthError(errorMsg);
    emit showMessage(errorMsg);
}

void TcpClient::connectionWarning(QString warnMsg) {
    emit showMessage(warnMsg);
}

void TcpClient::authError() {
    this->api = false;
    emit resetPassword();    
}

void TcpClient::connectApi(QString host, QString port, QString user, QString password,
        QString game, QString character, bool apiLich) {
    this->api = true;
    this->game = game;
    this->character = character;
    this->apiLich = apiLich;
    this->initEauthSession(host, port, user, password);
}

void TcpClient::connectToLich(QString sessionHost, QString sessionPort, QString sessionKey) {
    if(lich->isRunning()) lich->killLich();
    lich->run(sessionHost, sessionPort);
    lich->waitUntilRunning();

    if(!lich->isRunning()) {
        emit showMessage("Unable to start Lich.");
        emit connectAvailable(true);
        return;
    }

    waitingForLich = true;
    lichSessionPort = sessionPort;
    lichSessionKey = sessionKey;
    lichConnectElapsed.start();
    commandPrefix = "<c>";
    emit connectAvailable(false);
    emit connectStarted();
    emit showMessage("Waiting for Lich to become ready...");
    tryConnectToLich();
}

void TcpClient::tryConnectToLich() {
    if(!waitingForLich) return;

    if(!lich->isRunning()) {
        waitingForLich = false;
        emit showMessage("Lich exited before its local connection became ready.");
        emit connectAvailable(true);
        return;
    }

    if(lichConnectElapsed.hasExpired(120000)) {
        waitingForLich = false;
        emit showMessage("Timed out waiting for Lich to become ready.");
        emit connectAvailable(true);
        return;
    }

    if(tcpSocket->state() == QAbstractSocket::UnconnectedState) {
        tcpSocket->connectToHost("127.0.0.1", lichSessionPort.toInt());
    }

    QTimer::singleShot(250, this, SLOT(tryConnectToLich()));
}

void TcpClient::connectToLocalPort(QString port) {
    this->connectToHost("127.0.0.1", port);
}

void TcpClient::connectToHost(QString host, QString port) {
    emit connectAvailable(false);
    this->api = false;
    emit connectStarted();
    commandPrefix = "";

    tcpSocket->connectToHost(host, port.toInt());
}

bool TcpClient::connectToHost(QString sessionHost, QString sessionPort, QString sessionKey) {
    emit connectAvailable(false);    
    emit connectStarted();
    this->api = false;
    commandPrefix = "<c>";

    tcpSocket->connectToHost(sessionHost, sessionPort.toInt());
    bool connected = tcpSocket->waitForConnected();

    writeTransport(sessionKey, 0, -1, true, QStringLiteral("session-key"));
    writeTransport("/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML",
                   0, -1, false, QStringLiteral("frontend-handshake"));

    return connected;
}

void TcpClient::disconnectedFromHost() {
    waitingForLich = false;
    emit connectAvailable(true);
    emit transportDisconnected();
    emit diconnected();
}

void TcpClient::connectedToHost() {
    emit transportConnected();
    if(waitingForLich) {
        waitingForLich = false;
        writeTransport(lichSessionKey, 0, -1, true, QStringLiteral("session-key"));
        writeTransport("/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML",
                       0, -1, false, QStringLiteral("frontend-handshake"));
    }
    emit connectSucceeded();
}

void TcpClient::setProxy(bool enabled, QString proxyHost, QString proxyPort) {
    if(enabled) {
        QNetworkProxy proxy;
        proxy.setType(QNetworkProxy::HttpProxy);
        proxy.setHostName(proxyHost);
        proxy.setPort(proxyPort.toInt());

        QNetworkProxy::setApplicationProxy(proxy);
    } else {
        QNetworkProxy proxy(QNetworkProxy::NoProxy);
        QNetworkProxy::setApplicationProxy(proxy);
    }
}

void TcpClient::writeModeSettings() {
    writeTransport("", 0, -1, false, QStringLiteral("mode-settings"));
    writeTransport("_STATE CHATMODE OFF", 0, -1, false,
                   QStringLiteral("mode-settings"));
}

// TODO: does this have any effect?
void TcpClient::writeSettings() {
    writeTransport("", 0, -1, false, QStringLiteral("window-settings"));
    writeTransport("_swclose sooc", 0, -1, false,
                   QStringLiteral("window-settings"));
}

void TcpClient::writeDefaultSettings(QString settings) {
    writeTransport("<db>" + settings, 0, -1, false,
                   QStringLiteral("default-settings"));
}

void TcpClient::socketReadyRead() {
    QByteArray data = tcpSocket->readAll();

    if(!data.isEmpty()) {
        const qint64 sequence = ingressSequence_.fetchAndAddOrdered(1) + 1;
        emit transportBytesRead(data);
        ingressBuffer.append(data, sequence);
    }

    // log raw data
    this->logDebug(data);

    buffer.append(data);
    if(buffer.endsWith("\n") || isCmgr) {
        // process raw data
        emit addToQueue(ingressBuffer);
        buffer.clear();
        ingressBuffer.clear();
    }
}

void TcpClient::writeDispatchedCommand(QString cmd, qint64 commandId,
                                       int commandSource, QString commandOwner) {
    writeTransport(std::move(cmd), commandId, commandSource, false,
                   QStringLiteral("command"), std::move(commandOwner));
}

void TcpClient::writeTransport(QString cmd, qint64 commandId, int commandSource,
                               bool containsAuthenticationSecret, QString purpose,
                               QString commandOwner) {
    QByteArray sendCmd = commandPrefix + cmd.append("\r\n").toUtf8();
    this->logDebug(sendCmd);
    const qint64 accepted = tcpSocket->write(sendCmd);
    if(accepted > 0) {
        emit transportBytesWritten(sendCmd.left(accepted), commandId, commandSource,
                                   containsAuthenticationSecret, purpose, commandOwner);
    }
    tcpSocket->flush();
}

void TcpClient::socketError(QAbstractSocket::SocketError error) {
    if(waitingForLich && (error == QAbstractSocket::ConnectionRefusedError
                         || error == QAbstractSocket::NetworkError
                         || error == QAbstractSocket::SocketTimeoutError)) {
        return;
    }

    if(error == QAbstractSocket::RemoteHostClosedError) {        
        emit showMessage("Disconnected from server. [" + QTime::currentTime().toString("h:mm ap") + "]");
    } else if (error == QAbstractSocket::ConnectionRefusedError) {
        emit showMessage("Unable to connect to server. Please check your internet connection "
                        "and try again later. [" + QTime::currentTime().toString("h:mm ap") + "]");
    } else if (error == QAbstractSocket::NetworkError) {
        emit showMessage("Connection timed out. [" + QTime::currentTime().toString("h:mm ap") + "]");
    } else if (error == QAbstractSocket::HostNotFoundError) {
        emit showMessage("Unable to resolve game host. [" + QTime::currentTime().toString("h:mm ap") + "]");
    }    
    emit connectAvailable(true);

    qDebug() << error;
}

void TcpClient::logDebug(QByteArray buffer) {
    Q_UNUSED(buffer)
}

void TcpClient::setGameModeCmgr(bool cmgr) {
    isCmgr = cmgr;
}

void TcpClient::dropLink() {
    waitingForLich = false;
    if(tcpSocket && tcpSocket->state() == QAbstractSocket::ConnectedState) {
        tcpSocket->disconnectFromHost();
    }
}

void TcpClient::disconnectFromServer() {
    waitingForLich = false;
    if(tcpSocket && tcpSocket->state() == QAbstractSocket::ConnectedState) {
        writeTransport("quit", 0, -1, false, QStringLiteral("disconnect"));
        tcpSocket->waitForBytesWritten(1000);
        tcpSocket->disconnectFromHost();
        if(tcpSocket->state() != QAbstractSocket::UnconnectedState) {
            tcpSocket->waitForDisconnected(1000);
        }
    }
    emit connectAvailable(true);
}

Session* TcpClient::getSession() {
    return session;
}

TcpClient::~TcpClient() {
    if(tcpSocket && tcpSocket->state() == QAbstractSocket::ConnectedState) {
        tcpSocket->disconnectFromHost();
    }
    delete tcpSocket;
    delete eAuth;
    delete lich;
}

