// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The network widget (ushellnt.widget.network) against the mock network/1
// provider (tests/plugins/test.network): no adapter, no radio and no real
// network is touched. The connection on the bar; the card with the metered
// note, the Wi-Fi list (asked for only while the card is open), joining a
// saved network, the warning before an open one, the Bluetooth switch.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testitems.h"
#include "testtime.h"

#include <QFile>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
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

class TestNetwork : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString logPath() const { return m_dir.filePath("mock.log"); }
    QString log() const
    {
        QFile f(logPath());
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }

    void start()
    {
        qputenv("USHELLNT_MOCK_LOG", logPath().toUtf8()); // the provider process inherits it
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[{ \"plugin\": \"ushellnt.widget.network\" }] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(), qPrintable(m_host->services()->notAvailable()),
                                  TestTime::ms(20000));
    }
    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        return root ? TestItems::findItem(root, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
    }
    QQuickItem *widget()
    {
        return TestItems::findItem(left()->contentItem(), [](QQuickItem *i) { return i->property("openAsked").isValid(); });
    }
    QPoint centre(QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }
    // Still for a moment: the bar may still be placing a widget just shown.
    bool settled(QQuickItem *item)
    {
        QPoint last(-1, -1);
        for (int i = 0; i < 100; ++i) {
            if (item->width() > 0 && item->height() > 0 && centre(item) == last)
                return true;
            last = item->width() > 0 ? centre(item) : QPoint(-1, -1);
            QTest::qWait(50);
        }
        return false;
    }
    static QQuickItem *inCard(QObject *card, const QString &name)
    {
        return find(card->property("contentItem").value<QQuickItem *>(), name);
    }
    static QQuickItem *rowButton(QObject *card, const QString &row)
    {
        return find(inCard(card, row), "wifiButton");
    }
    // The widget clicked: its card open, the list asked for.
    QObject *openCard()
    {
        QQuickItem *w = widget();
        if (!w || !settled(w))
            return nullptr;
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(w));
        QObject *card = TestItems::findChild<QObject *>(w, "networkCard");
        if (card && !QTest::qWaitFor([card] { return card->property("opened").toBool(); }, TestTime::ms(5000)))
            return nullptr;
        return card;
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        QFile::remove(logPath());
        qunsetenv("USHELLNT_MOCK_LOG");
    }

    // On the bar: Wi-Fi bars filled as the signal says, no strike, no "!";
    // the tooltip names the network and says it is metered. Nothing scanned.
    void stateShown()
    {
        start();
        QTRY_VERIFY(widget() && widget()->isVisible());
        QQuickItem *w = widget();
        QTRY_COMPARE(w->property("tip").toString(), QString("Home: Connected, metered"));
        QQuickItem *glyph = find(w, "networkGlyph");
        QVERIFY(glyph);
        QVERIFY(!glyph->property("wired").toBool());
        QCOMPARE(glyph->property("bars").toInt(), 4); // 4 of Windows' 5 bars
        QVERIFY(!find(w, "networkStrike")->isVisible());
        QVERIFY(!find(w, "networkLimited")->isVisible());
        QVERIFY(!log().contains("watchNetworks")); // the list is asked for only by the open card
    }

    // The card: the connection with its metered note, the list (asked for on
    // opening, let go on closing), joining a saved network, a warning before
    // an open one, the Bluetooth switch.
    void quickSettings()
    {
        start();
        QTRY_VERIFY(widget() && widget()->isVisible());
        QObject *card = openCard();
        QVERIFY(card);
        QTRY_VERIFY(log().contains("watchNetworks on\n"));

        // State and metered.
        QTRY_VERIFY(inCard(card, "networkStatus"));
        QCOMPARE(inCard(card, "networkStatus")->property("text").toString(), QString("Home"));
        QCOMPARE(inCard(card, "networkState")->property("text").toString(), QString("Connected"));
        QVERIFY(inCard(card, "networkMetered")->isVisible());

        // The list, the connected one first.
        for (const char *ssid : {"Home", "Cafe", "Office", "Neighbour"})
            QTRY_VERIFY2(inCard(card, QString("wifi:") + ssid), ssid);
        QCOMPARE(rowButton(card, "wifi:Home")->property("text").toString(), QString("Disconnect"));
        QCOMPARE(rowButton(card, "wifi:Office")->property("text").toString(), QString("Connect"));
        // Their buttons one under another, not each where its name ends.
        const auto rightEdge = [&](const char *row) {
            QQuickItem *b = rowButton(card, row);
            return qRound(b->mapToScene(QPointF(b->width(), 0)).x());
        };
        for (const char *row : {"wifi:Cafe", "wifi:Office", "wifi:Neighbour"})
            QTRY_COMPARE(rightEdge(row), rightEdge("wifi:Home"));

        // A saved network: joined at once.
        QMetaObject::invokeMethod(rowButton(card, "wifi:Office"), "clicked");
        QTRY_VERIFY(log().contains("connectWifi Office\n"));
        QTRY_COMPARE(inCard(card, "networkStatus")->property("text").toString(), QString("Office"));
        QTRY_COMPARE(rowButton(card, "wifi:Office")->property("text").toString(), QString("Disconnect"));

        // An open network: a warning first, joined only on the second press.
        QTRY_VERIFY(rowButton(card, "wifi:Cafe")->property("enabled").toBool());
        QMetaObject::invokeMethod(rowButton(card, "wifi:Cafe"), "clicked");
        QTRY_COMPARE(rowButton(card, "wifi:Cafe")->property("text").toString(), QString("Connect anyway"));
        QVERIFY(find(inCard(card, "wifi:Cafe"), "detail")->property("text").toString().startsWith("Open network:"));
        QTest::qWait(200);
        QVERIFY(!log().contains("connectWifi Cafe"));
        QMetaObject::invokeMethod(rowButton(card, "wifi:Cafe"), "clicked");
        QTRY_VERIFY(log().contains("connectWifi Cafe\n"));

        // Bluetooth: off, switched on through the provider.
        QQuickItem *bluetooth = inCard(card, "bluetoothSwitch");
        QVERIFY(bluetooth && bluetooth->isVisible());
        QVERIFY(!bluetooth->property("checked").toBool());
        QVERIFY(inCard(card, "wifiSwitch")->property("checked").toBool());
        bluetooth->setProperty("checked", true); // as a click leaves it
        QMetaObject::invokeMethod(bluetooth, "toggled");
        QTRY_VERIFY(log().contains("setRadio bluetooth on\n"));
        QTRY_VERIFY(bluetooth->property("checked").toBool()); // the provider's answer, bound again

        // Closed: the list let go.
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(log().contains("watchNetworks off\n"));
    }
};

QTEST_MAIN(TestNetwork)
#include "tst_network.moc"
