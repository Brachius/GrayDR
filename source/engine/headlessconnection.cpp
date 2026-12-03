#include "headlessconnection.h"

#include <QTcpSocket>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <utility>

#include <QElapsedTimer>
#include <QTimer>

#include "commanddispatcher.h"
#include "commandrouter.h"
#include "enginesession.h"
#include "gamedatacontainer.h"
#include "luaengine.h"
#include "parsersignalbridge.h"
#include "travelsession.h"
#include "xml/xmlparserthread.h"

namespace GrayEngine {

HeadlessConnection::HeadlessConnection(QObject* parent)
    : QObject(parent) {
    socket_ = new QTcpSocket(this);
    dataContainer_ = GameDataContainer::Create(this);
    parser_ = new XmlParserThread(this, dataContainer_);
    engineSession_ = new EngineSession(this);
    engineSession_->setIngressSequenceProvider(
        [this]() { return ingressSequence_; });
    engineSession_->setAutomaticSkillBootstrap(true);
    parserBridge_ = new ParserSignalBridge(parser_, dataContainer_,
                                           engineSession_->state(), this);

    connect(parser_, SIGNAL(ingressBatchStarted()),
            engineSession_, SLOT(beginIngressBatch()));
    connect(parser_, SIGNAL(ingressBatchFinished()),
            engineSession_, SLOT(endIngressBatch()));

    connect(socket_, SIGNAL(readyRead()), this, SLOT(readIncoming()));
    connect(socket_, SIGNAL(connected()), this, SLOT(transportConnected()));
    connect(socket_, SIGNAL(connected()), this, SLOT(initializeSession()));
    connect(socket_, SIGNAL(connected()), this, SIGNAL(connected()));
    connect(socket_, SIGNAL(disconnected()), this, SLOT(transportDisconnected()));
    connect(socket_, SIGNAL(disconnected()), engineSession_, SLOT(notifyDisconnected()));
    connect(socket_, SIGNAL(disconnected()), this, SIGNAL(disconnected()));
    connect(parser_, SIGNAL(writeModeSettings()), this, SLOT(sendModeSettings()));
    connect(parser_, SIGNAL(writeSettings()), this, SLOT(sendSettings()));
    connect(parser_, SIGNAL(writeDefaultSettings(QString)), this,
            SLOT(sendDefaultSettings(QString)));
    connect(parserBridge_, SIGNAL(promptReceivedWithProvenance(qint64)),
            engineSession_, SLOT(notifyPromptWithProvenance(qint64)));
    connect(parserBridge_,
            SIGNAL(rawTextWithProvenance(QByteArray, bool, qint64, qint64)),
            engineSession_,
            SLOT(notifyTextWithProvenance(QByteArray, bool, qint64)));
    connect(parserBridge_, SIGNAL(castRoundtimeChanged(int)), engineSession_,
            SLOT(notifyCastRoundtime(int)));
    connect(parserBridge_, SIGNAL(roomUpdatedWithProvenance(qint64)),
            engineSession_, SLOT(notifyRoomWithProvenance(qint64)));
    connect(parserBridge_, SIGNAL(inventoryChanged(QStringList)), engineSession_,
            SLOT(notifyInventory()));
    connect(parserBridge_, SIGNAL(containerChanged(QStringList)), engineSession_,
            SLOT(notifyContainer()));
    connect(parserBridge_, SIGNAL(combatChanged(QString)), engineSession_,
            SLOT(notifyCombat(QString)));
    connect(parserBridge_, SIGNAL(vitalChanged(QString, QString)), engineSession_,
            SLOT(notifyVital(QString, QString)));
    connect(parserBridge_, SIGNAL(statusChanged(QString, QString)), engineSession_,
            SLOT(notifyStatus(QString, QString)));
    connect(parserBridge_, SIGNAL(handChanged(QString, QString, QString, QString)),
            engineSession_, SLOT(notifyHand(QString, QString, QString, QString)));
    connect(parserBridge_, SIGNAL(creaturesChanged(QStringList)),
            engineSession_, SLOT(notifyCreatures(QStringList)));
    connect(parserBridge_, SIGNAL(activeSpellsChanged(QStringList)),
            engineSession_, SLOT(notifyActiveSpells(QStringList)));
    connect(parserBridge_, SIGNAL(preparedSpellChanged(QString)),
            engineSession_, SLOT(notifyPreparedSpell(QString)));
    // A TCP connection is not a game-ready connection. Do not dispatch queued
    // commands until the parser has observed the first in-game prompt.
    connect(parserBridge_, SIGNAL(promptReceived()), engineSession_, SLOT(notifyConnected()));
    connect(engineSession_, SIGNAL(commandDispatched(qint64, qint64, QString, int, QString)), this,
            SLOT(sendCommand(qint64, qint64, QString, int, QString)));
    // .quit [cascade] [close]: a headless character has no window, so both
    // forms just log out (the "disconnect" purpose marks it as the user's).
    connect(engineSession_, &EngineSession::quitRequested, this, [this](bool) {
        if (socket_->state() == QAbstractSocket::ConnectedState)
            writeTransport(commandPrefix_ + "quit\r\n", 0, -1, false,
                           QStringLiteral("disconnect"), QString());
        close();
    });

    // Per-character travel conductor over this connection's own dispatch
    // and room state. The tick timer runs only while an attempt is active,
    // so idle characters pay nothing for travel.
    travelSession_ = new TravelSession(this);
    travelSession_->setCommandOwner(engineSession_);
    engineSession_->setTravelSession(travelSession_);
    // Map issues land in the SHARED logs dir (package root), surviving
    // package updates like the profiles do.
    travelSession_->setMapIssuesPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-issues.jsonl")));
    travelSession_->setMapLearnedPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-learned.jsonl")));
    // ".automap" (Brachius 2026-10-10): hand-walked moves for the Data Editor.
    travelSession_->setMapAutomapPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-automap.jsonl")));
    connect(engineSession_, &EngineSession::commandDispatched, travelSession_,
            [travel = travelSession_](qint64, qint64, QString text, int source, QString) {
        travel->onCommandDispatched(text, source);
    });
    connect(engineSession_, &EngineSession::responseTransactionFinished,
            travelSession_, &TravelSession::onTransactionFinished);
    // Burst confirmations come only from completed room pushes
    // (nav-then-compass, Lich's rule) — same wiring as the gui session.
    connect(parser_, &XmlParserThread::roomPushCompleted,
            travelSession_, &TravelSession::onRoomPushCompleted);
    connect(parser_, &XmlParserThread::roomPushCompletedWithProvenance,
            engineSession_,
            &EngineSession::notifyRoomPushCompletedWithProvenance);
    connect(socket_, &QTcpSocket::disconnected,
            travelSession_, &TravelSession::onDisconnected);
    // Game text becomes typed travel evidence only while an attempt is
    // active; idle characters skip the string work entirely.
    travelSession_->setArrivalSequenceProvider(
        [bridge = parserBridge_]() { return bridge->emittedSequence(); });
    connect(parserBridge_, &ParserSignalBridge::rawText, this,
            [this](QByteArray payload, bool, qint64 sequence) {
        if (!travelSession_->active() && !travelSession_->recording())
            return;
        const QStringList lines = QString::fromUtf8(payload)
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (const QString& line : lines)
            travelSession_->onGameLine(line, sequence);
    });
    travelTickTimer_ = new QTimer(this);
    // 100ms: the roundtime gate releases on tick boundaries, so tick
    // granularity is a floor on its precision (calibration 2026-08-14).
    travelTickTimer_->setInterval(100);
    connect(travelTickTimer_, &QTimer::timeout, this, [this]() {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        travelSession_->tick(nowMs - travelTickLastMs_);
        travelTickLastMs_ = nowMs;
    });
    connect(travelSession_, &TravelSession::travelStarted, this, [this]() {
        travelTickLastMs_ = QDateTime::currentMSecsSinceEpoch();
        travelTickTimer_->start();
    });
    connect(travelSession_, &TravelSession::travelFinished, this, [this](bool) {
        travelTickTimer_->stop();
    });

    if (!parser_->isRunning()) {
        parser_->start();
    }
}

TravelSession* HeadlessConnection::travelSession() {
    return travelSession_;
}

void HeadlessConnection::setTravelResponseClassifier(
    std::function<TravelResponseMatch(const QString&)> classifier) {
    travelSession_->setResponseClassifier(std::move(classifier));
}

void HeadlessConnection::setTravelGraph(const TravelGraph* graph) {
    travelSession_->setGraph(graph);
    lua()->setTravelGraph(graph);
}

void HeadlessConnection::setTravelerFactsProvider(
    std::function<QHash<QString, QString>()> provider) {
    travelSession_->setTravelerFactsProvider(provider);
    lua()->setTravelerFactsProvider(std::move(provider));
}

void HeadlessConnection::setCrossingCatalog(
    const CrossingProcedureCatalog* catalog) {
    travelSession_->setCrossingCatalog(catalog);
}

HeadlessConnection::~HeadlessConnection() {
    // QObject otherwise deletes children in construction order, which can
    // destroy the parser's shared data before its worker thread has stopped.
    // Delete the thread explicitly while every object it may still reference
    // remains alive. WorkQueueThread's destructor performs stop-and-wait.
    delete parser_;
    parser_ = nullptr;
}

void HeadlessConnection::open(QString host, quint16 port) {
    commandPrefix_.clear();
    sessionKey_.clear();
    inboundBuffer_.clear();
    inboundIngressBatch_.clear();
    socket_->connectToHost(host, port);
}

void HeadlessConnection::open(QString host, quint16 port, QString sessionKey) {
    commandPrefix_ = QByteArray("<c>");
    sessionKey_ = std::move(sessionKey);
    inboundBuffer_.clear();
    inboundIngressBatch_.clear();
    socket_->connectToHost(host, port);
}

void HeadlessConnection::close() {
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        socket_->disconnectFromHost();
    }
}

bool HeadlessConnection::isConnected() const {
    return socket_->state() == QAbstractSocket::ConnectedState;
}

CommandRouter* HeadlessConnection::router() {
    return engineSession_->commandRouter();
}

CommandDispatcher* HeadlessConnection::dispatcher() {
    return engineSession_->commandDispatcher();
}

LuaEngine* HeadlessConnection::lua() {
    return engineSession_->luaEngine();
}

EngineSession* HeadlessConnection::engineSession() {
    return engineSession_;
}

XmlParserThread* HeadlessConnection::parser() {
    return parser_;
}

ParserSignalBridge* HeadlessConnection::parserBridge() {
    return parserBridge_;
}

GameDataContainer* HeadlessConnection::dataContainer() {
    return dataContainer_;
}

SessionState* HeadlessConnection::state() {
    return engineSession_->state();
}

void HeadlessConnection::readIncoming() {
    const QByteArray data = socket_->readAll();
    if (!data.isEmpty()) {
        ++ingressSequence_;
        engineSession_->recordInboundBytes(data, QDateTime::currentMSecsSinceEpoch());
        inboundIngressBatch_.append(data, ingressSequence_);
    }
    // GrayDR's TcpClient buffers the socket stream until a complete
    // newline-delimited server unit is available. Preserve that boundary
    // here so the XML parser never receives a partial document fragment.
    inboundBuffer_.append(data);
    if (inboundBuffer_.endsWith('\n')) {
        parser_->addDataWithProvenance(inboundIngressBatch_);
        inboundBuffer_.clear();
        inboundIngressBatch_.clear();
    }
}

void HeadlessConnection::transportConnected() {
    engineSession_->notifyTransportConnected(QDateTime::currentMSecsSinceEpoch());
}

void HeadlessConnection::transportDisconnected() {
    engineSession_->notifyTransportDisconnected(QDateTime::currentMSecsSinceEpoch());
}

void HeadlessConnection::initializeSession() {
    if (sessionKey_.isEmpty()) {
        return;
    }

    writeTransport(commandPrefix_ + sessionKey_.toUtf8() + "\r\n", 0, -1, true,
                   QStringLiteral("session-key"));
    writeTransport(commandPrefix_ +
                       "/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n",
                   0, -1, false, QStringLiteral("frontend-handshake"));
    emit frontendHandshakeWritten();
    socket_->flush();
}

void HeadlessConnection::sendCommand(qint64 commandId, qint64, QString text,
                                     int source, QString owner) {
    writeTransport(commandPrefix_ + text.toUtf8() + "\r\n", commandId, source, false,
                   QStringLiteral("command"), std::move(owner));
    socket_->flush();
    emit commandSent(text);
}

void HeadlessConnection::sendModeSettings() {
    writeTransport(commandPrefix_ + "\r\n", 0, -1, false,
                   QStringLiteral("mode-settings"));
    writeTransport(commandPrefix_ + "_STATE CHATMODE OFF\r\n", 0, -1, false,
                   QStringLiteral("mode-settings"));
    socket_->flush();
}

void HeadlessConnection::sendSettings() {
    writeTransport(commandPrefix_ + "\r\n", 0, -1, false,
                   QStringLiteral("window-settings"));
    writeTransport(commandPrefix_ + "_swclose sooc\r\n", 0, -1, false,
                   QStringLiteral("window-settings"));
    socket_->flush();
}

void HeadlessConnection::sendDefaultSettings(QString settings) {
    writeTransport(commandPrefix_ + "<db>" + settings.toUtf8() + "\r\n",
                   0, -1, false, QStringLiteral("default-settings"));
    socket_->flush();
}

void HeadlessConnection::writeTransport(QByteArray payload, qint64 commandId,
                                        int commandSource,
                                        bool containsAuthenticationSecret,
                                        QString purpose, QString commandOwner) {
    const qint64 accepted = socket_->write(payload);
    if (accepted <= 0) return;
    engineSession_->recordOutboundBytes(
        payload.left(accepted), QDateTime::currentMSecsSinceEpoch(), commandId,
        commandSource, containsAuthenticationSecret, std::move(purpose),
        std::move(commandOwner));
}

} // namespace GrayEngine
