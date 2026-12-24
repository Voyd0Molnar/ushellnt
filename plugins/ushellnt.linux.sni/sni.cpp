// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// tray/1.0 and 1.1 on Linux: StatusNotifierItem (KDE's tray protocol, also spoken by
// libappindicator, Electron, Qt and GTK apps) on the session bus.
//
// The watcher keeps the list of items. When a desktop already runs one
// (Plasma), this provider registers as a host and reads the list from it;
// when none runs, it becomes org.kde.StatusNotifierWatcher itself, so apps
// can register with it. Each item's properties are read with GetAll and
// again on its New* signals. Icons: a pixmap from the item (ARGB32, network
// byte order) saved as PNG in the cache, else a file for its icon name
// from the item's own theme path or the icon themes (hicolor, the
// desktop's, /usr/share/pixmaps). Clicks become Activate, SecondaryActivate
// (middle), ContextMenu (right) and Scroll. Status NeedsAttention is
// "attention" (1.1: a dot on the icon, as KDE shows its attention icon -
// not "blinking", which is a picture that keeps changing), Passive is
// "hidden". Menus that only exist as dbusmenu (no ContextMenu method) are
// not drawn yet. Balloons do not come this way on Linux: apps send
// notifications to the desktop's own notification service.

#include <ushellnt/provider.h>

#include "rep_tray_1_0_source.h"
#include "rep_tray_1_1_source.h"

#include <QCryptographicHash>
#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QLoggingCategory>
#include <QRemoteObjectHostBase>
#include <QStandardPaths>
#include <QTimer>
#include <QRegularExpression>
#include <QUrl>

Q_LOGGING_CATEGORY(lcSni, "ushellnt.sni")

namespace {

const QString kWatcher = QStringLiteral("org.kde.StatusNotifierWatcher");
const QString kWatcherPath = QStringLiteral("/StatusNotifierWatcher");
const QString kItem = QStringLiteral("org.kde.StatusNotifierItem");
const QString kProps = QStringLiteral("org.freedesktop.DBus.Properties");

// a(iiay): icon pixmaps of several sizes.
struct Pixmap
{
    int width = 0;
    int height = 0;
    QByteArray data;
};
using Pixmaps = QList<Pixmap>;

const QDBusArgument &operator>>(const QDBusArgument &arg, Pixmap &p)
{
    arg.beginStructure();
    arg >> p.width >> p.height >> p.data;
    arg.endStructure();
    return arg;
}
QDBusArgument &operator<<(QDBusArgument &arg, const Pixmap &p)
{
    arg.beginStructure();
    arg << p.width << p.height << p.data;
    arg.endStructure();
    return arg;
}

// (sa(iiay)ss): icon name, pixmaps, title, description.
struct ToolTip
{
    QString icon;
    Pixmaps pixmaps;
    QString title;
    QString text;
};
const QDBusArgument &operator>>(const QDBusArgument &arg, ToolTip &t)
{
    arg.beginStructure();
    arg >> t.icon >> t.pixmaps >> t.title >> t.text;
    arg.endStructure();
    return arg;
}
QDBusArgument &operator<<(QDBusArgument &arg, const ToolTip &t)
{
    arg.beginStructure();
    arg << t.icon << t.pixmaps << t.title << t.text;
    arg.endStructure();
    return arg;
}

} // namespace

Q_DECLARE_METATYPE(Pixmap)
Q_DECLARE_METATYPE(ToolTip)

namespace {

class Tray;

// org.kde.StatusNotifierWatcher, served when the desktop has none.
class WatcherAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")
    Q_PROPERTY(QStringList RegisteredStatusNotifierItems READ items)
    Q_PROPERTY(bool IsStatusNotifierHostRegistered READ hostRegistered)
    Q_PROPERTY(int ProtocolVersion READ protocolVersion)

public:
    WatcherAdaptor(QObject *parent, std::function<void(const QString &)> onItem)
        : QDBusAbstractAdaptor(parent), m_onItem(std::move(onItem))
    {
    }
    QStringList list;
    QStringList items() const { return list; }
    bool hostRegistered() const { return true; }
    int protocolVersion() const { return 0; }

public Q_SLOTS:
    void RegisterStatusNotifierItem(const QString &service, const QDBusMessage &message)
    {
        // "service" is a bus name, or a path on the sender's connection.
        QString full = service;
        if (service.startsWith(QLatin1Char('/')))
            full = message.service() + service;
        if (!list.contains(full)) {
            list.append(full);
            emit StatusNotifierItemRegistered(full);
            m_onItem(full);
        }
    }
    void RegisterStatusNotifierHost(const QString &) {}

Q_SIGNALS:
    void StatusNotifierItemRegistered(const QString &service);
    void StatusNotifierItemUnregistered(const QString &service);
    void StatusNotifierHostRegistered();

private:
    std::function<void(const QString &)> m_onItem;
};

class Tray : public TrayV1_1SimpleSource
{
    Q_OBJECT

public:
    Tray()
    {
        qDBusRegisterMetaType<Pixmap>();
        qDBusRegisterMetaType<Pixmaps>();
        qDBusRegisterMetaType<ToolTip>();
        m_cache = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).absoluteFilePath(QStringLiteral("tray"));
        QDir().mkpath(m_cache);
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            qCWarning(lcSni) << "no session bus";
            return;
        }
        // Items leave with their bus names.
        m_names = new QDBusServiceWatcher(this);
        m_names->setConnection(bus);
        m_names->setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
        connect(m_names, &QDBusServiceWatcher::serviceUnregistered, this, &Tray::nameGone);
        // Any item's change: read it again (path and sender tell which).
        for (const char *signal : {"NewIcon", "NewTitle", "NewStatus", "NewToolTip", "NewAttentionIcon", "NewOverlayIcon"})
            bus.connect(QString(), QString(), kItem, QString::fromLatin1(signal), this, SLOT(itemChanged(QDBusMessage)));

        const QString host = QStringLiteral("org.kde.StatusNotifierHost-%1").arg(QCoreApplication::applicationPid());
        bus.registerService(host);
        if (bus.interface()->isServiceRegistered(kWatcher)) {
            // The desktop's watcher: be a host of it.
            bus.connect(kWatcher, kWatcherPath, kWatcher, QStringLiteral("StatusNotifierItemRegistered"), this,
                        SLOT(added(QString)));
            bus.connect(kWatcher, kWatcherPath, kWatcher, QStringLiteral("StatusNotifierItemUnregistered"), this,
                        SLOT(removed(QString)));
            QDBusMessage reg = QDBusMessage::createMethodCall(kWatcher, kWatcherPath, kWatcher, QStringLiteral("RegisterStatusNotifierHost"));
            reg << host;
            bus.asyncCall(reg);
            QDBusMessage get = QDBusMessage::createMethodCall(kWatcher, kWatcherPath, kProps, QStringLiteral("Get"));
            get << kWatcher << QStringLiteral("RegisteredStatusNotifierItems");
            const QDBusMessage reply = bus.call(get, QDBus::Block, 2000);
            if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
                for (const QString &s : reply.arguments().first().value<QDBusVariant>().variant().toStringList())
                    added(s);
            qCInfo(lcSni) << "host of the desktop's StatusNotifierWatcher";
        } else {
            // None: be the watcher.
            m_watcherObject = new QObject(this);
            m_watcher = new WatcherAdaptor(m_watcherObject, [this](const QString &s) { added(s); });
            bus.registerObject(kWatcherPath, m_watcherObject);
            if (!bus.registerService(kWatcher))
                qCWarning(lcSni) << "cannot own" << kWatcher;
            else
                qCInfo(lcSni) << "is the StatusNotifierWatcher";
        }
        m_publish.setSingleShot(true);
        m_publish.setInterval(50);
        connect(&m_publish, &QTimer::timeout, this, &Tray::publish);
    }

    void activate(QString id, int x, int y) override { call(id, isMenu(id) ? "ContextMenu" : "Activate", x, y); }
    void doubleClick(QString id, int x, int y) override { call(id, "Activate", x, y); }
    void middleClick(QString id, int x, int y) override { call(id, "SecondaryActivate", x, y); }
    void contextMenu(QString id, int x, int y) override { call(id, "ContextMenu", x, y); }
    void wheel(QString id, int delta) override
    {
        auto it = m_items.find(id);
        if (it == m_items.end())
            return;
        QDBusMessage m = QDBusMessage::createMethodCall(it->service, it->path, kItem, QStringLiteral("Scroll"));
        m << delta << QStringLiteral("vertical");
        QDBusConnection::sessionBus().asyncCall(m);
    }
    void hover(QString, bool, int, int) override {}

public Q_SLOTS:
    void added(const QString &full)
    {
        QString service = full, path = QStringLiteral("/StatusNotifierItem");
        const int slash = full.indexOf(QLatin1Char('/'));
        if (slash > 0) {
            service = full.left(slash);
            path = full.mid(slash);
        }
        if (m_items.contains(full))
            return;
        Item item;
        item.service = service;
        item.path = path;
        item.owner = QDBusConnection::sessionBus().interface()->serviceOwner(service).value();
        m_items.insert(full, item);
        m_order.append(full);
        m_names->addWatchedService(service);
        read(full);
    }
    void removed(const QString &full)
    {
        if (m_items.remove(full)) {
            m_order.removeAll(full);
            if (m_watcher) {
                m_watcher->list.removeAll(full);
                emit m_watcher->StatusNotifierItemUnregistered(full);
            }
            m_publish.start();
        }
    }
    void nameGone(const QString &name)
    {
        for (const QString &full : QStringList(m_order))
            if (m_items.value(full).service == name || m_items.value(full).owner == name)
                removed(full);
    }
    void itemChanged(const QDBusMessage &message)
    {
        for (auto it = m_items.begin(); it != m_items.end(); ++it)
            if ((it->owner == message.service() || it->service == message.service()) && it->path == message.path())
                read(it.key());
    }

private:
    struct Item
    {
        QString service, path, owner;
        QVariantMap props;
        QUrl iconUrl;
    };

    bool isMenu(const QString &id) const { return m_items.value(id).props.value(QStringLiteral("ItemIsMenu")).toBool(); }

    void call(const QString &id, const char *method, int x, int y)
    {
        auto it = m_items.find(id);
        if (it == m_items.end())
            return;
        QDBusMessage m = QDBusMessage::createMethodCall(it->service, it->path, kItem, QString::fromLatin1(method));
        m << qMax(0, x) << qMax(0, y);
        QDBusConnection::sessionBus().asyncCall(m);
    }

    void read(const QString &full)
    {
        auto it = m_items.find(full);
        if (it == m_items.end())
            return;
        QDBusMessage m = QDBusMessage::createMethodCall(it->service, it->path, kProps, QStringLiteral("GetAll"));
        m << kItem;
        auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
        connect(watch, &QDBusPendingCallWatcher::finished, this, [this, full](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            QDBusPendingReply<QVariantMap> reply = *w;
            auto it = m_items.find(full);
            if (it == m_items.end() || reply.isError())
                return;
            it->props = reply.value();
            it->iconUrl = iconFor(it->props);
            m_publish.start();
        });
    }

    // The icon: the item's pixmap (largest), else a file for its name.
    QUrl iconFor(const QVariantMap &p) const
    {
        const bool attention = p.value(QStringLiteral("Status")).toString() == QLatin1String("NeedsAttention");
        const QString pixKey = attention ? QStringLiteral("AttentionIconPixmap") : QStringLiteral("IconPixmap");
        const QString nameKey = attention ? QStringLiteral("AttentionIconName") : QStringLiteral("IconName");
        Pixmaps pixmaps;
        const QVariant raw = p.value(pixKey);
        if (raw.canConvert<QDBusArgument>())
            raw.value<QDBusArgument>() >> pixmaps;
        if (pixmaps.isEmpty() && attention && p.value(nameKey).toString().isEmpty()) {
            QVariantMap normal = p; // no attention icon: the normal one
            normal.insert(QStringLiteral("Status"), QStringLiteral("Active"));
            return iconFor(normal);
        }
        if (!pixmaps.isEmpty()) {
            const Pixmap *best = &pixmaps.first();
            for (const Pixmap &px : pixmaps)
                if (px.width * px.height > best->width * best->height)
                    best = &px;
            if (best->width > 0 && best->height > 0 && best->data.size() >= best->width * best->height * 4) {
                // ARGB32 in network byte order.
                QImage image(best->width, best->height, QImage::Format_ARGB32);
                const uchar *d = reinterpret_cast<const uchar *>(best->data.constData());
                for (int y = 0; y < best->height; ++y)
                    for (int x = 0; x < best->width; ++x) {
                        const uchar *px = d + (y * best->width + x) * 4;
                        image.setPixel(x, y, qRgba(px[1], px[2], px[3], px[0]));
                    }
                const QString name = QString::fromLatin1(QCryptographicHash::hash(best->data, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png");
                const QString path = QDir(m_cache).absoluteFilePath(name);
                if (QFile::exists(path) || image.save(path))
                    return QUrl::fromLocalFile(path);
            }
        }
        return fileForName(p.value(nameKey).toString(), p.value(QStringLiteral("IconThemePath")).toString());
    }

    // A file for an icon name: an absolute path, the item's theme path,
    // then the icon themes and /usr/share/pixmaps (largest first).
    static QUrl fileForName(const QString &name, const QString &themePath)
    {
        if (name.isEmpty())
            return QUrl();
        if (QFileInfo(name).isAbsolute() && QFile::exists(name))
            return QUrl::fromLocalFile(name);
        QStringList roots;
        if (!themePath.isEmpty())
            roots << themePath;
        for (const QString &d : QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QStringLiteral("icons"), QStandardPaths::LocateDirectory))
            roots << d;
        roots << QStringLiteral("/usr/share/pixmaps");
        static const QStringList themes = {QStringLiteral("hicolor"), QStringLiteral("breeze"), QStringLiteral("breeze-dark"),
                                           QStringLiteral("Adwaita"), QStringLiteral("Papirus")};
        static const QStringList sizes = {QStringLiteral("scalable"), QStringLiteral("256x256"), QStringLiteral("128x128"),
                                          QStringLiteral("64x64"), QStringLiteral("48x48"), QStringLiteral("32x32"),
                                          QStringLiteral("24x24"), QStringLiteral("22x22"), QStringLiteral("16x16")};
        for (const QString &root : std::as_const(roots)) {
            for (const char *ext : {".svg", ".png"}) {
                const QString direct = QDir(root).absoluteFilePath(name + QLatin1String(ext));
                if (QFile::exists(direct))
                    return QUrl::fromLocalFile(direct);
            }
            for (const QString &theme : themes)
                for (const QString &size : sizes)
                    for (const char *cat : {"apps", "status", "devices", "panel"})
                        for (const char *ext : {".svg", ".png"}) {
                            const QString file = QStringLiteral("%1/%2/%3/%4/%5%6").arg(root, theme, size, QLatin1String(cat), name, QLatin1String(ext));
                            if (QFile::exists(file))
                                return QUrl::fromLocalFile(file);
                        }
        }
        return QUrl();
    }

    void publish()
    {
        QVariantList list;
        for (const QString &full : std::as_const(m_order)) {
            const Item &item = m_items[full];
            const QVariantMap &p = item.props;
            ToolTip tip;
            const QVariant rawTip = p.value(QStringLiteral("ToolTip"));
            if (rawTip.canConvert<QDBusArgument>())
                rawTip.value<QDBusArgument>() >> tip;
            const QString title = p.value(QStringLiteral("Title")).toString();
            const QString id = p.value(QStringLiteral("Id")).toString();
            QString tooltip = tip.title.isEmpty() ? title : tip.title;
            if (!tip.text.isEmpty())
                tooltip += QLatin1Char('\n') + QString(tip.text).remove(QRegularExpression(QStringLiteral("<[^>]*>")));
            const QString status = p.value(QStringLiteral("Status")).toString();
            const QString iconName = p.value(QStringLiteral("IconName")).toString();
            list.append(QVariantMap{{QStringLiteral("iconId"), full},
                                    {QStringLiteral("appId"), id},
                                    {QStringLiteral("appName"), title.isEmpty() ? id : title},
                                    {QStringLiteral("tooltip"), tooltip.isEmpty() ? id : tooltip},
                                    {QStringLiteral("iconUrl"), item.iconUrl},
                                    {QStringLiteral("monochrome"), iconName.endsWith(QLatin1String("-symbolic"))},
                                    {QStringLiteral("blinking"), false},
                                    {QStringLiteral("hidden"), status == QLatin1String("Passive")},
                                    {QStringLiteral("appIds"), QStringList{id}},
                                    {QStringLiteral("attention"), status == QLatin1String("NeedsAttention")}});
        }
        if (list != icons())
            setIcons(list);
    }

    QHash<QString, Item> m_items;
    QStringList m_order;
    QDBusServiceWatcher *m_names = nullptr;
    QObject *m_watcherObject = nullptr;
    WatcherAdaptor *m_watcher = nullptr;
    QString m_cache;
    QTimer m_publish;
};

} // namespace

class SniPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_tray = new Tray;
        return host->enableRemoting<TrayV1_0SourceAPI>(m_tray) && host->enableRemoting<TrayV1_1SourceAPI>(m_tray);
    }
    ~SniPlugin() override { delete m_tray; }

private:
    Tray *m_tray = nullptr;
};

#include "sni.moc"
