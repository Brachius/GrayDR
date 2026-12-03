#include "lnetclient.h"

#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QTime>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

namespace {

const char* const kHost = "lnet.lichproject.org";
const quint16 kPort = 7155;
const int kMaximumLineBytes = 64 * 1024;
const int kMaximumMessageChars = 1024;

// The root the Lich client pins (lnet.lic 1.15 line 295): CN=RootCA,
// O="Matt Lowe", valid 2024-06-05 to 2044-05-31. A self-signed community
// root, so it is trusted explicitly here and nowhere else.
const char* const kPinnedRootPem =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDoDCCAoigAwIBAgIUYwhIyTlqWaEd5mYGXoQQoC+ndKcwDQYJKoZIhvcNAQEL\n"
    "BQAwYTELMAkGA1UEBhMCVVMxETAPBgNVBAgMCElsbGlub2lzMRIwEAYDVQQKDAlN\n"
    "YXR0IExvd2UxDzANBgNVBAMMBlJvb3RDQTEaMBgGCSqGSIb3DQEJARYLbWF0dEBp\n"
    "bzQudXMwHhcNMjQwNjA1MTM1NzUxWhcNNDQwNTMxMTM1NzUxWjBhMQswCQYDVQQG\n"
    "EwJVUzERMA8GA1UECAwISWxsaW5vaXMxEjAQBgNVBAoMCU1hdHQgTG93ZTEPMA0G\n"
    "A1UEAwwGUm9vdENBMRowGAYJKoZIhvcNAQkBFgttYXR0QGlvNC51czCCASIwDQYJ\n"
    "KoZIhvcNAQEBBQADggEPADCCAQoCggEBAJwhGfQgwI1h4vlqAqaR152AlewjJMlL\n"
    "yoqtjoS9Cyri23SY7c6v0rwhoOXuoV1D2d9InmmE2CgLL3Bn2sNa/kWFjkyedUca\n"
    "vd8JrtGQzEkVH83CIPiKFCWLE5SXLvqCVx7Jz/pBBL1s173p69kOy0REYAV/OAdj\n"
    "ioCXK6tHqYG70xvLIJGiTrExGeOttMw2S+86y4bSxj2i35IscaBTepPv7BWH8JtZ\n"
    "yN4Xv9DBr/99sWSarlzUW6+FTcNqdJLP5W5a508VLJnevmlisswlazKiYNriCQvZ\n"
    "snmPJrYFYMxe9JIKl1CA8MiUKUx8AUt39KzxkgZrq40VxIrpdxrnUKUCAwEAAaNQ\n"
    "ME4wHQYDVR0OBBYEFJxuCVGIbPP3LO6GAHAViOCKZ4HIMB8GA1UdIwQYMBaAFJxu\n"
    "CVGIbPP3LO6GAHAViOCKZ4HIMAwGA1UdEwQFMAMBAf8wDQYJKoZIhvcNAQELBQAD\n"
    "ggEBAGKn0vYx9Ta5+/X1WRUuADuie6JuNMHUxzYtxwEba/m5lA4nE5f2yoO6Y/Y3\n"
    "LZDX2Y9kWt+7pGQ2SKOT79gNcnOSc3SGYWkX48J6C1hihhjD3AfD0hb1mgvlJuij\n"
    "zNnZ7vczOF8AcvBeu8ww5eIrkN6TTshjICg71/deVo9HvjhiCGK0XvL+WL6EQwLe\n"
    "6/nVVFrPfd0sRZZ5OTJR5nM1kA71oChUw9mHCyrAc3zYyW37k+p8ADRFfON8th8M\n"
    "1Blel1SpgqlQ22WpYoHbUCSjGt6JKC/HrSHdKBezTuRahOSfqwncAE77Dz4FJaQ5\n"
    "WD2mk3SZbB2ytAHUDEy3xr697EI=\n"
    "-----END CERTIFICATE-----\n";

// --- Ruby Marshal, the smallest possible corner of it -----------------
// The server speaks Marshal for structured payloads. We touch exactly
// three shapes and refuse everything else: nil (our answer to any data
// request), a short plain string (password reservation), and an array of
// short plain strings (the "who is online" reply). No object graphs, no
// user classes, nothing executable: these are bytes with a length prefix.

QByteArray marshalNil() {
    return QByteArray("\x04\x08" "0", 3);
}

// Marshal small positive ints: 0 -> 0x00, 1..122 -> byte value+5.
bool marshalSmallLength(int value, char* out) {
    if (value == 0) { *out = 0; return true; }
    if (value < 1 || value > 122) return false;
    *out = static_cast<char>(value + 5);
    return true;
}

bool readSmallLength(const QByteArray& bytes, int* pos, int* out) {
    if (*pos >= bytes.size()) return false;
    const unsigned char b = static_cast<unsigned char>(bytes.at(*pos));
    if (b == 0) { *out = 0; ++*pos; return true; }
    if (b < 6 || b > 127) return false;
    *out = b - 5;
    ++*pos;
    return true;
}

QByteArray marshalString(const QString& text) {
    const QByteArray utf8 = text.toUtf8();
    char length = 0;
    if (!marshalSmallLength(utf8.size(), &length)) return QByteArray();
    QByteArray out("\x04\x08" "I\"", 4);
    out.append(length);
    out.append(utf8);
    out.append("\x06:\x06" "ET", 5);  // one ivar: :E => true (UTF-8)
    return out;
}

// Reads one Marshal string in either form the server can emit:
//   I"<len><bytes><n>( :<len>sym | ;<link> )( T | F | "<len><bytes> | @<link> )
//   "<len><bytes>                                  (no ivars)
// From the second string onward Marshal writes symbol links (;) and object
// links (@) instead of repeating what it already wrote, so a strict
// ":\x06ET" match would reject every "who" reply with two or more names.
bool readMarshalString(const QByteArray& bytes, int* pos, QString* out) {
    if (*pos >= bytes.size()) return false;
    bool hasIvars = false;
    if (bytes.at(*pos) == 'I') { hasIvars = true; ++*pos; }
    if (*pos >= bytes.size() || bytes.at(*pos) != '"') return false;
    ++*pos;
    int length = 0;
    if (!readSmallLength(bytes, pos, &length)) return false;
    if (*pos + length > bytes.size()) return false;
    *out = QString::fromUtf8(bytes.constData() + *pos, length);
    *pos += length;
    if (!hasIvars) return true;
    int ivars = 0;
    if (!readSmallLength(bytes, pos, &ivars)) return false;
    for (int index = 0; index < ivars; ++index) {
        if (*pos >= bytes.size()) return false;
        const char kind = bytes.at(*pos);
        ++*pos;
        int skip = 0;
        if (kind == ':') {
            if (!readSmallLength(bytes, pos, &skip)) return false;
            *pos += skip;
        } else if (kind == ';') {
            if (!readSmallLength(bytes, pos, &skip)) return false;
        } else {
            return false;
        }
        if (*pos >= bytes.size()) return false;
        const char value = bytes.at(*pos);
        ++*pos;
        if (value == 'T' || value == 'F') continue;
        if (value == '"') {
            if (!readSmallLength(bytes, pos, &skip)) return false;
            *pos += skip;
        } else if (value == '@') {
            if (!readSmallLength(bytes, pos, &skip)) return false;
        } else {
            return false;
        }
    }
    return *pos <= bytes.size();
}

bool unmarshalStringArray(const QByteArray& bytes, QStringList* out) {
    out->clear();
    if (bytes.size() < 4 || bytes.at(0) != 4 || bytes.at(1) != 8 ||
            bytes.at(2) != '[')
        return false;
    int pos = 3;
    int count = 0;
    if (!readSmallLength(bytes, &pos, &count)) return false;
    for (int index = 0; index < count; ++index) {
        QString item;
        if (!readMarshalString(bytes, &pos, &item)) return false;
        out->append(item);
    }
    return pos == bytes.size();
}

QString xmlElement(const QString& name,
                   const QList<QPair<QString, QString>>& attributes,
                   const QString& text = QString()) {
    QString out;
    QXmlStreamWriter writer(&out);
    writer.writeStartElement(name);
    for (const auto& attribute : attributes)
        writer.writeAttribute(attribute.first, attribute.second);
    if (!text.isEmpty()) writer.writeCharacters(text);
    writer.writeEndElement();
    return out;
}

QString clampMessage(const QString& text) {
    QString clean = text;
    clean.replace(QLatin1Char('\r'), QLatin1Char(' '));
    clean.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return clean.left(kMaximumMessageChars);
}

} // namespace

LnetClient::LnetClient(QObject* parent) : QObject(parent) {
    socket_ = new QSslSocket(this);
    connect(socket_, &QSslSocket::encrypted, this, &LnetClient::handleEncrypted);
    connect(socket_, &QSslSocket::readyRead, this, &LnetClient::handleReadyRead);
    connect(socket_, &QSslSocket::disconnected, this, &LnetClient::handleDisconnected);
    connect(socket_, QOverload<const QList<QSslError>&>::of(&QSslSocket::sslErrors),
            this, &LnetClient::handleSslErrors);
    connect(socket_, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),
            this, &LnetClient::handleSocketError);
}

void LnetClient::setIdentity(const QString& characterName, const QString& game) {
    characterName_ = characterName.trimmed();
    game_ = game.trimmed();
}

bool LnetClient::isConnected() const {
    return loggedIn_ && socket_->state() == QAbstractSocket::ConnectedState;
}

void LnetClient::connectToNetwork() {
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        emit status(QStringLiteral("already connected or connecting"));
        return;
    }
    if (characterName_.isEmpty()) {
        emit status(QStringLiteral("no character name yet; try again once logged in"));
        return;
    }
    if (!QSslSocket::supportsSsl()) {
        emit status(QStringLiteral("SSL is not available in this build; cannot reach LNet"));
        return;
    }
    const QList<QSslCertificate> roots = QSslCertificate::fromData(
            QByteArray(kPinnedRootPem), QSsl::Pem);
    if (roots.isEmpty()) {
        emit status(QStringLiteral("pinned LNet root certificate failed to load"));
        return;
    }
    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    configuration.setCaCertificates(roots);
    configuration.setPeerVerifyMode(QSslSocket::VerifyPeer);
    configuration.setProtocol(QSsl::TlsV1_2OrLater);
    socket_->setSslConfiguration(configuration);
    pending_.clear();
    loggedIn_ = false;
    emit status(QStringLiteral("connecting to %1 as %2...")
                    .arg(QLatin1String(kHost), characterName_));
    // The server presents its leaf certificate as CN=LichNet with no SAN
    // (probed 2026-09-14), so the name check is against that, not the host
    // we dial; the chain is still verified against the pinned root.
    socket_->setPeerVerifyName(QStringLiteral("LichNet"));
    socket_->connectToHostEncrypted(QLatin1String(kHost), kPort);
}

void LnetClient::disconnectFromNetwork() {
    if (socket_->state() == QAbstractSocket::UnconnectedState) {
        emit status(QStringLiteral("not connected"));
        return;
    }
    loggedIn_ = false;
    socket_->disconnectFromHost();
}

void LnetClient::handleEncrypted() {
    QList<QPair<QString, QString>> attributes = {
        {QStringLiteral("name"), characterName_},
        {QStringLiteral("game"), game_},
        {QStringLiteral("client"), QStringLiteral("1.15")},
        // The version Lich itself reports (lib/version.rb, 5.21.0 on this
        // machine). Live 2026-09-15: sending "GrayDR" here got the login
        // accepted and the socket closed a moment later.
        {QStringLiteral("lich"), QStringLiteral("5.21.0")},
    };
    if (!password_.isEmpty())
        attributes.append({QStringLiteral("password"), password_});
    sendElement(xmlElement(QStringLiteral("login"), attributes));
    loggedIn_ = true;
    emit status(QStringLiteral("connected as %1:%2").arg(game_, characterName_));
    // No automatic tune: Lich never tunes on login, the server places you
    // in its default channels itself (lnet.lic only tunes on ;tune).
}

void LnetClient::handleDisconnected() {
    const bool wasIn = loggedIn_;
    loggedIn_ = false;
    pending_.clear();
    if (wasIn) emit status(QStringLiteral("disconnected from LNet"));
}

void LnetClient::handleSslErrors(const QList<QSslError>& errors) {
    // Never ignore. A certificate that does not chain to the pinned root
    // is exactly the case the pin exists for.
    QStringList reasons;
    for (const QSslError& error : errors) reasons << error.errorString();
    emit status(QStringLiteral("LNet certificate rejected: %1")
                    .arg(reasons.join(QStringLiteral("; "))));
}

void LnetClient::handleSocketError(QAbstractSocket::SocketError error) {
    Q_UNUSED(error)
    emit status(QStringLiteral("LNet connection error: %1")
                    .arg(socket_->errorString()));
}

void LnetClient::sendElement(const QString& xml) {
    if (socket_->state() != QAbstractSocket::ConnectedState) return;
    socket_->write(xml.toUtf8());
    socket_->write("\n", 1);
}

void LnetClient::sendChannel(const QString& channel, const QString& message) {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    const QString text = clampMessage(message);
    if (text.trimmed().isEmpty()) return;
    sendElement(xmlElement(QStringLiteral("message"),
        {{QStringLiteral("type"), QStringLiteral("channel")},
         {QStringLiteral("channel"), channel}}, text));
}

void LnetClient::sendPrivate(const QString& to, const QString& message) {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    const QString text = clampMessage(message);
    if (to.trimmed().isEmpty() || text.trimmed().isEmpty()) return;
    sendElement(xmlElement(QStringLiteral("message"),
        {{QStringLiteral("type"), QStringLiteral("private")},
         {QStringLiteral("to"), to.trimmed()}}, text));
}

void LnetClient::tune(const QString& channel) {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    sendElement(xmlElement(QStringLiteral("tune"),
                           {{QStringLiteral("channel"), channel.trimmed()}}));
}

void LnetClient::untune(const QString& channel) {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    sendElement(xmlElement(QStringLiteral("untune"),
                           {{QStringLiteral("channel"), channel.trimmed()}}));
}

void LnetClient::queryConnected() {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    sendElement(xmlElement(QStringLiteral("query"),
                           {{QStringLiteral("type"), QStringLiteral("connected")}}));
}

void LnetClient::reservePassword(const QString& password) {
    if (!isConnected()) { emit status(QStringLiteral("not connected")); return; }
    const QByteArray packed = marshalString(password.trimmed());
    if (packed.isEmpty()) {
        emit status(QStringLiteral("password must be 1 to 122 characters"));
        return;
    }
    sendElement(xmlElement(QStringLiteral("data"),
        {{QStringLiteral("type"), QStringLiteral("newpassword")}},
        QString::fromLatin1(packed.toBase64())));
    emit status(QStringLiteral("password reserved on LNet for this name"));
}

void LnetClient::handleReadyRead() {
    pending_.append(socket_->readAll());
    if (pending_.size() > kMaximumLineBytes) {
        emit status(QStringLiteral("LNet sent an oversized line; disconnecting"));
        pending_.clear();
        socket_->abort();
        return;
    }
    int newline = -1;
    while ((newline = pending_.indexOf('\n')) >= 0) {
        const QByteArray line = pending_.left(newline).trimmed();
        pending_.remove(0, newline + 1);
        if (!line.isEmpty()) handleLine(line);
    }
}

void LnetClient::handleLine(const QByteArray& line) {
    QXmlStreamReader reader(line);
    if (!reader.readNextStartElement()) return;
    const QString name = reader.name().toString();
    const QXmlStreamAttributes attributes = reader.attributes();
    const QString type = attributes.value(QStringLiteral("type")).toString();
    const QString from = attributes.value(QStringLiteral("from")).toString();
    const QString to = attributes.value(QStringLiteral("to")).toString();
    const QString channel = attributes.value(QStringLiteral("channel")).toString();
    const QString text = reader.readElementText(QXmlStreamReader::IncludeChildElements);

    if (name == QLatin1String("ping")) {
        sendElement(QStringLiteral("<pong/>"));
    } else if (name == QLatin1String("message")) {
        handleMessage(type, from, to, channel, text);
    } else if (name == QLatin1String("request")) {
        handleRequest(type, from);
    } else if (name == QLatin1String("data")) {
        handleData(type, from, text);
    }
    // Anything else (admin, moderation, unknown) is ignored on purpose.
}

void LnetClient::handleMessage(const QString& type, const QString& from,
                               const QString& to, const QString& channel,
                               const QString& text) {
    if (type == QLatin1String("greeting")) {
        emit status(text);
    } else if (type == QLatin1String("server")) {
        echoThought(QStringLiteral("[server]"), text, QString());
        emit status(QStringLiteral("server: %1").arg(text));
    } else if (type == QLatin1String("private") && !from.isEmpty()) {
        lastPrivateFrom_ = from;
        echoThought(from, text, QStringLiteral("Private"));
    } else if (type == QLatin1String("privateto") && !to.isEmpty()) {
        echoThought(to, text, QStringLiteral("PrivateTo"));
    } else if (type == QLatin1String("channel") && !from.isEmpty() &&
               !channel.isEmpty()) {
        echoThought(from, text, channel);
    }
}

void LnetClient::handleRequest(const QString& type, const QString& from) {
    // Someone asked where we are, or for skills, health, spells. Chat-only
    // scope: answer nil straight away so their client does not wait 8 s,
    // and tell them nothing.
    if (type.isEmpty() || from.isEmpty()) return;
    sendElement(xmlElement(QStringLiteral("data"),
        {{QStringLiteral("type"), type}, {QStringLiteral("to"), from}},
        QString::fromLatin1(marshalNil().toBase64())));
}

void LnetClient::handleData(const QString& type, const QString& from,
                            const QString& payload) {
    if (type != QLatin1String("connected") || from != QLatin1String("server"))
        return;  // only the who-is-online reply is decoded
    QStringList names;
    if (!unmarshalStringArray(QByteArray::fromBase64(payload.toLatin1()), &names)) {
        emit status(QStringLiteral("who: reply was not in a form this client reads"));
        return;
    }
    QStringList ours;
    QStringList others;
    for (const QString& entry : names) {
        if (entry.startsWith(game_ + QLatin1Char(':'))) ours << entry.mid(game_.size() + 1);
        else others << entry;
    }
    ours.sort(Qt::CaseInsensitive);
    emit status(QStringLiteral("%1 online in %2: %3")
                    .arg(ours.size()).arg(game_, ours.join(QStringLiteral(", "))));
    if (!others.isEmpty())
        emit status(QStringLiteral("%1 online in other games").arg(others.size()));
}

// Lich's echo_thought, verbatim in shape:  [channel]-From: "message"
// with no channel prefix for [server]. The time suffix mirrors what the
// parser adds to every other Thoughts line.
void LnetClient::echoThought(const QString& from, const QString& message,
                             const QString& channel) {
    QString prefix;
    if (from != QLatin1String("[server]") && !channel.isEmpty())
        prefix = QStringLiteral("[%1]-").arg(channel);
    const QString line = QStringLiteral("%1%2: \"%3\"")
            .arg(prefix, from, message).toHtmlEscaped();
    emit thought(line + QStringLiteral(" <span class=\"body\">[%1]</span>")
                            .arg(QTime::currentTime().toString(QStringLiteral("h:mm ap"))));
}
