#ifndef GRAYDR_ENGINE_CAPTUREPROXY_H
#define GRAYDR_ENGINE_CAPTUREPROXY_H

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>

#include "protocolreplay.h"

class QTcpServer;
class QTcpSocket;

namespace GrayEngine {

class CaptureProxy : public QObject {
    Q_OBJECT

public:
    explicit CaptureProxy(QObject* parent = nullptr);

    bool start(const QString& upstreamHost, quint16 upstreamPort, quint16 listenPort,
               const QString& outputPath, const QString& description,
               QString* error = nullptr);
    quint16 listenPort() const;
    void stop(const QString& reason = QStringLiteral("stopped"));

signals:
    void finished(bool success, QString message, int events, qint64 bytes);

private slots:
    void acceptClient();
    void upstreamConnected();
    void readClient();
    void readUpstream();
    void clientDisconnected();
    void upstreamError();

private:
    void record(const QString& direction, const QByteArray& payload);
    void finish(bool success, const QString& message);

    QTcpServer* listener_ = nullptr;
    QTcpSocket* upstream_ = nullptr;
    QTcpSocket* client_ = nullptr;
    QByteArray pendingOutbound_;
    CaptureFile capture_;
    QElapsedTimer timer_;
    QString outputPath_;
    qint64 bytes_ = 0;
    bool finished_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CAPTUREPROXY_H
