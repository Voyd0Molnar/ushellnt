// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Panels (the task manager) and what they stand on: Command, the
// processes/1 provider, interest that ends with its owner. Real providers,
// real commands (sh) - Linux; on Windows the same with PowerShell.

#include "command.h"
#include "host.h"
#include "panels.h"
#include "serviceregistry.h"
#include "testtime.h"
#include "theme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest:
// offscreen, on two virtual screens, unless the caller chose otherwise.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    // The native Windows style cannot draw offscreen (OpenThemeData fails).
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestPanels : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;

    void start()
    {
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = TEST_SOURCE "/tests/panels-layout.json";
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QQuickItem *panel(const QString &id)
    {
        QQuickView *w = m_host->panels()->window(id);
        return w ? w->rootObject() : nullptr;
    }
    // A JS expression on the panel's root item (`root`).
    QVariant eval(const QString &id, const QString &js)
    {
        QQuickItem *root = panel(id);
        if (!root)
            return {};
        QQmlEngine *engine = qmlEngine(root);
        QJSValue f = engine->evaluate("(function(root) { return " + js + " })");
        return f.call({engine->newQObject(root)}).toVariant();
    }
    // A panel plugin's manifest "panel" object, read from its plugin.json.
    static QJsonObject panelSize(const QString &id)
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/") + id + QStringLiteral("/plugin.json"));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("panel")).toObject();
    }
    static QString rectText(const QRect &r)
    {
        return QStringLiteral("%1,%2 %3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    void colourSchemeFileReloadsLive()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("mine.json");
        auto write = [&](const char *accent) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QByteArray("{ \"name\": \"Mine\", \"palette\": { \"a\": \"") + accent
                    + "\" }, \"dark\": { \"accent\": \"$a\" } }");
        };
        write("#112233");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = TEST_SOURCE "/tests/panels-layout.json";
        o.colors = path;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QCOMPARE(Theme::instance()->colorScheme(), QString("Mine"));
        QCOMPARE(Theme::instance()->colors().value("accent").toString(), QString("#ff112233"));
        QTest::qWait(100);
        write("#445566");
        QTRY_COMPARE_WITH_TIMEOUT(Theme::instance()->colors().value("accent").toString(), QString("#ff445566"), TestTime::ms(5000));
        delete m_host;
        m_host = nullptr;
        Theme::instance()->setScheme({});
    }

    void commandStreamsLinesAndExitCode()
    {
        Command c;
        QStringList lines;
        int exit = -100;
        connect(&c, &Command::output, this, [&](int, const QString &l) { lines << l; });
        connect(&c, &Command::finished, this, [&](int, int code) { exit = code; });
#ifdef Q_OS_WIN
        const int id = c.runScript("'a'; 'zażółć'; exit 3");
#else
        const int id = c.runScript("echo a; printf 'zażółć'; exit 3");
#endif
        QVERIFY(id > 0);
        QTRY_COMPARE_WITH_TIMEOUT(exit, 3, TestTime::ms(20000));
        QCOMPARE(lines, QStringList({"a", "zażółć"}));
        QCOMPARE(c.running(), 0);

        // A program that does not exist: one line saying so, exit -1.
        lines.clear();
        exit = -100;
        c.run("ushellnt-no-such-program");
        QTRY_COMPARE(exit, -1);
        QCOMPARE(lines.size(), 1);
    }

    void taskManagerListsProcessesWhileOpen()
    {
        start();
        QVERIFY(m_host->panels()->open("ushellnt.panel.tasks"));
        QVERIFY(panel("ushellnt.panel.tasks"));
        // Our own process is in the list, with a name and memory.
        const QString me = QString::number(QCoreApplication::applicationPid());
        const QString find = "(function() { const all = root.procs.processes || []; for (const p of all)"
                             " if (String(p.pid) === '" + me + "') return p.name + ':' + (p.memory > 0); return '' })()";
        QTRY_VERIFY_WITH_TIMEOUT(eval("ushellnt.panel.tasks", find).toString().endsWith(":true"), TestTime::ms(20000));
        // ... and in the table the panel shows.
        QTRY_VERIFY(eval("ushellnt.panel.tasks", "(function() { for (let i = 0; i < root.resources.length; ++i) { const m = root.resources[i];"
                                                 " if (m && m.count > 5 && m.get) return true } return false })()").toBool());
        QTRY_VERIFY(eval("ushellnt.panel.tasks", "root.procs.count").toInt() > 5);

        // Closed: the interest ends with the window, the provider stops.
        QObject *procs = m_host->services()->get(qmlEngine(panel("ushellnt.panel.tasks")), "processes", 1);
        QVERIFY(procs);
        QVERIFY(procs->property("watching").toBool());
        m_host->panels()->close("ushellnt.panel.tasks");
        QTRY_VERIFY(!m_host->panels()->isOpen("ushellnt.panel.tasks"));
        QTRY_VERIFY_WITH_TIMEOUT(!procs->property("watching").toBool(), TestTime::ms(10000));
        // ... and starts again with the next window.
        QVERIFY(m_host->panels()->open("ushellnt.panel.tasks"));
        QTRY_VERIFY_WITH_TIMEOUT(procs->property("watching").toBool(), TestTime::ms(10000));
    }

    // "Get apps" opens and waits for a search (winget itself is checked by
    // hand: a test must not install anything or reach the network).
    void getAppsPanelOpens()
    {
        start();
        const QString id = "ushellnt.panel.getapps";
        QVERIFY(m_host->panels()->open(id));
        QTRY_VERIFY(panel(id));
        QCOMPARE(eval(id, "root.phase").toString(), QString("idle"));
#ifdef Q_OS_WIN
        QVERIFY(eval(id, "root.onWindows").toBool());
#else
        QVERIFY(!eval(id, "root.onWindows").toBool());
#endif
        QCOMPARE(eval(id, "root.results.length").toInt(), 0);
        m_host->panels()->close(id);
    }

    // "Get apps" against a made-up winget (a script answering from files):
    // installed and update marks from `winget list`, read once, the button
    // becoming Update; the category from `winget show`'s tags and the
    // results filtered by it; letter tiles for apps with no icon of their own.
    // Nothing real is installed and nothing goes online.
    void getAppsMarksCategoriesTiles()
    {
        QTemporaryDir fake;
        auto put = [&](const QString &name, const QByteArray &text) {
            QFile f(fake.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        // A winget table, columns padded to the header's starts.
        auto table = [](const QList<QStringList> &rows, const QList<int> &widths) {
            QByteArray out;
            for (int r = 0; r < rows.size(); ++r) {
                QString line;
                for (int c = 0; c < rows[r].size(); ++c)
                    line += c + 1 < rows[r].size() ? rows[r][c].leftJustified(widths[c]) : rows[r][c];
                out += line.trimmed().toUtf8() + "\r\n";
                if (r == 0)
                    out += QByteArray(70, '-') + "\r\n";
            }
            return out;
        };
        put("list.txt", table({{"Name", "Id", "Version", "Available", "Source"},
                               {"Mozilla Firefox", "Mozilla.Firefox", "120.0", "121.0", "winget"},
                               {"7-Zip", "7zip.7zip", "23.01", "", "winget"}}, {20, 20, 10, 10}));
        put("search.txt", table({{"Name", "Id", "Version", "Source"},
                                 {"Mozilla Firefox", "Mozilla.Firefox", "121.0", "winget"},
                                 {"VLC media player", "VideoLAN.VLC", "3.0.21", "winget"},
                                 {"Unknown Thing", "Acme.Thing", "1.0", "winget"}}, {20, 20, 10}));
        put("show-VideoLAN.VLC.txt", "Found VLC media player [VideoLAN.VLC]\r\nVersion: 3.0.21\r\nPublisher: VideoLAN\r\n"
                                     "Moniker: vlc\r\nTags:\r\n  media-player\r\n  video\r\nLicense: GPL-2.0-only\r\n");
        put("show-Mozilla.Firefox.txt", "Found Mozilla Firefox [Mozilla.Firefox]\r\nVersion: 121.0\r\nPublisher: Mozilla\r\n"
                                        "Tags:\r\n  browser\r\nLicense: MPL-2.0\r\n");
#ifdef Q_OS_WIN
        const QString winget = fake.filePath("winget.cmd");
        put("winget.cmd", "@echo off\r\nset d=%~dp0\r\n"
                          "if \"%1\"==\"list\" type \"%d%list.txt\"\r\n"
                          "if \"%1\"==\"search\" type \"%d%search.txt\"\r\n"
                          "if \"%1\"==\"show\" type \"%d%show-%3.txt\"\r\n"
                          "if \"%1\"==\"install\" echo %1 %3>>\"%d%log.txt\"\r\n"
                          "if \"%1\"==\"upgrade\" echo %1 %3>>\"%d%log.txt\"\r\n"
                          "exit /b 0\r\n");
#else
        const QString winget = fake.filePath("winget");
        put("winget", "#!/bin/sh\nd=$(dirname \"$0\")\ncase \"$1\" in\n"
                      "list) cat \"$d/list.txt\" ;;\nsearch) cat \"$d/search.txt\" ;;\n"
                      "show) cat \"$d/show-$3.txt\" ;;\ninstall|upgrade) echo \"$1 $3\" >> \"$d/log.txt\" ;;\nesac\n");
        QFile::setPermissions(winget, QFile::permissions(winget) | QFileDevice::ExeOwner | QFileDevice::ExeUser);
#endif

        start();
        const QString id = "ushellnt.panel.getapps";
        QVERIFY(m_host->panels()->open(id));
        QTRY_VERIFY(panel(id));
        // As on Windows, with the made-up winget.
        QVERIFY(panel(id)->setProperty("onWindows", true));
        QVERIFY(panel(id)->setProperty("winget", winget));
        // Nothing is read before a search or a pick.
        QCOMPARE(eval(id, "root.installedState").toString(), QString("unread"));
        // The start page: well-known apps of the chosen category.
        QVERIFY(eval(id, "root.popularIn('media').some(p => p.id === 'VideoLAN.VLC')").toBool());

        QQuickItem *field = TestItems::findChild<QQuickItem *>(panel(id), "searchField");
        QVERIFY(field);
        field->setProperty("text", "player");
        eval(id, "root.search()");
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.results.length").toInt(), 3, TestTime::ms(20000));
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.installedState").toString(), QString("read"), TestTime::ms(20000));
        // The marks.
        QCOMPARE(eval(id, "root.markOf(root.results[0])").toString(), QString("update"));
        QCOMPARE(eval(id, "root.installedOf(root.results[0]).available").toString(), QString("121.0"));
        QCOMPARE(eval(id, "root.markOf({ id: '7zip.7zip' })").toString(), QString("installed"));
        QCOMPARE(eval(id, "root.markOf(root.results[1])").toString(), QString());

        // Picking VLC reads its tags: Media; the filter keeps only it
        // (Firefox is Browsers, the unknown app none).
        eval(id, "root.pick(root.results[1])");
        QTRY_VERIFY_WITH_TIMEOUT(eval(id, "root.info !== null && root.phase === 'idle'").toBool(), TestTime::ms(20000));
        QCOMPARE(eval(id, "root.info.publisher").toString(), QString("VideoLAN"));
        QCOMPARE(eval(id, "root.categoryOf(root.picked)").toString(), QString("media"));
        QCOMPARE(eval(id, "root.pickedMark").toString(), QString());
        eval(id, "root.category = 'media'");
        QCOMPARE(eval(id, "root.shownResults.map(a => a.id).join(',')").toString(), QString("VideoLAN.VLC"));
        eval(id, "root.category = 'browsers'");
        QCOMPARE(eval(id, "root.shownResults.map(a => a.id).join(',')").toString(), QString("Mozilla.Firefox"));
        eval(id, "root.category = ''");
        QCOMPARE(eval(id, "root.shownResults.length").toInt(), 3);

        // Firefox has an update: the button says so and runs `upgrade`.
        eval(id, "root.pick(root.results[0])");
        QTRY_VERIFY_WITH_TIMEOUT(eval(id, "root.info !== null && root.phase === 'idle'").toBool(), TestTime::ms(20000));
        QQuickItem *button = TestItems::findChild<QQuickItem *>(panel(id), "installButton");
        QVERIFY(button);
        QCOMPARE(button->property("text").toString(), QString("Update to 121.0"));
        eval(id, "root.act()");
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.phase").toString(), QString("installed"), TestTime::ms(20000));
        QFile log(fake.filePath("log.txt"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(log.readAll()).trimmed(), QString("upgrade Mozilla.Firefox"));
        // The list is read again after the update (the made-up one still
        // says 120.0, so the mark stays).
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.installedState").toString(), QString("read"), TestTime::ms(20000));

        // Icons: none of their own here, so letter tiles.
        QCOMPARE(eval(id, "root.iconFor(root.results[0])").toString(), QString());
        QCOMPARE(eval(id, "root.letterOf(root.results[2])").toString(), QString("U"));
        const QString tiles = "(function() { let n = 0; const walk = item => { if (item.objectName === 'letterTile' && item.visible) ++n;"
                              " for (const c of item.children) walk(c) }; walk(root); return n })()";
        QTRY_VERIFY(eval(id, tiles).toInt() >= 3);
        // Closed while nothing runs: the panel's commands go with it.
        m_host->panels()->close(id);
    }

    // A panel kept between uses ("keep": the palette) runs the QML it was
    // made from: a reload drops it, hidden at once, open when it closes.
    void keptPanelGoesOnReload()
    {
        start();
        const QString id = "ushellnt.panel.palette";
        Panels *panels = m_host->panels();
        QVERIFY(panels->open(id));
        QPointer<QQuickView> first = panels->window(id);
        QVERIFY(first);
        panels->close(id);
        QTRY_COMPARE(panels->keptCount(), 1);
        QVERIFY(first); // hidden, not gone
        QVERIFY(panels->open(id));
        QCOMPARE(panels->window(id), first.data()); // the same window again
        panels->close(id);
        QTRY_COMPARE(panels->keptCount(), 1);

        bool ok = false;
        m_host->command({"reload"}, &ok);
        QVERIFY(ok);
        QCOMPARE(panels->keptCount(), 0);
        QTRY_VERIFY(!first); // the hidden one went with the old QML

        // Open while the QML is reloaded: gone when it closes, not kept.
        QVERIFY(panels->open(id));
        QPointer<QQuickView> second = panels->window(id);
        QVERIFY(second);
        m_host->command({"reload"}, &ok);
        QVERIFY(panels->isOpen(id));
        panels->close(id);
        QTRY_VERIFY(!second);
        QCOMPARE(panels->keptCount(), 0);
        // The next open is a new window that is kept again.
        QVERIFY(panels->open(id));
        panels->close(id);
        QTRY_COMPARE(panels->keptCount(), 1);
    }

    // Where a panel goes: never past what the bars leave free (a 1366x768
    // laptop at 125 % with a bar: about 1093x574), grown with the text
    // size and its root's implicitWidth, up to that room.
    void fitKeepsToTheRoom()
    {
        const QRect room(0, 0, 1093, 574);
        const QJsonObject control = panelSize("ushellnt.panel.control"); // frameless, dropped, 372x640
        const QJsonObject tasks = panelSize("ushellnt.panel.tasks");     // framed, 860x600
        QVERIFY(!control.isEmpty());
        QVERIFY(!tasks.isEmpty());

        Panels::Fit f = Panels::fit(control, room, 1.0);
        QVERIFY2(room.contains(f.geometry), qPrintable(rectText(f.geometry)));
        QCOMPARE(f.geometry.width(), 372);
        QVERIFY(f.geometry.height() <= room.height() - 16);
        QVERIFY(f.minimum.height() <= f.geometry.height());

        // Framed: the frame (8 left, 20 above, more around) stays in the room too.
        f = Panels::fit(tasks, room, 1.0);
        QVERIFY(f.geometry.width() <= room.width() - 32);
        QVERIFY(f.geometry.height() <= room.height() - 72);
        QVERIFY(f.geometry.left() >= room.left() + 8);
        QVERIFY(f.geometry.top() >= room.top() + 20);
        QVERIFY(room.contains(f.geometry));
        QVERIFY(f.minimum.width() <= f.geometry.width());
        QVERIFY(f.minimum.height() <= f.geometry.height());

        // The text size: twice the text, twice the manifest's width (it fits).
        f = Panels::fit(control, room, 2.0);
        QCOMPARE(f.geometry.width(), 744);
        QVERIFY(room.contains(f.geometry));
        // Content that asks for more than the room gets the room, no more.
        f = Panels::fit(control, room, 1.0, 5000);
        QCOMPARE(f.geometry.width(), room.width() - 16);
        QVERIFY(room.contains(f.geometry));
        // Beyond 2.25 counts as 2.25.
        QCOMPARE(Panels::fit(control, QRect(0, 0, 4000, 3000), 9.0).geometry.width(),
                 Panels::fit(control, QRect(0, 0, 4000, 3000), 2.25).geometry.width());
    }

    // A panel with "drop" (the Control Center): as tall as its content, up
    // to its manifest height and the room; dropped from the item it was
    // opened from - under a bar at the top, over one at the bottom,
    // centred on it, never past the room's edges.
    void dropFromItsItem()
    {
        const QRect room(0, 30, 1280, 690); // a bar 30 high at the top
        const QJsonObject control = panelSize("ushellnt.panel.control");
        QVERIFY(control.value("drop").toBool());
        QCOMPARE(Panels::fit(control, room, 1.0, 0, 420).geometry.height(), 420);
        QCOMPARE(Panels::fit(control, room, 1.0, 0, 5000).geometry.height(), 640);   // the manifest's height
        QCOMPARE(Panels::fit(control, QRect(0, 0, 1280, 400), 1.0, 0, 5000).geometry.height(), 400 - 16); // the room
        QJsonObject framed = control;
        framed.remove("drop");
        QCOMPARE(Panels::fit(framed, room, 1.0, 0, 420).geometry.height(), 640); // without "drop": the manifest's

        const QSize size(372, 420);
        // The icon at the right end of a top bar: under it, kept 8 from the right edge.
        QRect at = Panels::dropFrom(size, QRect(1240, 3, 28, 24), room);
        QCOMPARE(at.size(), size);
        QCOMPARE(at.right(), room.right() - 8);
        QCOMPARE(at.top(), room.top() + 6); // off the bar as a popover is
        // In the middle: centred on it.
        at = Panels::dropFrom(size, QRect(626, 3, 28, 24), room);
        QVERIFY2(qAbs(at.center().x() - QRect(626, 3, 28, 24).center().x()) <= 1, qPrintable(rectText(at)));
        // A bar at the bottom (the room ends above it): over it, 6 above the room's end.
        const QRect low(0, 0, 1280, 690);
        at = Panels::dropFrom(size, QRect(20, 694, 28, 24), low);
        QCOMPARE(at.left(), 8);
        QCOMPARE(at.bottom(), low.bottom() - 6);
        // A dock that leaves the room alone (the room is the whole screen): just over the item.
        at = Panels::dropFrom(size, QRect(20, 694, 28, 24), QRect(0, 0, 1280, 720));
        QCOMPARE(at.bottom(), 694 - 6 - 1);
        // A bar that hides (the room is the whole screen): under the item itself.
        at = Panels::dropFrom(size, QRect(600, 0, 28, 24), QRect(0, 0, 1280, 720));
        QCOMPARE(at.top(), 24 + 6);
        QVERIFY(QRect(0, 0, 1280, 720).contains(at));
    }

    // On a small screen the Control Center and the palette open inside
    // the room the bars leave.
    void smallScreenPanelsFit()
    {
        start();
        const QRect room(0, 0, 1093, 574);
        Panels::setFreeAreaOverride(room);
        auto back = qScopeGuard([] { Panels::setFreeAreaOverride(QRect()); });
        Panels *panels = m_host->panels();
        for (const QString &id : {QStringLiteral("ushellnt.panel.control"), QStringLiteral("ushellnt.panel.palette")}) {
            QVERIFY2(panels->open(id, nullptr, false), qPrintable(id));
            QQuickView *w = panels->window(id);
            QVERIFY(w);
            QTRY_VERIFY(w->isVisible());
            QVERIFY2(room.contains(w->geometry()), qPrintable(id + " at " + rectText(w->geometry())));
            panels->close(id);
            QTRY_VERIFY(!panels->isOpen(id));
        }
    }

    // At twice the text size the Kiosk panel grows, is kept to a small
    // screen's room, and scrolls; the keyboard's item is shown.
    void largeTextPanelScrolls()
    {
        start();
        // Low: in 430 its page scrolls anywhere (a shorter page is
        // handled below with a lower room still).
        QRect room(0, 0, 1093, 430);
        Panels::setFreeAreaOverride(room);
        Theme::SystemPrefs prefs = Theme::instance()->systemPrefs();
        const Theme::SystemPrefs before = prefs;
        auto back = qScopeGuard([before] {
            Panels::setFreeAreaOverride(QRect());
            Theme::instance()->setSystemPrefs(before);
        });
        const QString id = "ushellnt.panel.kiosk";
        Panels *panels = m_host->panels();
        QVERIFY(panels->open(id, nullptr, false));
        QQuickView *w = panels->window(id);
        QVERIFY(w);
        QTRY_VERIFY(w->isVisible());
        const QSize atOne = w->size();

        prefs.textScale = 2.0;
        Theme::instance()->setSystemPrefs(prefs);
        QTRY_COMPARE(Theme::instance()->textScale(), 2.0);
        // Fitted again once the change settles (250 ms): bigger, still in the room.
        QTRY_VERIFY2(w->width() > atOne.width() || w->width() >= room.width() - 32, qPrintable(rectText(w->geometry())));
        QVERIFY2(room.contains(w->geometry()), qPrintable(rectText(w->geometry())));

        QQuickItem *scroll = TestItems::findChild<QQuickItem *>(w->rootObject(), "pageScroll");
        QVERIFY(scroll);
        auto *flick = scroll->property("contentItem").value<QQuickItem *>();
        QVERIFY(flick);
        // Still a short page (a page can fit even 430 at twice the size -
        // VM runs 18 and 19): a room lower than the page, fitted again.
        QTest::qWait(300);
        const qreal page = flick->property("contentHeight").toReal();
        if (page <= flick->height() + 1) {
            const int chrome = w->height() - int(flick->height());
            room.setHeight(qMax(chrome + 48, chrome + int(page * 0.6)) + 40);
            Panels::setFreeAreaOverride(room);
            panels->refitAll(false);
            QTRY_VERIFY2(room.contains(w->geometry()), qPrintable(rectText(w->geometry()) + " in " + rectText(room)));
        }
        QTRY_VERIFY2(flick->property("contentHeight").toReal() > flick->height() + 1,
                     qPrintable(QString("at twice the text size the settings do not fit and scroll (page %1, view %2, window %3)")
                                    .arg(flick->property("contentHeight").toReal()).arg(flick->height())
                                    .arg(rectText(w->geometry()))));

        // The keyboard on the last item that takes it: scrolled into view.
        QQuickItem *last = nullptr;
        QQuickItem *at = flick;
        for (int i = 0; i < 300; ++i) {
            at = at->nextItemInFocusChain(true);
            if (!at || at == flick)
                break;
            bool inside = false;
            for (QQuickItem *p = at; p; p = p->parentItem())
                inside = inside || p == flick;
            // The lowest one, not the last in the chain: the chain's order
            // need not follow the page (VM run 24 tabbed to a switch at 75
            // of a page of 356, already in a view of 181).
            if (inside && at->isVisible() && at->isEnabled()
                && (!last || at->mapToItem(flick, QPointF(0, 0)).y() > last->mapToItem(flick, QPointF(0, 0)).y()))
                last = at;
        }
        QVERIFY(last);
        // It must start below the fold, or nothing has to scroll: a room
        // lower still when the lowest control already shows.
        const qreal lastBottom = last->mapToItem(flick, QPointF(0, last->height())).y();
        if (lastBottom <= flick->height() + 1) {
            const int chrome = w->height() - int(flick->height());
            room.setHeight(chrome + qMax(48, int(lastBottom * 0.5)) + 40);
            Panels::setFreeAreaOverride(room);
            panels->refitAll(false);
            QTRY_VERIFY2(lastBottom > flick->height() + 1,
                         qPrintable(QString("the lowest control (bottom %1) still shows in a view of %2 in %3")
                                        .arg(lastBottom).arg(flick->height()).arg(rectText(room))));
        }
        // The keyboard is only in an active window (Qt 6.8 gives an item of
        // an inactive one no active focus, and the area follows the active
        // focus item: VM run 23).
        w->requestActivate();
        QTRY_VERIFY2(w->isActive(), "the Kiosk panel never became active");
        last->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY2(last->hasActiveFocus(), qPrintable(QString("%1 \"%2\" did not take the keyboard")
                                                            .arg(QString::fromLatin1(last->metaObject()->className()), last->objectName())));
        QTRY_VERIFY2(flick->property("contentY").toReal() > 0,
                     qPrintable(QString("not scrolled to %1 at %2 (page %3, view %4)")
                                    .arg(QString::fromLatin1(last->metaObject()->className()))
                                    .arg(last->mapToItem(flick, QPointF(0, 0)).y())
                                    .arg(flick->property("contentHeight").toReal()).arg(flick->height())));
        const QPointF shown = last->mapToItem(flick, QPointF(0, last->height()));
        QVERIFY2(shown.y() <= flick->height() + 1, "the keyboard's item is not in view");
    }

    // The parts of four panels that did not scroll (fork 140 left them):
    // Get apps' picked app, the Plugins panel's top (an offer with many
    // permissions), the Kiosk page, the Presets header (a long YASB
    // report). At twice the text size in a small room each panel stays in
    // the room, its part scrolls, and Tab to its last control keeps that
    // control in view.
    void smallRoomSectionsScroll_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("scroll");
        QTest::addColumn<QString>("fill");
        QTest::newRow("getapps") << "ushellnt.panel.getapps" << "detailScroll"
                                 << "(function() { root.picked = { id: \"Test.LongApp\", name: \"Test long app\", version: \"1.0\" };"
                                    " root.info = { name: \"Test long app\", publisher: \"Someone\", version: \"1.0\","
                                    " description: \"A long description. \".repeat(120), homepage: \"\", license: \"MIT\", licenseUrl: \"\" };"
                                    " return true })()";
        QTest::newRow("plugins") << "ushellnt.panel.plugins" << "topScroll"
                                 << "(function() { const perms = [];"
                                    " for (let i = 0; i < 30; ++i) perms.push({ kind: \"network\", detail: \"host\" + i + \".example.org\" });"
                                    " root.offer = { ok: true, id: \"org.example.long\", name: \"Long\", kind: \"widget\", version: \"1.0\","
                                    " description: \"Asks for a lot.\", permissions: perms, warnings: [], problems: [], live: true, replaces: false };"
                                    " return true })()";
        QTest::newRow("kiosk") << "ushellnt.panel.kiosk" << "pageScroll" << "true";
        QTest::newRow("presets") << "ushellnt.panel.presets" << "headerScroll"
                                 << "(function() { const w = [];"
                                    " for (let i = 0; i < 30; ++i) w.push({ name: \"widget\" + i, mapped: i % 2 === 0, plugin: \"ushellnt.widget.clock\", note: \"\" });"
                                    " root.yasbReport = { widgets: w, notes: [\"A note.\"] };"
                                    " root.sharingName = \"Test\"; root.sharing = \"test\";"
                                    " return true })()";
    }
    void smallRoomSectionsScroll()
    {
        QFETCH(QString, id);
        QFETCH(QString, scroll);
        QFETCH(QString, fill);
        start();
        const QRect room(0, 0, 1093, 574);
        Panels::setFreeAreaOverride(room);
        Theme::SystemPrefs prefs = Theme::instance()->systemPrefs();
        const Theme::SystemPrefs before = prefs;
        auto back = qScopeGuard([before] {
            Panels::setFreeAreaOverride(QRect());
            Theme::instance()->setSystemPrefs(before);
        });
        prefs.textScale = 2.0;
        Theme::instance()->setSystemPrefs(prefs);
        QTRY_COMPARE(Theme::instance()->textScale(), 2.0);

        Panels *panels = m_host->panels();
        QVERIFY2(panels->open(id, nullptr, false), qPrintable(id));
        QQuickView *w = panels->window(id);
        QVERIFY(w);
        QTRY_VERIFY(w->isVisible());
        QVERIFY(eval(id, fill).toBool());
        QTRY_VERIFY2(room.contains(w->geometry()), qPrintable(id + " at " + rectText(w->geometry())));

        QQuickItem *area = TestItems::findChild<QQuickItem *>(w->rootObject(), scroll);
        QVERIFY2(area, qPrintable(scroll));
        QTRY_VERIFY2(area->isVisible(), qPrintable(scroll + " is not shown"));
        auto *flick = area->property("contentItem").value<QQuickItem *>();
        QVERIFY(flick);
        QTRY_VERIFY2(flick->property("contentHeight").toReal() > flick->height() + 1,
                     qPrintable(id + ": at twice the text size in a small room the part does not scroll"));
        // The part is kept inside the panel: nothing of it below the window.
        const QPointF bottom = area->mapToItem(w->contentItem(), QPointF(0, area->height()));
        QVERIFY2(bottom.y() <= w->height() + 1, qPrintable(id + ": the scrolling part runs past the panel"));

        // Tab to the last control in it: scrolled into view.
        QQuickItem *last = nullptr;
        QQuickItem *at = flick;
        for (int i = 0; i < 400; ++i) {
            at = at->nextItemInFocusChain(true);
            if (!at || at == flick)
                break;
            bool inside = false;
            for (QQuickItem *p = at; p; p = p->parentItem())
                inside = inside || p == flick;
            if (inside && at->isVisible() && at->isEnabled())
                last = at;
        }
        QVERIFY2(last, qPrintable(id + ": no control takes the keyboard in the part"));
        last->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(flick->property("contentY").toReal() > 0);
        const QPointF shown = last->mapToItem(flick, QPointF(0, last->height()));
        QVERIFY2(shown.y() <= flick->height() + 1, qPrintable(id + ": the keyboard's control is not in view"));
        panels->close(id);
    }

    // Its screen gone (unplugged): a panel on it closes, as with Esc; one
    // on another screen stays.
    void screenGoneClosesItsPanel()
    {
        start();
        Panels *panels = m_host->panels();
        const QString id = "ushellnt.panel.keys";
        QVERIFY(panels->open(id, nullptr, false));
        QQuickView *w = panels->window(id);
        QVERIFY(w);
        QTRY_VERIFY(w->isVisible());
        QScreen *home = panels->home(id);
        QVERIFY(home);
        QScreen *other = nullptr;
        for (QScreen *s : QGuiApplication::screens())
            if (s != home)
                other = s;
        QVERIFY(other); // two-screens.json

        panels->screenGone(other);
        QTest::qWait(TestTime::ms(100));
        QVERIFY(panels->isOpen(id));

        QPointer<QQuickView> gone = w;
        panels->screenGone(home);
        QTRY_VERIFY(!panels->isOpen(id));
        QTRY_VERIFY(!gone || !gone->isVisible());
        QVERIFY(QGuiApplication::focusWindow() != gone.data() || !gone);
        // Opened again: placed on a screen that is there.
        QVERIFY(panels->open(id, nullptr, false));
        QVERIFY(panels->home(id));
        panels->close(id);
    }
};

QTEST_MAIN(TestPanels)
#include "tst_panels.moc"
