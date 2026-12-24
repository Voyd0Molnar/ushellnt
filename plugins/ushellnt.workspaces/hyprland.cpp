// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Hyprland: $XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket.sock
// takes one request per connection ("j/workspaces", "j/monitors",
// "j/clients", "dispatch …") and answers until it closes; .socket2.sock
// streams "event>>data" lines. Special workspaces (scratchpads) are left
// out. Older Hyprland kept the folder in /tmp/hypr.

#include "backend.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSet>
#include <QTimer>

#include <functional>

namespace {

QString hyprDir()
{
    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (sig.isEmpty())
        return {};
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    for (const QString &base : {runtime + QStringLiteral("/hypr/"), QStringLiteral("/tmp/hypr/")})
        if (!runtime.isEmpty() || base.startsWith(QLatin1String("/tmp")))
            if (QFileInfo::exists(base + sig + QStringLiteral("/.socket.sock")))
                return base + sig;
    return {};
}

class Hyprland : public Backend
{
public:
    Hyprland(const QString &dir, QObject *parent) : Backend(parent), m_dir(dir)
    {
        m_debounce.setSingleShot(true);
        m_debounce.setInterval(30);
        connect(&m_debounce, &QTimer::timeout, this, &Hyprland::refresh);
        connect(&m_events, &QLocalSocket::readyRead, this, &Hyprland::onEvents);
        connect(&m_events, &QLocalSocket::disconnected, this, &Backend::gone);
        connect(&m_events, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
            if (e != QLocalSocket::PeerClosedError)
                emit gone();
        });
        m_events.connectToServer(m_dir + QStringLiteral("/.socket2.sock"));
        refresh();
    }
    QString name() const override { return QStringLiteral("hyprland"); }
    QStringList features() const override
    {
        return {QStringLiteral("create"), QStringLiteral("moveWindow"), QStringLiteral("rename")};
    }
    void switchTo(const QString &id) override { request("dispatch workspace " + target(id)); }
    void create() override { request(QStringLiteral("dispatch workspace emptym")); }
    void moveActiveWindow(const QString &id) override { request("dispatch movetoworkspacesilent " + target(id)); }
    void rename(const QString &id, const QString &name) override
    {
        request("dispatch renameworkspace " + id + ' ' + name.simplified());
    }

private:
    // A numbered workspace by its number, a named one (a negative id) by name.
    QString target(const QString &id) const
    {
        if (id.toInt() > 0)
            return id;
        for (const QVariant &v : rows())
            if (v.toMap().value(QStringLiteral("id")).toString() == id)
                return "name:" + v.toMap().value(QStringLiteral("name")).toString();
        return id;
    }

    void request(const QString &command, std::function<void(const QByteArray &)> done = {})
    {
        auto *s = new QLocalSocket(this);
        auto *answer = new QByteArray;
        connect(s, &QLocalSocket::connected, s, [s, command] { s->write(command.toUtf8()); });
        connect(s, &QLocalSocket::readyRead, s, [s, answer] { answer->append(s->readAll()); });
        connect(s, &QLocalSocket::disconnected, s, [s, answer, done] {
            answer->append(s->readAll());
            if (done)
                done(*answer);
            delete answer;
            s->deleteLater();
        });
        connect(s, &QLocalSocket::errorOccurred, s, [s](QLocalSocket::LocalSocketError e) {
            if (e != QLocalSocket::PeerClosedError)
                s->abort();
        });
        s->connectToServer(m_dir + QStringLiteral("/.socket.sock"));
    }

    void refresh()
    {
        request(QStringLiteral("j/monitors"), [this](const QByteArray &monitors) {
            request(QStringLiteral("j/workspaces"), [this, monitors](const QByteArray &workspaces) {
                build(QJsonDocument::fromJson(monitors).array(), QJsonDocument::fromJson(workspaces).array());
            });
        });
    }

    void build(const QJsonArray &monitors, const QJsonArray &workspaces)
    {
        QHash<QString, int> shownOn; // monitor -> its workspace id
        QString focusedMonitor;
        for (const QJsonValue &m : monitors) {
            const QJsonObject o = m.toObject();
            shownOn.insert(o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("activeWorkspace")).toObject().value(QStringLiteral("id")).toInt());
            if (o.value(QStringLiteral("focused")).toBool())
                focusedMonitor = o.value(QStringLiteral("name")).toString();
        }
        QList<QJsonObject> list;
        for (const QJsonValue &w : workspaces)
            if (!w.toObject().value(QStringLiteral("name")).toString().startsWith(QLatin1String("special")))
                list << w.toObject();
        // Per monitor, numbered ones by number, then the named ones.
        std::stable_sort(list.begin(), list.end(), [](const QJsonObject &a, const QJsonObject &b) {
            const int ia = a.value(QStringLiteral("id")).toInt(), ib = b.value(QStringLiteral("id")).toInt();
            if ((ia > 0) != (ib > 0))
                return ia > 0;
            return ia > 0 ? ia < ib : ia > ib;
        });
        QHash<QString, int> counter;
        QVariantList rows;
        for (const QJsonObject &w : list) {
            const int id = w.value(QStringLiteral("id")).toInt();
            const QString monitor = w.value(QStringLiteral("monitor")).toString();
            const bool shown = shownOn.value(monitor) == id;
            const bool focused = shown && monitor == focusedMonitor;
            if (shown)
                m_urgent.remove(id);
            const QString name = w.value(QStringLiteral("name")).toString();
            rows << workspaceRow(QString::number(id), name == QString::number(id) ? QString() : name, ++counter[monitor],
                                 monitor, shown, focused, w.value(QStringLiteral("windows")).toInt(), m_urgent.contains(id));
        }
        setRows(rows);
    }

    void onEvents()
    {
        while (m_events.canReadLine()) {
            const QByteArray line = m_events.readLine().trimmed();
            const QByteArray event = line.left(line.indexOf(">>"));
            if (event == "urgent") {
                const QByteArray address = "0x" + line.mid(line.indexOf(">>") + 2);
                request(QStringLiteral("j/clients"), [this, address](const QByteArray &clients) {
                    for (const QJsonValue &c : QJsonDocument::fromJson(clients).array())
                        if (c.toObject().value(QStringLiteral("address")).toString().toLatin1() == address)
                            m_urgent.insert(c.toObject().value(QStringLiteral("workspace")).toObject().value(QStringLiteral("id")).toInt());
                    m_debounce.start();
                });
                continue;
            }
            static const QSet<QByteArray> wanted{"workspace", "workspacev2", "focusedmon", "createworkspace",
                                                 "createworkspacev2", "destroyworkspace", "destroyworkspacev2",
                                                 "moveworkspace", "moveworkspacev2", "renameworkspace",
                                                 "openwindow", "closewindow", "movewindow", "movewindowv2", "monitoradded",
                                                 "monitorremoved"};
            if (wanted.contains(event))
                m_debounce.start();
        }
    }

    QString m_dir;
    QLocalSocket m_events;
    QTimer m_debounce;
    QSet<int> m_urgent;
};

} // namespace

Backend *makeHyprland(QObject *parent)
{
    const QString dir = hyprDir();
    return dir.isEmpty() ? nullptr : new Hyprland(dir, parent);
}
