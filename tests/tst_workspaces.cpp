// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// workspaces/1 and its widget. The widget against a made-up list
// (USHELLNT_WORKSPACES_FAKE): this screen's workspaces, names or numbers,
// click, wheel, the menu (new, rename, move the window), hide the empty
// ones; the experimental grid (grid.js's arithmetic in a bare engine, the
// wheel by row and column, wrap-around, the overview, Ctrl+Win+arrows not
// taken unless the shell replaces the taskbar). Then the real provider against made-up servers that speak each
// backend's own protocol - Hyprland's two sockets, the i3 IPC (sway),
// GlazeWM's WebSocket, a komorebic that prints a state, KWin on a private
// D-Bus - never the user's own desktop: every case names its backend.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"
#include "winnumbers.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJSEngine>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#ifdef HAVE_WEBSOCKETS
#  include <QWebSocket>
#  include <QWebSocketServer>
#endif
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#  include <QDBusAbstractAdaptor>
#  include <QDBusArgument>
#  include <QDBusConnection>
#  include <QDBusMetaType>
#  include <QProcess>
#  define HAVE_DBUS
#endif

#include <cstring>
#include <functional>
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

static QByteArray json(const QJsonValue &v)
{
    return v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                       : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
}

#ifdef HAVE_DBUS
// KWin's virtual desktops, made up.
struct KDesktop
{
    uint position = 0;
    QString id, name;
};
Q_DECLARE_METATYPE(KDesktop)
static QDBusArgument &operator<<(QDBusArgument &a, const KDesktop &d)
{
    a.beginStructure();
    a << d.position << d.id << d.name;
    a.endStructure();
    return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, KDesktop &d)
{
    a.beginStructure();
    a >> d.position >> d.id >> d.name;
    a.endStructure();
    return a;
}

class FakeKWin : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KWin.VirtualDesktopManager")
    Q_PROPERTY(QString current READ current WRITE setCurrent)
    Q_PROPERTY(QList<KDesktop> desktops READ desktops)
    Q_PROPERTY(uint count READ count)
public:
    explicit FakeKWin(QObject *parent) : QDBusAbstractAdaptor(parent) {}
    QList<KDesktop> list{{0, "d-one", "Desktop 1"}, {1, "d-two", "Mail"}, {2, "d-three", "Desktop 3"}};
    QString shown = "d-one";
    QStringList calls;
    QString current() const { return shown; }
    void setCurrent(const QString &id)
    {
        calls << "current " + id;
        shown = id;
        emit currentChanged(id);
    }
    QList<KDesktop> desktops() const { return list; }
    uint count() const { return uint(list.size()); }
public slots:
    void createDesktop(uint position, const QString &name)
    {
        calls << QStringLiteral("createDesktop %1").arg(position);
        list << KDesktop{position, "d-new", name.isEmpty() ? QStringLiteral("Desktop %1").arg(list.size() + 1) : name};
        emit countChanged(uint(list.size()));
    }
    void setDesktopName(const QString &id, const QString &name)
    {
        calls << "setDesktopName " + id + ' ' + name;
        for (KDesktop &d : list)
            if (d.id == id)
                d.name = name;
        emit desktopDataChanged(id, list.value(0));
    }
signals:
    void currentChanged(const QString &id);
    void countChanged(uint count);
    void desktopDataChanged(const QString &id, const KDesktop &desktop);
};
#endif

class TestWorkspaces : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    static QQuickItem *findItem(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        return TestItems::findItem(in, test);
    }
    QQuickWindow *surface(const QString &screen)
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == screen)
                return s;
        return nullptr;
    }
    QQuickItem *widget(const QString &screen = "left")
    {
        QQuickWindow *s = surface(screen);
        return s ? findItem(s->contentItem(), [](QQuickItem *i) { return i->property("shownList").isValid(); }) : nullptr;
    }
    QVariantList rows(const QString &screen = "left") { return widget(screen)->property("shownList").toList(); }
    QVariantMap row(const QString &id)
    {
        for (const QVariant &v : widget()->property("all").toList())
            if (v.toMap().value("id").toString() == id)
                return v.toMap();
        return {};
    }
    QQuickItem *pill(const QString &id)
    {
        return findItem(widget(), [&](QQuickItem *i) { return i->objectName() == "workspace:" + id; });
    }
    QPoint centre(QQuickItem *item) { return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint(); }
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
    void click(const QString &id, Qt::MouseButton button = Qt::LeftButton)
    {
        QTRY_VERIFY(pill(id));
        QVERIFY(settled(pill(id)));
        QTest::mouseClick(surface("left"), button, {}, centre(pill(id)));
    }
    void wheel(int notches)
    {
        QVERIFY(settled(widget()));
        const QPointF p = centre(widget());
        QWheelEvent e(p, surface("left")->mapToGlobal(p), QPoint(), QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(surface("left"), &e);
    }
    // The wheel with any delta and modifiers (sideways: x, Shift).
    void wheelBy(QPoint delta, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QVERIFY(settled(widget()));
        const QPointF p = centre(widget());
        QWheelEvent e(p, surface("left")->mapToGlobal(p), QPoint(), delta, Qt::NoButton, modifiers, Qt::NoScrollPhase,
                      false);
        QCoreApplication::sendEvent(surface("left"), &e);
    }
    // grid.js in a bare engine: the value of `code` as JSON text.
    QJSEngine m_js;
    QString js(const QString &code)
    {
        const QJSValue v = m_js.evaluate(QStringLiteral("JSON.stringify(%1)").arg(code));
        if (v.isError())
            qWarning().noquote() << code << "->" << v.toString();
        return v.toString();
    }
    // The menu of a workspace's right click, then one of its items.
    void menuItem(const QString &id, const QString &item)
    {
        click(id, Qt::RightButton);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = TestItems::findChild<QObject *>(widget(), "workspaceMenu")));
        QObject *it = TestItems::findChild<QObject *>(menu, item);
        QVERIFY(it);
        QVERIFY(it->property("enabled").toBool());
        QMetaObject::invokeMethod(it, "triggered");
        QMetaObject::invokeMethod(menu, "close");
        menu->setObjectName(QString()); // the next one is found, not this closing one
    }

    void start(const QByteArray &backend)
    {
        qputenv("USHELLNT_WORKSPACES_BACKEND", backend);
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"screens\": \"all\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.workspaces\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY(widget());
        QTRY_VERIFY(widget()->property("ready").toBool());
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONTROL", m_dir.filePath("control").toLocal8Bit()); // never the user's own shell's
        // grid.js as a script of its own (".pragma library" is QML's).
        QFile grid(TEST_SOURCE "/plugins/ushellnt.widget.workspaces/grid.js");
        QVERIFY(grid.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(grid.readAll()).replace(".pragma library", "");
        const QJSValue loaded = m_js.evaluate(code, grid.fileName());
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        for (const char *v : {"USHELLNT_WORKSPACES_FAKE", "USHELLNT_WORKSPACES_BACKEND", "HYPRLAND_INSTANCE_SIGNATURE",
                              "SWAYSOCK", "I3SOCK", "USHELLNT_GLAZEWM_PORT", "USHELLNT_KOMOREBIC"})
            qunsetenv(v);
    }

    void widgetOnAMadeUpList()
    {
        const QString fake = m_dir.filePath("workspaces.json");
        auto write = [&](const QJsonArray &list, const QJsonArray &features) {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(json(QJsonObject{{"backend", "fake"}, {"features", features}, {"workspaces", list}}));
        };
        auto ws = [](const char *id, const char *name, int index, const char *monitor, bool shown, bool focused, int windows, bool urgent) {
            return QJsonObject{{"id", id},           {"name", name},       {"index", index},     {"monitor", monitor},
                               {"shown", shown},     {"focused", focused}, {"windows", windows}, {"urgent", urgent}};
        };
        const QJsonArray list{ws("a1", "", 1, "left", true, true, 2, false), ws("a2", "Mail", 2, "left", false, false, 0, false),
                              ws("a3", "", 3, "left", false, false, 1, true), ws("b1", "", 1, "right", true, false, 0, false)};
        write(list, QJsonArray{"create", "rename", "moveWindow"});
        qputenv("USHELLNT_WORKSPACES_FAKE", fake.toLocal8Bit());
        start("fake");
        auto log = [&] {
            QFile f(fake + ".log");
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
        };

        // Each screen its own.
        QTRY_COMPARE(rows("left").size(), 3);
        QCOMPARE(rows("right").size(), 1);
        QTRY_VERIFY(pill("a2"));
        QCOMPARE(findItem(pill("a1"), [](QQuickItem *i) { return i->property("text").toString() == "1"; }) != nullptr, true);
        QCOMPARE(findItem(pill("a2"), [](QQuickItem *i) { return i->property("text").toString() == "Mail"; }) != nullptr, true);

        // A click shows one; the wheel steps (down: the next), wrapping.
        click("a2");
        QTRY_COMPARE(log().value(0), QString("switchTo a2"));
        wheel(-1);
        QTRY_COMPARE(log().value(1), QString("switchTo a2"));
        wheel(1);
        QTRY_COMPARE(log().value(2), QString("switchTo a3"));

        // The menu.
        menuItem("a2", "newWorkspace");
        QTRY_COMPARE(log().value(3), QString("create"));
        menuItem("a2", "moveHere");
        QTRY_COMPARE(log().value(4), QString("moveActiveWindow a2"));
        menuItem("a2", "rename");
        QObject *card = TestItems::findChild<QObject *>(widget(), "renameCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QObject *field = TestItems::findChild<QObject *>(card, "nameField");
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), QString("Mail"));
        field->setProperty("text", "Post");
        QMetaObject::invokeMethod(field, "accepted");
        QTRY_COMPARE(log().value(5), QString("rename a2 Post"));

        // Only those with something on them.
        widget()->setProperty("settings", QVariantMap{{"hideEmpty", true}});
        QTRY_COMPARE(rows("left").size(), 2);
        widget()->setProperty("settings", QVariantMap());

        // A backend that cannot make or rename: no such items.
        write(list, QJsonArray{});
        QTRY_VERIFY(widget()->property("features").toList().isEmpty());
        click("a2", Qt::RightButton);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = TestItems::findChild<QObject *>(widget(), "workspaceMenu")));
        QVERIFY(!TestItems::findChild<QObject *>(menu, "newWorkspace")->property("enabled").toBool());
        QVERIFY(!TestItems::findChild<QObject *>(menu, "rename")->property("visible").toBool());
        QMetaObject::invokeMethod(menu, "close");

        // Nothing to show: no room.
        write(QJsonArray{}, QJsonArray{});
        QTRY_VERIFY(!widget()->isVisible());
        QCOMPARE(widget()->implicitWidth(), 0.0);
    }

    // The grid's arithmetic (grid.js): 5 workspaces in 2 columns are
    //   0 1
    //   2 3
    //   4
    void gridMath_data()
    {
        QTest::addColumn<int>("index");
        QTest::addColumn<QString>("direction");
        QTest::addColumn<int>("columns");
        QTest::addColumn<bool>("wrap");
        QTest::addColumn<int>("expected");
        QTest::newRow("right in a row") << 0 << "right" << 2 << false << 1;
        QTest::newRow("right off the edge stays") << 1 << "right" << 2 << false << 1;
        QTest::newRow("right off the edge wraps") << 1 << "right" << 2 << true << 0;
        QTest::newRow("left off the edge wraps") << 2 << "left" << 2 << true << 3;
        QTest::newRow("down a row") << 1 << "down" << 2 << false << 3;
        QTest::newRow("down into the short row") << 2 << "down" << 2 << false << 4;
        QTest::newRow("down past the short row stays") << 3 << "down" << 2 << false << 3;
        QTest::newRow("down past the short row wraps to the top") << 3 << "down" << 2 << true << 1;
        QTest::newRow("down from the bottom wraps") << 4 << "down" << 2 << true << 0;
        QTest::newRow("up from the top stays") << 0 << "up" << 2 << false << 0;
        QTest::newRow("up from the top wraps to the bottom") << 0 << "up" << 2 << true << 4;
        QTest::newRow("up from the top of a short column") << 1 << "up" << 2 << true << 3;
        QTest::newRow("the short row alone") << 4 << "right" << 2 << true << 4;
        QTest::newRow("no grid: right is the next") << 2 << "right" << 0 << false << 3;
        QTest::newRow("no grid: down is the next") << 2 << "down" << 0 << false << 3;
        QTest::newRow("no grid: up is the previous") << 2 << "up" << 0 << false << 1;
        QTest::newRow("no grid: the end stays") << 4 << "right" << 0 << false << 4;
        QTest::newRow("no grid: the end wraps") << 4 << "right" << 0 << true << 0;
        QTest::newRow("no grid: the start wraps") << 0 << "left" << 0 << true << 4;
    }
    void gridMath()
    {
        QFETCH(int, index);
        QFETCH(QString, direction);
        QFETCH(int, columns);
        QFETCH(bool, wrap);
        QFETCH(int, expected);
        QCOMPARE(js(QStringLiteral("neighbour(%1, \"%2\", 5, %3, %4)").arg(index).arg(direction).arg(columns)
                        .arg(wrap ? "true" : "false")),
                 QString::number(expected));
    }
    void gridShapes()
    {
        QCOMPARE(js("rows(5, 2)"), QString("3"));
        QCOMPARE(js("rows(4, 2)"), QString("2"));
        QCOMPARE(js("rows(4, 0)"), QString("1"));
        QCOMPARE(js("rows(0, 2)"), QString("0"));
        QCOMPARE(js("cell(3, 2)"), QString("{\"row\":1,\"column\":1}"));
        QCOMPARE(js("cell(3, 0)"), QString("{\"row\":0,\"column\":3}"));
        QCOMPARE(js("at(2, 1, 5, 2)"), QString("-1")); // past the short row
        QCOMPARE(js("at(2, 0, 5, 2)"), QString("4"));
        QCOMPARE(js("overviewColumns(4, 0)"), QString("2"));
        QCOMPARE(js("overviewColumns(9, 0)"), QString("3"));
        QCOMPARE(js("overviewColumns(5, 0)"), QString("3"));
        QCOMPARE(js("overviewColumns(5, 4)"), QString("4"));
        QCOMPARE(js("neighbour(7, \"left\", 5, 2, true)"), QString("-1")); // no such workspace
    }

    // The grid on the widget: five workspaces in two columns, the wheel
    // down and up a row (Shift or sideways: along it), wrap-around or not,
    // the overview (a click and the keyboard), and one row as before with
    // no columns.
    void gridOnTheWidget()
    {
        const QString fake = m_dir.filePath("grid.json");
        auto ws = [](const char *id, int index, bool shown) {
            return QJsonObject{{"id", id},       {"name", ""},       {"index", index}, {"monitor", "left"},
                               {"shown", shown}, {"focused", shown}, {"windows", 0},   {"urgent", false}};
        };
        {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(json(QJsonObject{{"backend", "fake"}, {"features", QJsonArray{"moveWindow"}},
                                     {"workspaces", QJsonArray{ws("g1", 1, true), ws("g2", 2, false), ws("g3", 3, false),
                                                               ws("g4", 4, false), ws("g5", 5, false)}}}));
        }
        qputenv("USHELLNT_WORKSPACES_FAKE", fake.toLocal8Bit());
        start("fake");
        auto log = [&] {
            QFile f(fake + ".log");
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
        };
        QTRY_COMPARE(rows("left").size(), 5);

        // No columns: one row, the wheel the next as before.
        QVERIFY(!widget()->property("gridOn").toBool());
        wheel(-1);
        QTRY_COMPARE(log().value(0), QString("switchTo g2"));

        // Two columns: three rows of small cells, every workspace kept.
        widget()->setProperty("settings", QVariantMap{{"gridColumns", 2}, {"gridWrap", true}, {"hideEmpty", true}});
        QTRY_VERIFY(widget()->property("gridOn").toBool());
        QCOMPARE(widget()->property("gridRows").toInt(), 3);
        QVERIFY(widget()->property("tiny").toBool());
        QCOMPARE(rows("left").size(), 5); // hideEmpty does not punch holes in the grid
        QTRY_VERIFY(pill("g5"));

        // Down: the next row (g1 -> g3); up from the top wraps to the
        // bottom of the column (g5); Shift and sideways: along the row (g2).
        wheel(-1);
        QTRY_COMPARE(log().value(1), QString("switchTo g3"));
        wheel(1);
        QTRY_COMPARE(log().value(2), QString("switchTo g5"));
        wheelBy(QPoint(0, -120), Qt::ShiftModifier);
        QTRY_COMPARE(log().value(3), QString("switchTo g2"));
        // Sideways by itself: a WheelHandler takes only its own direction
        // unless a turn came just before (0.1 s), hence the wait.
        QTest::qWait(TestTime::ms(400));
        wheelBy(QPoint(-120, 0));
        QTRY_COMPARE(log().value(4), QString("switchTo g2"));
        // Down and then sideways at once: one step each, not two.
        wheel(-1);
        wheelBy(QPoint(-120, 0));
        QTRY_COMPARE(log().value(6), QString("switchTo g2"));
        QCOMPARE(log().value(5), QString("switchTo g3"));

        // Without wrap-around, up from the top stays where it is.
        widget()->setProperty("settings", QVariantMap{{"gridColumns", 2}, {"gridWrap", false}});
        QTRY_VERIFY(!widget()->property("wrap").toBool());
        wheel(1);
        QTest::qWait(TestTime::ms(600)); // the fake logs within 200 ms
        QCOMPARE(log().size(), 7);

        // Ctrl+Win+arrows: not taken while the shell does not replace the
        // taskbar (offscreen it never does), even with the setting on.
        widget()->setProperty("settings", QVariantMap{{"gridColumns", 2}, {"gridKeys", true}});
        QTest::qWait(TestTime::ms(100));
        QVERIFY(!WinNumbers::pressArrow("down", "left"));

        // The overview: a tile per workspace in the grid's two columns, the
        // shown one highlighted when it opens; a click shows one.
        QVERIFY(QMetaObject::invokeMethod(widget(), "openOverview", Q_ARG(QVariant, QVariant())));
        QObject *overview = TestItems::findChild<QObject *>(widget(), "workspaceOverview");
        QVERIFY(overview);
        QTRY_VERIFY(overview->property("opened").toBool());
        QCOMPARE(overview->property("overviewColumns").toInt(), 2);
        QCOMPARE(overview->property("highlight").toInt(), 0);
        // The tiles by the item tree: a Repeater's delegates are child items
        // only, not QObject children of the popover (Qt 6.8; VM run 19).
        auto overviewTile = [overview](const QString &id) -> QQuickItem * {
            auto *content = overview->property("contentItem").value<QQuickItem *>();
            return content ? findItem(content, [&](QQuickItem *i) { return i->objectName() == "overviewTile:" + id; })
                           : nullptr;
        };
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = overviewTile("g4")));
        QVERIFY(overviewTile("g1"));
        QVERIFY(settled(tile));
        QTest::mouseClick(tile->window(), Qt::LeftButton, {}, centre(tile));
        QTRY_COMPARE(log().value(7), QString("switchTo g4"));
        QTRY_VERIFY(!overview->property("opened").toBool());

        // From the keyboard: right then down from g1 is g4, Enter shows it.
        QVERIFY(QMetaObject::invokeMethod(widget(), "keyboardActivate", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(overview->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(overview, "stepHighlight", Q_ARG(QVariant, QString("right"))));
        QVERIFY(QMetaObject::invokeMethod(overview, "stepHighlight", Q_ARG(QVariant, QString("down"))));
        QCOMPARE(overview->property("highlight").toInt(), 3);
        QVERIFY(QMetaObject::invokeMethod(overview, "showHighlight"));
        QTRY_COMPARE(log().value(8), QString("switchTo g4"));
        QTRY_VERIFY(!overview->property("opened").toBool());

        // "Move the window in front here" on a tile, where the backend can.
        QVERIFY(QMetaObject::invokeMethod(widget(), "openOverview", Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(overview->property("opened").toBool());
        QQuickItem *move = nullptr;
        QTRY_VERIFY(overviewTile("g3"));
        move = findItem(overviewTile("g3"), [](QQuickItem *i) { return i->objectName() == "overviewMoveHere"; });
        QVERIFY(move);
        QTRY_VERIFY(move->isVisible());
        QMetaObject::invokeMethod(move, "clicked");
        QTRY_COMPARE(log().value(9), QString("moveActiveWindow g3"));
        QMetaObject::invokeMethod(overview, "close");
    }

#ifndef Q_OS_WIN
    void hyprland()
    {
        // $XDG_RUNTIME_DIR/hypr/<signature>/.socket.sock and .socket2.sock
        const QString runtime = m_dir.filePath("run");
        QVERIFY(QDir().mkpath(runtime + "/hypr/test-sig"));
        const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime.toLocal8Bit());
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "test-sig");
        int left = 1, right = 3;
        QStringList dispatched;
        QLocalServer requests, events;
        QVERIFY(requests.listen(runtime + "/hypr/test-sig/.socket.sock"));
        QVERIFY(events.listen(runtime + "/hypr/test-sig/.socket2.sock"));
        connect(&requests, &QLocalServer::newConnection, this, [&] {
            QLocalSocket *s = requests.nextPendingConnection();
            connect(s, &QLocalSocket::readyRead, s, [&, s] {
                const QByteArray r = s->readAll();
                if (r == "j/monitors") {
                    s->write(json(QJsonArray{QJsonObject{{"name", "left"}, {"focused", true}, {"activeWorkspace", QJsonObject{{"id", left}}}},
                                             QJsonObject{{"name", "right"}, {"focused", false}, {"activeWorkspace", QJsonObject{{"id", right}}}}}));
                } else if (r == "j/workspaces") {
                    s->write(json(QJsonArray{
                        QJsonObject{{"id", 2}, {"name", "2"}, {"monitor", "left"}, {"windows", 0}},
                        QJsonObject{{"id", 1}, {"name", "1"}, {"monitor", "left"}, {"windows", 2}},
                        QJsonObject{{"id", -1337}, {"name", "chat"}, {"monitor", "left"}, {"windows", 1}},
                        QJsonObject{{"id", 3}, {"name", "3"}, {"monitor", "right"}, {"windows", 1}},
                        QJsonObject{{"id", -98}, {"name", "special:scratch"}, {"monitor", "left"}, {"windows", 1}}}));
                } else if (r == "j/clients") {
                    s->write(json(QJsonArray{QJsonObject{{"address", "0xabc"}, {"workspace", QJsonObject{{"id", 1}}}}}));
                } else {
                    dispatched << QString::fromUtf8(r);
                    s->write("ok");
                }
                s->disconnectFromServer();
            });
        });
        QLocalSocket *eventSocket = nullptr;
        connect(&events, &QLocalServer::newConnection, this, [&] { eventSocket = events.nextPendingConnection(); });
        start("hyprland");
        qputenv("XDG_RUNTIME_DIR", oldRuntime);

        QTRY_COMPARE(widget()->property("all").toList().size(), 4); // no special workspace
        const QVariantList l = rows("left");
        QCOMPARE(l.size(), 3);
        QCOMPARE(l[0].toMap().value("id").toString(), QString("1")); // numbers in order, then the named
        QCOMPARE(l[2].toMap().value("name").toString(), QString("chat"));
        QCOMPARE(l[0].toMap().value("name").toString(), QString());
        QVERIFY(row("1").value("focused").toBool());
        QCOMPARE(row("1").value("windows").toInt(), 2);
        QVERIFY(row("3").value("shown").toBool());
        QVERIFY(!row("3").value("focused").toBool());
        QCOMPARE(row("3").value("monitor").toString(), QString("right"));

        click("2");
        QTRY_COMPARE(dispatched.value(0), QString("dispatch workspace 2"));
        click("-1337");
        QTRY_COMPARE(dispatched.value(1), QString("dispatch workspace name:chat"));
        // Hyprland moves on and says so.
        QTRY_VERIFY(eventSocket);
        left = 2;
        eventSocket->write("workspacev2>>2,2\n");
        QTRY_VERIFY(row("2").value("shown").toBool());
        QVERIFY(!row("1").value("shown").toBool());
        // A window on 1 asks for attention.
        eventSocket->write("urgent>>abc\n");
        QTRY_VERIFY(row("1").value("urgent").toBool());
        menuItem("1", "moveHere");
        QTRY_COMPARE(dispatched.value(2), QString("dispatch movetoworkspacesilent 1"));
        menuItem("1", "newWorkspace");
        QTRY_COMPARE(dispatched.value(3), QString("dispatch workspace emptym"));
    }

    void swayI3()
    {
        const QString path = m_dir.filePath("sway.sock");
        qputenv("SWAYSOCK", path.toLocal8Bit());
        QString focused = "1";
        QStringList commands;
        QList<QLocalSocket *> subscribed;
        auto message = [](quint32 type, const QByteArray &payload) {
            QByteArray m("i3-ipc");
            const quint32 h[2] = {quint32(payload.size()), type};
            m.append(reinterpret_cast<const char *>(h), sizeof h);
            return m + payload;
        };
        auto workspacesJson = [&] {
            auto w = [&](int num, const char *name, const char *output, bool urgent) {
                const bool shown = QString(name) == focused || QString(output) == "right";
                return QJsonObject{{"num", num}, {"name", name}, {"output", output}, {"visible", shown},
                                   {"focused", QString(name) == focused}, {"urgent", urgent}};
            };
            return json(QJsonArray{w(1, "1", "left", false), w(2, "2:web", "left", false), w(3, "3", "right", true)});
        };
        auto tree = [] {
            auto window = [](int pid) { return QJsonObject{{"type", "con"}, {"pid", pid}, {"nodes", QJsonArray{}}, {"floating_nodes", QJsonArray{}}}; };
            auto workspace = [](const char *name, const QJsonArray &nodes, const QJsonArray &floating = {}) {
                return QJsonObject{{"type", "workspace"}, {"name", name}, {"nodes", nodes}, {"floating_nodes", floating}};
            };
            return json(QJsonObject{{"type", "root"}, {"nodes", QJsonArray{
                QJsonObject{{"type", "output"}, {"name", "left"}, {"nodes", QJsonArray{
                    workspace("1", QJsonArray{window(10), QJsonObject{{"type", "con"}, {"nodes", QJsonArray{window(11)}}, {"floating_nodes", QJsonArray{}}}},
                              QJsonArray{window(12)}),
                    workspace("2:web", {})}}},
                QJsonObject{{"type", "output"}, {"name", "right"}, {"nodes", QJsonArray{workspace("3", QJsonArray{window(13)})}}}}}});
        };
        QLocalServer server;
        QVERIFY(server.listen(path));
        connect(&server, &QLocalServer::newConnection, this, [&] {
            QLocalSocket *s = server.nextPendingConnection();
            auto *buffer = new QByteArray;
            connect(s, &QObject::destroyed, [buffer] { delete buffer; });
            connect(s, &QLocalSocket::readyRead, s, [&, s, buffer] {
                buffer->append(s->readAll());
                while (buffer->size() >= 14) {
                    quint32 h[2];
                    std::memcpy(h, buffer->constData() + 6, sizeof h);
                    if (buffer->size() < 14 + qsizetype(h[0]))
                        return;
                    const QByteArray payload = buffer->mid(14, h[0]);
                    buffer->remove(0, 14 + h[0]);
                    switch (h[1]) {
                    case 0:
                        commands << QString::fromUtf8(payload);
                        s->write(message(0, "[{\"success\":true}]"));
                        break;
                    case 1: s->write(message(1, workspacesJson())); break;
                    case 2:
                        subscribed << s;
                        s->write(message(2, "{\"success\":true}"));
                        break;
                    case 4: s->write(message(4, tree())); break;
                    }
                }
            });
        });
        start("i3");

        QTRY_COMPARE(widget()->property("all").toList().size(), 3);
        QCOMPARE(rows("left").size(), 2);
        QCOMPARE(row("1").value("windows").toInt(), 3); // two tiled (one nested), one floating
        QCOMPARE(row("2:web").value("windows").toInt(), 0);
        QCOMPARE(row("2:web").value("name").toString(), QString("2:web"));
        QCOMPARE(row("1").value("name").toString(), QString());
        QVERIFY(row("3").value("urgent").toBool());

        click("2:web");
        QTRY_COMPARE(commands.value(0), QString("workspace --no-auto-back-and-forth \"2:web\""));
        focused = "2:web";
        QTRY_COMPARE(subscribed.size(), 1);
        subscribed[0]->write(message(0x80000000u, "{\"change\":\"focus\"}"));
        QTRY_VERIFY(row("2:web").value("focused").toBool());
        menuItem("1", "newWorkspace");
        QTRY_COMPARE(commands.value(1), QString("workspace number 4"));
        menuItem("1", "moveHere");
        QTRY_COMPARE(commands.value(2), QString("move container to workspace \"1\""));
    }

    void komorebi()
    {
        const QString state = m_dir.filePath("komorebi-state.json");
        const QString log = m_dir.filePath("komorebic.log");
        const QString program = m_dir.filePath("komorebic");
        {
            QFile f(program);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(("#!/bin/sh\nif [ \"$1\" = state ]; then cat '" + state + "'; else echo \"$@\" >> '" + log + "'; fi\n").toUtf8());
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }
        auto window = [] { return QJsonObject{{"hwnd", 1}}; };
        auto ws = [&](const QJsonValue &name, int tiled, int floating) {
            QJsonArray containers;
            for (int i = 0; i < tiled; ++i)
                containers << QJsonObject{{"windows", QJsonObject{{"elements", QJsonArray{window()}}, {"focused", 0}}}};
            QJsonArray floats;
            for (int i = 0; i < floating; ++i)
                floats << window();
            return QJsonObject{{"name", name}, {"containers", QJsonObject{{"elements", containers}, {"focused", 0}}},
                               {"floating_windows", floats}, {"monocle_container", QJsonValue()}, {"maximized_window", QJsonValue()}};
        };
        QFile f(state);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json(QJsonObject{{"monitors", QJsonObject{{"focused", 0}, {"elements", QJsonArray{
            QJsonObject{{"name", "left"}, {"workspaces", QJsonObject{{"focused", 1}, {"elements", QJsonArray{ws("I", 2, 1), ws("II", 0, 0)}}}}},
            QJsonObject{{"name", "right"}, {"workspaces", QJsonObject{{"focused", 0}, {"elements", QJsonArray{ws(QJsonValue(), 1, 0)}}}}}}}}}}));
        f.close();
        qputenv("USHELLNT_KOMOREBIC", program.toLocal8Bit());
        start("komorebi");
        auto calls = [&] {
            QFile l(log);
            return l.open(QIODevice::ReadOnly) ? QString::fromUtf8(l.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
        };

        QTRY_COMPARE(widget()->property("all").toList().size(), 3);
        QCOMPARE(rows("left").size(), 2);
        QCOMPARE(row("0:0").value("windows").toInt(), 3);
        QCOMPARE(row("0:0").value("name").toString(), QString("I"));
        QVERIFY(row("0:1").value("focused").toBool());
        QVERIFY(row("1:0").value("shown").toBool());
        QVERIFY(!row("1:0").value("focused").toBool());

        click("0:0");
        QTRY_COMPARE(calls().value(0), QString("focus-monitor-workspace 0 0"));
        menuItem("0:0", "newWorkspace");
        QTRY_COMPARE(calls().value(2), QString("focus-monitor-workspace 0 2"));
        QCOMPARE(calls().value(1), QString("ensure-workspaces 0 3"));
        menuItem("0:0", "moveHere");
        QTRY_COMPARE(calls().value(3), QString("move-to-monitor-workspace 0 0"));
    }
#endif

#ifdef HAVE_WEBSOCKETS
    void glazeWm()
    {
        QWebSocketServer server("fake glazewm", QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        qputenv("USHELLNT_GLAZEWM_PORT", QByteArray::number(server.serverPort()));
        QString shownLeft = "1";
        QStringList commands;
        QWebSocket *client = nullptr;
        auto monitors = [&] {
            auto window = [] { return QJsonObject{{"type", "window"}, {"hasFocus", false}}; };
            auto ws = [&](const char *name, const QJsonValue &display, bool shown, bool focus, QJsonArray children) {
                if (focus)
                    children.prepend(QJsonObject{{"type", "window"}, {"hasFocus", true}});
                return QJsonObject{{"type", "workspace"}, {"name", name}, {"displayName", display}, {"isDisplayed", shown},
                                   {"hasFocus", false}, {"children", children}};
            };
            const QJsonArray split{QJsonObject{{"type", "split"}, {"children", QJsonArray{window(), window()}}}};
            return json(QJsonObject{{"messageType", "client_response"}, {"clientMessage", "query monitors"}, {"success", true},
                {"data", QJsonObject{{"monitors", QJsonArray{
                    QJsonObject{{"type", "monitor"}, {"deviceName", "left"}, {"children", QJsonArray{
                        ws("1", QJsonValue(), shownLeft == "1", shownLeft == "1", split),
                        ws("2", "Mail", shownLeft == "2", shownLeft == "2", {})}}},
                    QJsonObject{{"type", "monitor"}, {"deviceName", "right"}, {"children", QJsonArray{ws("3", QJsonValue(), true, false, {})}}}}}}}});
        };
        connect(&server, &QWebSocketServer::newConnection, this, [&] {
            client = server.nextPendingConnection();
            connect(client, &QWebSocket::textMessageReceived, client, [&](const QString &m) {
                if (m == "query monitors")
                    client->sendTextMessage(QString::fromUtf8(monitors()));
                else if (m.startsWith("command "))
                    commands << m;
            });
        });
        start("glazewm");

        QTRY_COMPARE(widget()->property("all").toList().size(), 3);
        QCOMPARE(row("1").value("windows").toInt(), 3);
        QVERIFY(row("1").value("focused").toBool());
        QCOMPARE(row("2").value("name").toString(), QString("Mail"));
        QCOMPARE(row("1").value("name").toString(), QString());
        QVERIFY(row("3").value("shown").toBool());
        QVERIFY(!row("3").value("focused").toBool());

        click("2");
        QTRY_COMPARE(commands.value(0), QString("command focus --workspace 2"));
        shownLeft = "2";
        client->sendTextMessage("{\"messageType\":\"event_subscription\",\"data\":{\"eventType\":\"focus_changed\"}}");
        QTRY_VERIFY(row("2").value("focused").toBool());
        menuItem("1", "moveHere");
        QTRY_COMPARE(commands.value(1), QString("command move --workspace 1"));
        // GlazeWM's workspaces come from its config: no new one, no rename.
        click("1", Qt::RightButton);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = TestItems::findChild<QObject *>(widget(), "workspaceMenu")));
        QVERIFY(!TestItems::findChild<QObject *>(menu, "newWorkspace")->property("enabled").toBool());
        QMetaObject::invokeMethod(menu, "close");
    }
#endif

#ifdef HAVE_DBUS
    void kde()
    {
        QProcess daemon;
        daemon.start("dbus-daemon", {"--session", "--nofork", "--print-address"});
        if (!daemon.waitForStarted(TestTime::ms(3000)))
            QSKIP("no dbus-daemon");
        QTRY_VERIFY(daemon.canReadLine());
        const QByteArray address = daemon.readLine().trimmed();
        const QByteArray oldBus = qgetenv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", address); // the provider process gets this bus, never the user's
        qDBusRegisterMetaType<KDesktop>();
        qDBusRegisterMetaType<QList<KDesktop>>();
        {
            QDBusConnection bus = QDBusConnection::connectToBus(QString::fromLocal8Bit(address), "fake-kwin");
            QVERIFY(bus.isConnected());
            QObject kwin;
            auto *manager = new FakeKWin(&kwin);
            QVERIFY(bus.registerObject("/VirtualDesktopManager", &kwin));
            QVERIFY(bus.registerService("org.kde.KWin"));
            start("kde");

            QTRY_COMPARE(widget()->property("all").toList().size(), 3);
            QCOMPARE(rows("right").size(), 3); // they span every screen
            QCOMPARE(row("d-one").value("name").toString(), QString()); // "Desktop 1" is no name of the user's
            QCOMPARE(row("d-two").value("name").toString(), QString("Mail"));
            QVERIFY(row("d-one").value("shown").toBool());
            QCOMPARE(row("d-one").value("windows").toInt(), -1);

            click("d-two");
            QTRY_COMPARE(manager->calls.value(0), QString("current d-two"));
            QTRY_VERIFY(row("d-two").value("shown").toBool());
            menuItem("d-two", "rename");
            QObject *card = TestItems::findChild<QObject *>(widget(), "renameCard");
            QTRY_VERIFY(card->property("opened").toBool());
            QObject *field = TestItems::findChild<QObject *>(card, "nameField");
            field->setProperty("text", "Post");
            QMetaObject::invokeMethod(field, "accepted");
            QTRY_COMPARE(manager->calls.value(1), QString("setDesktopName d-two Post"));
            QTRY_COMPARE(row("d-two").value("name").toString(), QString("Post"));
            // A new one at the end, then shown.
            menuItem("d-one", "newWorkspace");
            QTRY_COMPARE(manager->calls.value(2), QString("createDesktop 3"));
            QTRY_COMPARE(widget()->property("all").toList().size(), 4);
            QTRY_COMPARE(manager->calls.value(3), QString("current d-new"));

            delete m_host;
            m_host = nullptr;
            bus.unregisterService("org.kde.KWin");
        }
        QDBusConnection::disconnectFromBus("fake-kwin");
        qputenv("DBUS_SESSION_BUS_ADDRESS", oldBus);
        daemon.kill();
        daemon.waitForFinished(3000);
    }
#endif
};

QTEST_MAIN(TestWorkspaces)
#include "tst_workspaces.moc"
