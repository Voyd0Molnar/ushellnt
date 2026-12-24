// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The desktop without Explorer (core/host/noexplorer.h), on a running shell
// with the mock's windows: the bars' room shared out, the wallpaper, the
// keys Explorer had, apps from the Store held back with an offer - and all
// of it gone again once Explorer is back. The machine's own Explorer is
// never looked at here (Hermetic): setGoneForTest() says it went.

#include "appbar.h"
#include "caller.h"
#include "host.h"
#include "leftovers.h"
#include "noexplorer.h"
#include "notices.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "testtime.h"
#include "wallpaper.h"
#include "winnumbers.h"

#include <QAbstractItemModel>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QRegularExpression>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-noexplorer-state").toUtf8());
    return true;
}();

class TestNoExplorer : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QQmlEngine *engine() const { return qmlEngine(m_host->surfaces().value(0)->contentItem()); }
    QObject *proxy() const { return m_host->services()->get(engine(), "windows", 1); }
    QObject *windows() const { return proxy() ? proxy()->property("replica").value<QObject *>() : nullptr; }
    // The appIds of the windows, in the model's order.
    QStringList apps() const
    {
        QStringList out;
        auto *model = windows()->property("windows").value<QAbstractItemModel *>();
        const int role = model->roleNames().key("appId");
        for (int i = 0; i < model->rowCount(); ++i)
            out << model->data(model->index(i, 0), role).toString();
        return out;
    }
    // Their states (1: minimised), in the model's order.
    QList<int> states() const
    {
        QList<int> out;
        auto *model = windows()->property("windows").value<QAbstractItemModel *>();
        const int role = model->roleNames().key("state");
        for (int i = 0; i < model->rowCount(); ++i)
            out << model->data(model->index(i, 0), role).toInt();
        return out;
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    static QList<QWindow *> wallpapers()
    {
        QList<QWindow *> out;
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (w->title().contains("wallpaper") && w->isVisible())
                out << w;
        return out;
    }
    QStringList placed() const
    {
        QFile f(m_dir.filePath("mock.log"));
        const QStringList all = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts)
                                                            : QStringList();
        return all.filter(QRegularExpression("^place "));
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_MOCK_LOG", m_dir.filePath("mock.log").toUtf8());
        QImage picture(64, 64, QImage::Format_RGB32);
        picture.fill(QColor(200, 30, 60));
        QVERIFY(picture.save(m_dir.filePath("wall.png")));
        qputenv("USHELLNT_WALLPAPER", m_dir.filePath("wall.png").toUtf8());
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"slots\": { \"center\": [ { \"plugin\": \"ushellnt.widget.apps\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY(windows());
        QTRY_COMPARE(apps(), (QStringList{"app.a", "app.a", "app.b"}));
        QVERIFY(NoExplorer::instance());
        QVERIFY(!NoExplorer::instance()->active());
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        QVERIFY(!NoExplorer::instance());
        QVERIFY(wallpapers().isEmpty());
    }

    // The bars' room, shared out by the shell itself.
    void strips()
    {
        const QRect screen(0, 0, 1000, 800);
        QRect room;
        QCOMPARE(AppBar::strips(screen, {}, &room), QList<QRect>());
        QCOMPARE(room, screen);
        // A top bar and a dock at the bottom.
        QCOMPARE(AppBar::strips(screen, {{AppBar::Top, 30}, {AppBar::Bottom, 70}}, &room),
                 (QList<QRect>{QRect(0, 0, 1000, 30), QRect(0, 730, 1000, 70)}));
        QCOMPARE(room, QRect(0, 30, 1000, 700));
        // A side one ends where the top one begins, whichever came first.
        QCOMPARE(AppBar::strips(screen, {{AppBar::Left, 50}, {AppBar::Top, 30}}, &room),
                 (QList<QRect>{QRect(0, 30, 50, 770), QRect(0, 0, 1000, 30)}));
        QCOMPARE(room, QRect(50, 30, 950, 770));
        // Two on one edge: one after the other, not on top of each other.
        QCOMPARE(AppBar::strips(screen, {{AppBar::Bottom, 40}, {AppBar::Bottom, 60}}, &room),
                 (QList<QRect>{QRect(0, 760, 1000, 40), QRect(0, 700, 1000, 60)}));
        QCOMPARE(room, QRect(0, 0, 1000, 700));
        // On a screen left of the main one, and never all of it taken.
        QCOMPARE(AppBar::strips(QRect(-1000, 0, 1000, 800), {{AppBar::Right, 5000}}, &room),
                 (QList<QRect>{QRect(-500, 0, 500, 800)}));
        QCOMPARE(room, QRect(-1000, 0, 500, 800));
    }

    void movesOfAWindow()
    {
        const QRect room(0, 30, 1001, 700);
        const NoExplorer::Move left = NoExplorer::moveFor("left", false, room), right = NoExplorer::moveFor("right", true, room);
        QCOMPARE(left.what, QString("place"));
        QCOMPARE(left.rect, QRect(0, 30, 500, 700));
        QCOMPARE(right.rect, QRect(500, 30, 501, 700)); // nothing left between them
        QCOMPARE(NoExplorer::moveFor("up", false, room).what, QString("maximize"));
        QCOMPARE(NoExplorer::moveFor("up", true, room).what, QString());
        QCOMPARE(NoExplorer::moveFor("down", true, room).what, QString("restore"));
        QCOMPARE(NoExplorer::moveFor("down", false, room).what, QString("minimize"));
        QCOMPARE(NoExplorer::moveFor("start", false, room).what, QString());
    }

    void whatNeedsExplorer()
    {
        QVERIFY(NoExplorer::needsExplorerFor("Some.App_8wekyb3d8bbwe!App"));
        QVERIFY(NoExplorer::needsExplorerFor("ms-settings:display"));
        QVERIFY(!NoExplorer::needsExplorerFor("c:\\program files\\wow!\\app.exe"));
        QVERIFY(!NoExplorer::needsExplorerFor("https://example.org/!"));
        QVERIFY(!NoExplorer::needsExplorerFor("https://example.org/a_8wekyb3d8bbwe!App"));
        QVERIFY(!NoExplorer::needsExplorerFor("mailto:a@example.org?subject=Hi!"));
        QVERIFY(!NoExplorer::needsExplorerFor("file:///C:/Notes!/a.txt"));
        QVERIFY(!NoExplorer::needsExplorerFor("app.a"));
        QVERIFY(!NoExplorer::needsExplorerFor(QString()));
    }

    // The command of the app asked for, not of another one in the package.
    void commandsInAManifest()
    {
        const QByteArray manifest =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<Package xmlns=\"http://schemas.microsoft.com/appx/manifest/foundation/windows10\"\n"
            "xmlns:uap3=\"http://schemas.microsoft.com/appx/manifest/uap/windows10/3\"\n"
            "xmlns:desktop=\"http://schemas.microsoft.com/appx/manifest/desktop/windows10\">\n"
            "<Applications>\n"
            "<Application Id=\"App\" Executable=\"Pad\\Pad.exe\"><Extensions>\n"
            "<uap3:Extension Category=\"windows.appExecutionAlias\"><uap3:AppExecutionAlias>\n"
            "<desktop:ExecutionAlias Alias=\"pad.exe\"/><desktop:ExecutionAlias Alias=\"notes.exe\"/>\n"
            "</uap3:AppExecutionAlias></uap3:Extension></Extensions></Application>\n"
            "<Application Id=\"Plain\" Executable=\"Plain.exe\"/>\n"
            "<Application Id=\"Odd\"><Extensions><uap3:Extension><uap3:AppExecutionAlias>\n"
            "<desktop:ExecutionAlias Alias=\"..\\..\\evil.exe\"/></uap3:AppExecutionAlias></uap3:Extension></Extensions></Application>\n"
            "</Applications>\n"
            "</Package>\n";
        QCOMPARE(NoExplorer::commandIn(manifest, "App"), QString("pad.exe"));
        QCOMPARE(NoExplorer::commandIn(manifest, "Plain"), QString());
        QCOMPARE(NoExplorer::commandIn(manifest, "Odd"), QString());
        QCOMPARE(NoExplorer::commandIn(manifest, "Nope"), QString());
        QCOMPARE(NoExplorer::commandIn("not xml", "App"), QString());
    }

    void whereThePictureGoes()
    {
        const QSizeF screen(1000, 500), square(200, 200);
        const QRectF all(-1000, 0, 2000, 500);
        QCOMPARE(Wallpaper::placeFor("fill", square, screen, all), QRectF(0, -250, 1000, 1000));
        QCOMPARE(Wallpaper::placeFor("fit", square, screen, all), QRectF(250, 0, 500, 500));
        QCOMPARE(Wallpaper::placeFor("stretch", square, screen, all), QRectF(0, 0, 1000, 500));
        QCOMPARE(Wallpaper::placeFor("center", square, screen, all), QRectF(400, 150, 200, 200));
        QCOMPARE(Wallpaper::placeFor("tile", square, screen, all), QRectF(0, 0, 200, 200));
        // One picture over both screens, seen from the right one.
        QCOMPARE(Wallpaper::placeFor("span", square, screen, all), QRectF(-1000, -750, 2000, 2000));
        QVERIFY(Wallpaper::placeFor("fill", QSizeF(), screen, all).isEmpty());
    }

    // With Explorer there: nothing of all this.
    void nothingWithExplorer()
    {
        QVERIFY(wallpapers().isEmpty());
        QVERIFY(!WinNumbers::pressDesktopKey("start"));
        QCOMPARE(msg({"explorer"}), QString("running"));
        QCOMPARE(msg({"explorer", "start"}), QString("running already"));
        bool ok = true;
        msg({"explorer", "stop"}, &ok); // nothing here ends Explorer
        QVERIFY(!ok);
        auto *shell = engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QVERIFY(!shell->explorerMissing());
    }

    void wallpaperWhileGone()
    {
        auto *shell = engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        int told = 0;
        const auto listening = connect(shell, &Shell::explorerMissingChanged, this, [&told] { ++told; });
        NoExplorer::instance()->setGoneForTest(true);
        QCOMPARE(msg({"explorer"}), QString("not running"));
        QVERIFY(shell->explorerMissing());
        QCOMPARE(told, 1);
        // One on each screen, all of it, never in front of the work.
        const QList<QWindow *> there = wallpapers();
        QCOMPARE(there.size(), QGuiApplication::screens().size());
        for (QWindow *w : there) {
            QCOMPARE(w->geometry(), w->screen()->geometry());
            QVERIFY(w->flags() & Qt::WindowStaysOnBottomHint);
            QCOMPARE(w->type(), Qt::Tool); // no button, not in Alt+Tab
        }
        // The bars' room noted for the guard: Explorer's again once it is back.
        const QString note = QDir(ShellState::dir()).filePath("work-area.txt");
        Leftovers::noteWorkArea(true);
        QVERIFY(QFile::exists(note));
        NoExplorer::instance()->setGoneForTest(false);
        QVERIFY(!QFile::exists(note));
        QVERIFY(wallpapers().isEmpty());
        QVERIFY(!shell->explorerMissing());
        QCOMPARE(told, 2);
        disconnect(listening);
    }

    // The Windows key alone opens and closes the search; so does Start.
    void startOpensTheSearch()
    {
        NoExplorer::instance()->setGoneForTest(true);
        QVERIFY(WinNumbers::pressDesktopKey("start"));
        QTRY_COMPARE_WITH_TIMEOUT(msg({"palette", "open"}), QString("open"), TestTime::ms(5000));
        QVERIFY(WinNumbers::pressDesktopKey("start")); // it was open: closed
        QVERIFY(WinNumbers::pressDesktopKey("start")); // and open again
        QCOMPARE(msg({"palette", "close"}), QString("closed"));
        auto *shell = engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        shell->openStartMenu();
        QCOMPARE(msg({"palette"}), QString("closed")); // toggled: it was open
        NoExplorer::instance()->setGoneForTest(false);
        QVERIFY(!WinNumbers::pressDesktopKey("start"));
    }

    // Win+D: all down, then all back with the same one in front.
    void showsTheDesktop()
    {
        NoExplorer::instance()->setGoneForTest(true);
        QMetaObject::invokeMethod(windows(), "activate", Q_ARG(quint64, 2));
        QTRY_COMPARE(windows()->property("activeWindowId").toULongLong(), 2ull);
        NoExplorer::instance()->press("desktop");
        QTRY_COMPARE(states(), (QList<int>{1, 1, 1}));
        auto *shell = engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell->showDesktop()); // the bars' own button does the same
        QTRY_COMPARE(states(), (QList<int>{0, 0, 0}));
        QTRY_COMPARE(windows()->property("activeWindowId").toULongLong(), 1ull); // the model's topmost
        // Pressed again at once, before the list tells of the first: still
        // down and back, no window lost on the way.
        const auto quickly = [](int times) {
            for (int i = 0; i < times; ++i)
                NoExplorer::instance()->press("desktop");
        };
        quickly(2);
        QTest::qWait(300);
        QTRY_COMPARE(states(), (QList<int>{0, 0, 0}));
        QTRY_COMPARE(windows()->property("activeWindowId").toULongLong(), 1ull);
        quickly(3);
        QTest::qWait(300);
        QTRY_COMPARE(states(), (QList<int>{1, 1, 1}));
        quickly(1);
        QTRY_COMPARE(states(), (QList<int>{0, 0, 0}));
        NoExplorer::instance()->setGoneForTest(false);
    }

    // Windows is asked, not the list; for what it does not know, the list.
    void asksWindowsWhatIsDown()
    {
        QVERIFY(NoExplorer::minimised(1, true));
        QVERIFY(!NoExplorer::minimised(1, false));
    }

    // Win+arrows on the window in front; Win+E a folder.
    void keysThatMoveAndOpen()
    {
        NoExplorer::instance()->setGoneForTest(true);
        QMetaObject::invokeMethod(windows(), "activate", Q_ARG(quint64, 3));
        QTRY_COMPARE(windows()->property("activeWindowId").toULongLong(), 3ull);
        const int before = placed().size();
        QVERIFY(WinNumbers::pressDesktopKey("right"));
        QTRY_COMPARE(placed().size(), before + 1);
        const QStringList words = placed().last().split(' ');
        const QRect room = NoExplorer::workAreaOf(3);
        QCOMPARE(words.value(1), QString("3"));
        QCOMPARE(words.value(2).toInt(), room.left() + room.width() / 2);
        QCOMPARE(words.value(5).toInt(), room.height());
        NoExplorer::instance()->press("down");
        QTRY_COMPARE(states().last(), 1);
        QMetaObject::invokeMethod(windows(), "restore", Q_ARG(quint64, 3));
        QTRY_COMPARE(states().last(), 0);

        const int opened = Caller::launched().size();
        NoExplorer::instance()->press("files");
        QCOMPARE(Caller::launched().size(), opened + 1);
        QCOMPARE(QUrl(Caller::launched().last()).toLocalFile(), QDir::homePath());
        NoExplorer::instance()->setGoneForTest(false);
    }

    // An app from the Store and a page of Settings: not tried, offered -
    // and started once Explorer is back.
    void storeAppsWait()
    {
        const QString app = "Some.App_8wekyb3d8bbwe!App";
        // As the service does it for a widget: asked first, then started.
        const auto launch = [this](const QString &id) {
            bool may = false;
            QMetaObject::invokeMethod(proxy()->property("gate").value<QObject *>(), "permitLaunch", Q_RETURN_ARG(bool, may),
                                      Q_ARG(QString, id));
            if (may)
                QMetaObject::invokeMethod(windows(), "launch", Q_ARG(QString, id));
        };
        NoExplorer::instance()->setGoneForTest(true);
        const int opened = Caller::launched().size();
        QStringList asked;
        const auto listening = connect(NoExplorer::instance(), &NoExplorer::needsExplorer, this,
                                       [&asked](const QString &target) { asked << target; });
        QDesktopServices::openUrl(QUrl("ms-settings:display"));
        QCOMPARE(asked, QStringList{"ms-settings:display"});
        QCOMPARE(Caller::launched().size(), opened);
        const auto said = [] { return Notices::instance()->history().value(0).toMap().value("title").toString(); };
        QTRY_COMPARE(said(), QString("Windows' Settings need Explorer"));

        launch(app);
        QCOMPARE(asked.size(), 2);
        QTRY_COMPARE(said(), QString("This app needs Explorer"));
        launch("windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");
        QTRY_COMPARE(said(), QString("Windows' Settings need Explorer"));
        launch(app);
        QTRY_COMPARE(said(), QString("This app needs Explorer"));
        QCOMPARE(asked.size(), 4);
        launch("app.c"); // any other program: as always
        QTRY_VERIFY(apps().contains("app.c"));
        QVERIFY(!apps().contains(app));

        // "Start Explorer": the app once it is there.
        QMetaObject::invokeMethod(Notices::instance(), "onChosen", Q_ARG(QString, "start"));
        NoExplorer::instance()->setGoneForTest(false);
        QTRY_VERIFY_WITH_TIMEOUT(apps().contains(app), TestTime::ms(10000));

        // With Explorer both go on at once.
        QDesktopServices::openUrl(QUrl("ms-settings:sound"));
        QCOMPARE(Caller::launched().last(), QString("ms-settings:sound"));
        QCOMPARE(asked.size(), 4);
        disconnect(listening);
    }

    // A kiosk gives no key that leads out of it, Explorer or not.
    void noKeysInAKiosk()
    {
        NoExplorer::instance()->setGoneForTest(true);
        QVERIFY(WinNumbers::pressDesktopKey("start"));
        msg({"palette", "close"});
        NoExplorer::instance()->setKeys(false);
        QVERIFY(!WinNumbers::pressDesktopKey("start"));
        NoExplorer::instance()->setKeys(true);
        QVERIFY(WinNumbers::pressDesktopKey("start"));
        msg({"palette", "close"});
        NoExplorer::instance()->setGoneForTest(false);
    }
};

QTEST_MAIN(TestNoExplorer)
#include "tst_noexplorer.moc"
