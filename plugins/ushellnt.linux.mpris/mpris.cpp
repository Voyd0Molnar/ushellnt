// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// media/1 from MPRIS (org.mpris.MediaPlayer2.* on the session bus): every
// player is a session; the current one is the one the user picked, else
// the one playing, else the one that played last. Players come and go with
// their bus names; their properties follow PropertiesChanged, the position
// (which MPRIS does not announce) is read again on Seeked and on every
// change of song or state. Cover art: file: URLs only.

#include <ushellnt/provider.h>

#include "rep_media_1_0_source.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QLoggingCategory>
#include <QRemoteObjectHostBase>
#include <QStandardItemModel>
#include <QUrl>

Q_LOGGING_CATEGORY(lcMpris, "ushellnt.mpris")

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): no real player is started,
// paused, skipped or moved.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

const QString kPrefix = QStringLiteral("org.mpris.MediaPlayer2.");
const QString kPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kRoot = QStringLiteral("org.mpris.MediaPlayer2");
const QString kPlayer = QStringLiteral("org.mpris.MediaPlayer2.Player");
const QString kProps = QStringLiteral("org.freedesktop.DBus.Properties");

struct Player
{
    QString service;   // org.mpris.MediaPlayer2.vlc
    QString owner;     // its unique name (:1.42), what signals come from
    QString identity;  // "VLC media player"
    QString desktop;   // "vlc"
    QVariantMap props; // org.mpris.MediaPlayer2.Player properties
    qint64 positionUs = -1;
    QDateTime positionTime;
    qint64 lastPlaying = 0; // when it last started playing (ms since epoch)
};

// D-Bus maps arrive as QDBusArgument; make them plain.
QVariant plain(const QVariant &v)
{
    if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::MapType) {
            QVariantMap map;
            arg >> map;
            for (auto it = map.begin(); it != map.end(); ++it)
                it.value() = plain(it.value());
            return map;
        }
        if (arg.currentType() == QDBusArgument::ArrayType) {
            QStringList list;
            arg >> list;
            return list;
        }
    }
    if (v.canConvert<QDBusVariant>())
        return plain(v.value<QDBusVariant>().variant());
    if (v.canConvert<QDBusObjectPath>())
        return v.value<QDBusObjectPath>().path();
    return v;
}

class Media : public MediaV1_0SimpleSource
{
    Q_OBJECT

public:
    Media()
    {
        m_sessions.setItemRoleNames({{Qt::UserRole + 1, "sourceAppId"}, {Qt::UserRole + 2, "sourceAppName"},
                                     {Qt::UserRole + 3, "title"}, {Qt::UserRole + 4, "artist"},
                                     {Qt::UserRole + 5, "status"}, {Qt::UserRole + 6, "current"}});
        setSessions(&m_sessions);
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            qCWarning(lcMpris) << "no session bus";
            return;
        }
        bus.connect(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                    QStringLiteral("org.freedesktop.DBus"), QStringLiteral("NameOwnerChanged"), this,
                    SLOT(nameOwnerChanged(QString,QString,QString)));
        bus.connect(QString(), kPath, kProps, QStringLiteral("PropertiesChanged"), this,
                    SLOT(propertiesChanged(QDBusMessage)));
        bus.connect(QString(), kPath, kPlayer, QStringLiteral("Seeked"), this, SLOT(seeked(QDBusMessage)));
        const QStringList names = bus.interface()->registeredServiceNames().value();
        for (const QString &name : names)
            if (name.startsWith(kPrefix))
                add(name);
        publish();
    }

    void play() override { call(QStringLiteral("Play")); }
    void pause() override { call(QStringLiteral("Pause")); }
    void playPause() override { call(QStringLiteral("PlayPause")); }
    void next() override { call(QStringLiteral("Next")); }
    void previous() override { call(QStringLiteral("Previous")); }
    void seek(qint64 positionMs) override
    {
        Player *p = current();
        if (!p || hermetic())
            return;
        const QString track = p->props.value(QStringLiteral("Metadata")).toMap().value(QStringLiteral("mpris:trackid")).toString();
        QDBusMessage m = QDBusMessage::createMethodCall(p->service, kPath, kPlayer, QStringLiteral("SetPosition"));
        m << QVariant::fromValue(QDBusObjectPath(track.isEmpty() ? QStringLiteral("/") : track)) << qint64(positionMs * 1000);
        QDBusConnection::sessionBus().asyncCall(m);
    }
    void selectSession(QString sourceAppId) override
    {
        for (const Player &p : std::as_const(m_players))
            if (p.service == sourceAppId) {
                m_picked = sourceAppId;
                publish();
            }
    }

public Q_SLOTS:
    void nameOwnerChanged(const QString &name, const QString &, const QString &newOwner)
    {
        if (!name.startsWith(kPrefix))
            return;
        m_players.remove(name);
        if (m_picked == name)
            m_picked.clear();
        if (!newOwner.isEmpty())
            add(name);
        publish();
    }
    void propertiesChanged(const QDBusMessage &message)
    {
        const QList<QVariant> args = message.arguments();
        if (args.size() < 2 || args.at(0).toString() != kPlayer)
            return;
        Player *p = byOwner(message.service());
        if (!p)
            return;
        const QVariantMap changed = plain(args.at(1)).toMap();
        const bool songOrState = changed.contains(QStringLiteral("Metadata")) || changed.contains(QStringLiteral("PlaybackStatus"));
        for (auto it = changed.begin(); it != changed.end(); ++it)
            p->props.insert(it.key(), it.value());
        if (changed.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing"))
            p->lastPlaying = QDateTime::currentMSecsSinceEpoch();
        if (songOrState)
            readPosition(p->service);
        publish();
    }
    void seeked(const QDBusMessage &message)
    {
        Player *p = byOwner(message.service());
        if (!p || message.arguments().isEmpty())
            return;
        p->positionUs = message.arguments().at(0).toLongLong();
        p->positionTime = QDateTime::currentDateTimeUtc();
        publish();
    }

private:
    Player *byOwner(const QString &owner)
    {
        for (Player &p : m_players)
            if (p.owner == owner || p.service == owner)
                return &p;
        return nullptr;
    }
    Player *current()
    {
        if (m_players.contains(m_picked))
            return &m_players[m_picked];
        Player *best = nullptr;
        for (Player &p : m_players) {
            const bool playing = p.props.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing");
            const bool bestPlaying = best && best->props.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing");
            if (!best || (playing && !bestPlaying) || (playing == bestPlaying && p.lastPlaying > best->lastPlaying))
                best = &p;
        }
        return best;
    }
    void add(const QString &service)
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        Player p;
        p.service = service;
        p.owner = bus.interface()->serviceOwner(service).value();
        m_players.insert(service, p);
        // Its name and all its player properties, without blocking.
        auto getAll = [this, service](const QString &interface) {
            QDBusMessage m = QDBusMessage::createMethodCall(service, kPath, kProps, QStringLiteral("GetAll"));
            m << interface;
            auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
            connect(watch, &QDBusPendingCallWatcher::finished, this, [this, service, interface](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                QDBusPendingReply<QVariantMap> reply = *w;
                auto it = m_players.find(service);
                if (reply.isError() || it == m_players.end())
                    return;
                const QVariantMap all = plain(QVariant::fromValue(reply.value())).toMap();
                if (interface == kRoot) {
                    it->identity = all.value(QStringLiteral("Identity")).toString();
                    it->desktop = all.value(QStringLiteral("DesktopEntry")).toString();
                } else {
                    for (auto p = all.begin(); p != all.end(); ++p)
                        it->props.insert(p.key(), plain(p.value()));
                    if (it->props.contains(QStringLiteral("Position"))) {
                        it->positionUs = it->props.value(QStringLiteral("Position")).toLongLong();
                        it->positionTime = QDateTime::currentDateTimeUtc();
                    }
                    if (it->props.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing"))
                        it->lastPlaying = QDateTime::currentMSecsSinceEpoch();
                }
                publish();
            });
        };
        getAll(kRoot);
        getAll(kPlayer);
        qCInfo(lcMpris).noquote() << "player" << service;
    }
    void readPosition(const QString &service)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(service, kPath, kProps, QStringLiteral("Get"));
        m << kPlayer << QStringLiteral("Position");
        auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(m), this);
        connect(watch, &QDBusPendingCallWatcher::finished, this, [this, service](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            QDBusPendingReply<QDBusVariant> reply = *w;
            auto it = m_players.find(service);
            if (reply.isError() || it == m_players.end())
                return;
            it->positionUs = reply.value().variant().toLongLong();
            it->positionTime = QDateTime::currentDateTimeUtc();
            publish();
        });
    }
    void call(const QString &method)
    {
        if (hermetic())
            return;
        if (Player *p = current())
            QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(p->service, kPath, kPlayer, method));
    }
    static int statusOf(const Player &p)
    {
        const QString s = p.props.value(QStringLiteral("PlaybackStatus")).toString();
        return s == QLatin1String("Playing") ? Playing : s == QLatin1String("Paused") ? Paused : Stopped;
    }
    static QString nameOf(const Player &p)
    {
        return p.identity.isEmpty() ? p.service.mid(kPrefix.size()) : p.identity;
    }
    void publish()
    {
        Player *p = current();
        setHasSession(p != nullptr);
        m_sessions.clear();
        for (const Player &each : std::as_const(m_players)) {
            const QVariantMap meta = each.props.value(QStringLiteral("Metadata")).toMap();
            auto *item = new QStandardItem;
            item->setData(each.service, Qt::UserRole + 1);
            item->setData(nameOf(each), Qt::UserRole + 2);
            item->setData(meta.value(QStringLiteral("xesam:title")).toString(), Qt::UserRole + 3);
            item->setData(meta.value(QStringLiteral("xesam:artist")).toStringList().join(QStringLiteral(", ")), Qt::UserRole + 4);
            item->setData(statusOf(each), Qt::UserRole + 5);
            item->setData(p && each.service == p->service, Qt::UserRole + 6);
            m_sessions.appendRow(item);
        }
        if (!p) {
            setTitle(QString());
            setArtist(QString());
            setAlbum(QString());
            setArtworkUrl(QUrl());
            setStatus(Stopped);
            setPositionMs(-1);
            setDurationMs(-1);
            setCanPlay(false);
            setCanPause(false);
            setCanNext(false);
            setCanPrevious(false);
            setCanSeek(false);
            return;
        }
        const QVariantMap meta = p->props.value(QStringLiteral("Metadata")).toMap();
        setSourceAppId(p->service);
        setSourceAppName(nameOf(*p));
        setTitle(meta.value(QStringLiteral("xesam:title")).toString());
        setArtist(meta.value(QStringLiteral("xesam:artist")).toStringList().join(QStringLiteral(", ")));
        setAlbum(meta.value(QStringLiteral("xesam:album")).toString());
        const QUrl art(meta.value(QStringLiteral("mpris:artUrl")).toString());
        setArtworkUrl(art.isLocalFile() ? art : QUrl());
        const qint64 length = meta.value(QStringLiteral("mpris:length")).toLongLong();
        setDurationMs(length > 0 ? length / 1000 : -1);
        setStatus(statusOf(*p));
        setPositionMs(p->positionUs >= 0 ? p->positionUs / 1000 : -1);
        setPositionTime(p->positionTime.isValid() ? p->positionTime : QDateTime::currentDateTimeUtc());
        const double rate = p->props.value(QStringLiteral("Rate"), 1.0).toDouble();
        setPlaybackRate(rate > 0 ? rate : 1.0);
        const bool control = p->props.value(QStringLiteral("CanControl"), true).toBool();
        setCanPlay(control && p->props.value(QStringLiteral("CanPlay"), true).toBool());
        setCanPause(control && p->props.value(QStringLiteral("CanPause"), true).toBool());
        setCanNext(control && p->props.value(QStringLiteral("CanGoNext"), false).toBool());
        setCanPrevious(control && p->props.value(QStringLiteral("CanGoPrevious"), false).toBool());
        setCanSeek(control && p->props.value(QStringLiteral("CanSeek"), false).toBool() && length > 0);
    }

    QHash<QString, Player> m_players;
    QString m_picked;
    QStandardItemModel m_sessions;
};

} // namespace

class MprisPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_media = new Media;
        return host->enableRemoting<MediaV1_0SourceAPI>(m_media);
    }
    ~MprisPlugin() override { delete m_media; }

private:
    Media *m_media = nullptr;
};

#include "mpris.moc"
