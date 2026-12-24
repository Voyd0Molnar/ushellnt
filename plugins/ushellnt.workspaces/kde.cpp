// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// KDE Plasma: KWin's org.kde.KWin.VirtualDesktopManager at
// /VirtualDesktopManager on the session bus - "desktops" (a(uss):
// position, id, name), "current" (writable), createDesktop, setDesktopName,
// and signals on every change. Desktops span every screen; the windows on
// each are not told.

#include "backend.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QTimer>

namespace {

struct KDesktop
{
    uint position = 0;
    QString id, name;
};

const QDBusArgument &operator>>(const QDBusArgument &a, KDesktop &d)
{
    a.beginStructure();
    a >> d.position >> d.id >> d.name;
    a.endStructure();
    return a;
}

QDBusArgument &operator<<(QDBusArgument &a, const KDesktop &d)
{
    a.beginStructure();
    a << d.position << d.id << d.name;
    a.endStructure();
    return a;
}

} // namespace

Q_DECLARE_METATYPE(KDesktop)

namespace {

const QString Service = QStringLiteral("org.kde.KWin");
const QString Path = QStringLiteral("/VirtualDesktopManager");
const QString Interface = QStringLiteral("org.kde.KWin.VirtualDesktopManager");

class Kde : public Backend
{
    Q_OBJECT
public:
    explicit Kde(QObject *parent) : Backend(parent)
    {
        qDBusRegisterMetaType<KDesktop>();
        qDBusRegisterMetaType<QList<KDesktop>>();
        m_debounce.setSingleShot(true);
        m_debounce.setInterval(30);
        connect(&m_debounce, &QTimer::timeout, this, &Kde::refresh);
        auto bus = QDBusConnection::sessionBus();
        for (const char *signal : {"currentChanged", "countChanged", "desktopCreated", "desktopRemoved", "desktopDataChanged"})
            bus.connect(Service, Path, Interface, QLatin1String(signal), this, SLOT(changed()));
        refresh();
    }
    QString name() const override { return QStringLiteral("kde"); }
    QStringList features() const override { return {QStringLiteral("create"), QStringLiteral("rename")}; }
    void switchTo(const QString &id) override
    {
        QDBusMessage m = QDBusMessage::createMethodCall(Service, Path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Set"));
        m << Interface << QStringLiteral("current") << QVariant::fromValue(QDBusVariant(id));
        QDBusConnection::sessionBus().asyncCall(m);
    }
    void create() override
    {
        QDBusMessage m = QDBusMessage::createMethodCall(Service, Path, Interface, QStringLiteral("createDesktop"));
        m << uint(rows().size()) << QString();
        m_showLast = true; // once it is in the list
        QDBusConnection::sessionBus().asyncCall(m);
    }
    void rename(const QString &id, const QString &name) override
    {
        QDBusMessage m = QDBusMessage::createMethodCall(Service, Path, Interface, QStringLiteral("setDesktopName"));
        m << id << name.simplified();
        QDBusConnection::sessionBus().asyncCall(m);
    }

private slots:
    void changed() { m_debounce.start(); }

private:
    void refresh()
    {
        QDBusMessage m = QDBusMessage::createMethodCall(Service, Path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"));
        m << Interface;
        auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
        connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
            w->deleteLater();
            QDBusPendingReply<QVariantMap> reply = *w;
            if (reply.isError()) {
                emit gone();
                return;
            }
            const QVariantMap props = reply.value();
            const QString current = props.value(QStringLiteral("current")).toString();
            QList<KDesktop> desktops;
            props.value(QStringLiteral("desktops")).value<QDBusArgument>() >> desktops;
            std::sort(desktops.begin(), desktops.end(), [](const KDesktop &a, const KDesktop &b) { return a.position < b.position; });
            QVariantList rows;
            for (int i = 0; i < desktops.size(); ++i) {
                const KDesktop &d = desktops[i];
                // KWin names new desktops "Desktop 3": that is no name of the user's.
                const bool generic = d.name == QStringLiteral("Desktop %1").arg(i + 1);
                rows << workspaceRow(d.id, generic ? QString() : d.name, i + 1, QString(), d.id == current, d.id == current, -1);
            }
            const bool grew = rows.size() > this->rows().size() && !this->rows().isEmpty();
            setRows(rows);
            if (m_showLast && grew && !desktops.isEmpty()) {
                m_showLast = false;
                switchTo(desktops.last().id);
            }
        });
    }

    QTimer m_debounce;
    bool m_showLast = false;
};

} // namespace

Backend *makeKde(QObject *parent)
{
    auto *iface = QDBusConnection::sessionBus().interface();
    if (!iface || !iface->isServiceRegistered(Service))
        return nullptr;
    return new Kde(parent);
}

#include "kde.moc"
