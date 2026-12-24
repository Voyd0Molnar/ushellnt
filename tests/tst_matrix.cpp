// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The test matrix (docs/test-matrix.md), the part a test can drive: after
// sleep, unlock, a reconnected session, a display change, a scale change,
// a full-screen app and Explorer starting again, every bar is shown at its
// edge on the right screen at its size - or stays hidden when a mode or a
// full-screen app wants it so - and clocks read the time again. What only
// Windows can do (real sleep, RDP, a monitor pulled out) is the manual list
// in the same document.

#include "appbar.h"
#include "testtime.h"
#include "host.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "systemevents.h"
#include "watchdog.h"

#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QRegularExpression>
#include <QScreen>
#include <QSignalSpy>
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
    // Resync settles at once in tests (1.5 s on a real system).
    qputenv("USHELLNT_RESYNC_SETTLE_MS", "50");
    return true;
}();

class TestMatrix : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    Shell *shell() const
    {
        return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
    }
    SystemEvents *events() const { return m_host->systemEvents(); }

    Surface *bar(const QString &plugin, const QString &screen) const
    {
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin && s->screen() && s->screen()->name() == screen)
                return s;
        return nullptr;
    }
    QScreen *screenNamed(const QString &name) const
    {
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name)
                return s;
        return nullptr;
    }
    // Where the bar belongs: its edge of its screen, its plugin's thickness
    // and the overhang the core granted it (a dock's room to magnify).
    static QRect expected(Surface *s)
    {
        const QRect g = s->screen()->geometry();
        const int t = s->rootObject() && s->rootObject()->property("thickness").toInt() > 0
                          ? s->rootObject()->property("thickness").toInt()
                          : 48;
        const int o = s->rootObject() ? qMax(0, s->rootObject()->property("overhangGranted").toInt()) : 0;
        const QString edge = s->config().edge;
        if (edge == QLatin1String("top"))
            return QRect(g.left(), g.top(), g.width(), t + o);
        if (edge == QLatin1String("left"))
            return QRect(g.left(), g.top(), t + o, g.height());
        if (edge == QLatin1String("right"))
            return QRect(g.right() + 1 - t - o, g.top(), t + o, g.height());
        return QRect(g.left(), g.bottom() + 1 - t - o, g.width(), t + o);
    }
    // Knocked off its edge, as an RDP session or a resolution change leaves it.
    static void knockOff(Surface *s) { s->setGeometry(QRect(s->screen()->geometry().topLeft() + QPoint(20, 20), QSize(64, 64))); }

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (!root)
            return nullptr;
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    QQuickItem *clockIn(Surface *s) const
    {
        return find(s->rootObject(), [](QQuickItem *i) {
            return i->metaObject()->indexOfProperty("shortTime") >= 0 && i->metaObject()->indexOfProperty("now") >= 0;
        });
    }

private slots:
    void initTestCase()
    {
        QCOMPARE(QGuiApplication::screens().size(), 2);
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit());
        // A reserving dock at the bottom of every screen (with a clock) and
        // an overlay menu bar at the top of every screen. A plain string:
        // moc reads the word in a raw string literal as Qt's.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": ["
                " { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"screens\": \"all\", \"mode\": \"reserve\","
                "   \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } },"
                " { \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\", \"screens\": \"all\", \"mode\": \"overlay\" } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(m_host->systemEvents());
        QCOMPARE(events()->settle(), 50);
        QTRY_VERIFY_WITH_TIMEOUT(m_host->surfaces().size() == 4, TestTime::ms(5000));
        for (Surface *s : m_host->surfaces())
            QTRY_COMPARE(s->geometry(), expected(s));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Sleep and back: the bars that were knocked off their edges are at
    // them again once the system settled, on the same screens, one per
    // screen; clocks are told at once.
    void sleepAndWake()
    {
        QSignalSpy woke(shell(), &Shell::woke);
        QSignalSpy resync(events(), &SystemEvents::resync);
        for (Surface *s : m_host->surfaces())
            knockOff(s);
        events()->simulate(SystemEvents::Suspending);
        QVERIFY(events()->asleep());
        QTest::qWait(150);
        QCOMPARE(resync.count(), 0); // nothing checked on the way down
        // Windows sends two resumes for one wake (automatic, then the user's)
        // and the unlock follows: the clocks are told once.
        events()->simulate(SystemEvents::Resumed);
        events()->simulate(SystemEvents::Resumed);
        events()->simulate(SystemEvents::Unlocked);
        QVERIFY(!events()->asleep());
        QTRY_COMPARE(woke.count(), 1);
        QCOMPARE(woke.at(0).at(0).toString(), QString("resumed"));
        QTRY_COMPARE(resync.count(), 1);
        QCOMPARE(resync.at(0).at(0).toString(), QString("resumed, unlocked"));
        QTest::qWait(150);
        QCOMPARE(woke.count(), 1);
        QCOMPARE(m_host->surfaces().size(), 4);
        for (Surface *s : m_host->surfaces()) {
            QVERIFY(s->isVisible());
            QTRY_COMPARE(s->geometry(), expected(s));
            QVERIFY(s->appBar()->placedNow());
        }
        QVERIFY(bar("ushellnt.dock", "left") && bar("ushellnt.dock", "right"));
        // Providers all ran: none had to be started again.
        QCOMPARE(m_host->services()->wake(), 0);
    }

    // A burst (unlock, then RDP's display change, then the reconnect) gives
    // one resync naming them all, after the last; a lock alone and a
    // disconnect give none, the time being set only tells the clocks.
    void burstGivesOneResync()
    {
        QSignalSpy resync(events(), &SystemEvents::resync);
        QSignalSpy jumped(events(), &SystemEvents::timeJumped);
        events()->simulate(SystemEvents::Locked);
        events()->simulate(SystemEvents::Disconnected);
        QTest::qWait(150);
        QCOMPARE(resync.count(), 0);
        events()->simulate(SystemEvents::Unlocked);
        events()->simulate(SystemEvents::DisplayChanged);
        events()->simulate(SystemEvents::Connected);
        events()->simulate(SystemEvents::DisplayChanged); // twice: named once
        QTRY_COMPARE(resync.count(), 1);
        QCOMPARE(resync.at(0).at(0).toString(), QString("unlocked, display changed, connected"));
        QTest::qWait(150);
        QCOMPARE(resync.count(), 1);
        QCOMPARE(jumped.count(), 1); // one wake for the burst, named after the unlock
        QCOMPARE(jumped.at(0).at(0).toString(), QString("unlocked"));
        resync.clear();
        events()->simulate(SystemEvents::TimeChanged);
        QCOMPARE(jumped.count(), 2); // the time being set: told every time
        QTest::qWait(150);
        QCOMPARE(resync.count(), 0);
        // After the burst, the next wake is told again.
        events()->simulate(SystemEvents::Unlocked);
        QCOMPARE(jumped.count(), 3);
        QTRY_COMPARE(resync.count(), 1);
    }

    // A clock that slept shows the old minute until its timer fires: on
    // waking it reads the time at once.
    void clockReadsTheTimeOnWake()
    {
        Surface *dock = bar("ushellnt.dock", "left");
        QVERIFY(dock);
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = clockIn(dock)) != nullptr);
        clock->setProperty("now", QDateTime(QDate(2001, 2, 3), QTime(4, 5)));
        QCOMPARE(clock->property("now").toDateTime().date().year(), 2001);
        events()->simulate(SystemEvents::TimeChanged);
        QTRY_COMPARE(clock->property("now").toDateTime().date().year(), QDate::currentDate().year());
        // The same through the command (what `ushellnt msg resync` does).
        clock->setProperty("now", QDateTime(QDate(2001, 2, 3), QTime(4, 5)));
        const QVariantMap r = shell()->command({"resync"});
        QVERIFY2(r.value("ok").toBool(), qPrintable(r.value("output").toString()));
        QVERIFY(r.value("output").toString().startsWith("resynced 4"));
        QTRY_COMPARE(clock->property("now").toDateTime().date().year(), QDate::currentDate().year());
    }

    // A full-screen app on one screen hides that screen's bar only; a
    // resync meanwhile does not show it; when the app closes it comes back
    // placed for the screen as it is now (a game changed the resolution).
    void fullscreenApp()
    {
        Surface *dock = bar("ushellnt.dock", "left");
        Surface *other = bar("ushellnt.dock", "right");
        QVERIFY(dock && other);
        dock->appBar()->notifyFullscreen(true);
        other->appBar()->notifyFullscreen(true, false); // not on its screen
        QVERIFY(!dock->isVisible());
        QVERIFY(dock->fullscreenApp());
        QVERIFY(other->isVisible());
        QVERIFY(!other->fullscreenApp());
        m_host->resync("test");
        QVERIFY(!dock->isVisible());
        knockOff(dock);
        dock->appBar()->notifyFullscreen(false);
        QVERIFY(dock->isVisible());
        QVERIFY(!dock->fullscreenApp());
        QTRY_COMPARE(dock->geometry(), expected(dock));
        // Said twice: nothing changes.
        QSignalSpy changed(dock, &Surface::fullscreenChanged);
        dock->appBar()->notifyFullscreen(false);
        QCOMPARE(changed.count(), 0);
    }

    // Explorer starts again (TaskbarCreated): a bar that held its edge takes
    // it again; one a mode hid stays hidden and gives nothing back to take,
    // also when its thickness changes meanwhile; the mode ending brings it.
    void explorerRestarts()
    {
        Surface *dock = bar("ushellnt.dock", "right");
        Surface *menu = bar("ushellnt.menubar", "right");
        QVERIFY(dock && menu);
        knockOff(menu);
        menu->appBar()->explorerRestarted();
        QTRY_COMPARE(menu->geometry(), expected(menu));
        QVERIFY(menu->appBar()->placedNow());

        dock->setHidden(true); // Cinema
        QVERIFY(!dock->isVisible());
        QVERIFY(!dock->appBar()->placedNow());
        dock->appBar()->explorerRestarted();
        QVERIFY(!dock->isVisible());
        QVERIFY(!dock->appBar()->placedNow());
        dock->appBar()->setThickness(expected(dock).height() + 22);
        QVERIFY(!dock->appBar()->placedNow());
        m_host->resync("test");
        QVERIFY(!dock->isVisible());
        dock->setHidden(false);
        QVERIFY(dock->isVisible());
        QVERIFY(dock->appBar()->placedNow());
        // Its own thickness again (the plugin's), not the one set while hidden.
        dock->resync();
        QTRY_COMPARE(dock->geometry(), expected(dock));
    }

    // The scale changed (100 % → 150 %): the bar places itself again.
    void scaleChange()
    {
        Surface *dock = bar("ushellnt.dock", "left");
        QVERIFY(dock);
        knockOff(dock);
        QEvent e(QEvent::DevicePixelRatioChange);
        QCoreApplication::sendEvent(dock, &e);
        QTRY_COMPARE(dock->geometry(), expected(dock));
    }

    // Qt (or Windows) moves a bar to another screen while its own is still
    // there (the scale differs: left is 1x, right 1.5x): it goes back to its
    // own screen's edge (Surface::home, "each bar stays with the screen it
    // was built for") and follows only that screen's changes; the next
    // resync leaves one bar of each entry per screen.
    void movedToAnotherScreen()
    {
        QScreen *left = screenNamed("left");
        QScreen *right = screenNamed("right");
        QVERIFY(left && right);
        Surface *menu = bar("ushellnt.menubar", "left");
        QVERIFY(menu);
        QCOMPARE(menu->home(), left);
        menu->setScreen(right);
        QTRY_COMPARE(menu->screen(), left);
        QTRY_COMPARE(menu->geometry(), expected(menu));
        knockOff(menu);
        const QRect off = menu->geometry();
        emit right->geometryChanged(right->geometry()); // not its screen
        QTest::qWait(50);
        QCOMPARE(menu->geometry(), off);
        emit left->geometryChanged(left->geometry());
        QTRY_COMPARE(menu->geometry(), expected(menu));

        // One menu bar on each screen after a resync too.
        events()->simulate(SystemEvents::DisplayChanged);
        QTRY_VERIFY(bar("ushellnt.menubar", "left") != nullptr);
        QTRY_VERIFY(bar("ushellnt.menubar", "right") != nullptr);
        int onRight = 0;
        for (Surface *s : m_host->surfaces())
            onRight += s->pluginId() == "ushellnt.menubar" && s->screen() == right;
        QCOMPARE(onRight, 1);
        QCOMPARE(m_host->surfaces().size(), 4);
        for (Surface *s : m_host->surfaces())
            QTRY_COMPARE(s->geometry(), expected(s));
    }

    // Nobody sees the bars (locked, then the displays dark - Windows' own
    // message numbers): Shell.unseen for QML, the providers away; back, it
    // ends, the displays lit give a resync, and the watchdog lets the slow
    // moment after waking be.
    void unseenWhileLockedOrDark()
    {
        constexpr quint32 kPowerBroadcast = 0x0218, kSessionChange = 0x02B1;
        constexpr quintptr kPowerSetting = 0x8013, kLock = 0x7, kUnlock = 0x8;
        // The case before ends with a "display changed" whose resync may still
        // be waiting (its bars were already in place, so nothing waited for
        // it - so on the Windows VM): let it go first, or it joins this one's.
        QTest::qWait(events()->settle() * 4);
        QSignalSpy unseen(shell(), &Shell::unseenChanged);
        QSignalSpy resync(events(), &SystemEvents::resync);
        QVERIFY(!shell()->unseen());
        QVERIFY(!m_host->services()->away());
        QVERIFY(events()->simulateNative(kSessionChange, kLock));
        QVERIFY(shell()->unseen());
        QVERIFY(m_host->services()->away());
        QCOMPARE(unseen.count(), 1);
        QVERIFY(events()->simulateNative(kPowerBroadcast, kPowerSetting, 0)); // dark
        QCOMPARE(unseen.count(), 1);
        QVERIFY(events()->simulateNative(kSessionChange, kUnlock));
        QVERIFY(shell()->unseen()); // still dark
        QVERIFY(m_host->services()->away());
        QVERIFY(m_host->watchdog());
        QVERIFY(m_host->watchdog()->inGrace());
        QVERIFY(events()->simulateNative(kPowerBroadcast, kPowerSetting, 1)); // lit
        QVERIFY(!shell()->unseen());
        QVERIFY(!m_host->services()->away());
        QCOMPARE(unseen.count(), 2);
        QTRY_COMPARE(resync.count(), 1);
        QCOMPARE(resync.at(0).at(0).toString(), QString("unlocked, display on"));
        for (Surface *s : m_host->surfaces())
            QTRY_COMPARE(s->geometry(), expected(s));
    }

    // The clock or the time zone set: QML's Date is told the zone may have
    // changed (no script error for it), and clocks read the time.
    void timeZoneChange()
    {
        QTest::failOnWarning(QRegularExpression("timeZoneUpdated"));
        Surface *dock = bar("ushellnt.dock", "left");
        QVERIFY(dock);
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = clockIn(dock)) != nullptr);
        clock->setProperty("now", QDateTime(QDate(2001, 2, 3), QTime(4, 5)));
        QVERIFY(events()->simulateNative(0x001E, 0)); // WM_TIMECHANGE
        QTRY_COMPARE(clock->property("now").toDateTime().date().year(), QDate::currentDate().year());
    }
};

QTEST_MAIN(TestMatrix)
#include "tst_matrix.moc"
