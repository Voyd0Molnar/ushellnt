// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Speed as a feature: every menu, popover, the command palette and the
// Control Center opens in under 100 ms. Measured from the click (or the
// command) to the first frame of the window it shows in, on a real dock
// with the mock provider: one open to warm up (QML compiled, images
// cached), then the median of five. The first, cold open has a budget of
// its own, 400 ms: it compiles the QML and makes the window. A framed
// panel (the plugin index) is a whole window made on every open, not a
// menu: held to the cold budget each time.
//
// USHELLNT_SPEED_SLACK=<factor> multiplies every budget, for a slow or
// loaded machine running the tests (a CI runner, the development VM's
// software renderer); the factor goes into the numbers.
//
// The numbers are printed; with USHELLNT_TEST_NUMBERS=<folder> they are
// also written to <folder>/menus.json, to publish with the method next to
// memory and CPU at rest ("Lightness shown with numbers").
//
// barMenu: what the bar's own menu holds (task manager, show the desktop,
// hide automatically, lock, this bar's settings), where it opens from (an
// empty part of the bar, the apps widget between its buttons, Shift+F10 on
// the bar) and that kiosk mode has none.

#include "host.h"
#include "testtime.h"
#include "kiosk.h"
#include "layouteditor.h"
#include "panels.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "theme.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QJSValue>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QSignalSpy>
#include <QStyleHints>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <functional>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-menus-state").toUtf8());
    return true;
}();

// The budget for a menu to open, in milliseconds (warm: the median of the
// runs after the first).
static constexpr qint64 kBudget = 100;
// The budget for the first, cold open, and for a panel made on every open.
static constexpr qint64 kColdBudget = 400;

// USHELLNT_SPEED_SLACK: a factor over every budget. Unset (or not a
// positive number): 1.5 on a machine the tests are told is slow
// (USHELLNT_TEST_SLOW above 1: the Windows VM, software-rendered, where the
// bar's menu took 113 ms in run 23), else 1.
static double slack()
{
    bool ok = false;
    const double f = qEnvironmentVariable("USHELLNT_SPEED_SLACK").toDouble(&ok);
    if (ok && f > 0)
        return f;
    const int slow = qEnvironmentVariableIntValue("USHELLNT_TEST_SLOW");
    return slow > 1 ? 1.5 : 1.0;
}
static qint64 budget(qint64 ms)
{
    return qint64(ms * slack() + 0.5);
}
// The cold open's budget: on a machine the tests are told is slow it grows
// with USHELLNT_TEST_SLOW like every other wait (never less than the slack
// gives). A first open reads and compiles the QML from a cold disk; on the
// VM, software-rendered at the lowest host priority, the Control Center's
// took 1154 ms in run 26 against 600, its warm opens within budget. The warm
// medians - what a user meets every time - keep the tight budget.
static qint64 coldBudgetFor(qint64 ms)
{
    const int slow = qEnvironmentVariableIntValue("USHELLNT_TEST_SLOW");
    const double f = qEnvironmentVariableIsSet("USHELLNT_SPEED_SLACK") || slow <= 1 ? slack() : qMax(slack(), double(slow));
    return qint64(ms * f + 0.5);
}
// Opens measured after the warm-up; the median of these is held to the budget.
static constexpr int kRuns = 5;

// When each Qt Quick window draws its first frame after arm(): the windows
// there already are, and every new one as it is shown (a popup's window is
// made when it opens).
class FirstFrames : public QObject
{
public:
    void arm()
    {
        disarm();
        m_clock.start();
        for (QWindow *w : QGuiApplication::topLevelWindows())
            watch(qobject_cast<QQuickWindow *>(w));
        qApp->installEventFilter(this);
    }
    void disarm()
    {
        qApp->removeEventFilter(this);
        for (const QMetaObject::Connection &c : std::as_const(m_connections))
            disconnect(c);
        m_connections.clear();
        m_watched.clear();
        m_heights.clear();
        QMutexLocker lock(&m_mutex);
        m_first.clear();
    }
    // Milliseconds from arm() to the window's first frame; -1 before it.
    qint64 first(QQuickWindow *w)
    {
        QMutexLocker lock(&m_mutex);
        return m_first.value(w, -1);
    }
    // The height the window had as it was shown; -1 before it.
    int heightAtFirst(QQuickWindow *w) const { return m_heights.value(w, -1); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (auto *w = e->type() == QEvent::Show ? qobject_cast<QQuickWindow *>(o) : nullptr; w && !m_heights.contains(w))
            m_heights.insert(w, w->height());
        // Before the window handles it: its first frame is drawn while it does.
        if (e->type() == QEvent::Show || e->type() == QEvent::Expose || e->type() == QEvent::PlatformSurface)
            watch(qobject_cast<QQuickWindow *>(o));
        return false;
    }

private:
    void watch(QQuickWindow *w)
    {
        if (!w || m_watched.contains(w))
            return;
        m_watched.insert(w);
        // Direct: a threaded render loop swaps on its own thread.
        m_connections << connect(w, &QQuickWindow::frameSwapped, this, [this, w] {
            QMutexLocker lock(&m_mutex);
            if (!m_first.contains(w))
                m_first.insert(w, m_clock.elapsed());
        }, Qt::DirectConnection);
    }

    QElapsedTimer m_clock;
    QSet<QQuickWindow *> m_watched;
    QHash<QQuickWindow *, int> m_heights;
    QList<QMetaObject::Connection> m_connections;
    QMutex m_mutex;
    QHash<QQuickWindow *, qint64> m_first;
};

class TestMenus : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    FirstFrames m_frames;
    QJsonObject m_numbers; // name -> { cold, median, max, runs }

    void start()
    {
        // A taskbar-style Apps widget (its menu and a combined button's
        // window list) and the widgets with a popover the mock can feed.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\","
                "               \"settings\": { \"style\": \"taskbar\", \"combine\": \"always\" } } ],"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.tray\", \"settings\": { \"pinned\": \"mock.chat#1\" } },"
                "            { \"plugin\": \"ushellnt.widget.nowplaying\" },"
                "            { \"plugin\": \"ushellnt.widget.brightness\" },"
                "            { \"plugin\": \"ushellnt.widget.volume\" },"
                "            { \"plugin\": \"ushellnt.widget.control\" },"
                "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        QDir(ShellState::dir()).remove("tray.ini");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        return TestItems::findItem(root, match);
    }
    QQuickItem *named(const QString &name)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; });
    }
    QQuickItem *widgetWith(const char *property)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) { return i->property(property).isValid(); });
    }
    // The widget that declares the popup `objectName` (its direct child).
    QQuickItem *holderOf(const QString &objectName)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) {
            return i->findChild<QObject *>(objectName, Qt::FindDirectChildrenOnly) != nullptr;
        });
    }
    // Where an item is once it rests: the dock centres itself as widgets
    // arrive. A null point when it never rests.
    QPoint resting(QQuickItem *item)
    {
        QPoint last(-1, -1);
        for (int i = 0; i < 100; ++i) {
            const QPoint p = item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
            if (item->width() > 0 && item->height() > 0 && p == last)
                return p;
            last = item->width() > 0 ? p : QPoint(-1, -1);
            QTest::qWait(50);
        }
        return {};
    }
    // A point on the left dock with no widget under it, where a right click
    // opens the bar's menu (asked of the bar's own test, overWidget()).
    QPoint emptySpot()
    {
        QQuickItem *controls = named("editControls");
        if (!controls || !controls->parentItem())
            return {};
        QQuickItem *parent = controls->parentItem();
        const int y = left()->height() / 2;
        for (int x = 3; x < left()->width() - 3; x += 6) {
            const QPointF q = parent->mapFromScene(QPointF(x, y));
            QVariant over;
            if (QMetaObject::invokeMethod(controls, "overWidget", Q_RETURN_ARG(QVariant, over),
                                          Q_ARG(QVariant, QVariant::fromValue(parent)), Q_ARG(QVariant, QVariant(q)))
                && !over.toBool())
                return QPoint(x, y);
        }
        return {};
    }
    // The popup that is open in the left dock (menus made per click are
    // children of their widget; a menu closing still lingers for a second).
    QObject *openPopup()
    {
        const QList<QObject *> all = TestItems::findChildren<QObject *>(left()->contentItem());
        for (QObject *o : all)
            if (o->inherits("QQuickPopup") && !o->inherits("QQuickToolTip") && o->property("visible").toBool())
                return o;
        return nullptr;
    }
    // Every popup of the left dock still up, by name, for a failure: VM run
    // 23 had a window list and the calendar stay up after close(), which
    // left the next click to close them, not to open the next menu.
    QString popupsUp()
    {
        QStringList up;
        const QList<QObject *> all = TestItems::findChildren<QObject *>(left()->contentItem());
        for (QObject *o : all)
            if (o->inherits("QQuickPopup") && o->property("visible").toBool())
                up << QStringLiteral("%1 \"%2\" (opened %3, opacity %4)")
                          .arg(QString::fromLatin1(o->metaObject()->className()), o->objectName())
                          .arg(o->property("opened").toBool())
                          .arg(o->property("opacity").toReal());
        return up.isEmpty() ? QStringLiteral("none") : up.join(QStringLiteral(", "));
    }
    // The window a popup is drawn in (its own, as Popup.Window).
    static QQuickWindow *windowOf(QObject *popup)
    {
        auto *content = popup ? popup->property("contentItem").value<QQuickItem *>() : nullptr;
        return content ? content->window() : nullptr;
    }

    // Opens one menu kRuns + 1 times: `trigger` opens it, `shownIn` gives
    // the window it is in once it is open (null before), `close` closes it.
    // Records the cold open and the median; fails above the budgets.
    // `panel`: a whole window made on each open, held to the cold budget.
    void measure(const QString &name, const std::function<void()> &trigger,
                 const std::function<QQuickWindow *()> &shownIn, const std::function<void()> &close,
                 bool panel = false, const std::function<QString()> &detail = {})
    {
        QList<qint64> times;
        for (int run = 0; run <= kRuns; ++run) {
            m_frames.arm();
            trigger();
            QQuickWindow *w = nullptr;
            qint64 t = -1;
            QElapsedTimer waited;
            waited.start();
            while (t < 0 && waited.elapsed() < 5000) {
                if (!w)
                    w = shownIn();
                if (w)
                    t = m_frames.first(w);
                if (t < 0)
                    QTest::qWait(2);
            }
            m_frames.disarm();
            QVERIFY2(w, qPrintable(name + QString(": did not open (open %1)").arg(run + 1)
                                   + (detail ? QStringLiteral("; ") + detail() : QString())));
            QVERIFY2(t >= 0, qPrintable(name + QString(": no frame drawn (open %1)").arg(run + 1)));
            times << t;
            const QPointer<QQuickWindow> shown = w;
            close();
            QTRY_VERIFY2(!shownIn(), qPrintable(name + QString(": did not close (open %1); popups up: %2")
                                                          .arg(run + 1).arg(popupsUp())));
            // Its window gone too, not only the popup marked closed: a popup
            // window still up takes the next click for itself (to close).
            // (A popup drawn in the bar itself has the bar as its window.)
            QTRY_VERIFY2(!shown || qobject_cast<Surface *>(shown.data()) || !shown->isVisible(),
                         qPrintable(name + ": its window stayed"));
            // Not a double click on the next open.
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        }
        const qint64 cold = times.takeFirst();
        QList<qint64> sorted = times;
        std::sort(sorted.begin(), sorted.end());
        const qint64 median = sorted.at(sorted.size() / 2);
        QJsonArray runs;
        for (qint64 t : std::as_const(times))
            runs.append(t);
        const qint64 warmBudget = budget(panel ? kColdBudget : kBudget);
        const qint64 coldBudget = coldBudgetFor(kColdBudget);
        m_numbers.insert(name, QJsonObject{{"cold", cold}, {"median", median}, {"max", sorted.last()}, {"runs", runs},
                                           {"budget", warmBudget}, {"coldBudget", coldBudget},
                                           {"kind", panel ? "panel" : "menu"}});
        qInfo().noquote() << QStringLiteral("%1: %2 ms (cold %3 ms, slowest %4 ms)")
                                 .arg(name, -18).arg(median).arg(cold).arg(sorted.last());
        QVERIFY2(median < warmBudget,
                 qPrintable(QStringLiteral("%1 opens in %2 ms, over %3 ms").arg(name).arg(median).arg(warmBudget)));
        QVERIFY2(cold < coldBudget,
                 qPrintable(QStringLiteral("%1 opens cold in %2 ms, over %3 ms").arg(name).arg(cold).arg(coldBudget)));
    }

    // A click on an item of the left dock opens the popup `objectName`
    // under it (a popover declared in the widget).
    // `clickAt`: where to click when not the widget's centre (a button there).
    void measurePopover(const QString &name, QQuickItem *at, const QString &objectName, QQuickItem *clickAt = nullptr)
    {
        QVERIFY2(at, qPrintable(name));
        const QPoint p = resting(clickAt ? clickAt : at);
        QVERIFY2(!p.isNull(), qPrintable(name + ": the widget never rests"));
        QObject *popup = at->findChild<QObject *>(objectName, Qt::FindDirectChildrenOnly);
        QVERIFY2(popup, qPrintable(name + ": no " + objectName));
        measure(name, [&] { QTest::mouseClick(left(), Qt::LeftButton, {}, p); },
                [&] { return popup->property("visible").toBool() ? windowOf(popup) : nullptr; },
                [&] { QMetaObject::invokeMethod(popup, "close"); });
    }
    // A menu made by the click (the bar's, an app's): whichever popup is open.
    void measureMenu(const QString &name, const QPoint &p, Qt::MouseButton button)
    {
        QVERIFY2(!p.isNull(), qPrintable(name));
        // On failure: where it clicked, what the bar's own layer heard, and
        // the windows up (a popup window still up takes the click itself).
        const auto detail = [&]() -> QString {
            QStringList up;
            for (QWindow *w : QGuiApplication::topLevelWindows())
                if (w->isVisible())
                    up << QStringLiteral("%1 [flags %2]").arg(w->title().isEmpty() ? QString::fromLatin1(w->metaObject()->className()) : w->title())
                              .arg(w->flags().toInt(), 0, 16);
            QQuickItem *controls = named(QStringLiteral("editControls"));
            return QStringLiteral("at %1,%2 in %3x%4; taps heard %5, menus asked %6; up: %7")
                .arg(p.x()).arg(p.y()).arg(left()->width()).arg(left()->height())
                .arg(controls ? controls->property("tapsHeard").toInt() : -1)
                .arg(controls ? controls->property("menusAsked").toInt() : -1)
                .arg(up.join(QStringLiteral(", ")));
        };
        measure(name, [&] { QTest::mouseClick(left(), button, {}, p); },
                [&] { return windowOf(openPopup()); },
                [&] {
                    if (QObject *popup = openPopup())
                        QMetaObject::invokeMethod(popup, "close");
                }, false, detail);
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    void everyMenuOpensFast()
    {
        start();
        QVERIFY(left());

        // The bar's own menu: a right click on an empty part of the dock.
        QTest::qWait(300); // the dock centres itself
        measureMenu("bar menu", emptySpot(), Qt::RightButton);

        // An app's menu and, for an app with two windows (the mock's app.a),
        // the taskbar button's window list.
        QQuickItem *appA = nullptr;
        QTRY_VERIFY((appA = named("app:app.a")));
        measureMenu("app menu", resting(appA), Qt::RightButton);
        measureMenu("window list", resting(appA), Qt::LeftButton);

        // The widgets' popovers, each once the mock has fed its widget
        // (volume and brightness both have "percentText": found by their popup).
        QTRY_VERIFY(holderOf("volumePopup") && holderOf("volumePopup")->property("ready").toBool());
        measurePopover("volume", holderOf("volumePopup"), "volumePopup");
        QTRY_VERIFY(holderOf("calendarCard"));
        measurePopover("calendar", holderOf("calendarCard"), "calendarCard");
        QTRY_VERIFY(holderOf("brightnessCard") && holderOf("brightnessCard")->property("display").toMap().contains("id"));
        measurePopover("brightness", holderOf("brightnessCard"), "brightnessCard");
        QTRY_VERIFY_WITH_TIMEOUT(holderOf("nowPlayingCard") && holderOf("nowPlayingCard")->property("ready").toBool(), TestTime::ms(10000));
        // On its title: the middle of the widget may be a button.
        QQuickItem *title = find(holderOf("nowPlayingCard"), [](QQuickItem *i) { return i->objectName() == "title"; });
        QVERIFY(title);
        measurePopover("now playing", holderOf("nowPlayingCard"), "nowPlayingCard", title);
        // The tray's overflow: every icon but the pinned one, behind the chevron.
        QQuickItem *more = nullptr;
        QTRY_VERIFY((more = named("trayMore")) && more->isVisible() && holderOf("trayPopup"));
        QObject *trayPopup = holderOf("trayPopup")->findChild<QObject *>("trayPopup", Qt::FindDirectChildrenOnly);
        QVERIFY(trayPopup);
        {
            const QPoint p = resting(more);
            QVERIFY(!p.isNull());
            measure("tray overflow", [&] { QTest::mouseClick(left(), Qt::LeftButton, {}, p); },
                    [&] { return trayPopup->property("visible").toBool() ? windowOf(trayPopup) : nullptr; },
                    [&] { QMetaObject::invokeMethod(trayPopup, "close"); });
        }

        // The command palette: a panel of its own, kept between uses.
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        const QString palette = "ushellnt.panel.palette";
        measure("command palette", [&] { shell->command({"palette", "open"}); },
                [&]() -> QQuickWindow * { return m_host->panels()->window(palette); },
                [&] { shell->command({"palette", "close"}); });

        // Start's own menu (a right click: the shell's tools), where the
        // Start button shows (Windows).
        if (QQuickItem *start = named("startButton"); start && start->isVisible())
            measureMenu("start menu", resting(start), Qt::RightButton);
        else
            qInfo("start menu: no Start button on this system, not measured");

        // The Control Center: its button on the dock, a card kept between uses.
        const QString control = "ushellnt.panel.control";
        QQuickItem *controlButton = nullptr;
        QTRY_VERIFY((controlButton = named("controlButton")));
        {
            const QPoint p = resting(controlButton);
            QVERIFY(!p.isNull());
            measure("control center", [&] { QTest::mouseClick(left(), Qt::LeftButton, {}, p); },
                    [&]() -> QQuickWindow * { return m_host->panels()->window(control); },
                    [&] { m_host->panels()->close(control); });
        }

        // A framed panel, made anew on every open (the plugin index).
        const QString plugins = "ushellnt.panel.plugins";
        measure("plugins panel", [&] { m_host->panels()->open(plugins); },
                [&]() -> QQuickWindow * { return m_host->panels()->window(plugins); },
                [&] { m_host->panels()->close(plugins); }, true);

        const QString dir = qEnvironmentVariable("USHELLNT_TEST_NUMBERS");
        if (!dir.isEmpty()) {
            QJsonObject out{{"what", "milliseconds from the click to the first frame of the menu's window;"
                                     " median of five opens after one to warm up (cold)"},
                            {"budget", budget(kBudget)},
                            {"coldBudget", coldBudgetFor(kColdBudget)},
                            {"slack", slack()},
                            {"qt", qVersion()},
                            {"system", QSysInfo::prettyProductName()},
                            {"cpu", QSysInfo::currentCpuArchitecture()},
                            {"platform", QGuiApplication::platformName()},
                            {"backend", QQuickWindow::sceneGraphBackend().isEmpty() ? QStringLiteral("default")
                                                                                     : QQuickWindow::sceneGraphBackend()},
                            {"menus", m_numbers}};
            QFile f(QDir(dir).filePath("menus.json"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(out).toJson());
        }
    }

    void barMenu()
    {
        start();
        QVERIFY(left());
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QTest::qWait(300); // the dock centres itself
        const QPoint spot = emptySpot();
        QVERIFY(!spot.isNull());

        // An entry of the open menu, by its objectName (as the QObject child
        // of the menu, or as an item in its list).
        auto entry = [&](QObject *menu, const QString &name) -> QObject * {
            if (QObject *o = TestItems::findChild<QObject *>(menu, name))
                return o;
            auto *content = menu->property("contentItem").value<QQuickItem *>();
            return content ? find(content, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
        };
        auto closeMenus = [&] {
            while (QObject *popup = openPopup()) {
                QMetaObject::invokeMethod(popup, "close");
                QTRY_VERIFY(!popup->property("visible").toBool());
            }
        };
        auto surfaceMode = [] {
            return LayoutEditor::instance()->json().value("surfaces").toArray().at(0).toObject().value("mode").toString();
        };

        // The six entries (docs/design/2026-12): this bar, widgets, the
        // theme, the lock, the task manager, the Settings window.
        m_frames.arm();
        QTest::mouseClick(left(), Qt::RightButton, {}, spot);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        for (const char *name : {"barSettingsItem", "editItem", "themesItem", "lockItem", "tasksItem", "settingsAppItem"})
            QVERIFY2(entry(menu, name), name);
        // No scratchpads yet: no entry for them; no mode on: none to end.
        QVERIFY(!entry(menu, "scratchpadsItem"));
        QVERIFY(!entry(menu, "endModeItem"));
        // The menu is as tall as its entries: those left out left an empty
        // strip at its bottom.
        {
            qreal entries = 0;
            QQuickWindow *own = nullptr; // the menu's window
            for (int i = 0; i < menu->property("count").toInt(); ++i) {
                QQuickItem *item = nullptr;
                QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, i));
                QVERIFY(item);
                entries += item->height();
                own = item->window();
            }
            const qreal tall = menu->property("height").toReal() - menu->property("topPadding").toReal()
                               - menu->property("bottomPadding").toReal();
            QVERIFY2(entries > 100 && qAbs(tall - entries) < 2, qPrintable(QString("%1 for %2").arg(tall).arg(entries)));
            // From the start: the shell's own style (FluentWinUI3, not the
            // tests') unrolls a menu to the height it has as it opens.
            QVERIFY(own && own != left());
            const int first = m_frames.heightAtFirst(own);
            m_frames.disarm();
            QVERIFY2(first > 0 && first - entries < 30, qPrintable(QString("opened %1 tall for %2").arg(first).arg(entries)));
        }
        // The themes, by id and name: the ones that come with the shell.
        {
            QStringList ids;
            for (const QVariant &t : entry(menu, "themesItem")->property("list").value<QJSValue>().toVariant().toList())
                ids << t.toMap().value("id").toString();
            QVERIFY2(ids.contains("ushellnt.theme.liquid") && ids.contains("ushellnt.theme.gloss"), qPrintable(ids.join(", ")));
        }
        // A theme from the menu is kept in the layout, one undo step.
        {
            const bool couldUndo = shell->canUndo();
            const QString was = Theme::instance()->id();
            const QString other = was == QLatin1String("ushellnt.theme.gloss") ? "ushellnt.theme.liquid" : "ushellnt.theme.gloss";
            QObject *pick = nullptr;
            QTRY_VERIFY((pick = entry(menu, qPrintable("theme:" + other))));
            QMetaObject::invokeMethod(pick, "triggered");
            QTRY_COMPARE(Theme::instance()->id(), other);
            QCOMPARE(LayoutEditor::instance()->json().value("theme").toString(), other);
            QVERIFY(shell->undo());
            QTRY_COMPARE(Theme::instance()->id(), was);
            QCOMPARE(shell->canUndo(), couldUndo);
        }
        closeMenus();

        // "Settings of this bar…": the card comes once the menu has gone, and
        // stays. Opened at once, it went with the menu: the foreground went
        // back to the program that had it, and Qt closes every popup then.
        {
            QObject *card = TestItems::findChild<QObject *>(named("editControls"), "barSettings");
            QVERIFY(card);
            QTest::mouseClick(left(), Qt::RightButton, {}, spot);
            QTRY_VERIFY((menu = openPopup()));
            QMetaObject::invokeMethod(entry(menu, "barSettingsItem"), "triggered");
            QVERIFY(!card->property("visible").toBool()); // not while the menu is there
            QMetaObject::invokeMethod(menu, "close");
            QTRY_VERIFY(card->property("opened").toBool());
            QTest::qWait(300);
            QVERIFY(card->property("opened").toBool());
            QMetaObject::invokeMethod(card, "close");
            QTRY_VERIFY(!card->property("visible").toBool());
        }

        // Hide automatically (in the bar's settings now, a tweak): the bar's
        // layout mode, one undo step back.
        const bool couldUndo = shell->canUndo();
        QVERIFY(shell->setTweak(left(), "surface/autoHide", true));
        QTRY_COMPARE(surfaceMode(), QString("autohide"));
        bool ticked = false;
        for (const QVariant &f : shell->tweakSettings(left()))
            if (f.toMap().value("key").toString() == QLatin1String("surface/autoHide"))
                ticked = f.toMap().value("value").toBool();
        QVERIFY(ticked);
        QVERIFY(shell->undo());
        QTRY_VERIFY(surfaceMode() != QLatin1String("autohide"));
        QCOMPARE(shell->canUndo(), couldUndo);
        QTest::qWait(500); // the bar back in place

        // The apps widget past its buttons opens the bar's menu, not an app's
        // (the space between two is theirs: overButton()).
        QQuickItem *apps = widgetWith("taskbarStyle");
        QVERIFY(apps);
        QPoint gap;
        const qreal y = apps->height() / 2;
        for (qreal x = 1; x < apps->width() - 1 && gap.isNull(); x += 2) {
            QVariant over;
            QVERIFY(QMetaObject::invokeMethod(apps, "overButton", Q_RETURN_ARG(QVariant, over),
                                              Q_ARG(QVariant, QVariant(QPointF(x, y)))));
            if (!over.toBool())
                gap = apps->mapToScene(QPointF(x, y)).toPoint();
        }
        if (gap.isNull()) {
            qInfo("apps widget: no space beside its buttons in this layout, not clicked");
        } else {
            QTest::mouseClick(left(), Qt::RightButton, {}, gap);
            QTRY_VERIFY((menu = openPopup()));
            QVERIFY2(entry(menu, "lockItem"), "the bar's menu, not an app's");
            closeMenus();
        }

        // Shift+F10 on the bar itself: the same menu.
        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        QVariant opened;
        QVERIFY(QMetaObject::invokeMethod(controls, "keyboardMenuAt", Q_RETURN_ARG(QVariant, opened),
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(nullptr))));
        QVERIFY(opened.toBool());
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY(entry(menu, "tasksItem"));
        closeMenus();

        // Kiosk mode: no bar menu at all (so no settings, no edit, no quit).
        bool ok = false;
        m_host->command({"kiosk", "on", "1234", "app.a"}, &ok);
        QVERIFY(ok);
        auto off = qScopeGuard([&] {
            bool done = false;
            m_host->command({"kiosk", "off", "1234"}, &done);
        });
        QTRY_VERIFY(Kiosk::instance() && Kiosk::instance()->active());
        // The kiosk's bars may be new ones: the shell and the bar looked for again.
        QTest::qWait(300);
        if (QQuickItem *c = left() ? named("editControls") : nullptr) {
            Shell *now = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
            QVERIFY(now && now->kiosk());
            QVERIFY(!now->showDesktop());
            QVERIFY(!now->openBarMenu(c, 2, 2));
            const QPoint p = emptySpot();
            if (!p.isNull())
                QTest::mouseClick(left(), Qt::RightButton, {}, p);
            QTest::qWait(200);
            QVERIFY(!openPopup());
        }
    }

    // The one Settings window (docs/design/2026-12): opened from the bar's
    // menu and by `msg settings <page>`; search finds single settings; a
    // theme picked there is kept in the layout, one undo step; the bars of
    // the layout are listed with their own settings.
    void settingsWindow()
    {
        start();
        QVERIFY(left());
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        const QString id = "ushellnt.panel.settings";
        auto root = [&]() -> QQuickItem * {
            QQuickView *w = m_host->panels()->window(id);
            return w ? w->rootObject() : nullptr;
        };
        auto inPage = [&](const QString &name) -> QQuickItem * {
            QQuickItem *r = root();
            return r ? find(r, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
        };

        // The bars, each once, with the window their settings are read from.
        const QVariantList bars = shell->bars();
        QVERIFY(!bars.isEmpty());
        for (const QVariant &b : bars) {
            const QVariantMap m = b.toMap();
            QVERIFY2(!m.value("plugin").toString().isEmpty() && m.value("window").value<QObject *>(), qPrintable(m.value("name").toString()));
        }
        // Every theme that comes with the shell, the current one marked.
        QStringList themes;
        int current = 0;
        for (const QVariant &t : shell->themeSwatches()) {
            themes << t.toMap().value("id").toString();
            current += t.toMap().value("current").toBool();
            QVERIFY(!t.toMap().value("light").toMap().value("accent").toString().isEmpty());
        }
        QVERIFY2(themes.contains("ushellnt.theme.liquid") && themes.contains("ushellnt.theme.gloss"), qPrintable(themes.join(", ")));
        QCOMPARE(current, 1);

        // From the bar's menu: Home.
        QTest::mouseClick(left(), Qt::RightButton, {}, emptySpot());
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QObject *item = TestItems::findChild<QObject *>(menu, "settingsAppItem");
        if (!item) {
            auto *content = menu->property("contentItem").value<QQuickItem *>();
            item = content ? find(content, [](QQuickItem *i) { return i->objectName() == "settingsAppItem"; }) : nullptr;
        }
        QVERIFY(item);
        QMetaObject::invokeMethod(item, "triggered");
        QTRY_VERIFY(root());
        QTRY_VERIFY(inPage("homePage"));
        QTRY_VERIFY(inPage("homeMiniature"));

        // `msg settings look`: the Look page, a swatch per theme.
        bool ok = false;
        QCOMPARE(m_host->command({"settings", "look"}, &ok), QString("look"));
        QVERIFY(ok);
        QTRY_VERIFY(inPage("lookPage"));
        const QString was = Theme::instance()->id();
        const QString other = was == QLatin1String("ushellnt.theme.gloss") ? "ushellnt.theme.liquid" : "ushellnt.theme.gloss";
        QQuickItem *swatch = nullptr;
        QTRY_VERIFY((swatch = inPage("theme:" + other)));
        const bool couldUndo = shell->canUndo();
        QMetaObject::invokeMethod(swatch, "clicked");
        QTRY_COMPARE(Theme::instance()->id(), other);
        QCOMPARE(LayoutEditor::instance()->json().value("theme").toString(), other);
        QVERIFY(shell->undo());
        QTRY_COMPARE(Theme::instance()->id(), was);
        QCOMPARE(shell->canUndo(), couldUndo);
        // The accent and the backdrop, kept the same way; the defaults leave
        // the keys out of the file.
        QVERIFY(shell->setLook("accent", "system"));
        QCOMPARE(shell->lookValue("accent"), QString("system"));
        QVERIFY(shell->setLook("accent", "theme"));
        QVERIFY(!LayoutEditor::instance()->json().contains("accent"));
        QVERIFY(!shell->setLook("accent", "teal"));
        QVERIFY(!shell->setLook("theme", "ushellnt.widget.clock"));
        QVERIFY(!shell->setLook("nonsense", "x"));

        // Search: "magnify" finds the dock's setting; a click goes there.
        QQuickItem *search = inPage("settingsSearch");
        QVERIFY(search);
        search->setProperty("text", "magnify");
        QQuickItem *hit = nullptr;
        QTRY_VERIFY((hit = inPage("found:Magnify icons on hover")));
        QMetaObject::invokeMethod(hit, "clicked");
        QTRY_VERIFY(inPage("dockPage"));
        QCOMPARE(search->property("text").toString(), QString());

        // The first scratchpad, made on Keys & modes: then the bar's menu
        // lists them.
        QCOMPARE(m_host->command({"settings", "keys"}, &ok), QString("keys"));
        QTRY_VERIFY(inPage("keysPage"));
        QQuickItem *add = nullptr;
        QTRY_VERIFY((add = inPage("addPadButton")));
        QVERIFY(add->property("enabled").toBool());
        QMetaObject::invokeMethod(add, "clicked");
        QTRY_VERIFY(inPage("padForm") && inPage("padForm")->isVisible());
        // No app is chosen until the user does, also when their list comes
        // later than the form: its first one was taken without a word.
        QQuickItem *apps = inPage("padApp");
        QVERIFY(apps);
        QCOMPARE(apps->property("currentIndex").toInt(), -1);
        const QVariant ownList = apps->property("model");
        apps->setProperty("model", QStringList{"First", "Second"});
        QCOMPARE(apps->property("count").toInt(), 2);
        QCOMPARE(apps->property("currentIndex").toInt(), -1);
        apps->setProperty("model", ownList);
        QCOMPARE(apps->property("currentIndex").toInt(), -1);
        inPage("padName")->setProperty("text", "notes");
        inPage("padTitle")->setProperty("text", "Notepad");
        inPage("padKey")->setProperty("text", "Ctrl+Alt+N");
        QMetaObject::invokeMethod(inPage("padSave"), "clicked");
        QTRY_VERIFY(!inPage("padForm")->isVisible());
        QCOMPARE(inPage("padSaid")->property("visible").toBool(), false);
        bool listed = false;
        for (const QJsonValue &v : LayoutEditor::instance()->json().value("scratchpads").toArray())
            listed = listed || (v.toObject().value("name").toString() == "notes" && v.toObject().value("key").toString() == "Ctrl+Alt+N");
        QVERIFY(listed);
        QTRY_VERIFY(inPage("pad:notes"));
        // A second with the same name: refused, said in the form.
        QMetaObject::invokeMethod(inPage("addPadButton"), "clicked");
        QTRY_VERIFY(inPage("padForm")->isVisible());
        inPage("padName")->setProperty("text", "Notes");
        inPage("padTitle")->setProperty("text", "Notepad");
        QMetaObject::invokeMethod(inPage("padSave"), "clicked");
        QTRY_VERIFY(inPage("padSaid")->property("visible").toBool());
        QVERIFY(inPage("padForm")->isVisible());
        QVERIFY(shell->undo());
        QTRY_VERIFY(!inPage("pad:notes"));

        // A page that is not there: refused, saying which are.
        ok = true;
        QVERIFY(m_host->command({"settings", "nowhere"}, &ok).contains("look"));
        QVERIFY(!ok);

        // "Arrange the bars" on Home: the window goes out of the bars' way,
        // as with the pages' own buttons.
        QCOMPARE(m_host->command({"settings", "home"}, &ok), QString("home"));
        QQuickItem *arrange = nullptr;
        QTRY_VERIFY((arrange = inPage("homeLink:edit")));
        QVERIFY(!shell->editMode());
        QMetaObject::invokeMethod(arrange, "clicked");
        QTRY_VERIFY(shell->editMode());
        QTRY_VERIFY(!m_host->panels()->window(id) || !m_host->panels()->window(id)->isVisible());
        shell->setEditMode(false);
        m_host->panels()->close(id);
    }
};

QTEST_MAIN(TestMenus)
#include "tst_menus.moc"
