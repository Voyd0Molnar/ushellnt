// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The Apps widget in a real dock on two virtual screens, with the mock
// windows/1 and apps/1 provider in its own process. Clicks are real mouse
// events on the dock's window.

#include "barfocus.h"
#include "host.h"
#include "layouteditor.h"
#include "notices.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"
#include "winnumbers.h"

#include <QDir>
#include <algorithm>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleHints>
#include <QJSValue>
#include <QJsonObject>
#include <QPointer>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QWheelEvent>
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
    // Pins of the tray, hidden titles: never in the user's own state folder.
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-apps-state").toUtf8());
    return true;
}();

// Where the keyboard is, for a failure message: the focused window and its
// focused item.
static QString focusWhere()
{
    QWindow *w = QGuiApplication::focusWindow();
    auto *quick = qobject_cast<QQuickWindow *>(w);
    QQuickItem *item = quick ? quick->activeFocusItem() : nullptr;
    return QString("keyboard in %1, on %2 \"%3\"")
        .arg(w ? (w->title().isEmpty() ? QString(w->metaObject()->className()) : w->title()) : QString("no window"),
             item ? QString(item->metaObject()->className()) : QString("nothing"),
             item ? item->objectName() : QString());
}

class TestApps : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void start(const QByteArray &settings)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QFile in(QStringLiteral(TEST_SOURCE "/tests/apps-layout.json.in"));
        QVERIFY(in.open(QIODevice::ReadOnly));
        f.write(in.readAll().replace("%SETTINGS%", settings));
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000)); // once 14 s in the Windows VM right after a build
    }
    Surface *surface(const QString &screen)
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == screen)
                return s;
        return nullptr;
    }
    static QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        return TestItems::findItem(root, match);
    }
    // Every item under `root` whose objectName starts with `prefix`, in order.
    static QList<QQuickItem *> findAll(QQuickItem *root, const QString &prefix)
    {
        QList<QQuickItem *> found;
        if (root->objectName().startsWith(prefix))
            found << root;
        for (QQuickItem *c : root->childItems())
            found << findAll(c, prefix);
        return found;
    }
    QQuickItem *apps(const QString &screen)
    {
        return findItem(surface(screen)->contentItem(),
                        [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); });
    }
    QQuickItem *button(const QString &screen, const QString &appId)
    {
        return findItem(surface(screen)->contentItem(), [&](QQuickItem *i) { return i->objectName() == "app:" + appId; });
    }
    // "app.b:0 app.p:0 app.a:2" - the buttons in order with their window counts.
    QString summary(const QString &screen)
    {
        QStringList parts;
        for (const QVariant &v : apps(screen)->property("buttons").value<QJSValue>().toVariant().toList()) {
            const QVariantMap b = v.toMap();
            parts << QString("%1:%2").arg(b["appId"].toString()).arg(b["windows"].toList().size());
        }
        return parts.join(' ');
    }
    // Where a button is once it rests: pins and windows arrive one by one
    // and the dock centres itself on every one. (-1, -1) when it never rests.
    // fx: how far across the button, 0.5 = its centre.
    QPointF resting(const QString &screen, const QString &appId, qreal fx = 0.5)
    {
        QPointF p, last;
        int still = 0;
        QElapsedTimer timer;
        timer.start();
        while (still < 4 && timer.elapsed() < TestTime::ms(5000)) {
            QTest::qWait(40);
            QQuickItem *b = button(screen, appId);
            if (!b) {
                still = 0;
                continue;
            }
            p = b->mapToScene(QPointF(b->width() * fx, b->height() / 2));
            still = p == last ? still + 1 : 0;
            last = p;
        }
        return still >= 4 ? p : QPointF(-1, -1);
    }
    void click(const QString &screen, const QString &appId, Qt::MouseButton which = Qt::LeftButton,
               Qt::KeyboardModifiers keys = {})
    {
        const QPointF p = resting(screen, appId); // the click is never repeated
        QVERIFY2(p.x() >= 0, qPrintable(appId));
        QTest::mouseClick(surface(screen), which, keys, p.toPoint());
    }
    // A wheel notch over appId's button: angle > 0 away from the user (up).
    // `notches` wheel events of `angle` each, one right after the other at
    // one place (resting() alone waits 160 ms and more, longer than the
    // widget's rest between steps, so two calls are two steps).
    void wheel(const QString &screen, const QString &appId, int angle, int notches = 1)
    {
        const QPointF p = resting(screen, appId);
        QVERIFY2(p.x() >= 0, qPrintable(appId));
        QWindow *w = surface(screen);
        for (int i = 0; i < notches; ++i) {
            QWheelEvent e(p, w->mapToGlobal(p), QPoint(), QPoint(0, angle), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
            QGuiApplication::sendEvent(w, &e);
        }
    }
    // How many of the windows on `screen`'s buttons are minimised.
    int minimised(const QString &screen)
    {
        int n = 0;
        for (const QVariant &v : buttonList(screen))
            for (const QVariant &w : v.toMap()["windows"].toList())
                n += w.toMap()["state"].toInt() == 1;
        return n;
    }
    // Drags appId's button to just before beforeAppId's, in small steps.
    void drag(const QString &screen, const QString &appId, const QString &beforeAppId)
    {
        const QPointF from = resting(screen, appId);
        const QPointF to = resting(screen, beforeAppId, 0.2);
        QVERIFY2(from.x() >= 0 && to.x() >= 0, qPrintable(appId + " -> " + beforeAppId));
        QWindow *w = surface(screen);
        QTest::mousePress(w, Qt::LeftButton, {}, from.toPoint());
        for (int i = 1; i <= 12; ++i) {
            QTest::mouseMove(w, (from + (to - from) * (i / 12.0)).toPoint());
            QTest::qWait(20);
        }
        QTest::mouseRelease(w, Qt::LeftButton, {}, to.toPoint());
    }
    QVariantList buttonList(const QString &screen)
    {
        return apps(screen)->property("buttons").value<QJSValue>().toVariant().toList();
    }
    QString activeTitle(const QString &screen)
    {
        for (const QVariant &v : buttonList(screen))
            for (const QVariant &w : v.toMap()["windows"].toList())
                if (w.toMap()["active"].toBool())
                    return w.toMap()["title"].toString();
        return QString();
    }
    // Calls a method of a service as a widget would.
    void call(const char *service, const QString &js)
    {
        QQmlEngine *engine = qmlEngine(apps("left"));
        QObject *o = m_host->services()->get(engine, QString::fromLatin1(service), 1);
        QVERIFY(o);
        QJSValue f = engine->evaluate("(function(s) { " + js + " })");
        const QJSValue r = f.call({engine->newQObject(o)});
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
    }

    void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QByteArray bookmark(const QString &path, const QByteArray &app, const QByteArray &exec, const QByteArray &time)
    {
        return "<bookmark href=\"" + QUrl::fromLocalFile(path).toEncoded() + "\" added=\"" + time + "\" modified=\""
               + time + "\" visited=\"" + time + "\"><info><metadata owner=\"http://freedesktop.org\">"
               "<mime:mime-type type=\"text/plain\"/><bookmark:applications><bookmark:application name=\"" + app
               + "\" exec=\"&apos;" + exec + " %u&apos;\" modified=\"" + time + "\" count=\"1\"/>"
               "</bookmark:applications></metadata></info></bookmark>\n";
    }
    QString data() const { return m_dir.filePath("data"); }
    QString opened() const { return m_dir.filePath("opened.log"); }

private slots:
    // Recent files (Linux): a made-up desktop file for the mock's app.p and
    // a recently-used.xbel of our own; open() only writes a log. Never the
    // user's own list.
    void initTestCase()
    {
#ifndef Q_OS_WIN
        qputenv("XDG_DATA_HOME", data().toUtf8());
        qputenv("USHELLNT_RECENT_OPENED", opened().toUtf8());
        write(data() + "/applications/app.p.desktop",
              "[Desktop Entry]\nType=Application\nName=Fake Editor\nName[pl]=Edytor\nExec=env LANG=C fake-editor --new %U\n"
              "Actions=new-window;private;\n"
              "[Desktop Action other]\nExec=other %U\n" // not in Actions=: left out
              "[Desktop Action private]\nName=Private window\nExec=fake-editor --private %U\n"
              "[Desktop Action new-window]\nName=New window\nExec=fake-editor --new-window\n");
        for (const char *name : {"notes.txt", "plan.md", "photo.png"})
            write(m_dir.filePath(name), "x");
        const QByteArray head = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<xbel version=\"1.0\" "
                                "xmlns:bookmark=\"http://www.freedesktop.org/standards/desktop-bookmarks\" "
                                "xmlns:mime=\"http://www.freedesktop.org/standards/shared-mime-info\">\n";
        write(data() + "/recently-used.xbel",
              head
                  + bookmark(m_dir.filePath("plan.md"), "Fake Editor", "other-name", "2026-12-01T09:00:00Z") // by its name
                  + bookmark(m_dir.filePath("notes.txt"), "fake-editor", "fake-editor", "2026-12-02T10:00:00.123456Z") // by its program
                  + bookmark(m_dir.filePath("gone.txt"), "fake-editor", "fake-editor", "2026-12-03T10:00:00Z") // deleted since
                  + bookmark(m_dir.filePath("photo.png"), "viewer", "viewer", "2026-12-03T11:00:00Z") // another app's
                  + "</xbel>\n");
#endif
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // The menu of app.p starts with its recent files, newest first; one is
    // opened with the app; a file used later shows up without a restart.
    void recentFilesInTheMenu()
    {
#ifdef Q_OS_WIN
        QSKIP("the made-up list is the Linux one (recently-used.xbel)");
#endif
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QObject *recent = apps("left")->property("recent").value<QObject *>();
        QVERIFY(recent);
        auto names = [recent](const QString &appId) {
            QStringList out;
            for (const QVariant &v : recent->property("files").toMap().value(appId).toList())
                out << v.toMap().value("name").toString();
            return out.join(' ');
        };
        QTRY_COMPARE(names("app.p"), QString("notes.txt plan.md"));
        QVERIFY(!recent->property("files").toMap().contains("app.a"));
        // recent/1.2: each file's type icon, a theme name here; nothing
        // pinned (Linux has no pinned jump list items).
        QCOMPARE(recent->property("files").toMap().value("app.p").toList().value(0).toMap().value("iconName").toString(),
                 QString("text-plain"));
        QVERIFY(recent->property("pinned").isValid()); // the 1.2 handle
        QVERIFY(recent->property("pinned").toMap().isEmpty());
        // recent/1.1: the desktop file's actions, in the order of Actions=.
        auto tasks = [recent](const QString &appId) {
            QStringList out;
            for (const QVariant &v : recent->property("tasks").toMap().value(appId).toList())
                out << v.toMap().value("id").toString() + "=" + v.toMap().value("title").toString();
            return out.join(", ");
        };
        QTRY_COMPARE(tasks("app.p"), QString("new-window=New window, private=Private window"));

        click("left", "app.p", Qt::RightButton);
        QObject *menu = nullptr;
        for (QObject *o : apps("left")->children())
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                menu = o;
        QVERIFY(menu);
        QCOMPARE(menu->property("count").toInt(), 10 + 7); // "Recent", two files, "Tasks", two tasks, a line
        QQuickItem *item = nullptr;
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 1)));
        QVERIFY(item);
        QCOMPARE(item->property("text").toString(), QString("notes.txt"));
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 3)));
        QCOMPARE(item->property("text").toString(), QString("Tasks"));
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 5)));
        QCOMPARE(item->property("text").toString(), QString("Private window"));
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 7)));
        QCOMPARE(item->property("text").toString(), QString("pin app.p")); // then the menu as before
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 1)));
        QMetaObject::invokeMethod(item, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        auto log = [this] {
            QFile f(opened());
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        QTRY_COMPARE(log(), "app.p\t" + m_dir.filePath("notes.txt") + "\n");

        // A task: run by the provider.
        QTest::qWait(300);
        click("left", "app.p", Qt::RightButton);
        menu = nullptr;
        for (QObject *o : apps("left")->children())
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                menu = o;
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, 5)));
        QMetaObject::invokeMethod(item, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(log().endsWith("task\tapp.p\tprivate\n"));

        // A file used now: GTK replaces the whole file.
        QFile xbel(data() + "/recently-used.xbel");
        QVERIFY(xbel.open(QIODevice::ReadOnly));
        QByteArray content = xbel.readAll();
        xbel.close();
        write(m_dir.filePath("new.txt"), "x");
        content.replace("</xbel>", bookmark(m_dir.filePath("new.txt"), "fake-editor", "fake-editor", "2026-12-03T12:00:00Z") + "</xbel>");
        write(data() + "/recently-used.xbel.tmp", content);
        QVERIFY(QFile::remove(data() + "/recently-used.xbel"));
        QVERIFY(QFile::rename(data() + "/recently-used.xbel.tmp", data() + "/recently-used.xbel"));
        QTRY_COMPARE(names("app.p"), QString("new.txt notes.txt plan.md"));
    }

    void pinsFirstAndOwnScreenOnly()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0"));
    }
    void allScreens()
    {
        start("{\"screens\":\"all\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
    }
    void ungrouped()
    {
        start("{\"group\":false,\"screens\":\"all\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
    }
    void taskbarStyle()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
        // Too many windows for the screen: combined by app.
        for (int i = 0; i < 25; ++i)
            call("windows", "s.launch('app.a')");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:27"));
    }
    void taskbarCombine()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        cleanup();
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"never\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
        for (int i = 0; i < 25; ++i)
            call("windows", "s.launch('app.a')");
        QTRY_COMPARE(summary("left").count("app.a:1"), 27);
    }
    // Titles next to running windows; a pin without one is its icon alone;
    // the user can hide an app's titles, and that is kept.
    void taskbarTitles()
    {
        const QByteArray settings = "{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"never\"}";
        start(settings);
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "setLabel", Q_ARG(QVariant, "app.a"), Q_ARG(QVariant, true))); // from an earlier run
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
        QTRY_VERIFY(button("left", "app.a")->property("wide").toBool());
        QCOMPARE(button("left", "app.a")->property("label").toString(), QString("A one"));
        QVERIFY(!button("left", "app.p")->property("wide").toBool());
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "setLabel", Q_ARG(QVariant, "app.a"), Q_ARG(QVariant, false)));
        QTRY_VERIFY(!button("left", "app.a")->property("wide").toBool());
        QVERIFY(button("left", "app.b")->property("wide").toBool());
        QTRY_VERIFY(apps("right")->property("noLabels").toStringList().contains("app.a")); // the other monitor's widget too
        cleanup();
        start(settings);
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
        QTRY_VERIFY(button("left", "app.b")->property("wide").toBool());
        QVERIFY(!button("left", "app.a")->property("wide").toBool());
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "setLabel", Q_ARG(QVariant, "app.a"), Q_ARG(QVariant, true)));
        QTRY_VERIFY(button("left", "app.a")->property("wide").toBool());
    }
    // Icons only: no names anywhere, still a button per window.
    void taskbarIconsOnly()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"labels\":false}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1"));
        for (const QVariant &v : buttonList("left"))
            QCOMPARE(v.toMap()["label"].toString(), QString());
        QVERIFY(!button("left", "app.a")->property("wide").toBool());
        QCOMPARE(button("left", "app.a")->property("tip").toString(), QString("A one")); // the name is in the tooltip
    }
    // A combined taskbar button lists its windows: a click on one brings it
    // up, its x closes it.
    void combinedButtonListsWindows()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        auto openList = [this]() -> QObject * {
            click("left", "app.a");
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < TestTime::ms(3000)) {
                QObject *list = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList");
                if (list && list->property("opened").toBool())
                    return list;
                QTest::qWait(20);
            }
            return nullptr;
        };
        auto rows = [](QObject *list) {
            QList<QQuickItem *> found;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *i) {
                if (i->objectName().startsWith("window:"))
                    found << i;
                for (QQuickItem *c : i->childItems())
                    walk(c);
            };
            walk(list->property("contentItem").value<QQuickItem *>());
            return found;
        };
        QObject *list = openList();
        QVERIFY(list);
        QTRY_COMPARE(rows(list).size(), 2);
        QQuickItem *second = rows(list).at(1);
        const QString title = second->property("modelData").toMap()["title"].toString();
        QTest::mouseClick(second->window(), Qt::LeftButton, {},
                          second->mapToScene(QPointF(60, second->height() / 2)).toPoint());
        QTRY_COMPARE(activeTitle("left"), title);
        QTRY_VERIFY(!list->property("visible").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);

        list = openList();
        QVERIFY(list);
        QTRY_COMPARE(rows(list).size(), 2);
        QObject *close = TestItems::findChild<QObject *>(rows(list).at(0), "close");
        QVERIFY(close);
        QMetaObject::invokeMethod(close, "clicked");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1"));
        QTRY_COMPARE(rows(list).size(), 1);
        QMetaObject::invokeMethod(list, "close");
    }
    // Dragging: a pin moves among the pins, a running app dropped among
    // them is pinned, running windows keep the place they were dropped in.
    // (Ungrouped, a pinned app's windows stand in its pin's place.)
    void dragMovesButtons()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        drag("left", "app.p", "app.b");
        QTRY_COMPARE(summary("left"), QString("app.p:0 app.b:0 app.a:2"));
        drag("left", "app.a", "app.b");
        QTRY_COMPARE(summary("left"), QString("app.p:0 app.a:2 app.b:0"));
        cleanup();

        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"never\"}");
        call("windows", "s.launch('app.x')");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1 app.a:1 app.x:1"));
        const QString before = activeTitle("left");
        drag("left", "app.x", "app.a");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.x:1 app.a:1 app.a:1"));
        // A drag is not a click.
        QTest::qWait(300);
        QCOMPARE(activeTitle("left"), before);
    }
    void clickPinLaunches()
    {
        start("{}");
        QTRY_VERIFY(button("left", "app.p"));
        click("left", "app.p");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:1 app.a:2"));
    }
    void clickActivatesThenMinimises()
    {
        start("{}");
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0"));
        click("right", "app.b");
        QTRY_VERIFY(button("right", "app.b")->property("active").toBool());
        click("right", "app.b");
        QTRY_VERIFY(!button("right", "app.b")->property("active").toBool());
        click("right", "app.b"); // minimised: comes back
        QTRY_VERIFY(button("right", "app.b")->property("active").toBool());
    }
    void clickCyclesWindows()
    {
        start("{}");
        QTRY_VERIFY(button("left", "app.a"));
        for (const char *expected : {"A one", "A two", "A one"}) {
            click("left", "app.a");
            QTRY_COMPARE(activeTitle("left"), QString(expected));
        }
    }
    void winNumbersGoToTheActiveWindowsMonitor()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0"));
        QTest::qWait(200);
        // Active window on the right: Win+1 is app.b there - its window comes up.
        WinNumbers::press(1, false, "right");
        QTRY_VERIFY(button("right", "app.b")->property("active").toBool());
        // On the left Win+2 starts the pinned app.p, Win+Shift+3 opens another app.a.
        WinNumbers::press(2, false, "left");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:1 app.a:2"));
        WinNumbers::press(3, true, "left");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:1 app.a:3"));
        // No dock on the active window's monitor: the primary one ("left") answers.
        WinNumbers::press(2, true, "elsewhere");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:2 app.a:3"));
        // Past the last button: nothing.
        WinNumbers::press(9, false, "left");
        QTest::qWait(200);
        QCOMPARE(summary("left"), QString("app.b:0 app.p:2 app.a:3"));
    }
    void middleClickOpensAnother()
    {
        start("{}");
        QTRY_VERIFY(button("left", "app.a"));
        click("left", "app.a", Qt::MiddleButton);
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:3"));
    }
    // Shift+click opens another window too, as on Windows' taskbar.
    void shiftClickOpensAnother()
    {
        start("{}");
        QTRY_VERIFY(button("left", "app.a"));
        click("left", "app.a", Qt::LeftButton, Qt::ShiftModifier);
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:3"));
    }
    // "middleClick": "close" - a middle click closes the app's top window;
    // Win+Shift+n (a middle click from the keyboard) still opens a new one.
    void middleClickCanClose()
    {
        start("{\"middleClick\":\"close\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        click("left", "app.a", Qt::MiddleButton);
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:1"));
        QTest::qWait(200);
        WinNumbers::press(3, true, "left");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
    }
    // Ctrl+click goes to the app's next window - on a taskbar's combined
    // button too, which a plain click opens the list of.
    void ctrlClickCyclesOnTheTaskbar()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        for (const char *expected : {"A one", "A two", "A one"}) {
            click("left", "app.a", Qt::LeftButton, Qt::ControlModifier);
            QTRY_COMPARE(activeTitle("left"), QString(expected));
        }
        QObject *list = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList");
        QVERIFY(!list || !list->property("opened").toBool());
    }
    // "wheelCycles": the wheel over a button goes through the app's windows
    // in a fixed order (by id), down on and up back; off, it does nothing.
    void wheelGoesThroughWindows()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        const QString before = activeTitle("left");
        wheel("left", "app.a", -120);
        QTest::qWait(300);
        QCOMPARE(activeTitle("left"), before);
        cleanup();

        start("{\"wheelCycles\":true}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        // The titles in id order.
        QList<QPair<qulonglong, QString>> byId;
        for (const QVariant &v : buttonList("left"))
            if (v.toMap()["appId"] == "app.a")
                for (const QVariant &w : v.toMap()["windows"].toList())
                    byId.append({w.toMap()["windowId"].toULongLong(), w.toMap()["title"].toString()});
        std::sort(byId.begin(), byId.end());
        QCOMPARE(byId.size(), 2);
        // None of them active (app.b's window, on the right, is): down
        // starts at the first. Made so first if the mock starts otherwise.
        if (activeTitle("left").startsWith("A ")) {
            click("right", "app.b");
            QTRY_VERIFY(!activeTitle("left").startsWith("A "));
            QTest::qWait(150);
        }
        wheel("left", "app.a", -120);
        QTRY_COMPARE(activeTitle("left"), byId[0].second);
        QTest::qWait(150);
        wheel("left", "app.a", -120);
        QTRY_COMPARE(activeTitle("left"), byId[1].second);
        QTest::qWait(150);
        wheel("left", "app.a", -120); // past the last: round to the first
        QTRY_COMPARE(activeTitle("left"), byId[0].second);
        QTest::qWait(150);
        wheel("left", "app.a", 120); // up: back
        QTRY_COMPARE(activeTitle("left"), byId[1].second);
        // Two notches at once are one step (the 120 ms rest between steps).
        QTest::qWait(150);
        wheel("left", "app.a", -120, 2);
        QTRY_COMPARE(activeTitle("left"), byId[0].second);
        QTest::qWait(300);
        QCOMPARE(activeTitle("left"), byId[0].second);
    }
    // Show desktop minimises every window; again, brings back those it did.
    void showDesktopAndBack()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QCOMPARE(minimised("left"), 0);
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "showDesktop"));
        QTRY_COMPARE(minimised("left"), 2);
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "showDesktop"));
        QTRY_COMPARE(minimised("left"), 0);
    }
    // A file held over a button brings its window up (the timer's end is
    // the fileHeld signal; a real drag cannot be made offscreen).
    void fileHeldBringsTheWindowUp()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "showDesktop"));
        QTRY_COMPARE(minimised("left"), 2);
        QQuickItem *b = button("left", "app.a");
        QVERIFY(b);
        QVERIFY(QMetaObject::invokeMethod(b, "fileHeld"));
        QTRY_COMPARE(minimised("left"), 1);
        QVERIFY(!activeTitle("left").isEmpty());
        // A pin without windows: nothing to bring up, nothing started.
        QQuickItem *pin = button("left", "app.p");
        QVERIFY(pin);
        QVERIFY(QMetaObject::invokeMethod(pin, "fileHeld"));
        QTest::qWait(200);
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
    }
    // Ctrl+Shift+click asks windows/1.6 to start the app as administrator
    // (the mock only logs it: no UAC in a test) and opens no new window;
    // "Run as administrator" in the menu does the same; a packaged app's
    // AUMID is never offered.
    // "Restart µShellNT" / "Quit µShellNT" in Start's right-click menu go
    // the one way out (Host::leave; only remembered here, a dry run); quit
    // asks first only while Windows' taskbar is hidden for the shell (not
    // in this layout: the real taskbar is never hidden by a test).
    void leaveFromStart()
    {
        qputenv("USHELLNT_QUIT_DRYRUN", "1");
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_QUIT_DRYRUN"); });
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QQuickItem *list = apps("left");
        QVariant confirm;
        QVERIFY(QMetaObject::invokeMethod(list, "leaveShell", Q_RETURN_ARG(QVariant, confirm), Q_ARG(QVariant, QVariant(true))));
        QCOMPARE(Host::lastLeave(), QString("restart"));
        QVERIFY(QMetaObject::invokeMethod(list, "leaveShell", Q_RETURN_ARG(QVariant, confirm), Q_ARG(QVariant, QVariant(false))));
        QVERIFY(confirm.isNull() || !confirm.value<QObject *>()); // nothing to confirm: the taskbar is not hidden
        QCOMPARE(Host::lastLeave(), QString("quit"));
#ifdef Q_OS_WIN
        // The menu itself (the Start button shows on Windows only).
        QQuickItem *startButton = findItem(surface("left")->contentItem(),
                                           [](QQuickItem *i) { return i->objectName() == "startButton"; });
        QVERIFY(startButton);
        QTest::mouseClick(surface("left"), Qt::RightButton, {},
                          startButton->mapToScene(QPointF(startButton->width() / 2, startButton->height() / 2)).toPoint());
        QObject *menu = nullptr;
        QTRY_VERIFY([&] {
            for (QObject *o : list->children())
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    menu = o;
            return menu != nullptr;
        }());
        QStringList names;
        for (int i = 0; i < menu->property("count").toInt(); ++i) {
            QQuickItem *it = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, i));
            if (it && it->isVisible())
                names << it->objectName();
        }
        QVERIFY2(names.contains("restartShell") && names.contains("quitShell"), qPrintable(names.join(' ')));
        QMetaObject::invokeMethod(menu, "close");
#endif
    }

    void runAsAdministrator()
    {
        const QString log = m_dir.filePath("mock-elevated.log");
        QFile::remove(log);
        qputenv("USHELLNT_MOCK_LOG", log.toUtf8());
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_MOCK_LOG"); });
        auto logged = [log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(ForegroundGate().permit("notKiosk")); // not in kiosk mode

        QVariant may;
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "canRunAsAdmin", Q_RETURN_ARG(QVariant, may), Q_ARG(QVariant, QVariant(QString("app.a")))));
        QVERIFY(may.toBool());
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "canRunAsAdmin", Q_RETURN_ARG(QVariant, may),
                                          Q_ARG(QVariant, QVariant(QString("Microsoft.WindowsCalculator_8wekyb3d8bbwe!App")))));
        QVERIFY(!may.toBool()); // packaged: cannot run elevated
        QVERIFY(QMetaObject::invokeMethod(apps("left"), "canRunAsAdmin", Q_RETURN_ARG(QVariant, may),
                                          Q_ARG(QVariant, QVariant(QString("C:/Tools/odd!name/tool.exe")))));
        QVERIFY(may.toBool()); // a path with "!" in it is still a desktop app

        click("left", "app.a", Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(logged().contains("launch-elevated app.a\n"));
        QTest::qWait(300);
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2")); // no ordinary new window

        click("left", "app.a", Qt::RightButton);
        QObject *menu = nullptr;
        for (QObject *o : apps("left")->children())
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                menu = o;
        QVERIFY(menu);
        QQuickItem *item = nullptr;
        for (int i = 0; i < menu->property("count").toInt(); ++i) {
            QQuickItem *it = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, i));
            if (it && it->objectName() == "runAsAdmin")
                item = it;
        }
        QVERIFY(item);
        QVERIFY(item->isVisible());
        QFile::remove(log);
        QMetaObject::invokeMethod(item, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(logged().contains("launch-elevated app.a\n"));
    }

    // "Run as administrator" that started nothing (windows/1.7's
    // launchElevatedFailed): the bar asked from says why, once; the user's
    // own "No" in the UAC prompt says nothing. Too many dropped files get
    // their own line.
    void runAsAdministratorTellsWhy()
    {
        const QString log = m_dir.filePath("mock-elevated-failed.log");
        QFile::remove(log);
        qputenv("USHELLNT_MOCK_LOG", log.toUtf8());
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_MOCK_LOG"); });
        auto logged = [log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(ForegroundGate().permit("notKiosk"));
        QQuickItem *list = apps("left");
        if (!Notices::instance())
            QSKIP("no notices in this shell");
        const int before = Notices::instance()->history().size();

        // The system refused: one notice, from this bar only.
        QVariant asked;
        QVERIFY(QMetaObject::invokeMethod(list, "runAsAdmin", Q_RETURN_ARG(QVariant, asked),
                                          Q_ARG(QVariant, QVariant(QString("app.elevfails")))));
        QVERIFY(asked.toBool());
        QTRY_VERIFY2(logged().contains("launch-elevated failed app.elevfails\n"), qPrintable(logged()));
        QTRY_COMPARE(Notices::instance()->history().size(), before + 1);
        const QVariantMap notice = Notices::instance()->history().constFirst().toMap();
        QVERIFY2(notice.value("title").toString().contains("app.elevfails"), qPrintable(notice.value("title").toString()));
        QVERIFY2(notice.value("title").toString().contains("administrator"), qPrintable(notice.value("title").toString()));
        QCOMPARE(notice.value("kind").toString(), QString("failed"));

        // The user said No: nothing to tell.
        QVERIFY(QMetaObject::invokeMethod(list, "runAsAdmin", Q_RETURN_ARG(QVariant, asked),
                                          Q_ARG(QVariant, QVariant(QString("app.uacno")))));
        QVERIFY(asked.toBool());
        QTRY_VERIFY2(logged().contains("launch-elevated cancelled app.uacno\n"), qPrintable(logged()));
        QTest::qWait(300);
        QCOMPARE(Notices::instance()->history().size(), before + 1);

        // 101 files: "tooMany", with its own line.
        QVariantList urls;
        for (int i = 0; i < 101; ++i)
            urls << QUrl::fromLocalFile(m_dir.filePath(QString("many-%1.txt").arg(i)));
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(list, "openFilesWith", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QString("app.p"))), Q_ARG(QVariant, QVariant(urls))));
        QCOMPARE(result.toString(), QString("launched"));
        QTRY_VERIFY2(logged().contains("launchWith refused tooMany app.p\n"), qPrintable(logged()));
        QTRY_COMPARE(Notices::instance()->history().size(), before + 2);
        QVERIFY2(Notices::instance()->history().constFirst().toMap().value("body").toString().contains("Too many"),
                 qPrintable(Notices::instance()->history().constFirst().toMap().value("body").toString()));
    }

    // Files dropped on an app's button open with that app (windows/1.7;
    // the mock only logs it). The drop itself is the button's filesDropped
    // signal: a real drag cannot be made offscreen. Two local files reach
    // the provider as paths (decoded from their file: URLs); a web address
    // is not taken, nothing is asked; a path the provider refuses, and an
    // app that takes no files, end in one notice, from the bar dropped on.
    void filesDroppedOpenWithTheApp()
    {
        const QString log = m_dir.filePath("mock-launchwith.log");
        QFile::remove(log);
        qputenv("USHELLNT_MOCK_LOG", log.toUtf8());
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_MOCK_LOG"); });
        auto logged = [log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString one = m_dir.filePath("dropped one.txt");
        const QString two = m_dir.filePath("dropped #2 100%.txt");
        for (const QString &path : {one, two}) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QQuickItem *list = apps("left");
        QVariant may;
        QVERIFY(QMetaObject::invokeMethod(list, "canOpenFiles", Q_RETURN_ARG(QVariant, may), Q_ARG(QVariant, QVariant(QString("app.p")))));
        QVERIFY(may.toBool());

        // The pinned app's button, as a drop of the two files.
        QQuickItem *pin = button("left", "app.p");
        QVERIFY(pin);
        QCOMPARE(pin->property("filesAppId").toString(), QString("app.p"));
        const QVariantList urls{QUrl::fromLocalFile(one), QUrl::fromLocalFile(two)};
        QVERIFY(QMetaObject::invokeMethod(pin, "filesDropped", Q_ARG(QVariant, QVariant(urls))));
        QTRY_VERIFY2(logged().contains("launchWith app.p " + one + "|" + two + "\n"), qPrintable(logged()));
        QTest::qWait(200);
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2")); // nothing else started

        // A web address: not taken, the provider is not asked.
        QFile::remove(log);
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(list, "openFilesWith", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QString("app.p"))),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(one),
                                                                                QUrl("https://example.com/a.txt")}))));
        QCOMPARE(result.toString(), QString("remote"));
        QVariant path;
        QVERIFY(QMetaObject::invokeMethod(list, "localPathOf", Q_RETURN_ARG(QVariant, path),
                                          Q_ARG(QVariant, QVariant(QUrl("ftp://example.com/a.txt")))));
        QCOMPARE(path.toString(), QString());
        QTest::qWait(300);
        QVERIFY2(!logged().contains("launchWith"), qPrintable(logged()));

        // A file that is not there: the provider refuses, one notice says so.
        const int before = Notices::instance() ? Notices::instance()->history().size() : 0;
        QVERIFY(QMetaObject::invokeMethod(list, "openFilesWith", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QString("app.p"))),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(m_dir.filePath("gone.txt"))}))));
        QCOMPARE(result.toString(), QString("launched"));
        QTRY_VERIFY2(logged().contains("launchWith refused paths app.p\n"), qPrintable(logged()));
        if (Notices::instance()) {
            QTRY_COMPARE(Notices::instance()->history().size(), before + 1);
            const QVariantMap notice = Notices::instance()->history().constFirst().toMap();
            QVERIFY2(notice.value("title").toString().contains("pin app.p"), qPrintable(notice.value("title").toString()));
            QCOMPARE(notice.value("kind").toString(), QString("failed"));
        }

        // An app that takes no files: nothing opens with another one; a notice.
        QVERIFY(QMetaObject::invokeMethod(list, "openFilesWith", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QString("app.nofiles"))),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(one)}))));
        QCOMPARE(result.toString(), QString("launched"));
        QTRY_VERIFY2(logged().contains("launchWith refused unsupported app.nofiles\n"), qPrintable(logged()));
        if (Notices::instance()) {
            QTRY_COMPARE(Notices::instance()->history().size(), before + 2); // once, not from every bar
            QVERIFY(Notices::instance()->history().constFirst().toMap().value("title").toString().contains("app.nofiles"));
        }

        // Start takes no files.
        QQuickItem *startButton = findItem(surface("left")->contentItem(),
                                           [](QQuickItem *i) { return i->objectName() == "startButton"; });
        if (startButton)
            QCOMPARE(startButton->property("filesAppId").toString(), QString());
    }

    // Win+T (or `ushellnt msg focus apps`): the keyboard into the apps. The
    // bar may take it only meanwhile; arrows move, Enter is a click, Esc gives
    // it back and the bar takes no keyboard again. Screen readers hear each
    // button's app.
    void keyboardIntoTheApps()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTest::qWait(200);
        Surface *bar = surface("left");
        QQuickItem *list = apps("left");
        QVERIFY(bar->flags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(!list->property("keyNavigating").toBool());
        auto keyName = [&] {
            QQuickItem *k = list->property("keyItem").value<QQuickItem *>();
            return k ? k->objectName() : QString();
        };

        // The letter goes to the bar on the active window's monitor.
        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY(list->property("keyNavigating").toBool());
        QTRY_VERIFY(list->hasActiveFocus());
        QVERIFY(!(bar->flags() & Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!keyName().isEmpty());

        QTest::keyClick(bar, Qt::Key_Home);
#ifdef Q_OS_WIN
        QTRY_COMPARE(keyName(), QString("startButton")); // Start first, as on Windows' taskbar
        QTest::keyClick(bar, Qt::Key_Right);
#endif
        QTRY_COMPARE(keyName(), QString("app:app.b"));
        QTest::keyClick(bar, Qt::Key_Right);
        QTRY_COMPARE(keyName(), QString("app:app.p"));
        // The ring on that button alone.
        auto ring = [&](const QString &appId) {
            QQuickItem *b = button("left", appId);
            QQuickItem *r = b ? findItem(b, [](QQuickItem *i) { return i->objectName() == "focusRing"; }) : nullptr;
            return r && r->isVisible();
        };
        QVERIFY(ring("app.p"));
        QVERIFY(!ring("app.b"));
        // Enter is a click: the pinned app.p starts.
        QTest::keyClick(bar, Qt::Key_Return);
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:1 app.a:2"));
        // Past the last one it stays on the last.
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QTest::keyClick(bar, Qt::Key_Right);
        QCOMPARE(keyName(), QString("app:app.a"));

        // Esc: the keyboard goes back, the bar takes none again.
        QTest::keyClick(bar, Qt::Key_Escape);
        QTRY_VERIFY(!list->property("keyNavigating").toBool());
        QVERIFY(bar->flags() & Qt::WindowDoesNotAcceptFocus);
        QTRY_VERIFY(!list->hasActiveFocus());
        QCOMPARE(keyName(), QString());
        QVERIFY(!ring("app.a"));

        // Accessible names: the apps' own, and the list says what it is.
        QQuickItem *a = button("left", "app.a");
        QVERIFY(a);
        const QString name = QQmlProperty::read(a, "Accessible.name", qmlContext(a)).toString();
        QVERIFY2(!name.isEmpty(), "an app button has no accessible name");
        QCOMPARE(name, a->property("tip").toString());
        QVERIFY(!QQmlProperty::read(list, "Accessible.name", qmlContext(list)).toString().isEmpty());

        // A letter nothing answers: no.
        QVERIFY(!WinNumbers::pressLetter("Q", "left"));
    }
    // Shift+F10 (or the menu key) opens a button's menu at the button, not
    // at the pointer: under it on this horizontal dock, or flipped above it
    // where the screen ends. Closed, the keyboard is on that button again.
    void keyboardMenuAtTheButton()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTest::qWait(200);
        Surface *bar = surface("left");
        QQuickItem *list = apps("left");
        auto keyName = [&] {
            QQuickItem *k = list->property("keyItem").value<QQuickItem *>();
            return k ? k->objectName() : QString();
        };
        // The menu open now (made with the list as its parent), or null.
        auto openMenu = [&]() -> QObject * {
            const QList<QObject *> all = TestItems::findChildren<QObject *>(list);
            for (QObject *o : all)
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    return o;
            return nullptr;
        };
        QVERIFY(!openMenu());

        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QQuickItem *b = button("left", "app.a");
        QVERIFY(b);

        QTest::keyClick(bar, Qt::Key_F10, Qt::ShiftModifier);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openMenu()));
        // In the list's coordinates: the menu's place is in its parent's.
        // Placed again once open and laid out (its size is only sure then):
        // waited for, as the user sees it settle.
        QString where;
        const auto atTheButton = [&] {
            QQuickItem *menuParent = menu->property("parent").value<QQuickItem *>();
            if (!menuParent) {
                where = "the menu has no parent";
                return false;
            }
            const QPointF at = menuParent->mapToItem(list, QPointF(menu->property("x").toReal(), menu->property("y").toReal()));
            const QPointF buttonAt = b->mapToItem(list, QPointF(0, 0));
            const qreal h = menu->property("height").toReal();
            where = QString("menu at %1,%2 (height %3), button at %4,%5 (height %6)")
                        .arg(at.x()).arg(at.y()).arg(h).arg(buttonAt.x()).arg(buttonAt.y()).arg(b->height());
            return qAbs(at.x() - buttonAt.x()) <= 2
                   && (qAbs(at.y() - (buttonAt.y() + b->height())) <= 2 || qAbs(at.y() + h - buttonAt.y()) <= 2);
        };
        QTRY_VERIFY2(atTheButton(), qPrintable(where));

        // Closed (Esc in it, or a choice): the keyboard on the same button.
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!openMenu());
        QTRY_VERIFY(list->hasActiveFocus());
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QVERIFY(list->property("keyNavigating").toBool());

        // The menu key does the same.
        QTest::keyClick(bar, Qt::Key_Menu);
        QTRY_VERIFY((menu = openMenu()));
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!openMenu());
        // Esc once the keyboard is back on the list, as a person presses it
        // (VM run 24: pressed at once, it went to the closing menu's window).
        QTRY_VERIFY2(list->hasActiveFocus(), qPrintable(focusWhere()));

        QTest::keyClick(bar, Qt::Key_Escape);
        QTRY_VERIFY2(!list->property("keyNavigating").toBool(), qPrintable(focusWhere()));
    }
    // Enter on a combined taskbar button: its window list takes the
    // keyboard. Arrows move the ring from window to window, screen readers
    // hear each window's title, Shift+F10 opens that window's menu at its
    // row, Enter brings it up, Delete closes it, Esc goes back to the button.
    void keyboardInTheWindowList()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        QTest::qWait(200);
        Surface *bar = surface("left");
        QQuickItem *list = apps("left");
        auto keyName = [&] {
            QQuickItem *k = list->property("keyItem").value<QQuickItem *>();
            return k ? k->objectName() : QString();
        };
        auto rows = [](QQuickItem *content) {
            QList<QQuickItem *> found;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *i) {
                if (i->objectName().startsWith("window:"))
                    found << i;
                for (QQuickItem *c : i->childItems())
                    walk(c);
            };
            walk(content);
            return found;
        };
        auto ring = [](QQuickItem *row) {
            QQuickItem *r = findItem(row, [](QQuickItem *i) { return i->objectName() == "windowRing"; });
            return r && r->isVisible();
        };
        // app.a's list, open with the keyboard in it; null otherwise.
        auto openByKeys = [&]() -> QObject * {
            QTest::keyClick(bar, Qt::Key_Return);
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < TestTime::ms(3000)) {
                QObject *popup = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList");
                if (popup && popup->property("opened").toBool()) {
                    QQuickItem *keys = popup->property("card").value<QQuickItem *>(); // the list, in the scrolling area
                    if (keys && keys->hasActiveFocus())
                        return popup;
                }
                QTest::qWait(20);
            }
            return nullptr;
        };
        auto giveBack = qScopeGuard([] { BarFocus::instance()->giveBack(false); });

        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));

        QObject *popup = openByKeys();
        QVERIFY(popup);
        QQuickItem *keys = popup->property("card").value<QQuickItem *>();
        QVERIFY(keys);
        QCOMPARE(keys->objectName(), QString("windowListKeys"));
        QVERIFY(!QQmlProperty::read(keys, "Accessible.name", qmlContext(keys)).toString().isEmpty());
        QQuickWindow *win = keys->window();
        QVERIFY(win);
        QTRY_COMPARE(rows(keys).size(), 2);
        const int first = popup->property("keyIndex").toInt();
        const int other = 1 - first;
        QTRY_VERIFY(ring(rows(keys).at(first)));
        QVERIFY(!ring(rows(keys).at(other)));

        QTest::keyClick(win, other > first ? Qt::Key_Right : Qt::Key_Left);
        QTRY_COMPARE(popup->property("keyIndex").toInt(), other);
        QTRY_VERIFY(ring(rows(keys).at(other)));
        QVERIFY(!ring(rows(keys).at(first)));
        QQuickItem *row = rows(keys).at(other);
        const QVariantMap window = row->property("modelData").toMap();
        const QString title = window["title"].toString();
        QVERIFY(!title.isEmpty());
        QCOMPARE(QQmlProperty::read(row, "Accessible.name", qmlContext(row)).toString(), title);
        // Past the last one it stays there.
        QTest::keyClick(win, Qt::Key_End);
        QTest::keyClick(win, Qt::Key_Down);
        QTRY_COMPARE(popup->property("keyIndex").toInt(), 1);
        QTest::keyClick(win, other == 1 ? Qt::Key_End : Qt::Key_Home);
        QTRY_COMPARE(popup->property("keyIndex").toInt(), other);

        // Shift+F10: that window's menu, at its row.
        auto openMenu = [&]() -> QObject * {
            const QList<QObject *> all = TestItems::findChildren<QObject *>(keys);
            for (QObject *o : all)
                if (o->objectName() == "windowMenu" && o->property("visible").toBool())
                    return o;
            return nullptr;
        };
        QTest::keyClick(win, Qt::Key_F10, Qt::ShiftModifier);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openMenu()));
        QCOMPARE(menu->property("window").toMap()["windowId"], window["windowId"]);
        // Under its row or above it, once placed (see keyboardMenuAtTheButton).
        QString where;
        const auto atTheRow = [&] {
            QQuickItem *menuParent = menu->property("parent").value<QQuickItem *>();
            if (!menuParent) {
                where = "the menu has no parent";
                return false;
            }
            const QPointF at = menuParent->mapToItem(row, QPointF(menu->property("x").toReal(), menu->property("y").toReal()));
            const qreal h = menu->property("height").toReal();
            where = QString("menu at %1,%2 (height %3), row height %4").arg(at.x()).arg(at.y()).arg(h).arg(row->height());
            return qAbs(at.y() - row->height()) <= 2 || qAbs(at.y() + h) <= 2;
        };
        QTRY_VERIFY2(atTheRow(), qPrintable(where));
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!openMenu());
        QTRY_VERIFY(keys->hasActiveFocus()); // back on the list

        // Enter: that window comes up and takes the keyboard - the list
        // closes and the bar gives the keyboard up, it does not come back.
        QTest::keyClick(win, Qt::Key_Return);
        QTRY_COMPARE(activeTitle("left"), title);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QTRY_VERIFY(!list->property("keyNavigating").toBool());
        QVERIFY(bar->flags() & Qt::WindowDoesNotAcceptFocus);

        // Delete closes the window the ring is on, as its x does.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY2(list->hasActiveFocus(), qPrintable(focusWhere()));
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        popup = openByKeys();
        QVERIFY(popup);
        keys = popup->property("card").value<QQuickItem *>();
        win = keys->window();
        QTRY_COMPARE(rows(keys).size(), 2);
        QTest::keyClick(win, Qt::Key_Delete);
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:1"));
        QTRY_COMPARE(rows(keys).size(), 1);
        QCOMPARE(popup->property("keyIndex").toInt(), 0);

        // Esc: closed, the keyboard on the button, still in the bar.
        QTest::keyClick(win, Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QTRY_VERIFY2(list->hasActiveFocus(), qPrintable(focusWhere()));
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QVERIFY(list->property("keyNavigating").toBool());
        QTest::keyClick(bar, Qt::Key_Escape);
        QTRY_VERIFY(!list->property("keyNavigating").toBool());
    }
    // Forty windows of one app: the list is kept to the room above the
    // dock and scrolls; End takes the keyboard's ring to the last window,
    // which is scrolled into view, Home back to the first.
    void longWindowListScrolls()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        for (int i = 0; i < 38; ++i)
            call("windows", "s.launch('app.a')");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:40"));
        QTest::qWait(200);
        Surface *bar = surface("left");
        QQuickItem *list = apps("left");
        auto giveBack = qScopeGuard([] { BarFocus::instance()->giveBack(false); });
        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(bar, Qt::Key_End);
        auto keyName = [&] {
            QQuickItem *k = list->property("keyItem").value<QQuickItem *>();
            return k ? k->objectName() : QString();
        };
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QTest::keyClick(bar, Qt::Key_Return);

        QObject *popup = nullptr;
        QTRY_VERIFY((popup = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList"))
                    && popup->property("opened").toBool());
        QQuickItem *keys = popup->property("card").value<QQuickItem *>();
        QVERIFY(keys);
        QTRY_VERIFY(keys->hasActiveFocus());
        auto *scroller = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        QCOMPARE(scroller->objectName(), QString("popoverScroller"));
        QTRY_COMPARE(findAll(keys, "window:").size(), 40);

        // Kept to the room above the dock: the free area of "left" less the
        // 8 px margin, up to the button less the 6 px gap.
        QQuickItem *anchorButton = button("left", "app.a");
        const QRect area = QGuiApplication::screenAt(anchorButton->mapToGlobal(QPointF(4, 4)).toPoint())->availableGeometry();
        const double room = anchorButton->mapToGlobal(QPointF(0, 0)).y() - 6 - (area.top() + 8);
        QTRY_VERIFY(popup->property("naturalHeight").toDouble() > room); // the card's whole height (implicitHeight is kept to the room)
        QVERIFY2(popup->property("height").toDouble() <= room + 0.5,
                 qPrintable(QString("height %1, room %2").arg(popup->property("height").toDouble()).arg(room)));
        QVERIFY(popup->property("scrolls").toBool());

        // End: the last window, in view.
        QTest::keyClick(keys->window(), Qt::Key_End);
        QTRY_COMPARE(popup->property("keyIndex").toInt(), 39);
        QTRY_VERIFY(scroller->property("contentY").toDouble() > 0);
        QQuickItem *last = findAll(keys, "window:").last();
        QTRY_VERIFY2(last->mapToItem(scroller, QPointF(0, 0)).y() >= 0
                         && last->mapToItem(scroller, QPointF(0, last->height())).y() <= scroller->height() + 0.5,
                     qPrintable(QString("row at %1 in %2").arg(last->mapToItem(scroller, QPointF(0, 0)).y()).arg(scroller->height())));
        // Home: the first window, in view again.
        QTest::keyClick(keys->window(), Qt::Key_Home);
        QTRY_COMPARE(popup->property("keyIndex").toInt(), 0);
        QQuickItem *first = findAll(keys, "window:").first();
        QTRY_VERIFY(first->mapToItem(scroller, QPointF(0, 0)).y() >= 0);

        QTest::keyClick(keys->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QTest::keyClick(bar, Qt::Key_Escape);
    }
    // The arrow away from the bar's edge (Up on this dock at the bottom) on a
    // button whose window has thumbnail buttons: their strip opens with the
    // keyboard on its first button; arrows move, Enter presses, Esc goes
    // back to the app's button.
    void keyboardIntoTheStrip()
    {
        const QString log = m_dir.filePath("mock-strip.log");
        QFile::remove(log);
        qputenv("USHELLNT_MOCK_LOG", log.toUtf8());
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_MOCK_LOG"); });
        auto logged = [log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:thumbs:1:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());
        QTest::qWait(200);
        Surface *bar = surface("left");
        QQuickItem *list = apps("left");
        auto keyName = [&] {
            QQuickItem *k = list->property("keyItem").value<QQuickItem *>();
            return k ? k->objectName() : QString();
        };
        auto giveBack = qScopeGuard([] { BarFocus::instance()->giveBack(false); });

        QVERIFY(WinNumbers::pressLetter("T", "left"));
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QVERIFY(!list->property("thumbStrip").value<QObject *>()); // not for the keyboard passing by

        // The plain arrow still moves between buttons; Shift and it open the strip.
        QTest::keyClick(bar, Qt::Key_Up);
        QTRY_VERIFY(keyName() != QString("app:app.a"));
        QVERIFY(!list->property("thumbStrip").value<QObject *>());
        QTest::keyClick(bar, Qt::Key_End);
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QTest::keyClick(bar, Qt::Key_Up, Qt::ShiftModifier);
        QObject *strip = nullptr;
        QTRY_VERIFY((strip = list->property("thumbStrip").value<QObject *>()) && strip->property("opened").toBool());
        QQuickItem *content = strip->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickWindow *win = content->window();
        auto focused = [&] {
            QQuickItem *f = win->activeFocusItem();
            return f ? f->objectName() : QString();
        };
        QTRY_COMPARE(focused(), QString("thumb:1"));
        QTest::keyClick(win, Qt::Key_Right);
        QTRY_COMPARE(focused(), QString("thumb:2"));
        QTest::keyClick(win, Qt::Key_Return);
        QTRY_VERIFY2(logged().contains("thumb 1 2"), qPrintable(logged()));
        QVERIFY(strip->property("opened").toBool()); // Play is not a "dismiss" button

        QTest::keyClick(win, Qt::Key_Escape);
        QTRY_VERIFY(!list->property("thumbStrip").value<QObject *>());
        QTRY_VERIFY(list->hasActiveFocus());
        QTRY_COMPARE(keyName(), QString("app:app.a"));
        QTest::keyClick(bar, Qt::Key_Escape);
        QTRY_VERIFY(!list->property("keyNavigating").toBool());
    }
    void titleChangeKeepsTheButton()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QPointer<QQuickItem> before = button("left", "app.a");
        QVERIFY(before);
        auto firstTitle = [this] {
            const QVariantList list = apps("left")->property("buttons").value<QJSValue>().toVariant().toList();
            const QVariantList windows = list.value(2).toMap().value("windows").toList();
            return windows.value(0).toMap().value("title").toString();
        };
        call("windows", "s.launch('mock:title:1:renamed')");
        QTRY_COMPARE(firstTitle(), QString("renamed"));
        QTest::qWait(100); // replaced delegates are deleted later
        QVERIFY(before);
        QCOMPARE(button("left", "app.a"), before.data());
    }
    void attentionBouncesAroundItsPlace()
    {
        start("{}");
        QTRY_VERIFY(button("left", "app.a"));
        call("windows", "s.launch('mock:attention:1')");
        QTRY_VERIFY(button("left", "app.a")->property("attention").toBool());
        QQuickItem *face = findItem(button("left", "app.a"), [](QQuickItem *i) { return i->property("bounce").isValid(); });
        QVERIFY(face);
        const qreal rest = face->y() - face->property("bounce").toReal();
        QTRY_VERIFY(face->property("bounce").toReal() < -1);
        for (int i = 0; i < 30; ++i) {
            QTest::qWait(50);
            QVERIFY(face->y() <= rest + 0.01 && face->y() >= rest - 6.01);
        }
    }
    // windows/1.1: a window's progress and badge on its app's button; the
    // most pressing of several windows; gone with the window.
    void progressAndBadges()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        auto part = [this](const char *name) {
            return findItem(button("left", "app.a"), [name](QQuickItem *i) { return i->objectName() == name; });
        };
        QQuickItem *bar = part("progress");
        QVERIFY(bar);
        QVERIFY(!bar->isVisible());
        QVERIFY(!part("badge")->isVisible());

        call("windows", "s.launch('mock:progress:1:normal:40')");
        QTRY_VERIFY(bar->isVisible());
        QQuickItem *fill = part("progressFill");
        QTRY_VERIFY(qAbs(fill->width() - bar->width() * 0.4) < 1);
        QCOMPARE(bar->property("kind").toString(), QString("normal"));

        // The other window's error wins over the first's progress.
        call("windows", "s.launch('mock:progress:2:error:10')");
        QTRY_COMPARE(bar->property("kind").toString(), QString("error"));
        QTRY_VERIFY(qAbs(fill->width() - bar->width() * 0.1) < 1);
        call("windows", "s.launch('mock:progress:2:none:0')");
        QTRY_COMPARE(bar->property("kind").toString(), QString("normal"));

        call("windows", "s.launch('mock:badge:1:3 unread messages')");
        QTRY_VERIFY(part("badge")->isVisible());
        QTRY_VERIFY(button("left", "app.a")->property("tip").toString().endsWith("\n3 unread messages"));
        QVERIFY(part("badge")->property("source").toUrl().isLocalFile());
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) { // a picture of the left dock, to look at
            call("windows", "s.launch('mock:progress:3:indeterminate:0')");
            QTest::qWait(400);
            surface("left")->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/progress.png");
        }

        // Window 1 closes: its progress and badge go with it.
        call("windows", "s.close(1)");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:1"));
        QTRY_VERIFY(!bar->isVisible());
        QTRY_VERIFY(!part("badge")->isVisible());
        QVERIFY(!button("left", "app.a")->property("tip").toString().contains("unread"));
    }
    void menuPinsAndUnpins()
    {
        start("{}");
        // What the widget had, the services and the providers, in a failure
        // (VM run 26 failed here with every button gone and nothing to go on).
        const auto state = [this] {
            return QString("buttons \"%1\"; %2; %3")
                .arg(summary("left"), m_host->services()->allAvailable() ? QString("every service answers")
                                                                         : m_host->services()->notAvailable(),
                     m_host->services()->status().join(" | "));
        };
        QTRY_VERIFY2(summary("left") == "app.b:0 app.p:0 app.a:2", qPrintable(state()));
        auto openMenu = [this](const QString &appId) -> QObject * {
            click("left", appId, Qt::RightButton);
            QObject *menu = nullptr;
            for (QObject *o : apps("left")->children())
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    menu = o;
            return menu;
        };
        auto choose = [](QObject *menu, int index) {
            QQuickItem *item = nullptr;
            QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, index)));
            QVERIFY(item);
            QVERIFY(item->isEnabled());
            QMetaObject::invokeMethod(item, "triggered");
            QMetaObject::invokeMethod(menu, "close");
        };
        QObject *menu = openMenu("app.a");
        QVERIFY(menu);
        QCOMPARE(menu->property("count").toInt(), 10); // "Show names" is there, hidden, in the dock; then "Run as administrator", the touch-only "Window buttons" last
        QVERIFY(!menu->property("pinned").toBool());
        choose(menu, 2); // Pin
        QTRY_VERIFY2(summary("left") == "app.b:0 app.p:0 app.a:2", qPrintable(state()));
        QTRY_VERIFY(apps("left")->property("buttons").value<QJSValue>().toVariant().toList().value(2).toMap()["pinned"].toBool());
        QTest::qWait(300);

        menu = openMenu("app.b");
        QVERIFY(menu);
        QVERIFY(menu->property("pinned").toBool());
        choose(menu, 2); // Unpin
        QTRY_VERIFY2(summary("left") == "app.p:0 app.a:2", qPrintable(state()));
        QTest::qWait(300);

        menu = openMenu("app.a");
        QVERIFY(menu);
        choose(menu, 6); // Close all windows
        QTRY_COMPARE(summary("left"), QString("app.p:0 app.a:0"));
    }
    // The dock's line between the pinned apps and the others that run: in
    // front of the first unpinned button only; off with the setting.
    void separatorAfterThePins()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        const auto line = [this](const char *appId) {
            QQuickItem *b = button("left", QString::fromLatin1(appId));
            QQuickItem *sep = b ? findItem(b, [](QQuickItem *i) { return i->objectName() == "pinsSeparator"; }) : nullptr;
            return sep && sep->isVisible();
        };
        QTRY_VERIFY(line("app.a"));
        QVERIFY(!line("app.b"));
        QVERIFY(!line("app.p"));
    }
    // Shortcuts and programs dropped on the dock are pinned, as on Windows'
    // taskbar: between the buttons at the end, on a pinned button at its
    // place (the drop itself is pinDropped: a real drag cannot be made
    // offscreen). Anything else is not taken: a text file opens with an app.
    void shortcutsDroppedArePinned()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QQuickItem *list = apps("left");
        const auto order = [list] { return list->property("pinOrder").toStringList(); };
        QTRY_COMPARE(order(), (QStringList{"app.b", "app.p"}));
        const QString tool = QDir::toNativeSeparators(m_dir.filePath("Tool.lnk"));
        const QString prog = QDir::toNativeSeparators(m_dir.filePath("prog.exe"));
        QVariant taken;

        // Text files: not pins.
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(m_dir.filePath("a.txt"))})),
                                          Q_ARG(QVariant, QVariant(-1))));
        QVERIFY(!taken.toBool());
        // A shortcut and a text file together: not pins either.
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(tool),
                                                                                QUrl::fromLocalFile(m_dir.filePath("a.txt"))})),
                                          Q_ARG(QVariant, QVariant(-1))));
        QVERIFY(!taken.toBool());
        QTest::qWait(200);
        QCOMPARE(order(), (QStringList{"app.b", "app.p"}));

        // Between the buttons: at the end. On the first pin: before it.
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(tool)})),
                                          Q_ARG(QVariant, QVariant(-1))));
        QVERIFY(taken.toBool());
        QTRY_COMPARE(order().size(), 3);
        QCOMPARE(QDir::toNativeSeparators(order().value(2)), tool);
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(prog)})),
                                          Q_ARG(QVariant, QVariant(0))));
        QVERIFY(taken.toBool());
        QTRY_COMPARE(order().size(), 4);
        QCOMPARE(QDir::toNativeSeparators(order().value(0)), prog);
        QCOMPARE(order().value(1), QString("app.b"));

        // Apps dragged from Start: Start hands over their shell:AppsFolder
        // entry as the "file" - an AUMID, or a desktop app's path under a
        // known folder - which Qt makes a relative file: URL (VM, 2026-12-20).
        const QString settings = "windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
        const QString calc = "{6D809377-6AF0-444B-8957-A3773F02200E}\\LibreOffice\\program\\scalc.exe";
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(settings),
                                                                                QUrl::fromLocalFile(calc)})),
                                          Q_ARG(QVariant, QVariant(-1))));
        QVERIFY(taken.toBool());
        QTRY_COMPARE(order().size(), 6);
        QCOMPARE(order().value(4), settings);
        QCOMPARE(order().value(5), calc);
        // Not a Start entry: a relative name with a path's or a URL's marks.
        QVERIFY(QMetaObject::invokeMethod(list, "pinDropped", Q_RETURN_ARG(QVariant, taken),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl("file:a b:c")})),
                                          Q_ARG(QVariant, QVariant(-1))));
        QVERIFY(!taken.toBool());
    }
    // An app's windows minimised and restored all at once from its menu;
    // the group items are there, hidden, for an app with one window.
    void menuMinimisesAndRestoresAll()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0"));
        auto openMenu = [this](const QString &screen, const QString &appId) -> QObject * {
            click(screen, appId, Qt::RightButton);
            QObject *menu = nullptr;
            for (QObject *o : apps(screen)->children())
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    menu = o;
            return menu;
        };
        auto item = [](QObject *menu, int index) {
            QQuickItem *i = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, i), Q_ARG(int, index));
            return i;
        };
        // "A one 0, A two 0" - app.a's windows with their states (1 = minimised).
        auto states = [this] {
            QStringList out;
            for (const QVariant &v : buttonList("left"))
                if (v.toMap()["appId"] == "app.a")
                    for (const QVariant &w : v.toMap()["windows"].toList())
                        out << w.toMap()["title"].toString() + " " + w.toMap()["state"].toString();
            out.sort();
            return out.join(", ");
        };
        QTRY_COMPARE(states(), QString("A one 0, A two 0"));

        // One window: the group items are hidden.
        QObject *menu = openMenu("right", "app.b");
        QVERIFY(menu);
        QCOMPARE(item(menu, 4)->objectName(), QString("minimizeAll"));
        QVERIFY(!item(menu, 4)->isVisible());
        QVERIFY(!item(menu, 5)->isVisible());
        QCOMPARE(item(menu, 6)->property("text").toString(), QString("Close window"));
        QMetaObject::invokeMethod(menu, "close");
        QTest::qWait(300);

        // Two windows, none minimised: only "Minimise all" can be chosen.
        menu = openMenu("left", "app.a");
        QVERIFY(menu);
        QVERIFY(item(menu, 4)->isVisible());
        QVERIFY(item(menu, 4)->isEnabled());
        QCOMPARE(item(menu, 5)->objectName(), QString("restoreAll"));
        QVERIFY(!item(menu, 5)->isEnabled());
        QMetaObject::invokeMethod(item(menu, 4), "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_COMPARE(states(), QString("A one 1, A two 1"));
        QTest::qWait(300);

        // All minimised: "Restore all" brings both back, the top one on top.
        menu = openMenu("left", "app.a");
        QVERIFY(menu);
        QVERIFY(!item(menu, 4)->isEnabled());
        QVERIFY(item(menu, 5)->isEnabled());
        QMetaObject::invokeMethod(item(menu, 5), "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_COMPARE(states(), QString("A one 0, A two 0"));
        QTRY_COMPARE(activeTitle("left"), QString("A one"));
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2")); // nothing closed
    }
    // The app's menu: Pin puts its button on every screen; "Close all
    // windows" asks each of its windows to close (the mock closes them) and
    // the pinned button stays with none, its close item now off; Unpin then
    // takes it away. The other screen's windows are left alone.
    void menuPinsAndClosesAll()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0"));
        auto openMenu = [this](const QString &screen, const QString &appId) -> QObject * {
            click(screen, appId, Qt::RightButton);
            QObject *menu = nullptr;
            for (QObject *o : apps(screen)->children())
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    menu = o;
            return menu;
        };
        auto item = [](QObject *menu, int index) {
            QQuickItem *i = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, i), Q_ARG(int, index));
            return i;
        };

        QObject *menu = openMenu("left", "app.a");
        QVERIFY(menu);
        QQuickItem *pin = item(menu, 2);
        QVERIFY(pin);
        QCOMPARE(pin->property("text").toString(), QString("Pin"));
        QVERIFY(pin->isEnabled());
        QMetaObject::invokeMethod(pin, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_COMPARE(summary("right"), QString("app.b:1 app.p:0 app.a:0"));
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QTest::qWait(300);

        menu = openMenu("left", "app.a");
        QVERIFY(menu);
        QTRY_COMPARE(item(menu, 2)->property("text").toString(), QString("Unpin"));
        QQuickItem *closeAll = item(menu, 6);
        QVERIFY(closeAll);
        QCOMPARE(closeAll->objectName(), QString("closeAll"));
        QCOMPARE(closeAll->property("text").toString(), QString("Close all windows"));
        QVERIFY(closeAll->isEnabled());
        QMetaObject::invokeMethod(closeAll, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:0"));
        QCOMPARE(summary("right"), QString("app.b:1 app.p:0 app.a:0")); // a pin is on every screen
        QTest::qWait(300);

        menu = openMenu("left", "app.a");
        QVERIFY(menu);
        QCOMPARE(item(menu, 6)->property("text").toString(), QString("Close window"));
        QVERIFY(!item(menu, 6)->isEnabled()); // nothing to close
        QCOMPARE(item(menu, 2)->property("text").toString(), QString("Unpin"));
        QMetaObject::invokeMethod(item(menu, 2), "triggered");
        QMetaObject::invokeMethod(menu, "close");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0"));
        QCOMPARE(summary("right"), QString("app.b:1 app.p:0"));
    }
    void providerCrashRecovers()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('app.x')");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2 app.x:1"));
        call("windows", "s.launch('mock:crash')");
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->services()->allAvailable(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(8000));
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
    }
};

QTEST_MAIN(TestApps)
#include "tst_apps.moc"
