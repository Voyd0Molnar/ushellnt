// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Modes that give everything back: Cinema and Game on a running shell. The
// system's own settings (power plan, staying awake) only in a dry run
// (USHELLNT_MODES_DRYRUN): this machine's are never touched.

#include "host.h"
#include "modes.h"
#include "noactivate.h"
#include "notices.h"
#include "shell.h"
#include "serviceregistry.h"
#include "surface.h"
#include "theme.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScopeGuard>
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

// The plans the provider names: Windows' own GUIDs, power-profiles-daemon's names.
#ifdef Q_OS_WIN
static const QString kBalanced = QStringLiteral("381b4222-f694-41f0-9685-ff5bb260df2e");
static const QString kPerformance = QStringLiteral("8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c");
static const char *const kBalancedName = "Balanced";
static const char *const kPerformanceName = "High performance";
#else
static const QString kBalanced = QStringLiteral("balanced");
static const QString kPerformance = QStringLiteral("performance");
static const char *const kBalancedName = "balanced";
static const char *const kPerformanceName = "performance";
#endif

class TestModes : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString log() const { return m_dir.filePath("system.log"); }
    QString power() const { return m_dir.filePath("system.log.power"); }
    static QString read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
    }
    static void write(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    // `pollers`: the dock also carries a widget that polls (tests/pollers)
    // and the system monitor (sysstats/1, which takes setInterest).
    void start(bool withMenuBar, bool pollers = false)
    {
        delete m_host;
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        QByteArray layout = "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" }";
        if (pollers)
            layout += ", { \"plugin\": \"test.poller\" }, { \"plugin\": \"ushellnt.widget.sysmon\" }";
        layout += " ] } }";
        if (withMenuBar)
            layout += ", { \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\" }";
        layout += " ] }";
        write(m_dir.filePath("layout.json"), layout);
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes", TEST_SOURCE "/tests/pollers"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTest::qWait(200);
    }
    int docksShown()
    {
        int n = 0;
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == "ushellnt.dock" && s->isVisible())
                ++n;
        return n;
    }
    QQuickView *pill()
    {
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *v = qobject_cast<QQuickView *>(w); v && v->rootObject() && v->rootObject()->objectName() == "modePill")
                return v;
        return nullptr;
    }
    static QQuickItem *findItem(QQuickItem *in, const QString &name)
    {
        if (!in)
            return nullptr;
        if (in->objectName() == name)
            return in;
        for (QQuickItem *child : in->childItems())
            if (QQuickItem *found = findItem(child, name))
                return found;
        return nullptr;
    }
    // The first test.poller widget on any bar.
    QQuickItem *poller()
    {
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(w))
                if (QQuickItem *found = findItem(q->contentItem(), QStringLiteral("poller")))
                    return found;
        return nullptr;
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_MODES_DRYRUN", log().toLocal8Bit());
        write(power(), kBalanced.toUtf8());
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Cinema: the docks go (both screens) and a pill says how to end it;
    // ending puts them back and takes the pill away.
    void cinemaHidesTheDocks()
    {
        start(false);
        QTRY_COMPARE(docksShown(), 2);
        QCOMPARE(msg({"mode", "cinema"}).section('\n', 0, 0), QString("cinema"));
        QTRY_COMPARE(docksShown(), 0);
        QTRY_VERIFY(pill());
        QVERIFY(read(log()).endsWith("awake on"));
        QVERIFY(msg({"mode"}).contains("Docks: shown → hidden"));
        QVERIFY(msg({"mode"}).contains("do not disturb")); // says what it could not do

        QCOMPARE(msg({"mode", "off"}), QString("off"));
        QTRY_COMPARE(docksShown(), 2);
        QTRY_VERIFY(!pill());
        QVERIFY(read(log()).endsWith("awake off"));
    }
    // The pill shows when a mode starts - in a game, a presentation: the
    // window that had the keyboard keeps it.
    void pillLeavesTheKeyboard()
    {
        start(false);
        QTRY_COMPARE(docksShown(), 2);
        QQuickWindow app; // the user's own window
        app.setTitle("an app");
        app.resize(200, 100);
        app.show();
        app.requestActivate();
        QTRY_VERIFY(app.isActive());
        msg({"mode", "cinema"});
        QTRY_COMPARE(docksShown(), 0);
        QTRY_VERIFY(pill());
        QVERIFY(NoActivate::refuses(pill()));
        QVERIFY(pill()->flags() & Qt::WindowDoesNotAcceptFocus);
        QTest::qWait(TestTime::ms(200)); // a platform's activation arrives queued
        QTRY_COMPARE(QGuiApplication::focusWindow(), static_cast<QWindow *>(&app));
        msg({"mode", "off"});
        QTRY_COMPARE(docksShown(), 2);
        QTRY_VERIFY(!pill());
    }
    // With a menu bar it stays (the mode can be ended from it): no pill.
    void cinemaKeepsTheMenuBar()
    {
        start(true);
        QTRY_COMPARE(docksShown(), 2);
        msg({"mode", "cinema"});
        QTRY_COMPARE(docksShown(), 0);
        bool menuBar = false;
        for (Surface *s : m_host->surfaces())
            menuBar = menuBar || (s->pluginId() == "ushellnt.menubar" && s->isVisible());
        QVERIFY(menuBar);
        QVERIFY(!pill());
        msg({"mode", "off"});
        QTRY_COMPARE(docksShown(), 2);
    }
    // Game: no animations, the performance plan; back as it was after.
    void gameAndBack()
    {
        start(false);
        QVERIFY(!Theme::instance()->reduceMotion());
        msg({"mode", "game"});
        QVERIFY(Theme::instance()->reduceMotion());
        QCOMPARE(read(power()), kPerformance);
        QVERIFY(msg({"mode"}).contains(QString("Power plan: %1 → %2").arg(kBalancedName, kPerformanceName)));
        QVERIFY(QFile::exists(m_dir.filePath("state/mode.json"))); // for a crash
        QCOMPARE(docksShown(), 2); // Game leaves the bars alone

        msg({"mode", "off"});
        QVERIFY(!Theme::instance()->reduceMotion());
        QCOMPARE(read(power()), kBalanced);
        QVERIFY(!QFile::exists(m_dir.filePath("state/mode.json")));
    }
    // What the user changed during the mode stays as the user made it.
    void theUsersChangeStays()
    {
        start(false);
        msg({"mode", "game"});
        write(power(), "power-saver");
        msg({"mode", "off"});
        QCOMPARE(read(power()), QString("power-saver"));
        write(power(), kBalanced.toUtf8());
    }
    // One mode at a time: Game after Cinema ends Cinema first.
    void switchingModes()
    {
        start(false);
        msg({"mode", "cinema"});
        QTRY_COMPARE(docksShown(), 0);
        msg({"mode", "game"});
        QTRY_COMPARE(docksShown(), 2);
        QVERIFY(Theme::instance()->reduceMotion());
        bool ok = true;
        msg({"mode", "party"}, &ok);
        QVERIFY(!ok);
        msg({"mode", "off"});
        QCOMPARE(read(power()), kBalanced);
    }
    // Presentation: the bars stay; Windows' presentation settings on, kept
    // awake; a pill with a timer that starts again on a click on the time;
    // ending turns them off and takes the pill away.
    void presentation()
    {
        start(false);
        write(log(), "");
        const QString out = msg({"mode", "presentation"});
        QVERIFY2(out.startsWith("presentation\n"), qPrintable(out));
        QVERIFY(out.contains("Windows' presentation settings (notifications, screen saver): off → on"));
        QVERIFY(out.contains("Timer: in the corner"));
        QCOMPARE(read(log()), QString("presentation settings on\nawake on"));
        QCOMPARE(docksShown(), 2);
        QTRY_VERIFY(pill());
        QObject *time = TestItems::findChild<QObject *>(pill()->rootObject(), "time");
        QVERIFY(time && time->property("visible").toBool());
        QTRY_VERIFY(time->property("text").toString().startsWith("00:0"));

        Shell shell;
        const QDateTime first = shell.modeSince();
        QVERIFY(first.isValid());
        QTest::qWait(20);
        shell.restartModeTimer();
        QVERIFY(shell.modeSince() > first);

        msg({"mode", "off"});
        QVERIFY(!pill());
        QCOMPARE(read(log()), QString("presentation settings on\nawake on\nawake off\npresentation settings off"));
        QVERIFY(!shell.modeSince().isValid());
    }
    // A PC without a battery: Windows' presentation settings would only open
    // a message box there ("available only on mobile PCs"), so they are left
    // alone, and the list says that Windows' notifications still show. The
    // rest of the mode as on a laptop.
    void presentationOnADesktop()
    {
        write(m_dir.filePath("system.log.nobattery"), "");
        auto battery = qScopeGuard([this] { QFile::remove(m_dir.filePath("system.log.nobattery")); });
        start(false);
        write(log(), "");
        Shell shell;
        QVERIFY(!shell.windowsFocus().value("canHold").toBool());
        const QString out = msg({"mode", "presentation"});
        QVERIFY2(out.contains("Windows' notifications: not changed"), qPrintable(out));
        QVERIFY2(!out.contains("off → on"), qPrintable(out));
        QCOMPARE(read(log()), QString("awake on"));
        QVERIFY(!QFile::exists(m_dir.filePath("state/mode.json"))); // nothing to put back after a crash
        QTRY_VERIFY(pill());
        msg({"mode", "off"});
        QCOMPARE(read(log()), QString("awake on\nawake off"));
        battery.dismiss();
        QFile::remove(m_dir.filePath("system.log.nobattery"));
        QVERIFY(shell.windowsFocus().value("canHold").toBool());
    }
    // Windows' presentation settings on before the mode: the user's own, on
    // after it too. Those of a mode that has just ended are not taken for
    // the user's: Windows needs a moment to turn them off.
    void presentationSettingsOnAlready()
    {
        qputenv("USHELLNT_FOCUS_FAKE", "presentation");
        auto fake = qScopeGuard([] { qunsetenv("USHELLNT_FOCUS_FAKE"); });
        start(false);
        write(log(), "");
        const QString out = msg({"mode", "presentation"});
        QVERIFY2(out.contains("on already, left as they are"), qPrintable(out));
        QCOMPARE(read(log()), QString("awake on"));
        QVERIFY(!QFile::exists(m_dir.filePath("state/mode.json")));
        msg({"mode", "off"});
        QCOMPARE(read(log()), QString("awake on\nawake off"));

        qputenv("USHELLNT_FOCUS_FAKE", "open");
        write(log(), "");
        msg({"mode", "presentation"});
        msg({"mode", "off"});
        qputenv("USHELLNT_FOCUS_FAKE", "presentation"); // not off yet
        msg({"mode", "presentation"});
        QCOMPARE(read(log()), QString("presentation settings on\nawake on\nawake off\npresentation settings off\n"
                                      "presentation settings on\nawake on"));
        msg({"mode", "off"});
    }
    // A shell that crashed in a presentation turns Windows' presentation
    // settings off on its next start.
    void presentationAfterACrash()
    {
        delete m_host;
        m_host = nullptr;
        QDir().mkpath(m_dir.filePath("state"));
        write(m_dir.filePath("state/mode.json"), "{\"mode\": \"presentation\", \"presentationSettings\": true}");
        write(log(), "");
        start(false);
        QCOMPARE(read(log()), QString("presentation settings off"));
        QVERIFY(!QFile::exists(m_dir.filePath("state/mode.json")));
    }
    // A shell that quits in a mode gives everything back.
    void quittingEndsTheMode()
    {
        start(false);
        msg({"mode", "game"});
        QCOMPARE(read(power()), kPerformance);
        delete m_host;
        m_host = nullptr;
        QCOMPARE(read(power()), kBalanced);
        QVERIFY(!Theme::instance()->reduceMotion());
    }
    // A shell that crashed in Game left the plan on performance: the next
    // start puts it back (unless the user changed it since).
    void afterACrash()
    {
        QDir().mkpath(m_dir.filePath("state"));
        write(m_dir.filePath("state/mode.json"),
              QString("{\"mode\": \"game\", \"powerBefore\": \"%1\", \"powerDuring\": \"%2\"}").arg(kBalanced, kPerformance).toUtf8());
        write(power(), kPerformance.toUtf8());
        start(false);
        QCOMPARE(read(power()), kBalanced);
        QVERIFY(!QFile::exists(m_dir.filePath("state/mode.json")));
    }
    // Game: a widget that polls waits (Shell.quiet) and does the missed work
    // once when the mode ends; a provider that takes setInterest is told
    // "quiet" next to its groups, and not any more after.
    void gamePausesPolling()
    {
        start(false, true);
        QTRY_VERIFY(poller());
        QQuickItem *p = poller();
        QTRY_VERIFY(p->property("polls").toInt() > 2); // polls as usual
        auto *services = ServiceRegistry::instance();
        QVERIFY(services);
        QTRY_VERIFY_WITH_TIMEOUT(services->interestSent("sysstats", 1).contains("cpu"), TestTime::ms(20000));
        QVERIFY(!services->interestSent("sysstats", 1).contains("quiet"));

        Shell shell;
        msg({"mode", "game"});
        QVERIFY(shell.quiet());
        QVERIFY(msg({"mode"}).contains("The widgets' polling: as usual → slowed down"));
        QTRY_VERIFY(services->interestSent("sysstats", 1).contains("quiet"));
        QVERIFY(services->interestSent("sysstats", 1).contains("cpu")); // still what it was asked for
        QTest::qWait(100); // a tick that only notes it
        const int during = p->property("polls").toInt();
        QTest::qWait(300);
        QCOMPARE(p->property("polls").toInt(), during); // nothing done meanwhile
        QVERIFY(p->property("missed").toBool());

        msg({"mode", "off"});
        QVERIFY(!shell.quiet());
        QCOMPARE(p->property("caughtUp").toInt(), 1); // the missed work at once, once
        QTRY_VERIFY(p->property("polls").toInt() > during + 2); // and as usual again
        QTRY_VERIFY(!services->interestSent("sysstats", 1).contains("quiet"));

        // Cinema and Presentation leave polling alone.
        msg({"mode", "cinema"});
        QVERIFY(!shell.quiet());
        msg({"mode", "off"});
    }
    // In a mode the shell's own notices are only kept (no card), and shown
    // again after it.
    void noticesQuietInAModeAndKept()
    {
        start(false);
        Notices *notices = Notices::instance();
        QVERIFY(notices);
        notices->setTimeout(60000);
        msg({"mode", "cinema"});
        bool ok = false;
        msg({"notify", "During", "the film"}, &ok);
        QVERIFY(ok);
        QCOMPARE(notices->history().value(0).toMap().value("title").toString(), QString("During"));
        QVERIFY(!notices->isShowing());
        msg({"mode", "off"});
        msg({"notify", "After"}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY(notices->isShowing());
        QCOMPARE(notices->history().value(1).toMap().value("title").toString(), QString("During")); // still there
    }
    // Windows' do not disturb cannot be set by other apps: the shell says what
    // Windows does with its notifications (a made-up state here) and opens
    // Windows' own pages instead of pretending.
    void windowsFocusShownNotSet()
    {
        qputenv("USHELLNT_FOCUS_FAKE", "busy");
        start(false);
        Shell shell;
        QVariantMap focus = shell.windowsFocus();
        QCOMPARE(focus.value("state").toString(), QString("busy"));
        QVERIFY(focus.value("holds").toBool());
        QVERIFY(focus.value("text").toString().contains("full screen"));

        const QString out = msg({"mode", "cinema"});
        QVERIFY2(out.contains("Windows' notifications now: Windows holds them back: an app is full screen"), qPrintable(out));
        QVERIFY(out.contains("do not disturb: not changed"));
        QVERIFY(out.contains("Night light: left as it is"));

        qputenv("USHELLNT_FOCUS_FAKE", "open");
        QVERIFY(msg({"mode"}).contains("Windows shows them")); // read again, not kept from the start
        QVERIFY(!shell.windowsFocus().value("holds").toBool());

        write(log(), "");
        QVERIFY(shell.openSystemSettings("focus"));
        QVERIFY(shell.openSystemSettings("nightlight"));
        QVERIFY(shell.openSystemSettings("dateandtime")); // the clock's menu
        QVERIFY(!shell.openSystemSettings("display"));
        QCOMPARE(read(log()), QString("open ms-settings:quiethours\nopen ms-settings:nightlight\nopen ms-settings:dateandtime"));
        msg({"mode", "off"});
        qunsetenv("USHELLNT_FOCUS_FAKE");
    }
    // Do not disturb (the shell's own) for a while: notices kept, the
    // computer may sleep (nothing held awake), the end reported to QML, a new
    // end for the same mode taken, a past one refused, and it ends by itself.
    void dndForAWhile()
    {
        start(false);
        Modes *modes = Modes::instance();
        QVERIFY(modes);
        Notices *notices = Notices::instance();
        notices->setTimeout(60000);
        write(log(), "");
        Shell shell;
        QVERIFY(!shell.setModeUntil("dnd", QDateTime::currentDateTime().addSecs(-5))); // not in the future
        QCOMPARE(modes->active(), QString());

        QVERIFY(shell.setModeUntil("dnd", QDateTime::currentDateTime().addSecs(3600)));
        QCOMPARE(shell.mode(), QString("dnd"));
        QVERIFY(shell.modeUntil().isValid());
        QVERIFY(!read(log()).contains("awake on")); // the computer may sleep
        QVERIFY(shell.modeChanges().join('\n').contains("kept in the centre"));
        bool ok = false;
        msg({"notify", "While quiet"}, &ok);
        QVERIFY(ok);
        QVERIFY(!notices->isShowing());

        // The same mode again: only the end moves.
        const QDateTime soon = QDateTime::currentDateTime().addMSecs(1500);
        QVERIFY(shell.setModeUntil("dnd", soon));
        QCOMPARE(shell.modeUntil(), soon);
        QTRY_COMPARE_WITH_TIMEOUT(shell.mode(), QString(), TestTime::ms(70000)); // checked at least once a minute
        QVERIFY(!shell.modeUntil().isValid());

        // A plain set() has no end.
        QVERIFY(modes->set("dnd"));
        QVERIFY(!modes->until().isValid());
        modes->set(QString());
    }
};

QTEST_MAIN(TestModes)
#include "tst_modes.moc"
