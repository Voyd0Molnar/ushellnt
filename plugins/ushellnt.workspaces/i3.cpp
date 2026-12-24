// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// sway and i3: the i3 IPC on $SWAYSOCK / $I3SOCK - "i3-ipc", a 32-bit
// length and type in the machine's byte order, then JSON. One connection
// asks (GET_WORKSPACES, GET_TREE for the windows per workspace,
// RUN_COMMAND), another is subscribed to workspace and window events.

#include "backend.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QQueue>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <cstring>
#include <functional>

namespace {

enum : quint32 { RunCommand = 0, GetWorkspaces = 1, Subscribe = 2, GetTree = 4 };

QByteArray message(quint32 type, const QByteArray &payload)
{
    QByteArray m("i3-ipc");
    const quint32 header[2] = {quint32(payload.size()), type};
    m.append(reinterpret_cast<const char *>(header), sizeof header);
    return m + payload;
}

// Takes whole messages off the front of `buffer`: (type, payload).
bool take(QByteArray &buffer, quint32 *type, QByteArray *payload)
{
    if (buffer.size() < 14)
        return false;
    quint32 header[2];
    std::memcpy(header, buffer.constData() + 6, sizeof header);
    if (buffer.size() < 14 + qsizetype(header[0]))
        return false;
    *type = header[1];
    *payload = buffer.mid(14, header[0]);
    buffer.remove(0, 14 + header[0]);
    return true;
}

QString quoted(const QString &s)
{
    return QLatin1Char('"') + QString(s).replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('"'), QLatin1String("\\\"")) + QLatin1Char('"');
}

// Windows under a node: leaves that hold a window (sway: pid / app_id, i3: window).
int countWindows(const QJsonObject &node)
{
    const QJsonArray nodes = node.value(QStringLiteral("nodes")).toArray();
    const QJsonArray floating = node.value(QStringLiteral("floating_nodes")).toArray();
    if (nodes.isEmpty() && floating.isEmpty())
        return node.contains(QStringLiteral("pid")) || node.value(QStringLiteral("window")).isDouble() ? 1 : 0;
    int n = 0;
    for (const QJsonValue &c : nodes)
        n += countWindows(c.toObject());
    for (const QJsonValue &c : floating)
        n += countWindows(c.toObject());
    return n;
}

void collectWorkspaces(const QJsonObject &node, QHash<QString, int> *windows)
{
    if (node.value(QStringLiteral("type")).toString() == QLatin1String("workspace")) {
        windows->insert(node.value(QStringLiteral("name")).toString(), countWindows(node));
        return;
    }
    for (const QJsonValue &c : node.value(QStringLiteral("nodes")).toArray())
        collectWorkspaces(c.toObject(), windows);
}

class I3 : public Backend
{
public:
    I3(const QString &path, bool sway, QObject *parent) : Backend(parent), m_path(path), m_sway(sway)
    {
        m_debounce.setSingleShot(true);
        m_debounce.setInterval(30);
        connect(&m_debounce, &QTimer::timeout, this, &I3::refresh);
        connect(&m_ask, &QLocalSocket::readyRead, this, &I3::onAnswer);
        connect(&m_events, &QLocalSocket::readyRead, this, &I3::onEvent);
        connect(&m_events, &QLocalSocket::disconnected, this, &Backend::gone);
        connect(&m_events, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
            if (e != QLocalSocket::PeerClosedError)
                emit gone();
        });
        m_ask.connectToServer(m_path);
        m_events.connectToServer(m_path);
        m_events.write(message(Subscribe, R"(["workspace","window","output"])"));
        refresh();
    }
    QString name() const override { return m_sway ? QStringLiteral("sway") : QStringLiteral("i3"); }
    QStringList features() const override
    {
        return {QStringLiteral("create"), QStringLiteral("moveWindow"), QStringLiteral("rename")};
    }
    void switchTo(const QString &id) override { command("workspace --no-auto-back-and-forth " + quoted(id)); }
    void create() override
    {
        // The smallest number not in use.
        QSet<int> used; // "2:web" is number 2
        static const QRegularExpression number(QStringLiteral("^(\\d+)"));
        for (const QVariant &v : rows()) {
            const auto m = number.match(v.toMap().value(QStringLiteral("id")).toString());
            if (m.hasMatch())
                used.insert(m.captured(1).toInt());
        }
        int n = 1;
        while (used.contains(n))
            ++n;
        command(QStringLiteral("workspace number %1").arg(n));
    }
    void moveActiveWindow(const QString &id) override { command("move container to workspace " + quoted(id)); }
    void rename(const QString &id, const QString &name) override
    {
        command("rename workspace " + quoted(id) + " to " + quoted(name.simplified()));
    }

private:
    void ask(quint32 type, const QByteArray &payload, std::function<void(const QByteArray &)> done)
    {
        m_pending.enqueue(done);
        m_ask.write(message(type, payload));
    }
    void command(const QString &c) { ask(RunCommand, c.toUtf8(), {}); }

    void refresh()
    {
        ask(GetTree, {}, [this](const QByteArray &tree) {
            m_windows.clear();
            collectWorkspaces(QJsonDocument::fromJson(tree).object(), &m_windows);
            ask(GetWorkspaces, {}, [this](const QByteArray &list) { build(QJsonDocument::fromJson(list).array()); });
        });
    }

    void build(const QJsonArray &list)
    {
        QHash<QString, int> counter;
        QVariantList rows;
        for (const QJsonValue &v : list) {
            const QJsonObject w = v.toObject();
            const QString name = w.value(QStringLiteral("name")).toString();
            const int num = w.value(QStringLiteral("num")).toInt(-1);
            const QString output = w.value(QStringLiteral("output")).toString();
            rows << workspaceRow(name, num >= 0 && name == QString::number(num) ? QString() : name, ++counter[output], output,
                                 w.value(QStringLiteral("visible")).toBool(), w.value(QStringLiteral("focused")).toBool(),
                                 m_windows.value(name, -1), w.value(QStringLiteral("urgent")).toBool());
        }
        setRows(rows);
    }

    void onAnswer()
    {
        m_askBuffer += m_ask.readAll();
        quint32 type;
        QByteArray payload;
        while (take(m_askBuffer, &type, &payload)) {
            if (m_pending.isEmpty())
                continue;
            const auto done = m_pending.dequeue();
            if (done)
                done(payload);
        }
    }

    void onEvent()
    {
        m_eventBuffer += m_events.readAll();
        quint32 type;
        QByteArray payload;
        while (take(m_eventBuffer, &type, &payload))
            if (type & 0x80000000u)
                m_debounce.start();
    }

    QString m_path;
    bool m_sway;
    QLocalSocket m_ask, m_events;
    QByteArray m_askBuffer, m_eventBuffer;
    QQueue<std::function<void(const QByteArray &)>> m_pending;
    QHash<QString, int> m_windows;
    QTimer m_debounce;
};

} // namespace

Backend *makeI3(QObject *parent)
{
    const QString sway = qEnvironmentVariable("SWAYSOCK");
    if (!sway.isEmpty())
        return new I3(sway, true, parent);
    const QString i3 = qEnvironmentVariable("I3SOCK");
    return i3.isEmpty() ? nullptr : new I3(i3, false, parent);
}
