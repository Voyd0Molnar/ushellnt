// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The MPRIS provider with the Now Playing widget, against a made-up player
// on a private D-Bus of its own (dbus-daemon): never the user's session bus,
// so a test never pauses the user's music.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QProcess>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

// A player as MPRIS describes it: two songs, play / pause / next.
class FakePlayer : public QObject
{
    Q_OBJECT
public:
    QString status = QStringLiteral("Playing");
    int song = 0;
    QDBusConnection bus;
    explicit FakePlayer(const QDBusConnection &connection) : bus(connection) {}

    QVariantMap metadata() const
    {
        static const char *titles[] = {"Fake song", "Other song"};
        return {{QStringLiteral("mpris:trackid"), QVariant::fromValue(QDBusObjectPath(QStringLiteral("/track/%1").arg(song)))},
                {QStringLiteral("xesam:title"), QString::fromLatin1(titles[song])},
                {QStringLiteral("xesam:artist"), QStringList{QStringLiteral("Fake Band")}},
                {QStringLiteral("xesam:album"), QStringLiteral("Fake Album")},
                {QStringLiteral("mpris:length"), qlonglong(180000000)}};
    }
    void changed(const QVariantMap &properties)
    {
        QDBusMessage signal = QDBusMessage::createSignal(QStringLiteral("/org/mpris/MediaPlayer2"),
                                                         QStringLiteral("org.freedesktop.DBus.Properties"),
                                                         QStringLiteral("PropertiesChanged"));
        signal << QStringLiteral("org.mpris.MediaPlayer2.Player") << properties << QStringList();
        bus.send(signal);
    }
};

class RootAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
public:
    explicit RootAdaptor(QObject *parent) : QDBusAbstractAdaptor(parent) {}
    QString identity() const { return QStringLiteral("Fake Player"); }
    QString desktopEntry() const { return QStringLiteral("fake"); }
};

class PlayerAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(bool CanGoNext READ yes)
    Q_PROPERTY(bool CanGoPrevious READ yes)
    Q_PROPERTY(bool CanPlay READ yes)
    Q_PROPERTY(bool CanPause READ yes)
    Q_PROPERTY(bool CanSeek READ yes)
    Q_PROPERTY(bool CanControl READ yes)
public:
    PlayerAdaptor(FakePlayer *player) : QDBusAbstractAdaptor(player), m_player(player) {}
    QString playbackStatus() const { return m_player->status; }
    QVariantMap metadata() const { return m_player->metadata(); }
    qlonglong position() const { return 42000000; } // 0:42
    bool yes() const { return true; }

public Q_SLOTS:
    void PlayPause()
    {
        m_player->status = m_player->status == QLatin1String("Playing") ? QStringLiteral("Paused") : QStringLiteral("Playing");
        m_player->changed({{QStringLiteral("PlaybackStatus"), m_player->status}});
    }
    void Play() { m_player->status = QStringLiteral("Playing"); m_player->changed({{QStringLiteral("PlaybackStatus"), m_player->status}}); }
    void Pause() { m_player->status = QStringLiteral("Paused"); m_player->changed({{QStringLiteral("PlaybackStatus"), m_player->status}}); }
    void Next()
    {
        m_player->song = 1 - m_player->song;
        m_player->changed({{QStringLiteral("Metadata"), m_player->metadata()}});
    }
    void Previous() { Next(); }

private:
    FakePlayer *m_player;
};

class TestMpris : public QObject
{
    Q_OBJECT

    QProcess m_daemon;
    QTemporaryDir m_dir;
    QByteArray m_oldBus;

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_daemon.start(QStringLiteral("dbus-daemon"), {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                                        QStringLiteral("--print-address")});
        if (!m_daemon.waitForStarted(TestTime::ms(3000)))
            QSKIP("no dbus-daemon");
        QTRY_VERIFY(m_daemon.canReadLine());
        const QByteArray address = m_daemon.readLine().trimmed();
        QVERIFY(!address.isEmpty());
        m_oldBus = qgetenv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", address); // the provider process gets this bus
    }
    void cleanupTestCase()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_oldBus);
        m_daemon.kill();
        m_daemon.waitForFinished(3000);
    }

    void nowPlayingFollowsTheFakePlayer()
    {
        QDBusConnection bus = QDBusConnection::connectToBus(QString::fromLocal8Bit(qgetenv("DBUS_SESSION_BUS_ADDRESS")),
                                                            QStringLiteral("fake-player"));
        QVERIFY(bus.isConnected());
        FakePlayer player(bus);
        new RootAdaptor(&player);
        new PlayerAdaptor(&player);
        QVERIFY(bus.registerObject(QStringLiteral("/org/mpris/MediaPlayer2"), &player));
        QVERIFY(bus.registerService(QStringLiteral("org.mpris.MediaPlayer2.fake")));

        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.nowplaying\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"}; // the real provider, no mock
        o.layoutPath = f.fileName();
        Host host(o);
        QString error;
        QVERIFY2(host.start(&error), qPrintable(error));
        Surface *left = nullptr;
        for (Surface *s : host.surfaces())
            if (s->screen()->name() == "left")
                left = s;
        QVERIFY(left);
        QQuickItem *widget = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((widget = find(left->contentItem(), [](QQuickItem *i) { return i->property("playing").isValid(); }))
                                     && widget->property("ready").toBool(), TestTime::ms(15000));
        QTRY_COMPARE(widget->property("title").toString(), QString("Fake song"));
        QCOMPARE(widget->property("artist").toString(), QString("Fake Band"));
        QVERIFY(widget->property("playing").toBool());
        QTRY_VERIFY(widget->property("position").toDouble() >= 42000);
        QVERIFY(widget->property("tip").toString().endsWith("Fake Player"));

        // The widget's play / pause and the card's next button.
        QObject *playPause = find(widget, [](QQuickItem *i) { return i->objectName() == "playPause"; });
        QVERIFY(playPause);
        QMetaObject::invokeMethod(playPause, "clicked");
        QTRY_VERIFY(!widget->property("playing").toBool());
        QCOMPARE(player.status, QString("Paused"));
        QObject *card = TestItems::findChild<QObject *>(widget, "nowPlayingCard");
        QVERIFY(card);
        // The card is built on its first opening (or a prewarm): built here.
        QVERIFY(QMetaObject::invokeMethod(card, "make", Q_ARG(QVariant, QVariant(false))));
        QTRY_VERIFY(TestItems::findChild<QObject *>(card, "next"));
        QObject *next = TestItems::findChild<QObject *>(card, "next");
        QVERIFY(next);
        QTRY_VERIFY(next->property("enabled").toBool());
        QMetaObject::invokeMethod(next, "clicked");
        QTRY_COMPARE(widget->property("title").toString(), QString("Other song"));

        // The player goes away: nothing is playing.
        bus.unregisterService(QStringLiteral("org.mpris.MediaPlayer2.fake"));
        QTRY_VERIFY(!widget->property("ready").toBool());
        QDBusConnection::disconnectFromBus(QStringLiteral("fake-player"));
    }
};

QTEST_MAIN(TestMpris)
#include "tst_mpris.moc"
