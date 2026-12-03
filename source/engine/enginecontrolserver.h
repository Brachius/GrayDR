#ifndef GRAYDR_ENGINE_ENGINECONTROLSERVER_H
#define GRAYDR_ENGINE_ENGINECONTROLSERVER_H

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>

#include "responsejournal.h"

namespace GrayEngine {

class RuntimeAdapter;

class EngineControlServer : public QObject {
    Q_OBJECT

public:
    static constexpr int MaximumClientOutputQueueBytes = 1024 * 1024;

    explicit EngineControlServer(RuntimeAdapter* adapter, QStringList characterIds,
                                 quint16 port, QObject* parent = nullptr);

    bool start(QString* error = nullptr);
    quint16 port() const;
    qint64 queuedClientOutputBytes() const;
    qint64 outputOverflowCount() const;
    qint64 maximumObservedClientOutputQueueBytes() const;

private slots:
    void acceptConnections();
    void readClient();
    void clientDisconnected();

private:
    struct ResponseWaiter {
        QString requestId;
        QTcpSocket* socket = nullptr;
        QString character;
        QString kind;
    };

    void handleLine(QTcpSocket* socket, const QByteArray& line);
    void handleRequest(QTcpSocket* socket, const QJsonObject& request);
    void send(QTcpSocket* socket, QJsonObject response);
    void sendError(QTcpSocket* socket, const QString& requestId, const QString& message);
    void sendEvent(const QString& event, const QString& character, QJsonObject payload = {});
    bool subscribed(QTcpSocket* socket, const QString& event, const QString& character) const;
    QJsonObject stateObject(const QString& character) const;
    QJsonObject responseObject(const ResponseTransactionResult& result) const;
    void finishResponseTransaction(const QString& character, qint64 transactionId);
    void removeClient(QTcpSocket* socket);

    RuntimeAdapter* adapter_ = nullptr;
    QStringList characterIds_;
    quint16 port_ = 0;
    QTcpServer* server_ = nullptr;
    QHash<QTcpSocket*, QByteArray> inputBuffers_;
    QHash<QTcpSocket*, QSet<QString>> subscriptions_;
    QHash<QTcpSocket*, QSet<QString>> subscriptionCharacters_;
    QHash<QString, QHash<qint64, ResponseWaiter>> responseWaiters_;
    qint64 outputOverflowCount_ = 0;
    qint64 maximumObservedClientOutputQueueBytes_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_ENGINECONTROLSERVER_H
