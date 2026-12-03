#ifndef LNETCLIENT_H
#define LNETCLIENT_H

#include <QByteArray>
#include <QObject>
#include <QSslSocket>
#include <QString>
#include <QStringList>

// LNet chat client: the Lich community's out-of-game chat network.
//
// Scope (user decision 2026-09-14): chat only. Channels, private messages,
// who is online. NOT the player-lookup half (locate/skills/health): those
// answers arrive as packed Ruby objects, which we neither produce nor read.
// When another user asks us for such data we answer "nothing" immediately,
// so their client does not hang, and we reveal nothing.
//
// This is a guest connection to a third-party service (lnet.lichproject.org,
// run by the Lich community). Nothing connects unless the character's
// "Chat: connect to LNet at startup" setting is on or the user types
// .chat connect. Identity on that network is just the character name.
//
// Wire protocol, ported literally from lnet.lic 1.15: TLS to port 7155
// verified against the pinned self-signed root the Lich client embeds;
// one XML element per line each way; server pings, we pong.
class LnetClient : public QObject {
    Q_OBJECT

public:
    explicit LnetClient(QObject* parent = nullptr);

    void setIdentity(const QString& characterName, const QString& game);
    void setPassword(const QString& password) { password_ = password; }
    void setDefaultChannel(const QString& channel) { defaultChannel_ = channel; }

    bool isConnected() const;
    QString lastPrivateFrom() const { return lastPrivateFrom_; }

public slots:
    void connectToNetwork();
    void disconnectFromNetwork();

    void sendChannel(const QString& channel, const QString& message);
    void sendPrivate(const QString& to, const QString& message);
    void tune(const QString& channel);
    void untune(const QString& channel);
    void queryConnected();
    // Reserves this character's name on the network. The server wants the
    // password as a packed Ruby string; we hand-build that one byte
    // pattern (a plain string carries no code, only length and bytes).
    void reservePassword(const QString& password);

signals:
    // A line for the Thoughts window, already in Lich's display form:
    //   [dr]-Name: "message"     [Private]-Name: "message"     [server]: "..."
    void thought(QString line);
    // Status for the story window, without the "[chat]" prefix.
    void status(QString line);

private slots:
    void handleEncrypted();
    void handleReadyRead();
    void handleDisconnected();
    void handleSslErrors(const QList<QSslError>& errors);
    void handleSocketError(QAbstractSocket::SocketError error);

private:
    void sendElement(const QString& xml);
    void handleLine(const QByteArray& line);
    void handleMessage(const QString& type, const QString& from,
                       const QString& to, const QString& channel,
                       const QString& text);
    void handleRequest(const QString& type, const QString& from);
    void handleData(const QString& type, const QString& from,
                    const QString& payload);
    void echoThought(const QString& from, const QString& message,
                     const QString& channel);

    QSslSocket* socket_ = nullptr;
    QByteArray pending_;
    QString characterName_;
    QString game_;
    QString password_;
    QString defaultChannel_;
    QString lastPrivateFrom_;
    bool loggedIn_ = false;
};

#endif // LNETCLIENT_H
