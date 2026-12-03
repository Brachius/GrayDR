#include "captureproxy.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

namespace GrayEngine {

CaptureProxy::CaptureProxy(QObject* parent) : QObject(parent) {
    listener_ = new QTcpServer(this);
    upstream_ = new QTcpSocket(this);
    connect(listener_, &QTcpServer::newConnection, this, &CaptureProxy::acceptClient);
    connect(upstream_, &QTcpSocket::connected, this, &CaptureProxy::upstreamConnected);
    connect(upstream_, &QTcpSocket::readyRead, this, &CaptureProxy::readUpstream);
    connect(upstream_, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error),
            this, &CaptureProxy::upstreamError);
}

bool CaptureProxy::start(const QString& upstreamHost, quint16 upstreamPort,
                         quint16 listenPortValue, const QString& outputPath,
                         const QString& description, QString* error) {
    if (upstreamHost.isEmpty() || upstreamPort == 0 || outputPath.isEmpty()) {
        if (error) *error = QStringLiteral("Upstream host, port, and output path are required.");
        return false;
    }
    capture_.provenance = QStringLiteral("unverified-recorded");
    capture_.sanitized = false;
    capture_.description = description;
    capture_.events.clear();
    outputPath_ = outputPath;
    bytes_ = 0;
    finished_ = false;
    pendingOutbound_.clear();
    if (!listener_->listen(QHostAddress::LocalHost, listenPortValue)) {
        if (error) *error = listener_->errorString();
        return false;
    }
    timer_.start();
    upstream_->connectToHost(upstreamHost, upstreamPort);
    return true;
}

quint16 CaptureProxy::listenPort() const {
    return listener_->serverPort();
}

void CaptureProxy::stop(const QString& reason) {
    finish(true, reason);
}

void CaptureProxy::acceptClient() {
    if (client_) {
        QTcpSocket* extra = listener_->nextPendingConnection();
        extra->disconnectFromHost();
        extra->deleteLater();
        return;
    }
    client_ = listener_->nextPendingConnection();
    connect(client_, &QTcpSocket::readyRead, this, &CaptureProxy::readClient);
    connect(client_, &QTcpSocket::disconnected, this, &CaptureProxy::clientDisconnected);
}

void CaptureProxy::upstreamConnected() {
    if (!pendingOutbound_.isEmpty()) {
        upstream_->write(pendingOutbound_);
        pendingOutbound_.clear();
    }
}

void CaptureProxy::readClient() {
    const QByteArray payload = client_->readAll();
    if (payload.isEmpty()) return;
    record(QStringLiteral("outbound"), payload);
    if (upstream_->state() == QAbstractSocket::ConnectedState) upstream_->write(payload);
    else pendingOutbound_.append(payload);
}

void CaptureProxy::readUpstream() {
    const QByteArray payload = upstream_->readAll();
    if (payload.isEmpty()) return;
    record(QStringLiteral("inbound"), payload);
    if (client_) client_->write(payload);
}

void CaptureProxy::clientDisconnected() {
    finish(true, QStringLiteral("client disconnected"));
}

void CaptureProxy::upstreamError() {
    if (!finished_) finish(false, upstream_->errorString());
}

void CaptureProxy::record(const QString& direction, const QByteArray& payload) {
    CaptureEvent event;
    event.offsetMilliseconds = timer_.elapsed();
    event.direction = direction;
    event.payload = payload;
    capture_.events.append(event);
    bytes_ += payload.size();
}

void CaptureProxy::finish(bool success, const QString& message) {
    if (finished_) return;
    finished_ = true;
    listener_->close();
    if (client_) client_->disconnectFromHost();
    upstream_->disconnectFromHost();
    QString saveError;
    const bool saved = ProtocolReplay::saveCapture(outputPath_, capture_, &saveError);
    emit finished(success && saved, saved ? message : saveError,
                  capture_.events.size(), bytes_);
}

} // namespace GrayEngine
