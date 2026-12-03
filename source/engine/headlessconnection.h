#ifndef GRAYDR_ENGINE_HEADLESSCONNECTION_H
#define GRAYDR_ENGINE_HEADLESSCONNECTION_H

#include <QObject>
#include <QString>

#include <functional>

#include "ingressprovenance.h"
#include "travelresponsecatalog.h"

class QElapsedTimer;
class QTcpSocket;
class QTimer;
class GameDataContainer;
class XmlParserThread;

namespace GrayEngine {

class CommandDispatcher;
class CommandRouter;
class EngineSession;
class LuaEngine;
class ParserSignalBridge;
class SessionState;
class CrossingProcedureCatalog;
class TravelGraph;
class TravelSession;

class HeadlessConnection : public QObject {
    Q_OBJECT

public:
    explicit HeadlessConnection(QObject* parent = nullptr);
    ~HeadlessConnection() override;

    void open(QString host, quint16 port);
    void open(QString host, quint16 port, QString sessionKey);
    void close();
    bool isConnected() const;

    CommandRouter* router();
    CommandDispatcher* dispatcher();
    LuaEngine* lua();
    EngineSession* engineSession();
    XmlParserThread* parser();
    ParserSignalBridge* parserBridge();
    GameDataContainer* dataContainer();
    SessionState* state();
    TravelSession* travelSession();
    void setTravelGraph(const TravelGraph* graph);
    void setTravelResponseClassifier(
        std::function<TravelResponseMatch(const QString&)> classifier);
    void setTravelerFactsProvider(
        std::function<QHash<QString, QString>()> provider);
    void setCrossingCatalog(const CrossingProcedureCatalog* catalog);

signals:
    void connected();
    void disconnected();
    void frontendHandshakeWritten();
    void commandSent(QString text);

private slots:
    void transportConnected();
    void transportDisconnected();
    void initializeSession();
    void readIncoming();
    void sendCommand(qint64 commandId, qint64 dispatchSequence, QString text,
                     int source, QString owner);
    void sendModeSettings();
    void sendSettings();
    void sendDefaultSettings(QString settings);

private:
    void writeTransport(QByteArray payload, qint64 commandId, int commandSource,
                        bool containsAuthenticationSecret, QString purpose,
                        QString commandOwner = {});

    QTcpSocket* socket_ = nullptr;
    QByteArray commandPrefix_;
    QString sessionKey_;
    QByteArray inboundBuffer_;
    IngressBatch inboundIngressBatch_;
    qint64 ingressSequence_ = 0;
    GameDataContainer* dataContainer_ = nullptr;
    XmlParserThread* parser_ = nullptr;
    ParserSignalBridge* parserBridge_ = nullptr;
    EngineSession* engineSession_ = nullptr;
    TravelSession* travelSession_ = nullptr;
    QTimer* travelTickTimer_ = nullptr;
    qint64 travelTickLastMs_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_HEADLESSCONNECTION_H
