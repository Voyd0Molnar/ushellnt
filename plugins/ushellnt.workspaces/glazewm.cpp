// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// GlazeWM 3: a WebSocket on localhost:6123 (USHELLNT_GLAZEWM_PORT for
// tests) taking text commands - "query monitors" (monitors with their
// workspaces and windows), "sub -e all", "command focus --workspace 2",
// "command move --workspace 2" - and answering with JSON. The client is the
// little of RFC 6455 a text conversation on localhost needs: no TLS, no
// extensions. Workspaces come from GlazeWM's config, so there is no create
// or rename here.

#include "backend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>

namespace {

class GlazeWm : public Backend
{
public:
    explicit GlazeWm(QObject *parent) : Backend(parent)
    {
        m_debounce.setSingleShot(true);
        m_debounce.setInterval(30);
        connect(&m_debounce, &QTimer::timeout, this, [this] { send("query monitors"); });
        connect(&m_socket, &QTcpSocket::connected, this, &GlazeWm::handshake);
        connect(&m_socket, &QTcpSocket::readyRead, this, &GlazeWm::onRead);
        connect(&m_socket, &QTcpSocket::disconnected, this, &Backend::gone);
        connect(&m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
            if (e != QAbstractSocket::RemoteHostClosedError)
                emit gone();
        });
        const int port = qEnvironmentVariableIsSet("USHELLNT_GLAZEWM_PORT") ? qEnvironmentVariableIntValue("USHELLNT_GLAZEWM_PORT") : 6123;
        m_socket.connectToHost(QStringLiteral("127.0.0.1"), quint16(port));
    }
    QString name() const override { return QStringLiteral("glazewm"); }
    QStringList features() const override { return {QStringLiteral("moveWindow")}; }
    void switchTo(const QString &id) override { send("command focus --workspace " + id.toUtf8()); }
    void moveActiveWindow(const QString &id) override { send("command move --workspace " + id.toUtf8()); }

private:
    void handshake()
    {
        QByteArray key(16, Qt::Uninitialized);
        for (char &c : key)
            c = char(QRandomGenerator::global()->bounded(256));
        m_socket.write("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Key: " + key.toBase64() + "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    }

    // One masked text frame (a client must mask).
    void send(const QByteArray &text)
    {
        if (!m_open)
            return;
        QByteArray frame;
        frame.append('\x81');
        if (text.size() < 126) {
            frame.append(char(0x80 | text.size()));
        } else {
            frame.append('\xFE' /* 0x80 | 126 */);
            frame.append(char((text.size() >> 8) & 0xFF));
            frame.append(char(text.size() & 0xFF));
        }
        const quint32 mask = QRandomGenerator::global()->generate();
        const char m[4] = {char(mask), char(mask >> 8), char(mask >> 16), char(mask >> 24)};
        frame.append(m, 4);
        for (qsizetype i = 0; i < text.size(); ++i)
            frame.append(char(text[i] ^ m[i % 4]));
        m_socket.write(frame);
    }

    void onRead()
    {
        m_buffer += m_socket.readAll();
        if (!m_open) {
            const qsizetype end = m_buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            if (!m_buffer.startsWith("HTTP/1.1 101")) {
                m_socket.abort();
                emit gone();
                return;
            }
            m_buffer.remove(0, end + 4);
            m_open = true;
            send("sub -e all");
            send("query monitors");
        }
        for (;;) {
            if (m_buffer.size() < 2)
                return;
            const quint8 b0 = quint8(m_buffer[0]), b1 = quint8(m_buffer[1]);
            qsizetype at = 2;
            quint64 length = b1 & 0x7F;
            if (length == 126) {
                if (m_buffer.size() < 4)
                    return;
                length = (quint8(m_buffer[2]) << 8) | quint8(m_buffer[3]);
                at = 4;
            } else if (length == 127) {
                if (m_buffer.size() < 10)
                    return;
                length = 0;
                for (int i = 0; i < 8; ++i)
                    length = (length << 8) | quint8(m_buffer[2 + i]);
                at = 10;
            }
            const bool masked = b1 & 0x80;
            QByteArray mask;
            if (masked) {
                if (m_buffer.size() < at + 4)
                    return;
                mask = m_buffer.mid(at, 4);
                at += 4;
            }
            if (quint64(m_buffer.size() - at) < length)
                return;
            QByteArray payload = m_buffer.mid(at, qsizetype(length));
            m_buffer.remove(0, at + qsizetype(length));
            if (masked)
                for (qsizetype i = 0; i < payload.size(); ++i)
                    payload[i] = char(payload[i] ^ mask[i % 4]);
            const int opcode = b0 & 0x0F;
            if (opcode == 0x8) { // close
                m_socket.disconnectFromHost();
                return;
            }
            if (opcode == 0x9) { // ping: answer with a pong
                QByteArray pong;
                pong.append('\x8A');
                pong.append(char(0x80 | payload.size()));
                pong.append(QByteArray(4, '\0'));
                pong.append(payload);
                m_socket.write(pong);
                continue;
            }
            if (opcode == 0x1 || opcode == 0x0) {
                m_message += payload;
                if (b0 & 0x80) {
                    onMessage(QJsonDocument::fromJson(m_message).object());
                    m_message.clear();
                }
            }
        }
    }

    void onMessage(const QJsonObject &o)
    {
        const QString type = o.value(QStringLiteral("messageType")).toString();
        if (type == QLatin1String("event_subscription")) {
            m_debounce.start();
            return;
        }
        if (o.value(QStringLiteral("clientMessage")).toString() != QLatin1String("query monitors"))
            return;
        QVariantList rows;
        for (const QJsonValue &m : o.value(QStringLiteral("data")).toObject().value(QStringLiteral("monitors")).toArray()) {
            const QJsonObject monitor = m.toObject();
            const QString screen = monitor.value(QStringLiteral("deviceName")).toString();
            int index = 0;
            for (const QJsonValue &w : monitor.value(QStringLiteral("children")).toArray()) {
                const QJsonObject ws = w.toObject();
                if (ws.value(QStringLiteral("type")).toString() != QLatin1String("workspace"))
                    continue;
                const QString name = ws.value(QStringLiteral("name")).toString();
                const QString display = ws.value(QStringLiteral("displayName")).toString();
                const bool shown = ws.value(QStringLiteral("isDisplayed")).toBool();
                rows << workspaceRow(name, display.isEmpty() || display == name ? (name.toInt() > 0 ? QString() : name) : display,
                                     ++index, screen, shown, shown && hasFocus(ws), windows(ws));
            }
        }
        setRows(rows);
    }

    static bool hasFocus(const QJsonObject &node)
    {
        if (node.value(QStringLiteral("hasFocus")).toBool())
            return true;
        for (const QJsonValue &c : node.value(QStringLiteral("children")).toArray())
            if (hasFocus(c.toObject()))
                return true;
        return false;
    }
    static int windows(const QJsonObject &node)
    {
        int n = 0;
        for (const QJsonValue &c : node.value(QStringLiteral("children")).toArray()) {
            const QJsonObject o = c.toObject();
            n += o.value(QStringLiteral("type")).toString() == QLatin1String("window") ? 1 : windows(o);
        }
        return n;
    }

    QTcpSocket m_socket;
    QByteArray m_buffer, m_message;
    bool m_open = false;
    QTimer m_debounce;
};

} // namespace

Backend *makeGlazeWm(QObject *parent)
{
    return new GlazeWm(parent);
}
