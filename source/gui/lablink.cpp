#include "lablink.h"

#include "commandline.h"
#include "mainwindow.h"
#include "sessionlaunchdialog.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>

LabLink::LabLink(SessionLaunchDialog* launcher, quint16 port,
                 QObject* parent)
    : QObject(parent), launcher_(launcher), port_(port) {
    server_ = new QTcpServer(this);
    connect(server_, &QTcpServer::newConnection, this,
            &LabLink::acceptConnections);
}

bool LabLink::start(QString* error) {
    if (!server_->listen(QHostAddress::LocalHost, port_)) {
        if (error) *error = server_->errorString();
        return false;
    }
    return true;
}

void LabLink::acceptConnections() {
    while (QTcpSocket* socket = server_->nextPendingConnection()) {
        buffers_.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, &LabLink::readClient);
        connect(socket, &QTcpSocket::disconnected, socket,
                &QObject::deleteLater);
        connect(socket, &QObject::destroyed, this,
                [this, socket]() { buffers_.remove(socket); });
    }
}

void LabLink::readClient() {
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    if (!socket) return;
    QByteArray& buffer = buffers_[socket];
    buffer.append(socket->readAll());
    int newline = -1;
    while ((newline = buffer.indexOf('\n')) >= 0) {
        const QByteArray line = buffer.left(newline).trimmed();
        buffer.remove(0, newline + 1);
        if (!line.isEmpty()) handleLine(socket, line);
    }
}

void LabLink::handleLine(QTcpSocket* socket, const QByteArray& line) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        QJsonObject response;
        response.insert(QStringLiteral("ok"), false);
        response.insert(QStringLiteral("error"),
                        QStringLiteral("invalid JSON: %1")
                            .arg(parseError.errorString()));
        send(socket, response);
        return;
    }
    send(socket, handleRequest(document.object()));
}

QJsonObject LabLink::handleRequest(const QJsonObject& request) {
    QJsonObject response;
    const QString op = request.value(QStringLiteral("op")).toString();
    const QString character =
        request.value(QStringLiteral("character")).toString();

    if (op == QStringLiteral("list")) {
        QJsonArray characters;
        for (const QString& id : launcher_->savedCharacterIds()) {
            QJsonObject entry;
            entry.insert(QStringLiteral("character"), id);
            entry.insert(QStringLiteral("running"),
                         launcher_->characterRunning(id));
            characters.append(entry);
        }
        response.insert(QStringLiteral("ok"), true);
        response.insert(QStringLiteral("characters"), characters);
        return response;
    }

    if (op == QStringLiteral("launch")) {
        if (character.isEmpty()) {
            response.insert(QStringLiteral("ok"), false);
            response.insert(QStringLiteral("error"),
                            QStringLiteral("launch requires character"));
            return response;
        }
        if (launcher_->characterRunning(character)) {
            response.insert(QStringLiteral("ok"), true);
            response.insert(QStringLiteral("status"),
                            QStringLiteral("already running"));
            return response;
        }
        if (!launcher_->savedCharacterIds().contains(character)) {
            response.insert(QStringLiteral("ok"), false);
            response.insert(QStringLiteral("error"),
                            QStringLiteral("no saved session for %1")
                                .arg(character));
            return response;
        }
        launcher_->launchCharacter(character);
        response.insert(QStringLiteral("ok"), true);
        response.insert(QStringLiteral("status"), QStringLiteral("queued"));
        return response;
    }

    if (op == QStringLiteral("command")) {
        MainWindow* window = launcher_->windowForCharacter(character);
        if (!window) {
            response.insert(QStringLiteral("ok"), false);
            response.insert(QStringLiteral("error"),
                            QStringLiteral("%1 is not running")
                                .arg(character));
            return response;
        }
        const QString text = request.value(QStringLiteral("text")).toString();
        // The exact typed path: echo into the game window plus engine
        // routing (aliases, the .script prefix, input claims).
        window->getCommandLine()->writeCommand(text);
        response.insert(QStringLiteral("ok"), true);
        return response;
    }

    if (op == QStringLiteral("close")) {
        MainWindow* window = launcher_->windowForCharacter(character);
        if (!window) {
            response.insert(QStringLiteral("ok"), false);
            response.insert(QStringLiteral("error"),
                            QStringLiteral("%1 is not running")
                                .arg(character));
            return response;
        }
        window->forceCloseWindow();
        response.insert(QStringLiteral("ok"), true);
        return response;
    }

    response.insert(QStringLiteral("ok"), false);
    response.insert(QStringLiteral("error"),
                    QStringLiteral("unknown op: %1").arg(op));
    return response;
}

void LabLink::send(QTcpSocket* socket, QJsonObject response) {
    socket->write(QJsonDocument(response).toJson(QJsonDocument::Compact));
    socket->write("\n");
    socket->flush();
}
