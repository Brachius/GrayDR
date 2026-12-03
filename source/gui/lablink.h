#ifndef LABLINK_H
#define LABLINK_H

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

class SessionLaunchDialog;

// Localhost remote-control port for the self-serve VISIBLE test rig:
// an assistant (or any local tool) can launch saved characters and
// feed command-line input while every session remains a real on-screen
// GrayDR window the user can watch — the visible-window testing rule
// made executable. Listens only when GRAYDR_LAB_PORT is set (the lab
// launcher sets it; retail runs never listen) and only on 127.0.0.1.
//
// Newline-delimited JSON requests:
//   {"op":"list"}                                  saved + running state
//   {"op":"launch","character":"Braxa"}            queue a visible login
//   {"op":"command","character":"Braxa","text":".buffs"}
//       exactly as if typed into that window's command line
//   {"op":"close","character":"Braxa"}             close that window
// Replies: {"ok":true,...} or {"ok":false,"error":"..."}.
// Output is NOT streamed back: the always-on session transcripts in
// logs\sessions\ are the capture.
class LabLink : public QObject {
    Q_OBJECT

public:
    LabLink(SessionLaunchDialog* launcher, quint16 port,
            QObject* parent = nullptr);

    bool start(QString* error = nullptr);

private slots:
    void acceptConnections();
    void readClient();

private:
    void handleLine(QTcpSocket* socket, const QByteArray& line);
    QJsonObject handleRequest(const QJsonObject& request);
    void send(QTcpSocket* socket, QJsonObject response);

    SessionLaunchDialog* launcher_ = nullptr;
    quint16 port_ = 0;
    QTcpServer* server_ = nullptr;
    QHash<QTcpSocket*, QByteArray> buffers_;
};

#endif // LABLINK_H
