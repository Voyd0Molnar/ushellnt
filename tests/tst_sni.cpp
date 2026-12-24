// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The Linux tray provider (StatusNotifierItem) with the tray widget, on a
// private D-Bus of its own (dbus-daemon) where nobody else is the watcher:
// the provider becomes it, a made-up app registers an item, and the widget
// shows its icon (from pixels), tooltip and state; clicks reach the app.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QGuiApplication>
#include <QImage>
#include <QPointer>
#include <QProcess>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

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

struct Pixmap
{
    int width = 0;
    int height = 0;
    QByteArray data;
};
using Pixmaps = QList<Pixmap>;
struct ToolTip
{
    QString icon;
    Pixmaps pixmaps;
    QString title;
    QString text;
};
Q_DECLARE_METATYPE(Pixmap)
Q_DECLARE_METATYPE(ToolTip)
QDBusArgument &operator<<(QDBusArgument &a, const Pixmap &p)
{
    a.beginStructure();
    a << p.width << p.height << p.data;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, Pixmap &p)
{
    a.beginStructure();
    a >> p.width >> p.height >> p.data;
    a.endStructure();
    return a;
}
QDBusArgument &operator<<(QDBusArgument &a, const ToolTip &t)
{
    a.beginStructure();
    a << t.icon << t.pixmaps << t.title << t.text;
    a.endStructure();
    return a;
}
const QDBusArgument &operator>>(const QDBusArgument &a, ToolTip &t)
{
    a.beginStructure();
    a >> t.icon >> t.pixmaps >> t.title >> t.text;
    a.endStructure();
    return a;
}

// A chat app's tray icon: red, "Two new messages", and what it was asked to do.
class FakeItem : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Id READ id)
    Q_PROPERTY(QString Title READ title)
    Q_PROPERTY(QString Status READ status)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(Pixmaps IconPixmap READ iconPixmap)
    Q_PROPERTY(ToolTip ToolTip READ toolTip)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu)

public:
    explicit FakeItem(QObject *parent) : QDBusAbstractAdaptor(parent) {}
    QString state = QStringLiteral("Active");
    QStringList calls;
    QString id() const { return QStringLiteral("fakechat"); }
    QString title() const { return QStringLiteral("Fake Chat"); }
    QString status() const { return state; }
    QString iconName() const { return QString(); }
    bool itemIsMenu() const { return false; }
    Pixmaps iconPixmap() const
    {
        Pixmap p;
        p.width = p.height = 16;
        for (int i = 0; i < 16 * 16; ++i)
            p.data.append("\xff\xe0\x20\x20", 4); // ARGB, network order: red
        return {p};
    }
    ToolTip toolTip() const
    {
        ToolTip t;
        t.title = QStringLiteral("Fake Chat");
        t.text = QStringLiteral("Two <b>new</b> messages");
        return t;
    }

public Q_SLOTS:
    void Activate(int x, int y) { calls << QStringLiteral("Activate %1,%2").arg(x).arg(y); }
    void SecondaryActivate(int, int) { calls << QStringLiteral("SecondaryActivate"); }
    void ContextMenu(int, int) { calls << QStringLiteral("ContextMenu"); }
    void Scroll(int delta, const QString &o) { calls << QStringLiteral("Scroll %1 %2").arg(delta).arg(o); }

Q_SIGNALS:
    void NewStatus(const QString &status);
};

class TestSni : public QObject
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
        qDBusRegisterMetaType<Pixmap>();
        qDBusRegisterMetaType<Pixmaps>();
        qDBusRegisterMetaType<ToolTip>();
        m_daemon.start(QStringLiteral("dbus-daemon"), {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                                        QStringLiteral("--print-address")});
        if (!m_daemon.waitForStarted(TestTime::ms(3000)))
            QSKIP("no dbus-daemon");
        QTRY_VERIFY(m_daemon.canReadLine());
        const QByteArray address = m_daemon.readLine().trimmed();
        m_oldBus = qgetenv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", address);
        qputenv("XDG_CACHE_HOME", m_dir.filePath("cache").toLocal8Bit()); // the provider's icon cache
    }
    void cleanupTestCase()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_oldBus);
        m_daemon.kill();
        m_daemon.waitForFinished(3000);
    }

    void trayShowsTheFakeItem()
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.tray\", \"settings\": { \"showAll\": true } } ] } } ] }");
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
        QTRY_VERIFY_WITH_TIMEOUT(host.services()->allAvailable(), TestTime::ms(15000));
        // The provider became the watcher on this bus.
        QDBusConnection bus = QDBusConnection::connectToBus(QString::fromLocal8Bit(qgetenv("DBUS_SESSION_BUS_ADDRESS")),
                                                            QStringLiteral("fake-chat"));
        QVERIFY(bus.isConnected());
        QTRY_VERIFY(bus.interface()->isServiceRegistered("org.kde.StatusNotifierWatcher"));

        QObject app;
        auto *item = new FakeItem(&app);
        QVERIFY(bus.registerObject(QStringLiteral("/StatusNotifierItem"), &app));
        const QString name = QStringLiteral("org.kde.StatusNotifierItem-4242-1");
        QVERIFY(bus.registerService(name));
        QDBusMessage reg = QDBusMessage::createMethodCall("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                                                          "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem");
        reg << name;
        QCOMPARE(bus.call(reg).type(), QDBusMessage::ReplyMessage);

        // The icon on the bar: from the item's pixels, with its tooltip.
        const QString iconName = "tray:" + name;
        QQuickItem *icon = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((icon = find(left->contentItem(), [&](QQuickItem *i) { return i->objectName() == iconName; })), TestTime::ms(10000));
        QQuickItem *tray = find(left->contentItem(), [](QQuickItem *i) { return i->property("icons").isValid() && i->property("pins").isValid(); });
        QVERIFY(tray);
        const QVariantMap first = tray->property("icons").toList().value(0).toMap();
        QCOMPARE(first.value("tooltip").toString(), QString("Fake Chat\nTwo new messages"));
        QCOMPARE(first.value("appName").toString(), QString("Fake Chat"));
        const QImage png(first.value("iconUrl").toUrl().toLocalFile());
        QVERIFY(!png.isNull());
        QCOMPARE(png.pixelColor(8, 8), QColor(0xe0, 0x20, 0x20));

        // Clicks reach the app.
        QTest::qWait(300);
        const QPoint at = icon->mapToScene(QPointF(icon->width() / 2, icon->height() / 2)).toPoint();
        QTest::mouseClick(left, Qt::LeftButton, {}, at);
        QTRY_VERIFY(!item->calls.isEmpty() && item->calls.last().startsWith("Activate"));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QTest::mouseClick(left, Qt::RightButton, {}, at);
        QTRY_COMPARE(item->calls.last(), QString("ContextMenu"));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QTest::mouseClick(left, Qt::MiddleButton, {}, at);
        QTRY_COMPARE(item->calls.last(), QString("SecondaryActivate"));

        // It wants attention (tray/1.1): a dot on the icon, not blinking.
        item->state = QStringLiteral("NeedsAttention");
        emit item->NewStatus(item->state);
        QTRY_VERIFY(tray->property("icons").toList().value(0).toMap().value("attention").toBool());
        QVERIFY(!tray->property("icons").toList().value(0).toMap().value("blinking").toBool());
        QCOMPARE(tray->property("icons").toList().value(0).toMap().value("appIds").toStringList().value(0),
                 tray->property("icons").toList().value(0).toMap().value("appId").toString());
        const QString dotName = "trayAttention:" + name;
        QTRY_VERIFY(find(left->contentItem(), [&](QQuickItem *i) { return i->objectName() == dotName && i->isVisible(); }));

        // The app goes: so does its icon.
        bus.unregisterService(name);
        QTRY_VERIFY(tray->property("icons").toList().isEmpty());
        QDBusConnection::disconnectFromBus(QStringLiteral("fake-chat"));
    }
};

QTEST_MAIN(TestSni)
#include "tst_sni.moc"
