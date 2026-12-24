// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The system widgets: battery, volume, disks. Audio and power come from the
// mock provider (tests never touch the user's volume); disks from the real
// sysstats provider; the real power provider reads a made-up
// /sys/class/power_supply on Linux (charging, full, battery saver too).
// Cards: the volume popover's mute, Now Playing's own buttons, the
// calendar's months, the clock's copy menu, the weather card in °F.

#include "barfocus.h"
#include "crashlog.h"
#include "edition.h"
#include "fonts.h"
#include "host.h"
#include "netgate.h"
#include "panels.h"
#include "serviceregistry.h"
#include "notices.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QStyleHints>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLocale>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTime>
#include <QTimeZone>
#include <QTest>
#include <QWheelEvent>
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
    return true;
}();

// A made-up Open-Meteo on 127.0.0.1: the geocoding search and a forecast.
class FakeOpenMeteo : public QTcpServer
{
public:
    QStringList paths; // what was asked, in order
    QByteArray calendar; // served at /cal.ics
    FakeOpenMeteo()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    const QByteArray request = socket->readAll();
                    const QByteArray path = request.split(' ').value(1);
                    paths << QString::fromLatin1(path);
                    QByteArray body;
                    if (path.startsWith("/v1/search"))
                        body = "{\"results\":[{\"name\":\"Testville\",\"latitude\":52.5,\"longitude\":13.4}]}";
                    else if (path.startsWith("/v1/forecast"))
                        body = forecast();
                    else if (path == "/cal.ics")
                        body = calendar;
                    socket->write("HTTP/1.1 " + QByteArray(body.isEmpty() ? "404 Not Found" : "200 OK")
                                  + "\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size())
                                  + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

private:
    static QByteArray forecast()
    {
        QJsonArray times, temps, codes, days;
        for (int h = 0; h < 24; ++h) {
            times.append(QStringLiteral("2026-12-03T%1:00").arg(h, 2, 10, QLatin1Char('0')));
            temps.append(2 + h * 0.3);
            codes.append(h < 12 ? 61 : 3);
            days.append(h >= 7 && h < 16 ? 1 : 0);
        }
        QJsonArray dates, max, min, rainChance, dayCodes;
        for (int d = 0; d < 5; ++d) {
            dates.append(QStringLiteral("2026-12-0%1").arg(3 + d));
            max.append(8 + d);
            min.append(1 + d);
            rainChance.append(d == 0 ? 80 : 0);
            dayCodes.append(d == 0 ? 61 : 2);
        }
        const QJsonObject root{
            {"current", QJsonObject{{"time", "2026-12-03T09:00"}, {"temperature_2m", 7.4}, {"apparent_temperature", 4.1},
                                    {"relative_humidity_2m", 81}, {"weather_code", 61}, {"is_day", 1}, {"wind_speed_10m", 12.3}}},
            {"hourly", QJsonObject{{"time", times}, {"temperature_2m", temps}, {"weather_code", codes}, {"is_day", days}}},
            {"daily", QJsonObject{{"time", dates}, {"weather_code", dayCodes}, {"temperature_2m_max", max},
                                  {"temperature_2m_min", min}, {"precipitation_probability_max", rainChance}}}};
        return QJsonDocument(root).toJson(QJsonDocument::Compact);
    }
};

class TestWidgets : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void start(const QStringList &roots, const QByteArray &widgets)
    {
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        startLayout(roots, "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": " + widgets + " } } ] }");
    }
    void startLayout(const QStringList &roots, const QByteArray &layout)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(layout);
        f.close();
        Host::Options o;
        o.pluginRoots = roots;
        o.pluginRoots << TEST_SOURCE "/plugins" << TEST_SOURCE "/themes";
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(),
                                  qPrintable(m_host->services()->notAvailable() + QLatin1Char('\n') + m_host->services()->status().join(QLatin1Char('\n'))), TestTime::ms(20000));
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
    // "disk:/" on Linux, "disk:C:/" on Windows: the widget's default drive.
    static QString systemDrive() { return "disk:" + QStorageInfo::root().rootPath(); }
    QPoint centre(QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }
    // A widget that just got room (brightness once its display arrives) is
    // still being laid out; on a busy machine the wheel would land beside it.
    // Not at rest, or gone meanwhile: a slot makes all its tiles again when
    // its widgets change (a kept pointer ended VM run r012529, 0xc0000409).
    bool settled(QPointer<QQuickItem> item)
    {
        QPoint last(-1, -1);
        for (int i = 0; item && i < 100; ++i) {
            if (item->width() > 0 && item->height() > 0 && centre(item) == last)
                return true;
            last = item->width() > 0 ? centre(item) : QPoint(-1, -1);
            QTest::qWait(50);
        }
        return false;
    }
    void wheel(QQuickItem *item, int notches)
    {
        QVERIFY(settled(item));
        const QPointF p = centre(item);
        QWheelEvent e(p, left()->mapToGlobal(p), QPoint(), QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(left(), &e);
    }

    // One value in a made-up /sys/class/power_supply (no device: the root).
    static void putSupply(const QString &root, const QString &device, const QByteArray &name, const QByteArray &value)
    {
        const QString dir = device.isEmpty() ? root : root + "/" + device;
        QDir().mkpath(dir);
        QFile f(dir + "/" + QString::fromLatin1(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(value + "\n");
    }

    // With USHELLNT_TEST_SHOTS=<folder>: a picture of the left dock, to look at.
    void shot(const QString &name)
    {
        const QString dir = qEnvironmentVariable("USHELLNT_TEST_SHOTS");
        if (!dir.isEmpty())
            left()->grabWindow().save(dir + "/" + name + ".png");
    }

private slots:
    // An abort() then says where, not only 0xc0000409.
    void initTestCase() { installCrashLog(); }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_POWER_SUPPLY");
        qunsetenv("USHELLNT_MACHINE_FAKE");
        qunsetenv("USHELLNT_OFFICE_FAKE");
        qunsetenv("USHELLNT_SECURITY_FAKE");
        qunsetenv("USHELLNT_MOUNTINFO");
    }

    void batteryShowsLevelAndTimeLeft()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.battery\" }]");
        QQuickItem *battery = widgetWith("pluggedIn");
        QVERIFY(battery);
        QTRY_COMPARE(battery->property("percent").toInt(), 15);
        QVERIFY(battery->isVisible());
        QVERIFY(battery->property("low").toBool());
        QCOMPARE(named("batteryPercent")->property("text").toString(), "15%");
        QCOMPARE(battery->property("tip").toString(), "Battery 15%: 1 h 30 min left");
        QTRY_VERIFY(named("batteryFill")->width() > 0); // it animates from 0
    }

    void volumeWheelMuteAndSlider()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.volume\", \"settings\": { \"step\": 10 } }]");
        QQuickItem *volume = widgetWith("percentText");
        QVERIFY(volume);
        QTRY_COMPARE(volume->property("percentText").toString(), "50%");
        QCOMPARE(volume->property("level").toInt(), 2);

        wheel(volume, 1);
        QTRY_COMPARE(volume->property("percentText").toString(), "60%");
        // The icon: a wave for each of quiet, middle and loud.
        auto *speaker = qobject_cast<QQuickItem *>(TestItems::findChild<QObject *>(volume, "speaker"));
        QVERIFY(speaker);
        const qreal iconWidth = speaker->width();
        QCOMPARE(speaker->property("waves").toInt(), 2);
        wheel(volume, 2);
        QTRY_COMPARE(volume->property("percentText").toString(), "80%");
        QCOMPARE(speaker->property("waves").toInt(), 3);
        QCOMPARE(speaker->width(), iconWidth);
        wheel(volume, -5);
        QTRY_COMPARE(volume->property("percentText").toString(), "30%");
        QCOMPARE(volume->property("level").toInt(), 1);
        QCOMPARE(volume->property("tip").toString(), "Mock speakers: 30%");
        QCOMPARE(speaker->property("waves").toInt(), 1);
        QCOMPARE(speaker->width(), iconWidth);

        QTest::mouseClick(left(), Qt::MiddleButton, {}, centre(volume));
        QTRY_VERIFY(volume->property("muted").toBool());
        QCOMPARE(volume->property("level").toInt(), 0);
        QCOMPARE(volume->property("tip").toString(), "Mock speakers: muted");
        QVERIFY(speaker->property("crossed").toBool());
        QCOMPARE(speaker->property("waves").toInt(), 0);
        QCOMPARE(speaker->width(), iconWidth);

        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        QObject *slider = TestItems::findChild<QObject *>(popup, "volumeSlider");
        QVERIFY(slider);
        QCOMPARE(slider->property("value").toDouble(), 0.3);
        // A drag that ends in moved(): the device follows, so does the label.
        slider->setProperty("value", 0.8);
        QMetaObject::invokeMethod(slider, "moved");
        QTRY_COMPARE(volume->property("percentText").toString(), "80%");
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
    }

    // The menu bar on top and the dock at the bottom of one screen: the
    // menu bar's widgets are compact (one line), and a popover opens below
    // the menu bar but above the dock.
    void menuBarAndDock()
    {
        const QByteArray widgets = "[{ \"plugin\": \"ushellnt.widget.clock\" }, { \"plugin\": \"ushellnt.widget.volume\" }]";
        startLayout({TEST_SOURCE "/tests/plugins"},
                    "{ \"surfaces\": ["
                    "{ \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\", \"sl" "ots\": { \"end\": " + widgets + " } },"
                    "{ \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"sl" "ots\": { \"end\": " + widgets + " } } ] }");
        Surface *top = nullptr, *bottom = nullptr;
        for (Surface *s : m_host->surfaces()) {
            if (s->screen()->name() != "left")
                continue;
            (s->geometry().top() == s->screen()->geometry().top() ? top : bottom) = s;
        }
        QVERIFY(top && bottom);
        QTRY_COMPARE(top->height(), 30);
        QVERIFY(bottom->height() > top->height());
        QCOMPARE(bottom->geometry().bottom(), bottom->screen()->geometry().bottom());
        auto in = [&](Surface *s, const char *property) {
            return find(s->contentItem(), [&](QQuickItem *i) { return i->property(property).isValid(); });
        };
        QQuickItem *clockTop = in(top, "timeFormat");
        QQuickItem *clockBottom = in(bottom, "timeFormat");
        QVERIFY(clockTop && clockBottom);
        QTRY_VERIFY(clockTop->property("compact").toBool());
        QVERIFY(!clockBottom->property("compact").toBool());
        QVERIFY(clockTop->implicitHeight() < 24); // one line
        QVERIFY(clockBottom->implicitHeight() > clockTop->implicitHeight());
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            top->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/menubar.png");
        }

        for (Surface *s : {top, bottom}) {
            QQuickItem *volume = in(s, "percentText");
            QVERIFY(volume);
            QTRY_VERIFY(volume->property("ready").toBool());
            QTest::mouseClick(s, Qt::LeftButton, {}, volume->mapToScene(QPointF(volume->width() / 2, volume->height() / 2)).toPoint());
            QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
            QVERIFY(popup);
            QTRY_VERIFY(popup->property("opened").toBool());
            if (s == top) {
                QCOMPARE(popup->property("edge").toString(), QString("top"));
                QVERIFY(popup->property("y").toReal() >= volume->height());
            } else {
                QCOMPARE(popup->property("edge").toString(), QString("bottom"));
                QVERIFY(popup->property("y").toReal() < 0);
            }
            QMetaObject::invokeMethod(popup, "close");
            QTRY_VERIFY(!popup->property("visible").toBool());
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        }
    }

    // Edit mode: widgets become tiles; x removes, a drag moves, + adds from
    // the catalogue; every change is in the layout file at once and can be
    // undone; edit mode outlives the rebuild of the bars.
    void editMode()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.clock\" }, { \"plugin\": \"ushellnt.widget.volume\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QVERIFY(shell->canEdit());
        const QString clock = "ushellnt.widget.clock-1", volume = "ushellnt.widget.volume-2";
        auto endSlot = [&] {
            QFile f(m_dir.filePath("layout.json"));
            if (!f.open(QIODevice::ReadOnly))
                return QString("(unreadable)");
            QStringList ids;
            const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
            for (const QJsonValue &w : root["surfaces"][0]["sl" "ots"]["end"].toArray())
                ids << w["id"].toString();
            return ids.join(' ');
        };
        QTRY_VERIFY(named("tile:" + clock));
        QVERIFY(!named("edit:" + clock)->isVisible());

        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        shell->setEditMode(true);
        QTRY_VERIFY(named("edit:" + clock)->isVisible());
        QObject *toolbar = TestItems::findChild<QObject *>(controls, "editToolbar");
        QVERIFY(toolbar);
        QTRY_VERIFY(toolbar->property("visible").toBool());
        // Beside the dock, above it.
        QVERIFY(toolbar->property("y").toInt() + toolbar->property("height").toInt() <= left()->y());

        // x removes the clock, with a real click.
        QQuickItem *remove = find(named("edit:" + clock), [](QQuickItem *i) { return i->objectName() == "remove"; });
        QVERIFY(remove);
        QTest::qWait(400); // the bar lays itself out again for the tiles
        shot("edit-mode");

        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(remove));
        QTRY_VERIFY(!named("tile:" + clock));
        QCOMPARE(endSlot(), volume);
        QVERIFY(shell->canUndo());
        QTRY_VERIFY(named("edit:" + volume) && named("edit:" + volume)->isVisible()); // still editing

        // Undo with a real click in the toolbar; the bar's window stays (an
        // edit changes its widgets in place, so the clicked window lives).
        QPointer<QQuickWindow> bar = left();
        auto *toolbarWindow = qobject_cast<QQuickWindow *>(toolbar);
        QVERIFY(toolbarWindow);
        QQuickItem *undoButton = find(toolbarWindow->contentItem(), [](QQuickItem *i) { return i->objectName() == "undo"; });
        QVERIFY(undoButton);
        QTRY_VERIFY(undoButton->isEnabled());
        QTest::mouseClick(toolbarWindow, Qt::LeftButton, {}, centre(undoButton));
        QTRY_VERIFY(named("tile:" + clock));
        QCOMPARE(endSlot(), clock + " " + volume);
        QVERIFY(bar);
        QCOMPARE(left(), bar.data());
        QVERIFY(shell->canRedo());
        QVERIFY(shell->redo());
        QTRY_VERIFY(!named("tile:" + clock));
        QVERIFY(shell->undo());
        QTRY_VERIFY(named("tile:" + clock));

        // A drag: the clock goes after the volume.
        QTest::qWait(300);
        const QPoint from = centre(named("edit:" + clock));
        QQuickItem *v = named("edit:" + volume);
        const QPoint to = v->mapToScene(QPointF(v->width() + 6, v->height() / 2)).toPoint();
        QTest::mousePress(left(), Qt::LeftButton, {}, from);
        for (int i = 1; i <= 12; ++i) {
            QTest::mouseMove(left(), from + (to - from) * i / 12);
            QTest::qWait(20);
        }
        QTest::mouseRelease(left(), Qt::LeftButton, {}, to);
        QTRY_COMPARE(endSlot(), volume + " " + clock);

        // Elsewhere: to "start"; then a new battery from the catalogue.
        QVERIFY(shell->moveWidget(volume, 0, "start", 0));
        QTRY_COMPARE(endSlot(), clock);
        bool listed = false;
        for (const QVariant &w : shell->widgetCatalog())
            listed = listed || w.toMap()["id"].toString() == "ushellnt.widget.battery";
        QVERIFY(listed);
        QCOMPARE(shell->addWidget("ushellnt.widget.battery", 0, "end", -1), QString("battery-1"));
        QTRY_VERIFY(named("tile:battery-1"));
        QCOMPARE(endSlot(), clock + " battery-1");
        QVERIFY(shell->addWidget("not.installed", 0, "end", -1).isEmpty());
        QVERIFY(shell->addWidget("ushellnt.dock", 0, "end", -1).isEmpty()); // not a widget
        QCOMPARE(left(), bar.data()); // through every edit

        shell->setEditMode(false);
        QTRY_VERIFY(!named("edit:" + clock)->isVisible());
        // A right click on an empty part of the bar: its menu, with "Edit bars".
        controls = named("editControls");
        QVERIFY(controls);
        QTest::mouseClick(left(), Qt::RightButton, {}, QPoint(5, left()->height() / 2));
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = [&]() -> QObject * {
            for (QObject *o : controls->children())
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    return o;
            return nullptr;
        }()));
        QMetaObject::invokeMethod(menu, "close");


        QTRY_VERIFY(!TestItems::findChild<QObject *>(named("editControls"), "editToolbar")->property("visible").toBool());
    }

    // The + of a slot, and a click on a name in its list: the widget is on
    // the bar. The list closes with the click, and its rows go with it -
    // nothing was added then, whatever was clicked (0.1.0.15).
    void addsFromTheList()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QTRY_VERIFY(named("tile:ushellnt.widget.clock-1"));
        shell->setEditMode(true);
        QTRY_VERIFY(named("add:end") && named("add:end")->isVisible());
        QTest::qWait(400); // the bar lays itself out again for the tiles

        int added = 0;
        for (const char *plugin : {"ushellnt.widget.disks", "ushellnt.widget.battery"}) { // one that always shows, one that may not
            QTest::mouseClick(left(), Qt::LeftButton, {}, centre(named("add:end")));
            QObject *list = TestItems::findChild<QObject *>(named("add:end"), "catalogue");
            QVERIFY(list);
            QTRY_VERIFY(list->property("opened").toBool());
            auto row = [&] {
                auto *content = list->property("contentItem").value<QQuickItem *>();
                return content ? find(content, [&](QQuickItem *i) { return i->objectName() == QLatin1String("catalogue:") + QLatin1String(plugin); })
                               : nullptr;
            };
            QTRY_VERIFY2(row(), plugin);
            // The toolbar stands where the list opens and lay over its last
            // rows: away while the list is open, back after it.
            QObject *toolbar = TestItems::findChild<QObject *>(named("editControls"), "editToolbar");
            QVERIFY(toolbar);
            QTRY_VERIFY(!toolbar->property("visible").toBool());
            QTest::qWait(300); // in place, its opening motion done
            QTest::mouseClick(row()->window(), Qt::LeftButton, {}, centre(row()));
            QTRY_VERIFY(!list->property("visible").toBool());
            QTRY_VERIFY(toolbar->property("visible").toBool());
            const QByteArray tile = QByteArray("tile:") + QByteArray(plugin).mid(16) + "-1";
            QTRY_VERIFY2(named(tile.constData()), tile.constData());
            QVERIFY(shell->canUndo());
            ++added;
        }
        QCOMPARE(added, 2);
        shell->setEditMode(false);
    }

    // A widget with nothing to show: one the user added keeps a dimmed
    // place on the bar that says what it waits for; "Hide when empty" takes
    // it away and brings it back; one from the layout takes no room; in edit
    // mode each has a place with its name.
    void emptyWidgetStays()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.privacy\" }, { \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QTRY_VERIFY(named("tile:ushellnt.widget.privacy-1"));
        const auto entry = [this](const QString &id) {
            QFile f(m_dir.filePath("layout.json"));
            if (f.open(QIODevice::ReadOnly))
                for (const QJsonValue &w : QJsonDocument::fromJson(f.readAll()).object()["surfaces"][0]["sl" "ots"]["end"].toArray())
                    if (w["id"].toString() == id)
                        return w.toObject();
            return QJsonObject();
        };
        // The layout's own: nothing there, also after its services answered.
        QTest::qWait(1800);
        QCOMPARE(named("tile:ushellnt.widget.privacy-1")->width(), 0.0);
        QVERIFY(!named("empty:ushellnt.widget.privacy-1"));

        QCOMPARE(shell->addWidget("ushellnt.widget.privacy", 0, "end", -1), QString("privacy-1"));
        QTRY_VERIFY(named("tile:privacy-1"));
        QCOMPARE(entry("privacy-1")["showEmpty"].toBool(), true);
        QTRY_VERIFY(named("empty:privacy-1"));
        QTRY_VERIFY(named("tile:privacy-1")->width() >= 24);
        QObject *tip = TestItems::findChild<QObject *>(named("empty:privacy-1"), "emptyTip");
        QVERIFY(tip);
        // What it waits for, from its manifest, after its name.
        QVERIFY2(tip->property("text").toString().contains(": shows when an app uses the microphone"),
                 qPrintable(tip->property("text").toString()));
        shot("empty-widget");

        QVERIFY(shell->setWidgetShowEmpty("privacy-1", false));
        QTRY_VERIFY(named("tile:privacy-1") && !named("empty:privacy-1"));
        QTRY_COMPARE(named("tile:privacy-1")->width(), 0.0);
        QVERIFY(!entry("privacy-1").contains("showEmpty"));

        // Edit mode: both have a place with a name, to move and remove.
        shell->setEditMode(true);
        for (const char *id : {"ushellnt.widget.privacy-1", "privacy-1"}) {
            QTRY_VERIFY2(named(QString("empty:") + id), id);
            QTRY_VERIFY2(named(QString("tile:") + id)->width() > 40, id);
        }
        shot("empty-widgets-edited");
        QQuickItem *edit = named("edit:privacy-1");
        QVERIFY(edit);
        QQuickItem *remove = find(edit, [](QQuickItem *i) { return i->objectName() == "remove"; });
        QVERIFY(remove);
        QTest::qWait(400);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(remove));
        QTRY_VERIFY(!named("tile:privacy-1"));
        shell->setEditMode(false);
        QTRY_VERIFY(!named("empty:ushellnt.widget.privacy-1"));

        // Undone: back, and hidden or shown as it was kept.
        QVERIFY(shell->undo());
        QTRY_VERIFY(named("tile:privacy-1"));
        QVERIFY(shell->setWidgetShowEmpty("privacy-1", true));
        QTRY_VERIFY(named("empty:privacy-1"));
    }

    // The tile's menu in edit mode: "Settings…" is grey for a widget with
    // nothing to set (it opened a card with only that said), and not for
    // one with settings.
    void settingsEntryGreyWithNothingToSet()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"id\": \"control\", \"plugin\": \"ushellnt.widget.control\" }, { \"id\": \"clock\", \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        shell->setEditMode(true);
        const auto off = qScopeGuard([&] { shell->setEditMode(false); });
        for (const char *id : {"control", "clock"}) {
            QTRY_VERIFY2(named(QString("edit:") + id) && named(QString("edit:") + id)->isVisible(), id);
            QTest::qWait(400); // the bar lays itself out again for the tiles
            QTest::mouseClick(left(), Qt::RightButton, {}, centre(named(QString("edit:") + id)));
            QObject *menu = nullptr;
            const auto openMenu = [&]() -> QObject * {
                for (QObject *o : TestItems::findChildren<QObject *>(left()->contentItem()))
                    if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                        return o;
                return nullptr;
            };
            QTRY_VERIFY2((menu = openMenu()), id);
            QQuickItem *settings = find(menu->property("contentItem").value<QQuickItem *>(),
                                        [](QQuickItem *i) { return i->objectName() == "settingsItem"; });
            QVERIFY2(settings, id);
            QCOMPARE(settings->isEnabled(), QByteArray(id) == "clock");
            QMetaObject::invokeMethod(menu, "close");
            QTRY_VERIFY(!openMenu());
        }
    }

    // The open menu of a widget (its own, or the slot's for it).
    QObject *openMenuUnder(QQuickItem *item)
    {
        for (QObject *o : TestItems::findChildren<QObject *>(item))
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                return o;
        return nullptr;
    }
    QQuickItem *entryOf(QObject *menu, const QString &name)
    {
        auto *content = menu->property("contentItem").value<QQuickItem *>();
        return content ? find(content, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
    }

    // A right click on a widget without a menu of its own: what the widget
    // offers, then Widget settings…, Edit bars and Remove from the bar. Grey
    // with nothing to set, and with the bars locked. Removed, a card offers
    // to undo it, until the next change. From the keyboard it opens
    // beside the tile, which has the keyboard again afterwards.
    void widgetRightClickMenu()
    {
        QTemporaryDir plugins;
        const auto plugin = [&](const QString &id, const QByteArray &name, const QByteArray &qml) {
            const QString folder = plugins.filePath(id);
            QDir().mkpath(folder);
            QFile manifest(folder + "/plugin.json"), widget(folder + "/W.qml");
            if (!manifest.open(QIODevice::WriteOnly) || !widget.open(QIODevice::WriteOnly))
                return false;
            manifest.write("{ \"manifest\": 1, \"id\": \"" + id.toUtf8() + "\", \"name\": \"" + name + "\", \"version\": \"0.1.0\","
                           " \"api\": \"^0.1\", \"license\": \"MPL-2.0\", \"kind\": \"widget\","
                           " \"entry\": { \"qml\": \"W.qml\" } }");
            widget.write("import QtQuick\nRectangle { implicitWidth: 60; implicitHeight: 24; property var settings: ({}); " + qml + " }\n");
            return true;
        };
        QVERIFY(plugin("test.offers", "Offers", "objectName: \"offers\"; property int done: 0; property bool fromKeys: false;"
                       " function menuActions(p) { fromKeys = p === null;"
                       " return [{ text: \"Do it\", run: () => ++done }, { text: \"Not now\", enabled: false, run: () => ++done }, { text: \"No run\" }] }"));
        QVERIFY(plugin("test.plain", "Plain", "objectName: \"plain\""));
        QVERIFY(plugin("test.own", "Own", "objectName: \"own\"; readonly property bool handlesTouchHold: true"));
        start({plugins.path(), TEST_SOURCE "/tests/plugins"},
              "[{ \"id\": \"offers\", \"plugin\": \"test.offers\" }, { \"id\": \"plain\", \"plugin\": \"test.plain\" },"
              " { \"id\": \"own\", \"plugin\": \"test.own\" }, { \"id\": \"disks\", \"plugin\": \"ushellnt.widget.disks\" },"
              " { \"id\": \"cpu\", \"plugin\": \"ushellnt.widget.sysmon\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        const auto off = qScopeGuard([&] { shell->setLayoutLocked(false); shell->setEditMode(false); });
        QObject *menu = nullptr;
        const auto rightClick = [&](const char *id) {
            // Looked up again after each wait (see settled()).
            const auto tile = [&] { return named(QString("tile:") + id); };
            menu = nullptr;
            if (!tile() || !settled(tile()) || !tile())
                return false;
            QTest::mouseClick(left(), Qt::RightButton, {}, centre(tile()));
            return QTest::qWaitFor([&] { return tile() && (menu = openMenuUnder(tile())) != nullptr; }, TestTime::ms(3000));
        };
        const auto close = [&](const char *id) {
            QMetaObject::invokeMethod(menu, "close");
            return QTest::qWaitFor([&] { return !openMenuUnder(named(QString("tile:") + id)); }, TestTime::ms(3000));
        };

        // What it offers, in order; one without a run is left out.
        QVERIFY(rightClick("offers"));
        QQuickItem *first = entryOf(menu, "widgetAction:0");
        QVERIFY(first);
        QCOMPARE(first->property("text").toString(), QString("Do it"));
        QVERIFY(first->isEnabled());
        QVERIFY(entryOf(menu, "widgetAction:1") && !entryOf(menu, "widgetAction:1")->isEnabled());
        QVERIFY(!entryOf(menu, "widgetAction:2"));
        QTRY_VERIFY(first->y() < entryOf(menu, "widgetSettingsItem")->y());
        QVERIFY(entryOf(menu, "widgetSettingsItem")->y() < entryOf(menu, "widgetEditItem")->y());
        QVERIFY(entryOf(menu, "widgetEditItem")->y() < entryOf(menu, "widgetRemoveItem")->y());
        shot("widget-menu");
        QTest::qWait(300); // in place, its opening motion done
        QVERIFY(!entryOf(menu, "widgetSettingsItem")->isEnabled()); // nothing to set
        QTest::mouseClick(first->window(), Qt::LeftButton, {}, centre(first));
        QTRY_COMPARE(named("offers")->property("done").toInt(), 1);
        QVERIFY(!named("offers")->property("fromKeys").toBool());
        QTRY_VERIFY(!openMenuUnder(named("tile:offers")));

        // Nothing of its own: the common part alone. One with its own right
        // click gets none from the slot.
        QVERIFY(rightClick("plain"));
        QVERIFY(!entryOf(menu, "widgetAction:0"));
        QVERIFY(close("plain"));
        QVERIFY(settled(named("tile:own")));
        QTest::mouseClick(left(), Qt::RightButton, {}, centre(named("tile:own")));
        QTest::qWait(300);
        QVERIFY(!openMenuUnder(named("tile:own")));

        // The shell's own widgets.
        QTRY_VERIFY(named(systemDrive()) && named(systemDrive())->isVisible());
        QVERIFY(rightClick("disks"));
        QVERIFY(entryOf(menu, "widgetAction:0"));
        QVERIFY(entryOf(menu, "widgetAction:0")->property("text").toString().startsWith("Open drive "));
        QTRY_VERIFY(entryOf(menu, "widgetSettingsItem")->isEnabled());
        QVERIFY(close("disks"));
        QVERIFY(rightClick("cpu"));
        QCOMPARE(entryOf(menu, "widgetAction:0")->property("text").toString(), QString("Task manager"));
        // Its settings, on the bar as it is: no edit mode.
        QTest::qWait(300);
        QQuickItem *settings = entryOf(menu, "widgetSettingsItem");
        QTest::mouseClick(settings->window(), Qt::LeftButton, {}, centre(settings));
        QObject *page = TestItems::findChild<QObject *>(named("slot:end"), "widgetSettings");
        QVERIFY(page);
        QTRY_VERIFY(page->property("opened").toBool());
        QCOMPARE(page->property("instanceId").toString(), QString("cpu"));
        QVERIFY(!shell->editMode());
        QMetaObject::invokeMethod(page, "close");
        QTRY_VERIFY(!page->property("visible").toBool());

        // The keyboard: beside the tile, and back on it.
        {
            QQuickItem *tile = named("tile:offers");
            auto giveBack = qScopeGuard([] { BarFocus::instance()->giveBack(false); });
            QVERIFY(BarFocus::instance()->take(tile));
            QTRY_VERIFY(tile->hasActiveFocus());
            QTest::keyClick(left(), Qt::Key_F10, Qt::ShiftModifier);
            QTRY_VERIFY((menu = openMenuUnder(tile)));
            QVERIFY(named("offers")->property("fromKeys").toBool());
            QTRY_VERIFY(qAbs(menu->property("y").toReal() - tile->height()) <= 2
                        || qAbs(menu->property("y").toReal() + menu->property("height").toReal()) <= 2);
            QVERIFY(close("offers"));
            QTRY_VERIFY(tile->hasActiveFocus());
        }

        // Locked bars: nothing that changes them.
        QVERIFY(shell->setLayoutLocked(true));
        QVERIFY(rightClick("disks"));
        QTest::qWait(300);
        for (const char *name : {"widgetSettingsItem", "widgetEditItem", "widgetRemoveItem"})
            QVERIFY2(!entryOf(menu, name)->isEnabled(), name);
        QVERIFY(entryOf(menu, "widgetAction:0")->isEnabled());
        QVERIFY(close("disks"));
        QVERIFY(shell->setLayoutLocked(false));

        // Remove: a card offers to undo it, without a sound of it in the
        // notification centre. Then Edit bars.
        Notices *notices = Notices::instance();
        QVERIFY(notices);
        const int kept = notices->history().size();
        const auto removePlain = [&] {
            if (!rightClick("plain"))
                return false;
            QTest::qWait(300);
            QQuickItem *remove = entryOf(menu, "widgetRemoveItem");
            QTest::mouseClick(remove->window(), Qt::LeftButton, {}, centre(remove));
            return QTest::qWaitFor([&] { return !named("tile:plain") && notices->isShowing(); }, TestTime::ms(3000));
        };
        QVERIFY(removePlain());
        QTest::qWait(1000); // the layout written and read: the card stays
        QVERIFY(notices->isShowing());
        QQuickItem *card = notices->window()->rootObject();
        QVERIFY(card);
        QCOMPARE(card->property("title").toString(), QString("Removed: Plain"));
        QCOMPARE(notices->history().size(), kept);
        QCOMPARE(notices->unseen(), 0);
        QQuickItem *undo = find(card, [](QQuickItem *i) { return i->objectName() == "noticeAction:undo"; });
        QVERIFY(undo);
        QTest::mouseClick(undo->window(), Qt::LeftButton, {}, centre(undo));
        QTRY_VERIFY(named("tile:plain"));
        QTRY_VERIFY(!notices->isShowing());
        // Another change: the card goes, its button would undo that one.
        QVERIFY(removePlain());
        QVERIFY(shell->removeWidget("own"));
        QTRY_VERIFY(!notices->isShowing());
        QVERIFY(!named("tile:plain"));
        QVERIFY(shell->undo());
        QVERIFY(shell->undo());
        QTRY_VERIFY(named("tile:plain") && named("tile:own"));
        // Once: QTRY_VERIFY would right click again, on the open menu's last
        // entry (Remove), and `menu` would go with the tile.
        QVERIFY(rightClick("plain"));
        QTest::qWait(300);
        QQuickItem *edit = entryOf(menu, "widgetEditItem");
        QTest::mouseClick(edit->window(), Qt::LeftButton, {}, centre(edit));
        QTRY_VERIFY(shell->editMode());
    }

    // The clock's own menu ends with the same entries; its settings open.
    void clockMenuOpensItsSettings()
    {
        start({}, "[{ \"id\": \"clock\", \"plugin\": \"ushellnt.widget.clock\" }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QVERIFY(settled(clock));
        QTest::mouseClick(left(), Qt::RightButton, {}, centre(clock));
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openMenuUnder(clock)));
        QVERIFY(menu->objectName() != "widgetMenu"); // its own, not the slot's as well
        QVERIFY(entryOf(menu, "copyTime") && entryOf(menu, "widgetEditItem") && entryOf(menu, "widgetRemoveItem"));
        QQuickItem *settings = entryOf(menu, "widgetSettingsItem");
        QVERIFY(settings);
        QTRY_VERIFY(settings->isEnabled());
        QTest::qWait(300);
        QTest::mouseClick(settings->window(), Qt::LeftButton, {}, centre(settings));
        QObject *card = TestItems::findChild<QObject *>(named("slot:end"), "widgetSettings");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QCOMPARE(card->property("instanceId").toString(), QString("clock"));
        QMetaObject::invokeMethod(card, "close");
    }

    // Edit mode on a bar short of room: the empty widgets give up their
    // names before any widget leaves for the » menu; with room again the
    // names are back. Before, a widget that fits outside edit mode was said
    // not to fit.
    void emptyNamesGiveWay()
    {
        QTemporaryDir plugins;
        const auto plugin = [&](const QString &id, const QByteArray &name, const QByteArray &qml) {
            const QString folder = plugins.filePath(id);
            QDir().mkpath(folder);
            QFile manifest(folder + "/plugin.json"), widget(folder + "/W.qml");
            if (!manifest.open(QIODevice::WriteOnly) || !widget.open(QIODevice::WriteOnly))
                return false;
            manifest.write("{ \"manifest\": 1, \"id\": \"" + id.toUtf8() + "\", \"name\": \"" + name + "\", \"version\": \"0.1.0\","
                           " \"api\": \"^0.1\", \"license\": \"MPL-2.0\", \"kind\": \"widget\","
                           " \"entry\": { \"qml\": \"W.qml\" } }");
            widget.write("import QtQuick\nRectangle { property var settings: ({}); " + qml + " }\n");
            return true;
        };
        QVERIFY(plugin("test.wide", "Wide", "implicitWidth: 400; implicitHeight: 18; color: \"grey\""));
        QVERIFY(plugin("test.blank", "A widget with a long name", "implicitWidth: 0; implicitHeight: 0"));
        // Beside the middle's "+" the end slot has about half of 1920 px:
        // room for these with four signs, not with four long names.
        startLayout({plugins.path(), TEST_SOURCE "/tests/plugins"},
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\", \"sl" "ots\": { \"end\": "
              "[{ \"plugin\": \"test.blank\", \"id\": \"b1\" }, { \"plugin\": \"test.blank\", \"id\": \"b2\" },"
              " { \"plugin\": \"test.blank\", \"id\": \"b3\" }, { \"plugin\": \"test.blank\", \"id\": \"b4\" },"
              " { \"plugin\": \"test.wide\", \"id\": \"w1\" }, { \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock\" }]"
              " } } ] }");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QTRY_VERIFY(named("tile:w1") && named("tile:w1")->width() == 400);
        QQuickItem *end = named("slot:end");
        QVERIFY(end);
        QCOMPARE(end->property("overflowCount").toInt(), 0);
        // What shows nothing is not there for a screen reader: told without a
        // size, it was as big as the whole slot and lay over the others.
        const auto ignored = [&](const char *name) {
            QQuickItem *tile = named(name);
            return tile && QQmlProperty(tile, "Accessible.ignored", qmlContext(tile)).read().toBool();
        };
        QVERIFY(ignored("tile:b1"));
        QVERIFY(!ignored("tile:w1"));

        shell->setEditMode(true);
        QTRY_VERIFY(!ignored("tile:b1")); // its sign is there now
        QTRY_VERIFY(named("empty:b1") && named("add:end") && named("add:end")->isVisible());
        QTest::qWait(300); // the bar has shared its room out
        QVERIFY2(end->property("naturalLength").toReal() > end->property("maxLength").toReal(),
                 "the names would fit: this checks nothing");
        QCOMPARE(end->property("overflowCount").toInt(), 0);
        QVERIFY(end->property("usedLength").toReal() <= end->property("maxLength").toReal());
        for (const char *id : {"b1", "b2", "b3", "b4"}) {
            QVERIFY2(named(QString("tile:") + id)->isVisible(), id);
            QVERIFY2(named(QString("tile:") + id)->width() > 20 && named(QString("tile:") + id)->width() < 40, id);
        }
        shot("edit-narrow");
        // The name is still there under the pointer.
        QObject *tip = TestItems::findChild<QObject *>(named("edit:b2"), "namelessTip");
        QVERIFY(tip);
        QCOMPARE(tip->property("text").toString(), QString("A widget with a long name"));
        QTest::mouseMove(left(), centre(named("tile:b2")) + QPoint(1, 0));
        QTest::qWait(50);
        QTest::mouseMove(left(), centre(named("tile:b2")));
        QTRY_VERIFY(tip->property("visible").toBool());

        // Room again: the names are back, and stay.
        for (const char *id : {"w1", "b4"})
            QVERIFY2(shell->removeWidget(id), id);
        const auto numbers = [&] {
            return QString("%1 wide, natural %2, room %3, terse %4").arg(named("tile:b1") ? named("tile:b1")->width() : -1)
                .arg(end->property("naturalLength").toReal()).arg(end->property("maxLength").toReal())
                .arg(end->property("terse").toBool());
        };
        QTRY_VERIFY2(named("tile:b1") && named("tile:b1")->width() > 100, qPrintable(numbers()));
        QTest::qWait(300);
        QVERIFY2(named("tile:b3")->width() > 100, qPrintable(numbers()));
        QVERIFY2(end->property("naturalLength").toReal() <= end->property("maxLength").toReal(), qPrintable(numbers()));
        QCOMPARE(end->property("overflowCount").toInt(), 0);
        shell->setEditMode(false);
    }

    // The list of widgets says of each that may have nothing to show whether
    // it would show something now, or what it waits for.
    void listSaysWhatWaits()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        // Every widget that can be empty says so in its manifest.
        int waits = 0;
        for (const QVariant &v : shell->widgetCatalog()) {
            const QVariantMap w = v.toMap();
            if (w["id"].toString().startsWith("ushellnt.widget."))
                QVERIFY2(!w["glyph"].toString().isEmpty(), qPrintable(w["id"].toString()));
            waits += !w["waits"].toString().isEmpty();
            // Not built to look at: its service reads files and goes online.
            if (w["id"].toString() == "ushellnt.widget.aiusage" || w["id"].toString() == "ushellnt.widget.meeting")
                QVERIFY(w["url"].toUrl().isEmpty());
            if (w["id"].toString() == "ushellnt.widget.battery")
                QVERIFY(!w["url"].toUrl().isEmpty());
        }
        QCOMPARE(waits, 15);
        shell->setEditMode(true);
        QTRY_VERIFY(named("add:end") && named("add:end")->isVisible());
        QTest::qWait(400);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(named("add:end")));
        QObject *list = TestItems::findChild<QObject *>(named("add:end"), "catalogue");
        QVERIFY(list);
        QTRY_VERIFY(list->property("opened").toBool());
        auto *content = list->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *view = find(content, [](QQuickItem *i) { return i->inherits("QQuickListView"); });
        QVERIFY(view);
        const auto stateOf = [&](const char *plugin) {
            QQuickItem *row = find(content, [&](QQuickItem *i) { return i->objectName() == QLatin1String("catalogue:") + QLatin1String(plugin); });
            QQuickItem *words = row ? find(row, [](QQuickItem *i) { return i->objectName() == "choiceState"; }) : nullptr;
            return words ? words->property("text").toString() : QString("(no row)");
        };
        const auto bring = [&](const char *plugin) {
            const QVariantList all = shell->widgetCatalog();
            for (qsizetype i = 0; i < all.size(); ++i)
                if (all.at(i).toMap()["id"].toString() == QLatin1String(plugin))
                    QMetaObject::invokeMethod(view, "positionViewAtIndex", Q_ARG(int, int(i)), Q_ARG(int, 1)); // Center
        };
        bring("ushellnt.widget.privacy");
        QTRY_VERIFY2(stateOf("ushellnt.widget.privacy").startsWith("Shows when an app uses"),
                     qPrintable(stateOf("ushellnt.widget.privacy")));
        bring("ushellnt.widget.battery"); // the mock's: there
        // Its own words, without its name; one that is a sentence stays one.
        QTRY_VERIFY2(stateOf("ushellnt.widget.battery").startsWith("15%"), qPrintable(stateOf("ushellnt.widget.battery")));
        shot("widget-list");
        QMetaObject::invokeMethod(list, "close");
        shell->setEditMode(false);
    }

    // The dock's shapes: islands are a capsule per slot that has widgets,
    // and every widget is built once whatever the shape.
    void dockShapes()
    {
        for (const char *style : {"dock", "bar", "islands"}) {
            startLayout({TEST_SOURCE "/tests/plugins"},
                        QByteArray("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"settings\": { \"style\": \"") + style
                            + "\" }, \"sl" "ots\": { \"start\": [ { \"plugin\": \"ushellnt.widget.clock\" } ],"
                              " \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" } ] } } ] }");
            QTRY_VERIFY(widgetWith("timeFormat"));
            int clocks = 0;
            std::function<void(QQuickItem *)> count = [&](QQuickItem *i) {
                if (i->property("timeFormat").isValid())
                    ++clocks;
                for (QQuickItem *c : i->childItems())
                    count(c);
            };
            count(left()->contentItem());
            QCOMPARE(clocks, 1);
            if (QByteArray(style) == "islands") {
                QTRY_VERIFY(named("island:start") && named("island:start")->isVisible());
                QVERIFY(named("island:end")->isVisible());
                QVERIFY(!named("island:center")->isVisible()); // empty: no capsule
                QVERIFY(named("island:start")->x() < named("island:end")->x());
            }
            cleanup();
        }
    }

    // The layout's accent: the wallpaper's colour, or the user's own.
    void accentFromTheLayout()
    {
        QImage wallpaper(320, 180, QImage::Format_RGB32);
        wallpaper.fill(QColor("#0f766e")); // teal
        const QString file = m_dir.filePath("wallpaper.png");
        QVERIFY(wallpaper.save(file));
        qputenv("USHELLNT_WALLPAPER", file.toLocal8Bit());
        startLayout({}, "{ \"accent\": \"wallpaper\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        const QColor teal = QColor::fromString(Theme::instance()->colors().value("accent").toString());
        QVERIFY2(qAbs(teal.hsvHue() - QColor("#0f766e").hsvHue()) <= 10, qPrintable(teal.name()));
        cleanup();
        qunsetenv("USHELLNT_WALLPAPER");
        startLayout({}, "{ \"accent\": \"#ff8800\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QCOMPARE(Theme::instance()->colors().value("accent").toString(), QString("#ffff8800"));
        cleanup();
        startLayout({}, "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QVERIFY(Theme::instance()->colors().value("accent").toString() != QString("#ffff8800"));
    }

    // The layout's "glassColour": Liquid's glass takes the wallpaper's own
    // colour (a red picture, a red-ish glass, the text still readable), or
    // the accent's; "theme" and a grey picture leave it as it is.
    void glassColourFromTheLayout()
    {
        auto colour = [](const char *key) {
            return QColor::fromString(Theme::instance()->colors().value(QLatin1String(key)).toString());
        };
        auto redish = [](const QColor &c) {
            const int h = c.hslHue();
            return h >= 0 && (h <= 20 || h >= 340);
        };
        startLayout({}, "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        const QColor own = colour("surface");
        QVERIFY(!Theme::instance()->glassColour().isValid());
        cleanup();

        QImage red(320, 180, QImage::Format_RGB32);
        red.fill(QColor("#b91c1c"));
        const QString file = m_dir.filePath("red-wallpaper.png");
        QVERIFY(red.save(file));
        qputenv("USHELLNT_WALLPAPER", file.toLocal8Bit());
        startLayout({}, "{ \"glassColour\": \"wallpaper\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QVERIFY2(redish(Theme::instance()->glassColour()), qPrintable(Theme::instance()->glassColour().name()));
        QColor surface = colour("surface");
        QVERIFY2(redish(surface), qPrintable(surface.name()));
        surface.setAlphaF(1);
        QVERIFY(Theme::contrast(surface, colour("text")) >= 4.5);
        QVERIFY(Theme::instance()->legible());
        cleanup();

        QImage grey(320, 180, QImage::Format_RGB32);
        grey.fill(QColor("#808080"));
        const QString greyFile = m_dir.filePath("grey-wallpaper.png");
        QVERIFY(grey.save(greyFile));
        qputenv("USHELLNT_WALLPAPER", greyFile.toLocal8Bit());
        startLayout({}, "{ \"glassColour\": \"wallpaper\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QVERIFY(!Theme::instance()->glassColour().isValid());
        QCOMPARE(colour("surface"), own);
        cleanup();
        qunsetenv("USHELLNT_WALLPAPER");

        startLayout({}, "{ \"accent\": \"#d4145a\", \"glassColour\": \"accent\", "
                        "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QCOMPARE(Theme::instance()->glassColour(), QColor("#d4145a"));
        QVERIFY(colour("surface") != own);
        cleanup();
        startLayout({}, "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QCOMPARE(colour("surface"), own);
        QVERIFY(!Theme::instance()->glassColour().isValid());
    }

    // Now Playing with the mock player: the song on the bar, play / pause
    // with its button and a middle click, the card with next and seeking.
    void nowPlaying()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.nowplaying\" }]");
        QQuickItem *player = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((player = widgetWith("playing")) && player->property("ready").toBool(), TestTime::ms(10000));
        QVERIFY(player->isVisible());
        QTest::qWait(200);
        shot("nowplaying");
        QCOMPARE(named("title")->property("text").toString(), QString("First song"));
        QVERIFY(player->property("playing").toBool());
        QCOMPARE(player->property("tip").toString(), QString("First song · Mock Artist · Mock Player"));
        const double at = player->property("position").toDouble();
        QVERIFY(at >= 30000 && at < 40000);

        QQuickItem *button = named("playPause");
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(button));
        QTRY_VERIFY(!player->property("playing").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseClick(left(), Qt::MiddleButton, {}, centre(named("title")));
        QTRY_VERIFY(player->property("playing").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);

        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(named("title")));
        QObject *card = TestItems::findChild<QObject *>(player, "nowPlayingCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QObject *next = TestItems::findChild<QObject *>(card, "next");
        QVERIFY(next);
        QMetaObject::invokeMethod(next, "clicked");
        QTRY_COMPARE(named("title")->property("text").toString(), QString("Second song"));
        QObject *seek = TestItems::findChild<QObject *>(card, "seek");
        QVERIFY(seek);
        seek->setProperty("value", 0.5);
        QMetaObject::invokeMethod(seek, "moved");
        QTRY_VERIFY(qAbs(player->property("position").toDouble() - 100000) < 3000);
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    // The net gate: https to the hosts a manifest names, nothing else.
    // The clock's tooltip: the whole date and the ISO week.
    void clockTip()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        const QDate today = QDate::currentDate();
        const QString tip = clock->property("tip").toString();
        QVERIFY2(tip.contains(QLocale().toString(today, QLocale::LongFormat).section(' ', -1)), qPrintable(tip)); // the year at least
        QVERIFY2(tip.endsWith(QString::number(today.weekNumber())), qPrintable(tip));
        QObject *bubble = TestItems::findChild<QObject *>(clock, "clockTip");
        QVERIFY(bubble);
        // Its menu open over the bar: no tip under it.
        QTest::mouseMove(left(), centre(clock));
        QTest::mouseClick(left(), Qt::RightButton, {}, centre(clock));
        QTRY_VERIFY(clock->property("menuUp").toBool());
        QTRY_VERIFY(!bubble->property("visible").toBool());
        QTest::qWait(500); // longer than a tip waits
        QVERIFY(!bubble->property("visible").toBool());
        for (QObject *o : TestItems::findChildren<QObject *>(left()->contentItem()))
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                QMetaObject::invokeMethod(o, "close");
        QTRY_VERIFY(!clock->property("menuUp").toBool());
    }

    // A clock of another city (timeZone) and more places in the tooltip
    // (otherZones): the time is that place's, its city replaces the date,
    // each other place has a line, an unknown zone says so. Windows' names
    // and offsets are understood too.
    void clockZones()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"timeZone\": \"Asia/Tokyo\",\n"
            "                        \"otherZones\": \"Office=America/New_York\\nUTC+05:30\\nNowhere/Atlantis\" } }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QTRY_VERIFY(clock->property("zoned").toBool());
        const QDateTime tokyo = QDateTime::currentDateTime().toTimeZone(QTimeZone("Asia/Tokyo"));
        const QDateTime shown = clock->property("shown").toDateTime();
        // The shown Date's local fields are Tokyo's (a minute either way for the tick).
        const int there = tokyo.time().hour() * 60 + tokyo.time().minute();
        const int got = shown.time().hour() * 60 + shown.time().minute();
        QVERIFY2(qAbs(there - got) <= 1 || qAbs(there - got) >= 24 * 60 - 1,
                 qPrintable(QString("%1 vs %2").arg(there).arg(got)));
        const QString tip = clock->property("tip").toString();
        QVERIFY2(tip.contains("(Tokyo)"), qPrintable(tip));
        QVERIFY2(tip.contains("Office  "), qPrintable(tip));
        QVERIFY2(tip.contains("Nowhere/Atlantis: unknown time zone"), qPrintable(tip));
        QCOMPARE(tip.split('\n').size(), 5); // date, week, three places

        Shell shell;
        const QVariantMap win = shell.timeZone("Tokyo Standard Time", QDateTime::currentDateTime());
        QVERIFY(win.value("valid").toBool());
        QCOMPARE(win.value("id").toString(), QString("Asia/Tokyo"));
        QCOMPARE(win.value("city").toString(), QString("Tokyo"));
        QCOMPARE(win.value("offset").toInt(), 9 * 3600);
        QCOMPARE(shell.timeZone("UTC+05:30", QDateTime::currentDateTime()).value("offset").toInt(), 5 * 3600 + 1800);
        QVERIFY(!shell.timeZone("Nowhere/Atlantis", QDateTime::currentDateTime()).value("valid").toBool());
        QCOMPARE(shell.timeZone("America/Argentina/Buenos_Aires", QDateTime::currentDateTime()).value("city").toString(),
                 QString("Buenos Aires"));
    }

    void netGate()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        const NetGate *gate = m_host->netGate();
        QVERIFY(gate);
        QVERIFY(gate->allows(QUrl("https://api.open-meteo.com/v1/forecast")));
        QVERIFY(gate->allows(QUrl("https://geocoding-api.open-meteo.com/v1/search")));
        QVERIFY(!gate->allows(QUrl("http://api.open-meteo.com/v1/forecast")));  // not https
        QVERIFY(!gate->allows(QUrl("https://example.com/")));                   // nobody asked
        QVERIFY(!gate->allows(QUrl("https://open-meteo.com.example.com/")));
        QVERIFY(gate->allows(QUrl::fromLocalFile("/tmp/x.png")));
        QVERIFY(gate->allows(QUrl("qrc:/qt/qml/UShellNT/qml/WidgetSlot.qml")));
    }

    // The weather from a made-up Open-Meteo: the city looked up once (and
    // kept), the forecast on the bar and in the card; then a request the
    // gate refuses leaves the last forecast up, marked old.
    void weather()
    {
        QDir(ShellState::dir()).remove("weather.ini"); // the place kept by an earlier run
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        const QByteArray settings = "{ \"city\": \"Testville\", \"apiBase\": \"" + server.base().toLatin1()
                                    + "\", \"geoBase\": \"" + server.base().toLatin1() + "\" }";
        start({}, "[{ \"plugin\": \"ushellnt.widget.weather\", \"settings\": " + settings + " }]");
        QQuickItem *weather = nullptr;
        QTRY_VERIFY((weather = widgetWith("forecast")));
        QTRY_COMPARE_WITH_TIMEOUT(named("temperature")->property("text").toString(), QString("7°"), TestTime::ms(10000));
        QCOMPARE(weather->property("kind").toString(), QString("rain"));
        QCOMPARE(weather->property("tip").toString(), QString("Testville: Light rain, 7°C"));
        // (A widget on each of the two screens.)
        QVERIFY(server.paths.value(0).startsWith("/v1/search?"));
        QVERIFY(std::any_of(server.paths.begin(), server.paths.end(),
                            [](const QString &p) { return p.startsWith("/v1/forecast?latitude=52.5&longitude=13.4"); }));
        shot("weather");

        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(weather));
        QObject *card = TestItems::findChild<QObject *>(weather, "weatherCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QCOMPARE(card->property("hours").toList().size(), 8);
        QCOMPARE(card->property("hours").toList().value(0).toMap().value("time").toString(), QString("09:00"));
        QMetaObject::invokeMethod(card, "close");
        cleanup();

        // Again: the place is kept, only the forecast is asked for.
        server.paths.clear();
        start({}, "[{ \"plugin\": \"ushellnt.widget.weather\", \"settings\": " + settings + " }]");
        QTRY_COMPARE_WITH_TIMEOUT(named("temperature")->property("text").toString(), QString("7°"), TestTime::ms(10000));
        QVERIFY(!server.paths.isEmpty());
        for (const QString &path : std::as_const(server.paths))
            QVERIFY2(path.startsWith("/v1/forecast?"), qPrintable(path));
        cleanup();

        // A host the gate refuses: no request goes out, the kept forecast shows, old.
        qunsetenv("USHELLNT_NET_ALLOW");
        server.paths.clear();
        start({}, "[{ \"plugin\": \"ushellnt.widget.weather\", \"settings\": " + settings + " }]");
        QTRY_VERIFY_WITH_TIMEOUT(widgetWith("forecast") && widgetWith("forecast")->property("stale").toBool(), TestTime::ms(10000));
        QCOMPARE(named("temperature")->property("text").toString(), QString("7°"));
        QVERIFY(server.paths.isEmpty());
    }

    // A popover opened from the keyboard takes it: Enter on the clock's tile
    // opens the calendar with the days focused (arrows a day and a week,
    // Page Up a month, Home today), Tab stays in the card, Esc closes it
    // with the keyboard back on the tile. Shift+F10 on the tile opens the
    // clock's menu at the clock, and closing it puts the keyboard back too.
    void keyboardIntoThePopover()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"weekStart\": \"monday\" } }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QVERIFY(settled(clock));
        // Its tile: the slot's item with the keyboard ring.
        QQuickItem *tile = clock;
        auto hasRing = [](QQuickItem *i) {
            for (QQuickItem *c : i->childItems())
                if (c->objectName().startsWith("tileFocusRing:"))
                    return true;
            return false;
        };
        while (tile && !hasRing(tile))
            tile = tile->parentItem();
        QVERIFY(tile);
        auto giveBack = qScopeGuard([] { BarFocus::instance()->giveBack(false); });
        QVERIFY(BarFocus::instance()->take(tile));
        QTRY_VERIFY(tile->hasActiveFocus());

        QObject *card = TestItems::findChild<QObject *>(clock, "calendarCard");
        QVERIFY(card);
        QTest::keyClick(left(), Qt::Key_Return);
        QTRY_VERIFY(card->property("visible").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *days = find(content, [](QQuickItem *i) { return i->objectName() == "dayGrid"; });
        QVERIFY(days);
        QTRY_VERIFY(days->hasActiveFocus());
        QQuickWindow *win = days->window();
        QVERIFY(win);

        const QDate today = QDate::currentDate();
        auto selected = [&] { return card->property("selected").toDateTime().date(); };
        QCOMPARE(selected(), today);
        // A screen reader hears the day picked.
        const QString name = QQmlProperty::read(days, "Accessible.name", qmlContext(days)).toString();
        QVERIFY2(name.startsWith(QLocale().toString(today, QLocale::LongFormat)), qPrintable(name));
        QTest::keyClick(win, Qt::Key_Right);
        QTRY_COMPARE(selected(), today.addDays(1));
        QTest::keyClick(win, Qt::Key_Down);
        QTRY_COMPARE(selected(), today.addDays(8));
        QTest::keyClick(win, Qt::Key_Home);
        QTRY_COMPARE(selected(), today);
        QTest::keyClick(win, Qt::Key_PageUp);
        QTRY_COMPARE(selected().month(), today.addMonths(-1).month());
        QCOMPARE(card->property("month").toDateTime().date().month(), today.addMonths(-1).month());
        QTest::keyClick(win, Qt::Key_Home);
        QTRY_COMPARE(selected(), today);

        // Tab goes on inside the card, not out of it.
        QTest::keyClick(win, Qt::Key_Tab);
        QTRY_VERIFY(!days->hasActiveFocus());
        QQuickItem *focused = win->activeFocusItem();
        bool inside = false;
        for (QQuickItem *p = focused; p; p = p->parentItem())
            inside = inside || p == content;
        QVERIFY2(inside, focused ? qPrintable(focused->objectName() + " " + focused->metaObject()->className()) : "nothing");

        // Esc: closed, the keyboard on the tile again.
        QTest::keyClick(win, Qt::Key_Escape);
        QTRY_VERIFY(!card->property("visible").toBool());
        QTRY_VERIFY(tile->hasActiveFocus());

        // Shift+F10: the clock's menu at the clock, not at the pointer.
        auto openMenu = [&]() -> QObject * {
            const QList<QObject *> all = TestItems::findChildren<QObject *>(clock);
            for (QObject *o : all)
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    return o;
            return nullptr;
        };
        QVERIFY(!openMenu());
        QTest::keyClick(left(), Qt::Key_F10, Qt::ShiftModifier);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openMenu()));
        // Placed again once open and laid out (its size is only sure then).
        QString where;
        const auto atTheClock = [&] {
            QQuickItem *menuParent = menu->property("parent").value<QQuickItem *>();
            if (!menuParent) {
                where = "the menu has no parent";
                return false;
            }
            const QPointF at = menuParent->mapToItem(clock, QPointF(menu->property("x").toReal(), menu->property("y").toReal()));
            const qreal h = menu->property("height").toReal();
            where = QString("menu at %1,%2 (height %3), clock %4 high").arg(at.x()).arg(at.y()).arg(h).arg(clock->height());
            return qAbs(at.x()) <= 2 && (qAbs(at.y() - clock->height()) <= 2 || qAbs(at.y() + h) <= 2);
        };
        QTRY_VERIFY2(atTheClock(), qPrintable(where));
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!openMenu());
        QTRY_VERIFY(tile->hasActiveFocus());
    }

    // The bar never takes the keyboard back from the user's app. A popover
    // opened with the mouse starts no keyboard mode; a window the bar opened
    // in keyboard mode and closed by Esc leaves the keyboard with the bar;
    // one that went because the user clicked into an app ends keyboard mode
    // without bringing the bar back to the front.
    void keyboardStaysWithTheApp()
    {
        auto reset = qScopeGuard([] {
            BarFocus::setForeignForegroundForTest(-1);
            BarFocus::instance()->giveBack(false);
        });
        QQuickWindow bar;
        bar.setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        bar.resize(200, 40);
        auto *item = new QQuickItem(bar.contentItem());
        item->setSize(QSizeF(40, 40));
        item->setActiveFocusOnTab(true);
        bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QWindow *const barWindow = &bar;

        // The mouse: a popover shown and closed, nothing took the keyboard.
        {
            QQuickWindow pop;
            pop.setTransientParent(&bar);
            pop.resize(100, 100);
            pop.show();
            QVERIFY(QTest::qWaitForWindowExposed(&pop));
            pop.hide();
            QTest::qWait(200);
            QVERIFY(!BarFocus::instance()->window());
            QVERIFY(bar.flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        }

        auto openAside = [&](QQuickWindow &pop) {
            pop.setTransientParent(&bar);
            pop.resize(100, 100);
            pop.show();
            pop.requestActivate();
            // Really active, the focus event handled (qWaitForWindowActive only
            // waits for the window to be exposed where the platform plugin
            // says it cannot activate windows, as the offscreen one may).
            return QTest::qWaitFor([&] { return pop.isActive() && QGuiApplication::focusWindow() == &pop; },
                                   TestTime::ms(5000));
        };

        QVERIFY(BarFocus::instance()->take(item));
        QTRY_VERIFY(bar.isActive());

        // Esc in it: the bar keeps the keyboard and is in front again.
        {
            QQuickWindow pop;
            QVERIFY(openAside(pop));
            QCOMPARE(BarFocus::instance()->window(), barWindow);
            BarFocus::setForeignForegroundForTest(0);
            pop.hide();
            QCOMPARE(BarFocus::instance()->window(), barWindow);
            QTRY_VERIFY(bar.isActive());
        }

        // Closed by a click into an app: over, and the bar stays behind.
        {
            QQuickWindow pop;
            QVERIFY(openAside(pop));
            QCOMPARE(BarFocus::instance()->window(), barWindow);
            BarFocus::setForeignForegroundForTest(1);
            pop.hide();
            QVERIFY(!BarFocus::instance()->window());
            QVERIFY(bar.flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        }

        // The bar destroyed while it has the keyboard: over, and said so.
        BarFocus::setForeignForegroundForTest(-1);
        {
            auto *other = new QQuickWindow;
            other->resize(200, 40);
            auto *otherItem = new QQuickItem(other->contentItem());
            otherItem->setSize(QSizeF(40, 40));
            other->show();
            QVERIFY(QTest::qWaitForWindowExposed(other));
            QVERIFY(BarFocus::instance()->take(otherItem));
            QSignalSpy changed(BarFocus::instance(), &BarFocus::windowChanged);
            delete other;
            QVERIFY(!BarFocus::instance()->window());
            QCOMPARE(changed.count(), 1);
        }
    }

    // Windows opened from the bar stack: a menu opened in a popover going
    // gives the keyboard back to the popover, on the item that opened the
    // menu - the bar comes back only after the popover. A window of the
    // shell's not opened from the bar (the command palette from its hotkey)
    // taking the keyboard ends the bar's turn, and its closing does not
    // bring the bar back; a panel marked opened from the bar counts as one.
    void keyboardWindowsStack()
    {
        auto reset = qScopeGuard([] {
            BarFocus::setForeignForegroundForTest(-1);
            BarFocus::instance()->giveBack(false);
        });
        BarFocus::setForeignForegroundForTest(0);
        QQuickWindow bar;
        bar.setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        bar.resize(200, 40);
        auto *item = new QQuickItem(bar.contentItem());
        item->setSize(QSizeF(40, 40));
        item->setActiveFocusOnTab(true);
        bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QWindow *const barWindow = &bar;
        auto showActive = [](QQuickWindow &w, QWindow *parent) {
            w.setTransientParent(parent);
            w.resize(100, 100);
            w.show();
            w.requestActivate();
            // Really active (see keyboardStaysWithTheApp).
            return QTest::qWaitFor([&] { return w.isActive() && QGuiApplication::focusWindow() == &w; },
                                   TestTime::ms(5000));
        };

        QVERIFY(BarFocus::instance()->take(item));
        QTRY_VERIFY(bar.isActive());

        // The popover, its item focused, then a menu opened from it.
        QQuickWindow pop;
        auto *popItem = new QQuickItem(pop.contentItem());
        popItem->setSize(QSizeF(40, 40));
        QVERIFY(showActive(pop, &bar));
        popItem->forceActiveFocus();
        QTRY_VERIFY(popItem->hasActiveFocus());
        QCOMPARE(BarFocus::instance()->asides().size(), 1);
        {
            QQuickWindow menu;
            QVERIFY(showActive(menu, &pop));
            QCOMPARE(BarFocus::instance()->asides().size(), 2);
            QCOMPARE(BarFocus::instance()->asides().value(1), static_cast<QWindow *>(&menu));
            menu.hide(); // Esc or a choice in the menu
        }
        QCOMPARE(BarFocus::instance()->window(), barWindow);
        QCOMPARE(BarFocus::instance()->asides().size(), 1);
        QTRY_VERIFY(pop.isActive());
        // The bar is not the window with the keyboard. Not !bar.isActive():
        // Qt 6.8 counts a window active while a transient child of it has
        // the focus (QWindow::isAncestorOf with transients; VM run 18).
        QVERIFY(QGuiApplication::focusWindow() != barWindow);
        QTRY_VERIFY(popItem->hasActiveFocus());
        pop.hide(); // Esc in the popover: now the bar
        QTRY_VERIFY(bar.isActive());
        QCOMPARE(BarFocus::instance()->window(), barWindow);
        QVERIFY(BarFocus::instance()->asides().isEmpty());

        // A panel marked opened from the bar: one of them.
        {
            QQuickWindow panel;
            BarFocus::markOpenedFrom(&panel, &bar);
            QVERIFY(showActive(panel, nullptr));
            QCOMPARE(BarFocus::instance()->asides().size(), 1);
            panel.hide();
            QTRY_VERIFY(bar.isActive());
            QCOMPARE(BarFocus::instance()->window(), barWindow);
        }

        // The command palette from its hotkey (opened from no bar, a kept
        // window marked so after it had been opened from the bar once).
        {
            QQuickWindow palette;
            BarFocus::markOpenedFrom(&palette, &bar);
            BarFocus::markOpenedFrom(&palette, nullptr);
            QSignalSpy changed(BarFocus::instance(), &BarFocus::windowChanged);
            QVERIFY(showActive(palette, nullptr));
            QTRY_VERIFY(!BarFocus::instance()->window());
            QCOMPARE(changed.count(), 1);
            QVERIFY(bar.flags().testFlag(Qt::WindowDoesNotAcceptFocus));
            palette.hide();
            QTest::qWait(200);
            QVERIFY(!BarFocus::instance()->window());
            QVERIFY(!bar.isActive());
        }
    }

    // The clock's calendar: weeks start where the settings say, today's
    // event from an .ics address shows under the month, with a dot on the day.
    void calendar()
    {
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        const QDate today = QDate::currentDate();
        server.calendar = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:x\r\nSUMMARY:Dentist\r\nLOCATION:Main St 1\r\nDTSTART:"
                          + today.toString("yyyyMMdd").toLatin1() + "T100000\r\nDTEND:" + today.toString("yyyyMMdd").toLatin1()
                          + "T103000\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"weekStart\": \"monday\", \"calendars\": \""
                      + server.base().toLatin1() + "/cal.ics\" } }]");
        qunsetenv("USHELLNT_NET_ALLOW");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QTRY_COMPARE(clock->property("events").toList().size(), 1);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(clock));
        QObject *card = TestItems::findChild<QObject *>(clock, "calendarCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QCOMPARE(card->property("dayEvents").toList().size(), 1);
        QCOMPARE(card->property("dayEvents").toList().value(0).toMap().value("summary").toString(), QString("Dentist"));
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QQuickItem *day = find(content, [&](QQuickItem *i) {
            return i->objectName() == QString("day:%1-%2-%3").arg(today.year()).arg(today.month()).arg(today.day()); });
        QVERIFY(day);
        QCOMPARE(day->property("count").toInt(), 1);
        QQuickItem *first = find(content, [](QQuickItem *i) { return i->objectName() == "weekday:0"; });
        QVERIFY(first);
        QCOMPARE(first->property("text").toString(), QLocale().dayName(Qt::Monday, QLocale::ShortFormat));
        QVERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "event:Dentist"; }));
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            content->window()->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/calendar.png");
        }
        QMetaObject::invokeMethod(card, "close");
    }

    // An event's title and place are whatever the invitation's sender
    // wrote: shown as plain text, never as markup (no bold, no picture
    // fetched from an address in it).
    void calendarTextIsPlain()
    {
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        const QByteArray day = QDate::currentDate().toString("yyyyMMdd").toLatin1();
        server.calendar = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:x\r\nSUMMARY:<b>Bold</b><img src=\"https://example.com/t.png\">\r\n"
                          "LOCATION:<i>Room</i>\r\nDTSTART:" + day + "T100000\r\nDTEND:" + day + "T103000\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"calendars\": \""
                      + server.base().toLatin1() + "/cal.ics\" } }]");
        qunsetenv("USHELLNT_NET_ALLOW");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QTRY_COMPARE(clock->property("events").toList().size(), 1);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(clock));
        QObject *card = TestItems::findChild<QObject *>(clock, "calendarCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QQuickItem *title = find(content, [](QQuickItem *i) {
            return i->property("text").toString() == QString("<b>Bold</b><img src=\"https://example.com/t.png\">"); });
        QVERIFY(title);
        QCOMPARE(title->property("textFormat").toInt(), int(Qt::PlainText));
        QQuickItem *place = find(content, [](QQuickItem *i) { return i->property("text").toString().endsWith(" · <i>Room</i>"); });
        QVERIFY(place);
        QCOMPARE(place->property("textFormat").toInt(), int(Qt::PlainText));
        QMetaObject::invokeMethod(card, "close");
    }

    // audio/1.1 in the volume popover: switch the output device, and each
    // app's own volume and mute (the mixer).
    void mixerAndDevices()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.volume\" }]");
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QTRY_COMPARE(volume->property("devices").toList().size(), 2); // the registry chose 1.1
        QTRY_COMPARE(volume->property("apps").toList().size(), 2);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *content = popup->property("contentItem").value<QQuickItem *>();

        QQuickItem *box = find(content, [](QQuickItem *i) { return i->objectName() == "deviceBox"; });
        QVERIFY(box && box->isVisible());
        QCOMPARE(box->property("currentIndex").toInt(), 0);
        QMetaObject::invokeMethod(box, "activated", Q_ARG(int, 1));
        QTRY_COMPARE(volume->property("tip").toString(), QString("Mock headphones: 50%"));
        QTRY_COMPARE(box->property("currentIndex").toInt(), 1);

        QQuickItem *music = find(content, [](QQuickItem *i) { return i->objectName() == "app:s1"; });
        QVERIFY(music);
        QQuickItem *slider = find(music, [](QQuickItem *i) { return i->objectName() == "appSlider"; });
        QVERIFY(slider);
        QCOMPARE(slider->property("value").toDouble(), 0.8);
        // One column of sliders: every app's starts and ends where the
        // device's does, and the names do not widen the card.
        QQuickItem *main = find(content, [](QQuickItem *i) { return i->objectName() == "volumeSlider"; });
        QVERIFY(main);
        for (const char *row : {"app:s1", "app:s2"}) {
            QQuickItem *r = find(content, [row](QQuickItem *i) { return i->objectName() == QLatin1String(row); });
            QVERIFY2(r, row);
            QQuickItem *s = find(r, [](QQuickItem *i) { return i->objectName() == "appSlider"; });
            QVERIFY(s);
            const QString at = QString("%1: %2 wide at %3, the device's %4 wide at %5").arg(QLatin1String(row)).arg(s->width())
                                   .arg(s->mapToScene(QPointF()).x()).arg(main->width()).arg(main->mapToScene(QPointF()).x());
            QTRY_VERIFY2(qAbs(s->mapToScene(QPointF()).x() - main->mapToScene(QPointF()).x()) <= 0.5
                             && qAbs(s->width() - main->width()) <= 0.5, qPrintable(at));
        }
        QCOMPARE(popup->property("width").toDouble(), 328.0 + 2 * 16);
        slider->setProperty("value", 0.3);
        QMetaObject::invokeMethod(slider, "moved");
        auto app = [&](int i) { return volume->property("apps").toList().value(i).toMap(); };
        QTRY_COMPARE(app(0).value("volume").toDouble(), 0.3);
        QVERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "app:s1"; }) == music); // the same row
        QQuickItem *mute = find(music, [](QQuickItem *i) { return i->objectName() == "appMute"; });
        QVERIFY(mute);
        QMetaObject::invokeMethod(mute, "clicked");
        QTRY_VERIFY(app(0).value("muted").toBool());
        QVERIFY(!app(1).value("muted").toBool());
        QCOMPARE(volume->property("volume").toDouble(), 0.5); // the device's own volume untouched
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            content->window()->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/mixer.png");
        }
        QMetaObject::invokeMethod(popup, "close");
    }

    // Thirty-two app sessions: the mixer is kept to the room above the
    // dock and scrolls; the keyboard on the last app's slider shows it.
    void longMixerScrolls()
    {
        qputenv("USHELLNT_MOCK_AUDIO_APPS", "30"); // read when the mock provider starts
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_MOCK_AUDIO_APPS"); });
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.volume\" }]");
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QTRY_COMPARE(volume->property("apps").toList().size(), 32);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *scroller = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        QCOMPARE(scroller->objectName(), QString("popoverScroller"));
        QQuickItem *card = popup->property("card").value<QQuickItem *>();
        QVERIFY(card);
        QQuickItem *last = nullptr;
        QTRY_VERIFY((last = find(card, [](QQuickItem *i) { return i->objectName() == "app:x30"; })));

        // Kept to the room above the dock (the free area less the 8 px
        // margin, up to the widget less the 6 px gap), and it scrolls.
        const QRect area = QGuiApplication::screenAt(volume->mapToGlobal(QPointF(4, 4)).toPoint())->availableGeometry();
        const double room = volume->mapToGlobal(QPointF(0, 0)).y() - 6 - (area.top() + 8);
        QTRY_VERIFY(popup->property("naturalHeight").toDouble() > room); // the card's whole height (implicitHeight is kept to the room)
        QVERIFY2(popup->property("height").toDouble() <= room + 0.5,
                 qPrintable(QString("height %1, room %2").arg(popup->property("height").toDouble()).arg(room)));
        QVERIFY(popup->property("scrolls").toBool());
        QCOMPARE(scroller->property("contentY").toDouble(), 0.0);

        // The keyboard on the last app's slider: scrolled into view.
        QQuickItem *slider = find(last, [](QQuickItem *i) { return i->objectName() == "appSlider"; });
        QVERIFY(slider);
        slider->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(slider->hasActiveFocus());
        QTRY_VERIFY(scroller->property("contentY").toDouble() > 0);
        QTRY_VERIFY2(slider->mapToItem(scroller, QPointF(0, 0)).y() >= 0
                         && slider->mapToItem(scroller, QPointF(0, slider->height())).y() <= scroller->height() + 0.5,
                     qPrintable(QString("slider at %1 in %2").arg(slider->mapToItem(scroller, QPointF(0, 0)).y()).arg(scroller->height())));
        // PageUp pages back towards the top.
        const double bottom = scroller->property("contentY").toDouble();
        QTest::keyClick(slider->window(), Qt::Key_PageUp);
        QTRY_VERIFY(scroller->property("contentY").toDouble() < bottom);
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
    }

    // `ushellnt msg …` through the real console client: answers, edit mode,
    // a panel, a colour scheme, the widgets, a bad command, no shell.
    void msgCommands()
    {
#ifdef Q_OS_WIN
        const QString name = QStringLiteral("ushellnt-test-%1").arg(QCoreApplication::applicationPid());
        const QString client = QCoreApplication::applicationDirPath() + "/ushellnt-msg.exe";
#else
        const QString name = m_dir.filePath("control");
        const QString client = QCoreApplication::applicationDirPath() + "/ushellnt-msg";
#endif
        QVERIFY2(QFile::exists(client), qPrintable(client));
        const QByteArray previous = qgetenv("USHELLNT_CONTROL"); // ctest gives each test its own
        qputenv("USHELLNT_CONTROL", name.toLocal8Bit());
        auto msg = [&](const QStringList &args, int *code = nullptr) {
            QProcess p;
            p.start(client, args);
            // The shell answers in this thread: keep its event loop going.
            QElapsedTimer t;
            t.start();
            while (p.state() != QProcess::NotRunning && t.elapsed() < TestTime::ms(10000))
                QTest::qWait(20);
            const bool finished = p.state() == QProcess::NotRunning;
            if (code)
                *code = finished ? p.exitCode() : -1;
            return QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
        };
        int code = 0;
        QVERIFY(msg({"ping"}, &code).contains("not running"));
        QCOMPARE(code, 2);

        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        QCOMPARE(msg({"ping"}, &code), QString("pong"));
        QCOMPARE(code, 0);
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QCOMPARE(msg({"msg", "edit", "on"}), QString("editing")); // as ushellnt.com would get it
        QVERIFY(shell->editMode());
        QCOMPARE(msg({"edit"}), QString("done editing"));
        QVERIFY(!shell->editMode());
        QCOMPARE(msg({"panel", "ushellnt.panel.tasks", "open"}), QString("open"));
        QTRY_VERIFY(m_host->panels()->isOpen("ushellnt.panel.tasks"));
        QCOMPARE(msg({"panel", "ushellnt.panel.tasks"}), QString("closed"));
        QCOMPARE(msg({"colors", "nord"}), QString("Nord"));
        QCOMPARE(Theme::instance()->colorScheme(), QString("Nord"));
        QCOMPARE(msg({"colors", "theme"}), QString("theme"));
        QVERIFY(msg({"widgets"}).contains("0 end ushellnt.widget.clock-1 ushellnt.widget.clock"));
        QVERIFY2(msg({"font"}).startsWith("ui: "), qPrintable(msg({"font"})));
        // (offscreen on Windows lists no fonts: nothing to pick there)
        const QString family = shell->fontFamilies(true).value(0);
        if (!family.isEmpty()) {
            QCOMPARE(msg({"font", "mono", family}), family);
            QTRY_COMPARE(Theme::instance()->fonts().value("mono").toString(), family);
        }
        QCOMPARE(msg({"font", "mono", "theme"}), QString("theme"));
        QVERIFY(msg({"font", "ui", "No Such Font 12345"}, &code).contains("no font"));
        QCOMPARE(code, 1);
        QVERIFY(msg({"panel", "no.such.panel"}, &code).contains("no panel"));
        QCOMPARE(code, 1);
        QVERIFY(msg({"fly"}, &code).contains("unknown command"));
        QCOMPARE(code, 1);
        if (previous.isEmpty())
            qunsetenv("USHELLNT_CONTROL");
        else
            qputenv("USHELLNT_CONTROL", previous);
    }

    // The script widget with real commands (they read the same in sh and
    // PowerShell): plain text, Waybar-style JSON, a failure, a click.
    void scriptWidget()
    {
        const QString clicked = m_dir.filePath("clicked.txt");
        const QByteArray widgets = "[{ \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"command\": \"echo hello\" } },"
            " { \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"format\": \"json\", \"command\":"
            " \"echo '{\\\"text\\\": \\\"42%\\\", \\\"tooltip\\\": \\\"CPU\\\", \\\"class\\\": \\\"warning\\\", \\\"percentage\\\": 42}'\" } },"
            " { \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"command\": \"exit 3\" } },"
            " { \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"command\": \"echo before\", \"onClick\": \"echo clicked > '"
            + QDir::toNativeSeparators(clicked).toUtf8().replace("\\", "\\\\") + "'\" } }]";
        // One bar, the main screen's: four PowerShells starting cold at once
        // on a VM, not eight (a bar on every screen runs its own).
        startLayout({}, "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"screens\": \"primary\", \"sl" "ots\": { \"end\": "
                            + widgets + " } } ] }");
        QList<QQuickItem *> scripts;
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            scripts.clear();
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *i) {
                if (i->property("runId").isValid())
                    scripts << i;
                for (QQuickItem *c : i->childItems())
                    walk(c);
            };
            walk(left()->contentItem());
            return scripts.size() == 4 && scripts[0]->property("text").toString() == "hello"
                && scripts[1]->property("text").toString() == "42%" && scripts[2]->property("failed").toBool()
                && scripts[3]->property("text").toString() == "before";
        }(), TestTime::ms(20000));
        QCOMPARE(scripts[1]->property("tip").toString(), QString("CPU"));
        QCOMPARE(scripts[1]->property("cls").toString(), QString("warning"));
        QCOMPARE(scripts[1]->property("percentage").toDouble(), 42.0);
        QCOMPARE(scripts[2]->property("text").toString(), QString("!"));
        QVERIFY(scripts[2]->property("tip").toString().contains("(3)"));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(scripts[3]));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(clicked), TestTime::ms(20000));
        shot("script");
    }

    // Fonts: the user's choice goes into the layout (undoable) and over the
    // theme's tokens; `ushellnt msg font`; the fonts that come with the
    // shell are loaded and can be picked; the panel opens.
    void fonts()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        const QString themeUi = Theme::instance()->fonts().value("ui").toString();

        // The fonts that come with the shell (<program>/fonts, copied there
        // by CMake): loaded at start and listed, on any platform plugin;
        // nothing installed into the system.
        const QStringList bundled = shell->bundledFonts();
        QVERIFY2(bundled.contains("Inter Variable"), qPrintable(bundled.join(", ")));
        QVERIFY2(bundled.contains("Symbols Nerd Font"), qPrintable(bundled.join(", ")));
        for (const QString &family : bundled)
            QVERIFY2(shell->fontFamilies(false).contains(family), qPrintable(family));
        QVERIFY(Fonts::loadBundled() == bundled); // once per process

        const QStringList all = shell->fontFamilies(false);
        const QStringList mono = shell->fontFamilies(true);
        if (all.size() <= bundled.size())
            QSKIP("this platform plugin lists no system fonts (offscreen on Windows)");
        QVERIFY(mono.size() < all.size());
        const QString pick = all.value(all.size() / 2);
        QVERIFY(shell->setFont("ui", pick));
        QTRY_COMPARE(Theme::instance()->fonts().value("ui").toString(), pick);
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(f.readAll()).object().value("fonts").toObject().value("ui").toString(), pick);
        f.close();
        QVERIFY(shell->undo());
        QTRY_COMPARE(Theme::instance()->fonts().value("ui").toString(), themeUi);
        QVERIFY(!shell->setFont("weird", pick));

        // A bundled one can be picked like any other.
        QVERIFY(shell->setFont("ui", "Inter Variable"));
        QTRY_COMPARE(Theme::instance()->fonts().value("ui").toString(), QString("Inter Variable"));
        QVERIFY(shell->undo());

        QVERIFY(m_host->panels()->open("ushellnt.panel.fonts"));
        QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.fonts") && m_host->panels()->window("ushellnt.panel.fonts")->rootObject());
        QQuickItem *panel = m_host->panels()->window("ushellnt.panel.fonts")->rootObject();
        QTRY_VERIFY(panel->property("families").toStringList().size() == all.size());
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            m_host->panels()->window("ushellnt.panel.fonts")->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/fonts.png");
        }
        panel->setProperty("monoOnly", true);
        QTRY_COMPARE(panel->property("families").toStringList().size(), mono.size());
        m_host->panels()->close("ushellnt.panel.fonts");
    }

    // The bundled fonts installed into Windows for this user, and out again:
    // only in the GitHub edition ("fonts-install"). A folder stands for
    // Windows here (USHELLNT_FONTS_DRYRUN: its Fonts folder and the HKCU
    // key as a JSON file) - never the real font folder or registry. A file
    // and a registry value that were there before are left as they were.
    void fontsInstallGitHubOnly()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QTemporaryDir windows;
        qputenv("USHELLNT_FONTS_DRYRUN", windows.path().toLocal8Bit());
        QFile::remove(QDir(ShellState::dir()).filePath("fonts-installed.json"));
        auto key = [&] {
            QFile f(windows.filePath("fonts-key.json"));
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        };
        // Before: someone else's value under the name Inter will use, and
        // the Nerd Font's file already in the user's fonts folder.
        QVERIFY(QDir().mkpath(windows.filePath("Fonts")));
        {
            QFile f(windows.filePath("fonts-key.json"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{ \"Inter Variable (TrueType)\": \"C:\\\\old\\\\Inter.ttf\", \"Arial (TrueType)\": \"arial.ttf\" }");
        }
        const QDir bundledDir(QCoreApplication::applicationDirPath() + "/fonts");
        const QStringList files = bundledDir.entryList({"*.ttf"}, QDir::Files, QDir::Name);
        QVERIFY2(files.size() >= 2, qPrintable(files.join(", ")));
        QString nerdFile;
        for (const QString &file : files)
            if (file.contains("Nerd"))
                nerdFile = file;
        QVERIFY(!nerdFile.isEmpty());
        QVERIFY(QFile::copy(bundledDir.filePath(nerdFile), windows.filePath("Fonts/" + nerdFile)));
        const QJsonObject keyBefore = key();

        if (!Edition::kGitHub) {
            QVERIFY(!shell->editionAllows("fonts-install"));
            QVERIFY(shell->installBundledFonts().contains("GitHub edition"));
            QVERIFY(!shell->bundledFontsInstalled());
            QCOMPARE(key(), keyBefore);
            QCOMPARE(QDir(windows.filePath("Fonts")).entryList(QDir::Files), QStringList{nerdFile});
            // The panel offers nothing of it.
            QVERIFY(m_host->panels()->open("ushellnt.panel.fonts"));
            QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.fonts") && m_host->panels()->window("ushellnt.panel.fonts")->rootObject());
            QQuickItem *row = TestItems::findChild<QQuickItem *>(m_host->panels()->window("ushellnt.panel.fonts")->rootObject(), "installRow");
            QVERIFY(!row || !row->isVisible());
            m_host->panels()->close("ushellnt.panel.fonts");
            qunsetenv("USHELLNT_FONTS_DRYRUN");
            return;
        }

        QVERIFY(shell->editionAllows("fonts-install"));
        QCOMPARE(shell->installBundledFonts(), QString());
        QVERIFY(shell->bundledFontsInstalled());
        QVERIFY(shell->installBundledFonts().contains("already")); // once
        for (const QString &file : files)
            QVERIFY2(QFile::exists(windows.filePath("Fonts/" + file)), qPrintable(file));
        QCOMPARE(key().value("Inter Variable (TrueType)").toString(),
                 QDir::toNativeSeparators(windows.filePath("Fonts/" + files.filter("Inter").value(0))));
        QVERIFY(key().value("Symbols Nerd Font (TrueType)").toString().endsWith(nerdFile));
        QCOMPARE(key().value("Arial (TrueType)").toString(), QString("arial.ttf")); // not ours

        // The panel: the row is there and says it can be undone.
        QVERIFY(m_host->panels()->open("ushellnt.panel.fonts"));
        QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.fonts") && m_host->panels()->window("ushellnt.panel.fonts")->rootObject());
        QQuickItem *panel = m_host->panels()->window("ushellnt.panel.fonts")->rootObject();
        QQuickItem *row = TestItems::findChild<QQuickItem *>(panel, "installRow");
        QVERIFY(row && row->isVisible());
        QVERIFY(row->property("installed").toBool());
        QVERIFY(TestItems::findChild<QQuickItem *>(panel, "installNote")->property("text").toString().contains("registry"));
        m_host->panels()->close("ushellnt.panel.fonts");

        // Out again: the file we copied gone, the one that was there stays;
        // the value we replaced comes back, the one we added is gone.
        QCOMPARE(shell->uninstallBundledFonts(), QString());
        QVERIFY(!shell->bundledFontsInstalled());
        QCOMPARE(key(), keyBefore);
        QCOMPARE(QDir(windows.filePath("Fonts")).entryList(QDir::Files), QStringList{nerdFile});
        QVERIFY(!shell->uninstallBundledFonts().isEmpty()); // nothing to take out
        qunsetenv("USHELLNT_FONTS_DRYRUN");
    }

    // This machine with the real provider fed a made-up one: the tag of the
    // first matching rule, the name, the restart dot; the card's facts and
    // Copy; a remote session's own rule; "only the tag" takes no room
    // without one.
    void machineAndTag()
    {
        const QString fake = m_dir.filePath("machine.json");
        auto write = [&fake](const QJsonObject &o) {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QJsonDocument(o).toJson());
        };
        const qint64 boot = QDateTime::currentMSecsSinceEpoch() - (2 * 24 + 3) * 3600000LL - 60000;
        write({{"hostName", "SRV-PROD-07"}, {"userName", "CORP\\ana"}, {"domain", "corp.example"},
               {"domainJoined", true}, {"addresses", QJsonArray{"10.1.2.3", "2001:db8::7"}},
               {"osName", "Windows 11 Pro 24H2 (build 26100.2605)"}, {"bootTime", double(boot)},
               {"rebootPending", true}, {"remoteSession", false}});
        qputenv("USHELLNT_MACHINE_FAKE", fake.toUtf8());
        // As JSON objects: moc cannot read these rules in a raw string.
        auto machineWidget = [](const QJsonObject &settings) {
            return QJsonDocument(QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.machine"}, {"settings", settings}}})
                .toJson(QJsonDocument::Compact);
        };
        start({TEST_SOURCE "/tests/plugins"},
              machineWidget({{"tags", "DESK-*=DEV green; SRV-PROD-*=PROD #d70015; remote=REMOTE orange"}}));
        QTRY_COMPARE(named("machineName")->property("text").toString(), QString("SRV-PROD-07"));
        QQuickItem *tag = named("machineTag");
        QTRY_VERIFY(tag->isVisible());
        QCOMPARE(tag->property("color").value<QColor>(), QColor("#d70015"));
        QVERIFY(named("rebootDot")->isVisible());
        QQuickItem *widget = widgetWith("summary");
        QVERIFY(widget);
        QVERIFY(widget->property("tip").toString().startsWith("PROD  ·  SRV-PROD-07\n"));

        QVERIFY(settled(widget)); // just shown: the bar may still be placing it
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(widget));
        QObject *card = TestItems::findChild<QObject *>(widget, "machineCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        const QString summary = widget->property("summary").toString();
        QVERIFY2(summary.startsWith("Computer: SRV-PROD-07\nUser: CORP\\ana\nDomain: corp.example\n"
                                    "Addresses: 10.1.2.3, 2001:db8::7\nSystem: Windows 11 Pro 24H2 (build 26100.2605)\n"
                                    "Up for: 2 d 3 h"), qPrintable(summary));
        QVERIFY(summary.endsWith("Restart: waiting - an update needs it"));
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            auto *content = card->property("contentItem").value<QQuickItem *>();
            if (content && content->window())
                content->window()->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/machine.png");
        }
        QMetaObject::invokeMethod(card, "close");

        // On a remote session to a desk: the first rule that matches wins.
        write({{"hostName", "DESK-12"}, {"remoteSession", true}, {"rebootPending", false}});
        QTRY_COMPARE(named("machineName")->property("text").toString(), QString("DESK-12"));
        QTRY_COMPARE(tag->property("color").value<QColor>(), QColor("green"));
        // Each property comes over in its own message: the name can be
        // there before the restart flag.
        QTRY_VERIFY(!named("rebootDot")->isVisible());
        write({{"hostName", "LAPTOP"}, {"remoteSession", true}});
        QTRY_COMPARE(tag->property("color").value<QColor>(), QColor("orange"));
        write({{"hostName", "LAPTOP"}, {"remoteSession", false}});
        QTRY_VERIFY(!tag->isVisible());
        QVERIFY(widget->isVisible());
        delete m_host;
        m_host = nullptr;

        // Only the tag: nothing on the bar without one.
        start({TEST_SOURCE "/tests/plugins"}, machineWidget({{"show", "tag"}, {"tags", "SRV-*=SRV"}}));
        QTRY_VERIFY((widget = widgetWith("summary")) && widget->property("hostName").toString() == "LAPTOP");
        QCOMPARE(widget->implicitWidth(), 0.0);
        QVERIFY(!widget->isVisible());
        qunsetenv("USHELLNT_MACHINE_FAKE");
    }

    // The office widgets with the real provider fed a made-up office: the
    // VPN's padlock and Connect, a disconnected drive in red and Reconnect,
    // the printer out of paper with its queue and Cancel; each takes no
    // room when there is nothing to show.
    void officeWidgets()
    {
        const QString fake = m_dir.filePath("office.json");
        auto write = [&fake](const QJsonObject &o) {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QJsonDocument(o).toJson());
        };
        auto vpn = [](const char *state) {
            return QJsonArray{QJsonObject{{"id", "work"}, {"name", "Work VPN"}, {"state", state}}};
        };
        const QJsonArray drives{QJsonObject{{"id", "Z:"}, {"name", "Z:"}, {"remote", "fs/team"}, {"connected", false}},
                                QJsonObject{{"id", "Y:"}, {"name", "Y:"}, {"remote", "fs/home"}, {"connected", true}}};
        const QJsonArray printers{
            QJsonObject{{"id", "Office"}, {"name", "Office"}, {"isDefault", true}, {"state", "paper"},
                        {"jobs", QJsonArray{QJsonObject{{"id", 12}, {"document", "Report.pdf"}, {"owner", "ana"}, {"state", "waiting"}}}}},
            QJsonObject{{"id", "PDF"}, {"name", "PDF"}, {"isDefault", false}, {"state", "ready"}, {"jobs", QJsonArray{}}}};
        write({{"vpns", vpn("disconnected")}, {"drives", drives}, {"printers", printers}});
        qputenv("USHELLNT_OFFICE_FAKE", fake.toUtf8());
        start({TEST_SOURCE "/tests/plugins"},
              QJsonDocument(QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.vpn"}}, QJsonObject{{"plugin", "ushellnt.widget.netdrives"}},
                                       QJsonObject{{"plugin", "ushellnt.widget.printer"}}})
                  .toJson(QJsonDocument::Compact));
        auto log = [&fake] {
            QFile f(fake + ".log");
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        auto press = [](QObject *card, const QString &row, const char *button) {
            auto *content = card->property("contentItem").value<QQuickItem *>();
            QQuickItem *r = find(content, [&](QQuickItem *i) { return i->objectName() == row; });
            QQuickItem *b = r ? find(r, [&](QQuickItem *i) { return i->objectName() == button; }) : nullptr;
            QVERIFY2(b, qPrintable(row));
            QMetaObject::invokeMethod(b, "clicked");
        };

        // VPN: open padlock, Connect asks the provider.
        QTRY_VERIFY(named("vpnLock") && named("vpnLock")->isVisible());
        QQuickItem *vpnWidget = widgetWith("connecting");
        QCOMPARE(vpnWidget->property("tip").toString(), QString("VPN: not connected"));
        QVERIFY(!named("vpnLock")->property("closed").toBool());
        QVERIFY(settled(vpnWidget)); // just shown: the bar may still be placing it
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(vpnWidget));
        QObject *card = TestItems::findChild<QObject *>(vpnWidget, "vpnCard");
        QTRY_VERIFY(card->property("opened").toBool());
        press(card, "vpn:work", "vpnButton");
        QTRY_VERIFY(log().contains("connectVpn work\n"));
        QMetaObject::invokeMethod(card, "close");
        // Gone, its window too, before the next click: a popup window still up
        // takes a press outside it for itself (to close; Windows, VM run 19).
        QTRY_VERIFY(!card->property("visible").toBool());
        // Connecting is not only a colour (high contrast has one): the
        // lock's body is hollow then, and solid again once connected.
        QVERIFY(!named("vpnBody")->property("hollow").toBool());
        write({{"vpns", vpn("connecting")}, {"drives", drives}, {"printers", printers}});
        QTRY_VERIFY(named("vpnBody")->property("hollow").toBool());
        QVERIFY(!named("vpnLock")->property("closed").toBool());
        write({{"vpns", vpn("connected")}, {"drives", drives}, {"printers", printers}});
        QTRY_VERIFY(named("vpnLock")->property("closed").toBool());
        QVERIFY(!named("vpnBody")->property("hollow").toBool());
        QCOMPARE(vpnWidget->property("tip").toString(), QString("VPN: Work VPN"));

        // Drives: Z: lost - red, Reconnect.
        QQuickItem *drivesWidget = widgetWith("lost");
        QVERIFY(drivesWidget && drivesWidget->isVisible());
        const QColor lostColor = named("driveIcon")->property("border").value<QObject *>()->property("color").value<QColor>();
        QVERIFY2(lostColor.red() > lostColor.green() + 60, qPrintable(lostColor.name())); // red
        // ... and struck through: lost is not said with colour alone.
        QVERIFY(named("driveLostMark") && named("driveLostMark")->isVisible());
        QVERIFY(drivesWidget->property("tip").toString().startsWith("Disconnected: Z: fs/team"));
        QVERIFY(settled(drivesWidget)); // just shown: the bar may still be placing it
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(drivesWidget));
        card = TestItems::findChild<QObject *>(drivesWidget, "drivesCard");
        QTRY_VERIFY(card->property("opened").toBool());
        press(card, "drive:Z:", "reconnect");
        QTRY_VERIFY(log().contains("reconnectDrive Z:\n"));
        QMetaObject::invokeMethod(card, "close");
        // Gone, its window too, before the next click: a popup window still up
        // takes a press outside it for itself (to close; Windows, VM run 19).
        QTRY_VERIFY(!card->property("visible").toBool());

        // Printer: out of paper, one job; Cancel.
        QQuickItem *printerWidget = widgetWith("jobCount");
        QVERIFY(printerWidget->property("trouble").toBool());
        QCOMPARE(named("jobCount")->property("text").toString(), QString("1"));
        // English's plural forms come from i18n/ushellnt_en.ts - in a build
        // with Qt's Linguist tools; without them the source text shows.
        const QString tip = printerWidget->property("tip").toString();
        QVERIFY2(tip == "Office: Out of paper\n1 job waiting" || tip == "Office: Out of paper\n1 job(s) waiting", qPrintable(tip));
        QVERIFY(settled(printerWidget)); // just shown: the bar may still be placing it
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(printerWidget));
        card = TestItems::findChild<QObject *>(printerWidget, "printerCard");
        QTRY_VERIFY(card->property("opened").toBool());
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(300);
            auto *content = card->property("contentItem").value<QQuickItem *>();
            content->window()->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/printer.png");
        }
        press(card, "job:12", "cancelJob");
        QTRY_VERIFY(log().contains("cancelJob Office 12\n"));
        QMetaObject::invokeMethod(card, "close");
        // Gone, its window too, before the next click: a popup window still up
        // takes a press outside it for itself (to close; Windows, VM run 19).
        QTRY_VERIFY(!card->property("visible").toBool());

        // Nothing to show: no room taken.
        QJsonArray connectedDrives;
        for (const QJsonValue &d : drives) {
            QJsonObject o = d.toObject();
            o["connected"] = true;
            connectedDrives.append(o);
        }
        write({{"vpns", QJsonArray{}}, {"drives", connectedDrives}, {"printers", QJsonArray{}}});
        QTRY_VERIFY(!vpnWidget->isVisible() && !drivesWidget->isVisible() && !printerWidget->isVisible());
        QCOMPARE(vpnWidget->implicitWidth() + drivesWidget->implicitWidth() + printerWidget->implicitWidth(), 0.0);
        qunsetenv("USHELLNT_OFFICE_FAKE");
    }

    // Security state with the real provider fed made-up checks: no room
    // while all is well; red with the firewall off, yellow with updates
    // waiting; Open asks the provider for the system's page.
    void securityWidget()
    {
        const QString fake = m_dir.filePath("security.json");
        auto write = [&fake](const char *firewall, const char *updates) {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            const QJsonArray checks{
                QJsonObject{{"id", "antivirus"}, {"state", "ok"}, {"detail", "Defender, up to date"}},
                QJsonObject{{"id", "firewall"}, {"state", firewall}, {"detail", QString(firewall) == "ok" ? "on for every network" : "off for public networks"}},
                QJsonObject{{"id", "encryption"}, {"state", "unknown"}, {"detail", "no BitLocker on this Windows"}},
                QJsonObject{{"id", "updates"}, {"state", updates}, {"detail", QString(updates) == "ok" ? "up to date" : "3 updates waiting"}}};
            f.write(QJsonDocument(QJsonObject{{"checks", checks}}).toJson());
        };
        write("ok", "ok");
        qputenv("USHELLNT_SECURITY_FAKE", fake.toUtf8());
        start({TEST_SOURCE "/tests/plugins"},
              QJsonDocument(QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.security"}}}).toJson(QJsonDocument::Compact));
        QQuickItem *widget = nullptr;
        QTRY_VERIFY((widget = widgetWith("worst")) && widget->property("checks").toList().size() == 4);
        QCOMPARE(widget->property("worst").toString(), QString("ok"));
        QVERIFY(!widget->isVisible()); // all is well (unknown does not count)
        QCOMPARE(widget->implicitWidth(), 0.0);

        write("off", "warning");
        QTRY_COMPARE(widget->property("worst").toString(), QString("off"));
        QTRY_VERIFY(widget->isVisible());
        QCOMPARE(widget->property("tip").toString(), QString("Firewall: off for public networks\nUpdates: 3 updates waiting"));
        const QColor red = named("shield")->property("tone").value<QColor>();
        QVERIFY2(red.red() > red.green() + 60, qPrintable(red.name()));

        QVERIFY(settled(widget)); // just shown: the bar may still be placing it
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(widget));
        QObject *card = TestItems::findChild<QObject *>(widget, "securityCard");
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QQuickItem *row = find(content, [](QQuickItem *i) { return i->objectName() == "check:firewall"; });
        QQuickItem *open = row ? find(row, [](QQuickItem *i) { return i->objectName() == "open"; }) : nullptr;
        QVERIFY(open);
        QMetaObject::invokeMethod(open, "clicked");
        auto log = [&fake] {
            QFile f(fake + ".log");
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        QTRY_COMPARE(log(), QString("openSettings firewall\n"));

        write("ok", "warning");
        QTRY_COMPARE(widget->property("worst").toString(), QString("warning"));
        const QColor yellow = named("shield")->property("tone").value<QColor>();
        QVERIFY2(yellow.red() > yellow.blue() + 60 && yellow.green() > yellow.blue(), qPrintable(yellow.name()));
        qunsetenv("USHELLNT_SECURITY_FAKE");
    }

    // The next meeting from an .ics address: the countdown, Join from 10
    // minutes before with the Teams link in the description; ended and
    // all-day events left out. The microphone button while an app holds the
    // microphone (the real privacy provider fed a made-up list), muting the
    // mock's recording device - never the real one.
    void nextMeeting()
    {
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        const QDateTime now = QDateTime::currentDateTimeUtc();
        auto stamp = [](const QDateTime &t) { return t.toUTC().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1(); };
        auto event = [&](const char *uid, const char *summary, const QDateTime &from, const QDateTime &to, const QByteArray &extra) {
            return QByteArray("BEGIN:VEVENT\r\nUID:") + uid + "\r\nSUMMARY:" + summary + "\r\nDTSTART:" + stamp(from)
                   + "\r\nDTEND:" + stamp(to) + "\r\n" + extra + "END:VEVENT\r\n";
        };
        const QByteArray today = QDate::currentDate().toString("yyyyMMdd").toLatin1();
        server.calendar = "BEGIN:VCALENDAR\r\n"
            + event("past", "Breakfast", now.addSecs(-3600), now.addSecs(-600), "")
            + event("standup", "Standup", now.addSecs(5 * 60 + 20), now.addSecs(20 * 60),
                    "DESCRIPTION:Join: https://teams.microsoft.com/l/meetup-join/19%3ameeting_x%40thread.v2/0?context=y\\nAgenda\r\n")
            + event("plan", "Planning", now.addSecs(2 * 3600), now.addSecs(3 * 3600), "LOCATION:https://us02web.zoom.us/j/123?pwd=z\r\n")
            + "BEGIN:VEVENT\r\nUID:holiday\r\nSUMMARY:Holiday\r\nDTSTART;VALUE=DATE:" + today + "\r\nEND:VEVENT\r\n"
            + "END:VCALENDAR\r\n";
        const QString privacy = m_dir.filePath("privacy.json");
        auto micInUse = [&privacy](bool on) {
            QFile f(privacy);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QJsonDocument(on ? QJsonArray{QJsonObject{{"kind", "microphone"}, {"appId", "teams"}, {"appName", "Teams"}, {"since", 0}}}
                                     : QJsonArray{}).toJson());
        };
        micInUse(false);
        qputenv("USHELLNT_PRIVACY_FAKE", privacy.toUtf8());
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        start({TEST_SOURCE "/tests/plugins"}, // the mock's audio: never the real microphone
              QJsonDocument(QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.meeting"},
                                                   {"settings", QJsonObject{{"calendars", server.base() + "/cal.ics"}}}}})
                  .toJson(QJsonDocument::Compact));
        qunsetenv("USHELLNT_NET_ALLOW");
        QQuickItem *widget = nullptr;
        QTRY_VERIFY((widget = widgetWith("upcoming")) && widget->property("upcoming").toList().size() == 2);
        QTRY_VERIFY2(named("meetingLabel")->property("text").toString().startsWith(QString::fromUtf8("Standup  ·  in ")),
                     qPrintable(named("meetingLabel")->property("text").toString()));
        QVERIFY(widget->property("joinable").toBool()); // 5 min before: Join is there
        QCOMPARE(widget->property("link").toString(),
                 QString("https://teams.microsoft.com/l/meetup-join/19%3ameeting_x%40thread.v2/0?context=y"));
        QVERIFY(named("join")->isVisible());
        QVERIFY(!named("microphone")->isVisible()); // nobody holds the microphone yet

        // A call takes the microphone: the button, and it mutes the (mock) device.
        micInUse(true);
        QQuickItem *mic = nullptr;
        QTRY_VERIFY((mic = named("microphone")) && mic->isVisible());
        QVERIFY(!widget->property("micMuted").toBool());
        QVERIFY(settled(mic));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(mic));
        QTRY_VERIFY(widget->property("micMuted").toBool());
        // The call ends: still shown while muted (so it can be unmuted), then gone.
        micInUse(false);
        QTest::qWait(600);
        QVERIFY(mic->isVisible());
        QVERIFY(settled(mic));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(mic));
        QTRY_VERIFY(!widget->property("micMuted").toBool());
        QTRY_VERIFY(!mic->isVisible());
        qunsetenv("USHELLNT_PRIVACY_FAKE");
    }

    // A clock and a meeting widget with the same address read it once
    // (calendars.js): the meeting widget's 15-minute read takes the clock's
    // when it is younger than 14 minutes; a forced read goes out again.
    void meetingSharesTheClocksRead()
    {
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        const QDateTime now = QDateTime::currentDateTimeUtc();
        auto stamp = [](const QDateTime &t) { return t.toUTC().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1(); };
        server.calendar = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:review\r\nSUMMARY:Review\r\nDTSTART:"
                          + stamp(now.addSecs(30 * 60)) + "\r\nDTEND:" + stamp(now.addSecs(60 * 60))
                          + "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        // A new server, a new port: no read from another test is reused.
        const QString address = server.base() + "/cal.ics";
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        start({TEST_SOURCE "/tests/plugins"},
              QJsonDocument(QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.clock"},
                                                   {"settings", QJsonObject{{"calendars", address}}}},
                                       QJsonObject{{"plugin", "ushellnt.widget.meeting"},
                                                   {"settings", QJsonObject{{"calendars", address}}}}})
                  .toJson(QJsonDocument::Compact));
        qunsetenv("USHELLNT_NET_ALLOW");
        QQuickItem *clock = nullptr;
        QQuickItem *meeting = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")) && clock->property("events").toList().size() == 1);
        QTRY_VERIFY((meeting = widgetWith("upcoming")) && meeting->property("upcoming").toList().size() == 1);
        QCOMPARE(server.paths.count("/cal.ics"), 1);
        // The meeting widget's timer: the clock's read is fresh, no new request.
        QVERIFY(QMetaObject::invokeMethod(meeting, "loadCalendars", Q_ARG(QVariant, QVariant(false))));
        QTest::qWait(300);
        QCOMPARE(server.paths.count("/cal.ics"), 1);
        // Forced (as after waking from sleep): read again, both widgets get it.
        QVERIFY(QMetaObject::invokeMethod(meeting, "loadCalendars", Q_ARG(QVariant, QVariant(true))));
        QTRY_COMPARE(server.paths.count("/cal.ics"), 2);
        QCOMPARE(meeting->property("calendarError").toString(), QString());
    }

    // Brightness with the mock: this screen's display, the wheel, the card's
    // slider for each display.
    void brightness()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.brightness\", \"settings\": { \"showPercent\": true } }]");
        QQuickItem *widget = nullptr;
        QTRY_VERIFY((widget = widgetWith("percentText")) && widget->property("display").isValid()
                    && widget->property("display").toMap().value("id").toString() == "d1"); // the left screen's
        QCOMPARE(named("brightnessPercent")->property("text").toString(), QString("60%"));
        wheel(widget, 2);
        QTRY_COMPARE(named("brightnessPercent")->property("text").toString(), QString("70%"));
        wheel(widget, -1);
        QTRY_COMPARE(widget->property("tip").toString(), QString("Mock left: 65%"));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(widget));
        QObject *card = TestItems::findChild<QObject *>(widget, "brightnessCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QQuickItem *right = find(content, [](QQuickItem *i) { return i->objectName() == "display:d2"; });
        QVERIFY(right);
        QQuickItem *slider = find(right, [](QQuickItem *i) { return i->objectName() == "brightnessSlider"; });
        QVERIFY(slider);
        slider->setProperty("value", 0.9);
        QMetaObject::invokeMethod(slider, "moved");
        QTRY_COMPARE(widget->property("displays").toList().value(1).toMap().value("brightness").toDouble(), 0.9);
        QMetaObject::invokeMethod(card, "close");
    }

    // The real Linux provider on a made-up /sys/class/backlight: it reads
    // the panel, writes the test file (never the real one), keeps 1 % at least.
    void brightnessProviderReadsSysfs()
    {
#ifdef Q_OS_WIN
        QSKIP("sysfs is Linux");
#else
        QTemporaryDir sys;
        QDir(sys.path()).mkpath("panel0");
        auto put = [&](const char *name, const QByteArray &value) {
            QFile f(sys.filePath(QString("panel0/") + name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(value + "\n");
        };
        put("max_brightness", "400");
        put("brightness", "100");
        qputenv("USHELLNT_BACKLIGHT", sys.path().toLocal8Bit());
        start({}, "[{ \"plugin\": \"ushellnt.widget.brightness\", \"settings\": { \"showPercent\": true } }]");
        QQuickItem *widget = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((widget = widgetWith("percentText")) && widget->property("level").toDouble() == 0.25, TestTime::ms(10000));
        QCOMPARE(widget->property("tip").toString(), QString("Built-in display: 25%"));
        wheel(widget, -10); // far below 0: kept at 1 %
        auto raw = [&] {
            QFile f(sys.filePath("panel0/brightness"));
            return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().toInt() : -1;
        };
        QTRY_COMPARE(raw(), 4);
        put("brightness", "300"); // changed outside: read again within 2 s
        QTRY_COMPARE_WITH_TIMEOUT(widget->property("level").toDouble(), 0.75, TestTime::ms(5000));
        qunsetenv("USHELLNT_BACKLIGHT");
#endif
    }

    // The command palette: apps, windows, panels and the shell's commands,
    // a typed query ranks them, Enter runs the first and closes it; what
    // was picked comes first next time, even with nothing typed.
    void commandPalette()
    {
        QDir(ShellState::dir()).remove("palette.ini");
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        const QString id = "ushellnt.panel.palette";
        auto open = [&] {
            QCOMPARE(shell->command({"palette", "open"}).value("output").toString(), QString("open"));
            QTRY_VERIFY(m_host->panels()->window(id) && m_host->panels()->window(id)->rootObject());
        };
        auto palette = [&] { return m_host->panels()->window(id)->rootObject(); };
        auto type = [&](const QString &text) {
            QQuickItem *field = find(palette(), [](QQuickItem *i) { return i->objectName() == "query"; });
            QVERIFY(field);
            field->setProperty("text", text);
        };
        auto first = [&] {
            const QVariantList r = palette()->property("results").value<QJSValue>().toVariant().toList();
            return r.isEmpty() ? QString() : r.first().toMap().value("item").toMap().value("title").toString();
        };
        auto enter = [&] {
            QQuickItem *field = find(palette(), [](QQuickItem *i) { return i->objectName() == "query"; });
            QMetaObject::invokeMethod(palette(), "run", Q_ARG(QVariant, 0));
            Q_UNUSED(field)
        };

        open();
        // A colour scheme by a few letters.
        type("nord");
        QTRY_COMPARE(first(), QString("Colours: nord"));
        enter();
        QTRY_COMPARE(Theme::instance()->colorScheme(), QString("Nord"));
        QTRY_VERIFY(!m_host->panels()->isOpen(id)); // closed after running

        // An installed app (mock: Calculator) starts a window.
        open();
        type("calc");
        QTRY_COMPARE(first(), QString("Calculator"));
        enter();
        QTRY_VERIFY(shell->command({"panels"}).value("ok").toBool());

        // A panel, twice; then with nothing typed it comes first.
        for (int i = 0; i < 2; ++i) {
            open();
            type("task man");
            QTRY_COMPARE(first(), QString("Task manager"));
            enter();
            QTRY_VERIFY(m_host->panels()->isOpen("ushellnt.panel.tasks"));
            m_host->panels()->close("ushellnt.panel.tasks");
        }
        open();
        type("");
        QTRY_COMPARE(first(), QString("Task manager"));
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            type("co");
            QTest::qWait(300);
            m_host->panels()->window(id)->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/palette.png");
        }
        QCOMPARE(shell->command({"palette"}).value("output").toString(), QString("closed")); // toggles
        shell->command({"colors", "theme"});
    }

    void disksShowTheSystemDrive()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.disks\" }]");
        QTRY_VERIFY_WITH_TIMEOUT(named(systemDrive()), TestTime::ms(10000));
        QQuickItem *drive = named(systemDrive());
        QTRY_VERIFY(drive->isVisible());
        QQuickItem *free = find(drive, [](QQuickItem *i) { return i->objectName() == "free"; });
        QVERIFY(free);
        QVERIFY2(free->property("text").toString().contains("B"), qPrintable(free->property("text").toString()));
        // Only the system drive unless asked for all.
        int shown = 0;
        find(left()->contentItem(), [&](QQuickItem *i) {
            if (i->objectName().startsWith("disk:") && i->isVisible())
                ++shown;
            return false;
        });
        QCOMPARE(shown, 1);
    }

    // Network shares and automount points are never asked for their size:
    // one whose server is away would hold the provider (a real NFS automount
    // did, 2026-12-11). The mount table is made up; "/" stands in for a share.
    void disksLeaveOutNetworkMounts()
    {
#ifdef Q_OS_WIN
        QSKIP("the mount table is Linux's");
#endif
        QTemporaryDir dir;
        auto mountinfo = [&](const QByteArray &rootType) {
            QFile f(dir.filePath("mountinfo"));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("22 1 0:21 / /proc rw - proc proc rw\n"
                    "30 1 0:30 / /mnt/away rw,relatime - autofs systemd-1 rw,direct\n"
                    "31 30 0:31 / /mnt/away rw - nfs4 192.0.2.1:/ rw\n"
                    "32 1 0:32 / /mnt/with\\040space rw - cifs //192.0.2.1/x rw\n"
                    "1 0 0:1 / / rw - " + rootType + " /dev/sda1 rw\n");
        };
        qputenv("USHELLNT_MOUNTINFO", dir.filePath("mountinfo").toLocal8Bit());
        const char *all = "[{ \"plugin\": \"ushellnt.widget.disks\", \"settings\": { \"allDrives\": true } }]";

        mountinfo("nfs4");
        start({}, all);
        QTest::qWait(2000); // the provider has sampled by now
        QVERIFY(!named(systemDrive()) || !named(systemDrive())->isVisible());
        delete m_host;
        m_host = nullptr;

        mountinfo("ext4");
        start({}, all);
        QTRY_VERIFY_WITH_TIMEOUT(named(systemDrive()) && named(systemDrive())->isVisible(), TestTime::ms(10000));
        int shown = 0;
        find(left()->contentItem(), [&](QQuickItem *i) {
            if (i->objectName().startsWith("disk:") && i->isVisible())
                ++shown;
            return false;
        });
        QCOMPARE(shown, 1);
    }

    void allTogether()
    {
        start({TEST_SOURCE "/tests/plugins"},
              "[{ \"plugin\": \"ushellnt.widget.disks\" }, { \"plugin\": \"ushellnt.widget.volume\", \"settings\": { \"showPercent\": true } },\n"
                  "                  { \"plugin\": \"ushellnt.widget.battery\" }, { \"plugin\": \"ushellnt.widget.clock\" }]");
        QTRY_VERIFY_WITH_TIMEOUT(named(systemDrive()) && named(systemDrive())->isVisible(), TestTime::ms(10000));
        QQuickItem *volume = widgetWith("percentText");
        QTRY_COMPARE(volume->property("percentText").toString(), "50%");
        QTest::qWait(300); // the battery's fill animates
        shot("widgets");
        QTest::mouseClick(left(), Qt::MiddleButton, {}, centre(volume));
        QTRY_VERIFY(volume->property("muted").toBool());
        shot("widgets-muted");
    }

    // The sandbox's pieces: a surface as an ordinary window, and surfaces
    // rebuilt from files read anew.
    void windowModeAndReload()
    {
        QTemporaryDir plugins;
        const QString folder = plugins.filePath("test.marker");
        QVERIFY(QDir().mkpath(folder));
        auto write = [&](const QString &name, const QByteArray &text) {
            QFile f(folder + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        write("plugin.json", "{ \"manifest\": 1, \"id\": \"test.marker\", \"name\": \"Marker\", \"version\": \"0.1.0\","
                             " \"api\": \"^0.1\", \"license\": \"MPL-2.0\", \"kind\": \"widget\","
                             " \"entry\": { \"qml\": \"Marker.qml\" } }");
        write("Marker.qml", "import QtQuick\nText { objectName: \"marker\"; text: \"one\" }\n");

        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"mode\": \"window\", \"screens\": \"primary\","
                " \"sl" "ots\": { \"center\": [ { \"plugin\": \"test.marker\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {plugins.path(), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QCOMPARE(m_host->surfaces().size(), 1);
        Surface *s = m_host->surfaces().first();
        QVERIFY(!(s->flags() & Qt::FramelessWindowHint)); // a normal window
        auto marker = [&] {
            QQuickItem *m = find(m_host->surfaces().first()->contentItem(),
                                 [](QQuickItem *i) { return i->objectName() == "marker"; });
            return m ? m->property("text").toString() : QString();
        };
        QTRY_COMPARE(marker(), QString("one"));
        QTRY_VERIFY(s->width() > 300 && s->height() > 72); // the frame around the dock

        write("Marker.qml", "import QtQuick\nText { objectName: \"marker\"; text: \"two\" }\n");
        m_host->reloadSurfaces();
        QTRY_COMPARE(marker(), QString("two"));
    }

    // One layout per monitor: the primary gets the clock, every other screen
    // the volume; naming a screen takes it out of "others".
    void layoutPerMonitor_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        QTest::addColumn<QString>("left");
        QTest::addColumn<QString>("right");
        QTest::newRow("primary + others") << "primary" << "others" << "clock" << "volume";
        QTest::newRow("by name + others") << "right" << "others" << "volume" << "clock";
        QTest::newRow("all + one") << "all" << "right" << "clock" << "clock volume";
    }
    void layoutPerMonitor()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        QFETCH(QString, left);
        QFETCH(QString, right);
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        const QString surface = "{ \"plugin\": \"ushellnt.dock\", \"screens\": \"%1\", \"sl" "ots\": { \"end\": "
                                "[ { \"plugin\": \"%2\" } ] } }";
        f.write(QString("{ \"surfaces\": [ " + surface.arg(first, "ushellnt.widget.clock") + ", " +
                        surface.arg(second, "ushellnt.widget.volume") + " ] }").toUtf8());
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        auto widgetsOn = [&](const QString &screen) {
            QStringList found;
            for (Surface *s : m_host->surfaces()) {
                if (s->screen()->name() != screen)
                    continue;
                for (const QVariant &w : s->widgets("end"))
                    found << w.toMap().value("plugin").toString().section('.', -1);
            }
            found.sort();
            return found.join(' ');
        };
        QCOMPARE(widgetsOn("left"), left);
        QCOMPARE(widgetsOn("right"), right);
    }

    // (Layouts below in plain strings: moc misreads '#' in raw string literals.)
    // The tray: pinned icons on the bar, the rest behind the chevron; hidden
    // ones nowhere; clicks reach the app; a pin in the popover moves an icon
    // to the bar and is kept.
    void tray()
    {
        QDir(ShellState::dir()).remove("tray.ini");
        start({TEST_SOURCE "/tests/plugins"},
              "[{ \"plugin\": \"ushellnt.widget.tray\", \"settings\": { \"pinned\": \"mock.chat#1\" } }]");
        QTRY_VERIFY(named("tray:mock.chat#1"));
        QPointer<QQuickItem> chat = named("tray:mock.chat#1"); // stays the same item through updates
        QVERIFY(!named("tray:mock.cloud#1"));
        QVERIFY(!named("tray:mock.hidden#1"));
        QQuickItem *more = named("trayMore");
        QVERIFY(more && more->isVisible());

        QQuickItem *tray = widgetWith("overflow");
        auto tooltipOf = [&](const QString &id) {
            for (const QVariant &v : tray->property("icons").toList())
                if (v.toMap().value("iconId").toString() == id)
                    return v.toMap().value("tooltip").toString();
            return QString();
        };
        QCOMPARE(tooltipOf("mock.chat#1"), QString("Chat\n2 unread"));
        QTest::qWait(300); // the dock centres itself
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(chat));
        QTRY_COMPARE(tooltipOf("mock.chat#1"), QString("activate -1,-1"));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100); // not a double click
        QTest::mouseClick(left(), Qt::RightButton, {}, centre(chat));
        QTRY_COMPARE(tooltipOf("mock.chat#1"), QString("contextMenu -1,-1"));
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QTest::mouseClick(left(), Qt::MiddleButton, {}, centre(chat));
        QTRY_COMPARE(tooltipOf("mock.chat#1"), QString("middleClick -1,-1"));
        QVERIFY(chat); // a new tooltip did not rebuild the icon

        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(more));
        QObject *popup = TestItems::findChild<QObject *>(tray, "trayPopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        // Repeater rows are items under the popup's content, not its QObject children.
        auto inPopup = [&](const QString &name) {
            auto *content = popup->property("contentItem").value<QQuickItem *>();
            return content ? find(content, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
        };
        QQuickItem *pin = nullptr;
        QTRY_VERIFY((pin = inPopup("pin:mock.cloud#1")));
        QVERIFY(!inPopup("pin:mock.hidden#1"));
        // A line stays where it is while the list is open, pinned or not:
        // it moved, and the next click at the same place met another icon.
        const auto lines = [&] { return tray->property("popupIds").toString(); };
        const QString opened = lines();
        QCOMPARE(opened, QString("mock.chat#1\nmock.cloud#1"));
        for (const bool on : {false, true}) {
            QQuickItem *chatPin = inPopup("pin:mock.chat#1");
            QVERIFY(chatPin);
            QVERIFY(QMetaObject::invokeMethod(chatPin, "toggle"));
            QVERIFY(QMetaObject::invokeMethod(chatPin, "toggled"));
            QTRY_COMPARE(named("tray:mock.chat#1") != nullptr, on);
            QCOMPARE(lines(), opened);
            QCOMPARE(inPopup("pin:mock.chat#1")->property("checked").toBool(), on);
        }
        QTRY_VERIFY((pin = inPopup("pin:mock.cloud#1")));
        QVERIFY(QMetaObject::invokeMethod(pin, "toggle"));
        QVERIFY(QMetaObject::invokeMethod(pin, "toggled"));
        QTRY_VERIFY(named("tray:mock.cloud#1"));
        QTRY_VERIFY(!more->isVisible()); // nothing left in the overflow
        QTRY_VERIFY(!popup->property("visible").toBool() || QMetaObject::invokeMethod(popup, "close"));

        // Kept for the next start.
        delete m_host;
        m_host = nullptr;
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.tray\" }]");
        QTRY_VERIFY(named("tray:mock.cloud#1"));
        QVERIFY(named("tray:mock.chat#1"));
    }

    // The whole tray, the clock and the calendar on every screen: a bar on
    // "all" has them working on both, sharing one tray and one calendar
    // read; a popover opens on the screen that was clicked.
    void trayClockAndCalendarOnEveryScreen()
    {
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        const QDate today = QDate::currentDate();
        server.calendar = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:x\r\nSUMMARY:Dentist\r\nDTSTART:"
                          + today.toString("yyyyMMdd").toLatin1() + "T100000\r\nDTEND:" + today.toString("yyyyMMdd").toLatin1()
                          + "T103000\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        QDir(ShellState::dir()).remove("tray.ini");
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        startLayout({TEST_SOURCE "/tests/plugins"},
                    "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"screens\": \"all\", \"sl" "ots\": { \"end\": ["
                    " { \"plugin\": \"ushellnt.widget.tray\", \"settings\": { \"pinned\": \"mock.chat#1\" } },"
                    " { \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"calendars\": \""
                        + server.base().toLatin1() + "/cal.ics\" } } ] } } ] }");
        qunsetenv("USHELLNT_NET_ALLOW");

        Surface *bars[2] = {nullptr, nullptr};
        for (Surface *s : m_host->surfaces())
            bars[s->screen()->name() == "left" ? 0 : 1] = s;
        QVERIFY(bars[0] && bars[1]);
        QCOMPARE(bars[1]->screen()->name(), QString("right"));
        auto on = [&](Surface *bar, const std::function<bool(QQuickItem *)> &match) {
            return find(bar->contentItem(), match);
        };
        auto namedOn = [&](Surface *bar, const QString &name) {
            return on(bar, [&](QQuickItem *i) { return i->objectName() == name; });
        };
        auto with = [&](Surface *bar, const char *property) {
            return on(bar, [&](QQuickItem *i) { return i->property(property).isValid(); });
        };
        // A popover's own window lies on `screen`.
        auto openedOn = [](QObject *popup, QScreen *screen) {
            auto *content = popup->property("contentItem").value<QQuickItem *>();
            return popup->property("opened").toBool() && content && content->window()
                   && screen->geometry().contains(content->window()->geometry().center());
        };

        // The tray on both, one tray service: a click on either reaches the app.
        QQuickItem *chat[2] = {nullptr, nullptr};
        for (int b = 0; b < 2; ++b)
            QTRY_VERIFY((chat[b] = namedOn(bars[b], "tray:mock.chat#1")));
        QQuickItem *trays[2] = {with(bars[0], "overflow"), with(bars[1], "overflow")};
        QVERIFY(trays[0] && trays[1]);
        QCOMPARE(QQmlEngine::contextForObject(trays[0])->engine(), QQmlEngine::contextForObject(trays[1])->engine());
        auto tooltip = [&](QQuickItem *tray) {
            for (const QVariant &v : tray->property("icons").toList())
                if (v.toMap().value("iconId").toString() == "mock.chat#1")
                    return v.toMap().value("tooltip").toString();
            return QString();
        };
        QVERIFY(settled(chat[1]));
        QTest::mouseClick(bars[1], Qt::RightButton, {}, centre(chat[1]));
        QTRY_COMPARE(tooltip(trays[1]), QString("contextMenu -1,-1"));
        QTRY_COMPARE(tooltip(trays[0]), QString("contextMenu -1,-1")); // the same icon on the other screen
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QVERIFY(settled(chat[0]));
        QTest::mouseClick(bars[0], Qt::MiddleButton, {}, centre(chat[0]));
        QTRY_COMPARE(tooltip(trays[1]), QString("middleClick -1,-1"));

        // The overflow opens on the screen whose chevron was clicked.
        QQuickItem *more = namedOn(bars[1], "trayMore");
        QVERIFY(more && more->isVisible());
        QVERIFY(settled(more));
        QTest::mouseClick(bars[1], Qt::LeftButton, {}, centre(more));
        QObject *trayPopup = TestItems::findChild<QObject *>(trays[1], "trayPopup");
        QVERIFY(trayPopup);
        QTRY_VERIFY(openedOn(trayPopup, bars[1]->screen()));
        QVERIFY(!TestItems::findChild<QObject *>(trays[0], "trayPopup")->property("opened").toBool());
        QMetaObject::invokeMethod(trayPopup, "close");
        QTRY_VERIFY(!trayPopup->property("visible").toBool());

        // A clock on both, the calendar read once for the two of them.
        QQuickItem *clocks[2] = {nullptr, nullptr};
        for (int b = 0; b < 2; ++b) {
            QTRY_VERIFY((clocks[b] = with(bars[b], "calendarCount")));
            QTRY_COMPARE(clocks[b]->property("events").toList().size(), 1);
        }
        QCOMPARE(server.paths.count("/cal.ics"), 1);
        // Asked again within the half hour (another clock waking): no second read.
        QVERIFY(QMetaObject::invokeMethod(clocks[0], "loadCalendars", Q_ARG(QVariant, QVariant(false))));
        QTest::qWait(300);
        QCOMPARE(server.paths.count("/cal.ics"), 1);
        QCOMPARE(clocks[0]->property("events").toList().size(), 1);

        // The calendar card opens on the clicked clock's screen, the other stays shut.
        QVERIFY(settled(clocks[1]));
        QTest::mouseClick(bars[1], Qt::LeftButton, {}, centre(clocks[1]));
        QObject *card = TestItems::findChild<QObject *>(clocks[1], "calendarCard");
        QVERIFY(card);
        QTRY_VERIFY(openedOn(card, bars[1]->screen()));
        QCOMPARE(card->property("dayEvents").toList().size(), 1);
        QVERIFY(!TestItems::findChild<QObject *>(clocks[0], "calendarCard")->property("opened").toBool());
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QVERIFY(settled(clocks[0]));
        QTest::mouseClick(bars[0], Qt::LeftButton, {}, centre(clocks[0]));
        QObject *leftCard = TestItems::findChild<QObject *>(clocks[0], "calendarCard");
        QTRY_VERIFY(openedOn(leftCard, bars[0]->screen()));
        QMetaObject::invokeMethod(leftCard, "close");
    }

    void powerProviderReadsSysfs()
    {
#ifndef Q_OS_LINUX
        QSKIP("reads /sys/class/power_supply");
#else
        QTemporaryDir sys;
        auto put = [&](const QString &dev, const QByteArray &name, const QByteArray &value) {
            QDir().mkpath(sys.filePath(dev));
            QFile f(sys.filePath(dev + "/" + name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(value + "\n");
        };
        put("BAT0", "type", "Battery");
        put("BAT0", "status", "Discharging");
        put("BAT0", "capacity", "41");
        put("BAT0", "energy_now", "21000000");
        put("BAT0", "energy_full", "50000000");
        put("BAT0", "power_now", "10000000");
        put("AC", "type", "Mains");
        put("AC", "online", "0");
        put("hidpp_battery_0", "type", "Battery"); // a mouse: not ours
        put("hidpp_battery_0", "scope", "Device");
        put("hidpp_battery_0", "capacity", "5");
        qputenv("USHELLNT_POWER_SUPPLY", sys.path().toLocal8Bit());

        start({}, "[{ \"plugin\": \"ushellnt.widget.battery\" }]");
        QQuickItem *battery = widgetWith("pluggedIn");
        QVERIFY(battery);
        QTRY_COMPARE_WITH_TIMEOUT(battery->property("percent").toInt(), 42, TestTime::ms(10000)); // from energy, not "capacity"
        QVERIFY(!battery->property("charging").toBool());
        QVERIFY(!battery->property("pluggedIn").toBool());
        QCOMPARE(battery->property("tip").toString(), "Battery 42%: 2 h 6 min left");
#endif
    }

    // Only reads: the real device's volume is never changed by a test.
    void audioProviderReadsTheDefaultOutput()
    {
#ifndef Q_OS_LINUX
        QSKIP("the Windows provider is checked by hand (Core Audio)");
#else
        if (QStandardPaths::findExecutable("pactl").isEmpty())
            QSKIP("no pactl");
        start({}, "[{ \"plugin\": \"ushellnt.widget.volume\" }]");
        QQuickItem *volume = widgetWith("percentText");
        QVERIFY(volume);
        QObject *audio = volume->property("audio").value<QObject *>();
        QVERIFY(audio);
        QTRY_VERIFY_WITH_TIMEOUT(audio->property("volume").toDouble() >= 0 || !audio->property("hasDevice").toBool(), TestTime::ms(5000));
        QTest::qWait(500);
        if (!audio->property("hasDevice").toBool())
            QSKIP("no sound server or no output device");
        QVERIFY(!audio->property("deviceName").toString().isEmpty());
        const double v = audio->property("volume").toDouble();
        QVERIFY2(v >= 0 && v <= 1, qPrintable(QString::number(v)));
#endif
    }

    void noBatteryTakesNoRoom()
    {
#ifndef Q_OS_LINUX
        QSKIP("reads /sys/class/power_supply");
#else
        QTemporaryDir sys;
        QDir().mkpath(sys.filePath("AC"));
        qputenv("USHELLNT_POWER_SUPPLY", sys.path().toLocal8Bit());
        start({}, "[{ \"plugin\": \"ushellnt.widget.battery\" }]");
        QQuickItem *battery = widgetWith("pluggedIn");
        QVERIFY(battery);
        QTest::qWait(300);
        QVERIFY(!battery->isVisible());
        QCOMPARE(battery->implicitWidth(), 0.0);
#endif
    }

    // A bar never runs past its edge: widgets that do not fit go into a »
    // menu at the slot's inner end (the end slot loses its first widgets
    // first, the clock last of all) and work there; edit mode says what does
    // not fit; with room again they come back to the bar.
    void overflowMenu()
    {
        QTemporaryDir plugins;
        const QString folder = plugins.filePath("test.wide");
        QVERIFY(QDir().mkpath(folder));
        auto write = [&](const QString &name, const QByteArray &text) {
            QFile f(folder + "/" + name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        write("plugin.json", "{ \"manifest\": 1, \"id\": \"test.wide\", \"name\": \"Wide\", \"version\": \"0.1.0\","
                             " \"api\": \"^0.1\", \"license\": \"MPL-2.0\", \"kind\": \"widget\","
                             " \"entry\": { \"qml\": \"Wide.qml\" } }");
        write("Wide.qml", "import QtQuick\n"
                          "Rectangle { property var settings: ({}); implicitWidth: 400; implicitHeight: 18; color: \"grey\" }\n");

        // Six of 400 px and the clock: more than the 1920 px of the left screen.
        QByteArray widgets;
        for (int i = 1; i <= 6; ++i)
            widgets += "{ \"plugin\": \"test.wide\", \"id\": \"w" + QByteArray::number(i) + "\" }, ";
        widgets += "{ \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock\" }";
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\", \"sl" "ots\": { \"end\": [ "
                + widgets + " ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {plugins.path(), TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(),
                                  qPrintable(m_host->services()->notAvailable() + QLatin1Char('\n') + m_host->services()->status().join(QLatin1Char('\n'))), TestTime::ms(20000));

        Surface *bar = left();
        QVERIFY(bar);
        QTRY_VERIFY(named("tile:clock") && named("tile:clock")->width() > 0);
        QQuickItem *end = named("slot:end");
        QVERIFY(end);
        QTRY_VERIFY(end->property("overflowCount").toInt() > 0);
        QTRY_VERIFY(named("tile:clock")->isVisible()); // the clock goes last
        QVERIFY(!named("tile:w1")->isVisible()); // from the end slot's inner end
        QVERIFY(named("tile:w6")->isVisible());
        QVERIFY(end->property("overflowCount").toInt() < 6);
        // Nothing past the edge, nothing over the bar's left half.
        for (QQuickItem *t : end->childItems()) {
            if (!t->isVisible() || t->width() <= 0)
                continue;
            const QRectF r = t->mapRectToScene(QRectF(0, 0, t->width(), t->height()));
            QVERIFY2(r.right() <= bar->width() && r.left() >= 0, qPrintable(t->objectName()));
        }

        // The » sits where the widgets left, and its menu has them, working.
        QQuickItem *more = named("more:end");
        QVERIFY(more && more->isVisible());
        QVERIFY(more->mapToScene(QPointF()).x() < named("tile:w6")->mapToScene(QPointF()).x());
        QTest::mouseClick(bar, Qt::LeftButton, {}, centre(more));
        QObject *popup = TestItems::findChild<QObject *>(end, "overflowPopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *content = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        auto inMenu = [&](const QString &id) {
            return find(content, [&](QQuickItem *i) { return i->objectName() == "overflow:" + id; });
        };
        QTRY_VERIFY(inMenu("w1"));
        QTRY_COMPARE(inMenu("w1")->implicitWidth(), 400.0);
        QVERIFY(!inMenu("w6"));
        QVERIFY(!inMenu("clock"));
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());

        // Edit mode names what does not fit.
        Shell *shell = bar->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        shell->setEditMode(true);
        auto *toolbar = qobject_cast<QQuickWindow *>(TestItems::findChild<QObject *>(named("editControls"), "editToolbar"));
        QVERIFY(toolbar);
        QTRY_VERIFY(toolbar->isVisible());
        QQuickItem *warning = find(toolbar->contentItem(), [](QQuickItem *i) { return i->objectName() == "overflowWarning"; });
        QVERIFY(warning);
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(warning->property("text").toString().contains("Wide"));

        // Room again: everything is back on the bar, no », no warning. In
        // edit mode the empty middle slot shows its "+", so the end slot has
        // only the half beside it (MenuBar.room): three of 400 px still did
        // not fit there (runs 13-15) - one and the clock do.
        for (const char *id : {"w1", "w2", "w3", "w4", "w5"})
            QVERIFY2(shell->removeWidget(id), id);
        QTRY_COMPARE(end->property("overflowCount").toInt(), 0);
        QTRY_VERIFY(!named("more:end")->isVisible());
        QTRY_VERIFY(!warning->isVisible());
        QVERIFY(named("tile:w6")->isVisible());
        shell->setEditMode(false);
    }

    // A made-up laptop charging with the power profile on low power: the
    // widget says charging and when it is full, never low while plugged
    // in, and marks battery saver with more than a colour.
    void batteryChargingWithSaver()
    {
#ifndef Q_OS_LINUX
        QSKIP("reads /sys/class/power_supply");
#else
        QTemporaryDir sys;
        putSupply(sys.path(), "BAT0", "type", "Battery");
        putSupply(sys.path(), "BAT0", "status", "Charging");
        putSupply(sys.path(), "BAT0", "capacity", "50");
        putSupply(sys.path(), "BAT0", "energy_now", "25000000");
        putSupply(sys.path(), "BAT0", "energy_full", "50000000");
        putSupply(sys.path(), "BAT0", "power_now", "12500000");
        putSupply(sys.path(), "AC", "type", "Mains");
        putSupply(sys.path(), "AC", "online", "1");
        putSupply(sys.path(), QString(), "platform_profile", "low-power"); // the made-up machine's, not this one's
        qputenv("USHELLNT_POWER_SUPPLY", sys.path().toLocal8Bit());

        start({}, "[{ \"plugin\": \"ushellnt.widget.battery\" }]");
        QQuickItem *battery = widgetWith("pluggedIn");
        QVERIFY(battery);
        QTRY_COMPARE_WITH_TIMEOUT(battery->property("percent").toInt(), 50, TestTime::ms(10000));
        QVERIFY(battery->property("charging").toBool());
        QVERIFY(battery->property("pluggedIn").toBool());
        QVERIFY(!battery->property("low").toBool());
        QCOMPARE(battery->property("tip").toString(), QString("Battery 50%: charging, full in 2 h 0 min\nBattery saver is on"));
        QTRY_VERIFY(named("batterySaverMark") && named("batterySaverMark")->isVisible());
        QCOMPARE(named("batteryPercent")->property("text").toString(), QString("50%"));
#endif
    }

    // On mains power: full says so; one that stopped charging short of full
    // (a charge limit) says it is plugged in but not charging. Neither is
    // low, neither shows a time or the battery saver mark.
    void batteryOnMains()
    {
#ifndef Q_OS_LINUX
        QSKIP("reads /sys/class/power_supply");
#else
        auto run = [&](const QByteArray &status, const QByteArray &now, const QString &tip) {
            QTemporaryDir sys;
            putSupply(sys.path(), "BAT0", "type", "Battery");
            putSupply(sys.path(), "BAT0", "status", status);
            putSupply(sys.path(), "BAT0", "energy_now", now);
            putSupply(sys.path(), "BAT0", "energy_full", "50000000");
            putSupply(sys.path(), "BAT0", "power_now", "0");
            putSupply(sys.path(), "AC", "type", "Mains");
            putSupply(sys.path(), "AC", "online", "1");
            qputenv("USHELLNT_POWER_SUPPLY", sys.path().toLocal8Bit());
            start({}, "[{ \"plugin\": \"ushellnt.widget.battery\" }]");
            QQuickItem *battery = widgetWith("pluggedIn");
            QVERIFY(battery);
            QTRY_VERIFY_WITH_TIMEOUT(battery->property("percent").toInt() > 0, TestTime::ms(10000));
            QVERIFY(battery->isVisible());
            QVERIFY(!battery->property("charging").toBool());
            QVERIFY(battery->property("pluggedIn").toBool());
            QVERIFY(!battery->property("low").toBool());
            QCOMPARE(battery->property("tip").toString(), tip);
            QVERIFY(!named("batterySaverMark")->isVisible());
            cleanup();
        };
        run("Full", "50000000", "Battery 100%: fully charged");
        if (QTest::currentTestFailed())
            return;
        run("Not charging", "40000000", "Battery 80%: plugged in, not charging");
#endif
    }

    // The volume popover's own mute button and the M key on its slider:
    // the device is muted and unmuted, the widget's tip follows, the button
    // says what a press will do.
    void volumePopupMuteButtonAndKey()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.volume\" }]");
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QTRY_COMPARE(volume->property("tip").toString(), QString("Mock speakers: 50%"));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto *mute = qobject_cast<QQuickItem *>(TestItems::findChild<QObject *>(popup, "muteButton"));
        QVERIFY(mute);
        auto nameOf = [](QQuickItem *item) {
            return QQmlProperty(item, "Accessible.name", qmlContext(item)).read().toString();
        };
        QCOMPARE(nameOf(mute), QString("Mute"));

        QMetaObject::invokeMethod(mute, "clicked");
        QTRY_VERIFY(volume->property("muted").toBool());
        QCOMPARE(volume->property("tip").toString(), QString("Mock speakers: muted"));
        QCOMPARE(nameOf(mute), QString("Unmute"));

        auto *slider = qobject_cast<QQuickItem *>(TestItems::findChild<QObject *>(popup, "volumeSlider"));
        QVERIFY(slider);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_M, Qt::NoModifier, QString("m"));
        QCoreApplication::sendEvent(slider, &press);
        QVERIFY(press.isAccepted());
        QTRY_VERIFY(!volume->property("muted").toBool());
        QCOMPARE(volume->property("tip").toString(), QString("Mock speakers: 50%"));
        QCOMPARE(volume->property("volume").toDouble(), 0.5); // mute leaves the level alone
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
    }

    // The Now Playing card's own buttons: previous goes back a song (from
    // the first, the mock's last), the big button pauses and plays; the
    // card's title and the bar's follow.
    void nowPlayingCardPreviousAndPause()
    {
        start({TEST_SOURCE "/tests/plugins"}, "[{ \"plugin\": \"ushellnt.widget.nowplaying\" }]");
        QQuickItem *player = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((player = widgetWith("playing")) && player->property("ready").toBool(), TestTime::ms(10000));
        QTest::qWait(200);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(named("title")));
        QObject *card = TestItems::findChild<QObject *>(player, "nowPlayingCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        QObject *title = nullptr;
        QTRY_VERIFY((title = TestItems::findChild<QObject *>(card, "cardTitle")));
        QCOMPARE(title->property("text").toString(), QString("First song"));

        QObject *previous = TestItems::findChild<QObject *>(card, "previous");
        QVERIFY(previous);
        QVERIFY(previous->property("enabled").toBool());
        QMetaObject::invokeMethod(previous, "clicked");
        QTRY_COMPARE(title->property("text").toString(), QString("Third song"));
        QCOMPARE(named("title")->property("text").toString(), QString("Third song"));
        QVERIFY(player->property("playing").toBool()); // a new song plays

        QObject *playPause = TestItems::findChild<QObject *>(card, "cardPlayPause");
        QVERIFY(playPause);
        QMetaObject::invokeMethod(playPause, "clicked");
        QTRY_VERIFY(!player->property("playing").toBool());
        QMetaObject::invokeMethod(playPause, "clicked");
        QTRY_VERIFY(player->property("playing").toBool());
        QCOMPARE(title->property("text").toString(), QString("Third song"));
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    // The calendar's month buttons: the title is the month's own name and
    // the year; next and previous walk the months (across a year too),
    // the days are that month's; opened again it is today's month.
    void calendarMonthButtons()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\" }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QVERIFY(settled(clock));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(clock));
        QObject *card = TestItems::findChild<QObject *>(clock, "calendarCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        auto item = [&](const QString &name) { return find(content, [&](QQuickItem *i) { return i->objectName() == name; }); };
        auto heading = [](const QDate &d) {
            const QString name = QLocale().standaloneMonthName(d.month(), QLocale::LongFormat);
            return name.left(1).toUpper() + name.mid(1) + " " + QString::number(d.year());
        };
        auto dayOf = [](const QDate &d) { return QString("day:%1-%2-15").arg(d.year()).arg(d.month()); };
        const QDate today = QDate::currentDate();
        QQuickItem *title = item("monthTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), heading(today));

        QMetaObject::invokeMethod(item("nextMonth"), "clicked");
        const QDate next = today.addMonths(1);
        QTRY_COMPARE(title->property("text").toString(), heading(next));
        QTRY_VERIFY(item(dayOf(next)) && item(dayOf(next))->property("inMonth").toBool());

        for (int i = 0; i < 13; ++i)
            QMetaObject::invokeMethod(item("previousMonth"), "clicked");
        const QDate back = today.addMonths(-12);
        QTRY_COMPARE(title->property("text").toString(), heading(back)); // a year back
        QTRY_VERIFY(item(dayOf(back)) && item(dayOf(back))->property("inMonth").toBool());

        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(clock));
        QTRY_VERIFY(card->property("opened").toBool());
        QTRY_VERIFY(item("monthTitle"));
        QTRY_COMPARE(item("monthTitle")->property("text").toString(), heading(today));
        QMetaObject::invokeMethod(card, "close");
    }

    // The clock's menu (Shift+F10 on its tile, or a right click): "Copy the
    // date" puts the whole date on the clipboard, "Copy the time" the time
    // in the clock's format; "Adjust date and time" only on Windows.
    void clockMenuCopiesDateAndTime()
    {
        start({}, "[{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"format\": \"24h\" } }]");
        QQuickItem *clock = nullptr;
        QTRY_VERIFY((clock = widgetWith("calendarCount")));
        QVERIFY(QMetaObject::invokeMethod(clock, "keyboardMenu", Q_ARG(QVariant, QVariant())));
        QObject *copyDate = nullptr;
        QTRY_VERIFY((copyDate = TestItems::findChild<QObject *>(clock, "copyDate")));
        QPointer<QObject> copyTime = TestItems::findChild<QObject *>(clock, "copyTime");
        QVERIFY(copyTime);
        QObject *settings = TestItems::findChild<QObject *>(clock, "dateTimeSettings");
        QVERIFY(settings);
#ifdef Q_OS_WIN
        QVERIFY(settings->property("visible").toBool());
#else
        QVERIFY(!settings->property("visible").toBool());
#endif

        QGuiApplication::clipboard()->setText(QString("before"));
        const QString date = clock->property("fullDate").toString();
        QVERIFY(!date.isEmpty());
        QMetaObject::invokeMethod(copyDate, "triggered");
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), date);

        // (The menu goes a second after it closed: the item is still there.)
        QVERIFY(copyTime);
        const QString before = QTime::currentTime().toString("HH:mm");
        QMetaObject::invokeMethod(copyTime, "triggered");
        const QString after = QTime::currentTime().toString("HH:mm");
        QTRY_VERIFY(QGuiApplication::clipboard()->text() != date);
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY2(copied == before || copied == after, qPrintable(copied));
    }

    // The weather card and the units: "imperial" asks Open-Meteo for
    // Fahrenheit and says °F on the bar's tip and in the card, with the
    // description; the refresh timer runs every 15 minutes (30 when saving
    // power) and asks for the forecast only, the place being known.
    void weatherCardAndImperial()
    {
        QDir(ShellState::dir()).remove("weather.ini");
        FakeOpenMeteo server;
        QVERIFY(server.isListening());
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_NET_ALLOW"); });
        const QByteArray settings = "{ \"city\": \"Testville\", \"units\": \"imperial\", \"apiBase\": \"" + server.base().toLatin1()
                                    + "\", \"geoBase\": \"" + server.base().toLatin1() + "\" }";
        start({}, "[{ \"plugin\": \"ushellnt.widget.weather\", \"settings\": " + settings + " }]");
        QQuickItem *weather = nullptr;
        QTRY_VERIFY((weather = widgetWith("forecast")));
        QTRY_COMPARE_WITH_TIMEOUT(named("temperature")->property("text").toString(), QString("7°"), TestTime::ms(10000));
        QCOMPARE(weather->property("tip").toString(), QString("Testville: Light rain, 7°F"));
        QVERIFY(std::any_of(server.paths.begin(), server.paths.end(), [](const QString &p) {
            return p.startsWith("/v1/forecast?") && p.contains("temperature_unit=fahrenheit") && p.contains("wind_speed_unit=mph");
        }));

        QVERIFY(settled(weather));
        QTest::mouseClick(left(), Qt::LeftButton, {}, centre(weather));
        QObject *card = TestItems::findChild<QObject *>(weather, "weatherCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *temperature = find(content, [](QQuickItem *i) { return i->objectName() == "cardTemperature"; });
        QQuickItem *description = find(content, [](QQuickItem *i) { return i->objectName() == "cardDescription"; });
        QVERIFY(temperature && description);
        QCOMPARE(temperature->property("text").toString(), QString("7°F"));
        QCOMPARE(description->property("text").toString(), QString("Light rain"));
        QMetaObject::invokeMethod(card, "close");

        QObject *timer = TestItems::findChild<QObject *>(weather, "weatherRefresh");
        QVERIFY(timer);
        QVERIFY(timer->property("running").toBool());
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QCOMPARE(timer->property("interval").toInt(), (shell->powerSaving() ? 30 : 15) * 60 * 1000);
        server.paths.clear();
        QMetaObject::invokeMethod(timer, "triggered");
        QTRY_VERIFY(!server.paths.isEmpty());
        for (const QString &path : std::as_const(server.paths))
            QVERIFY2(path.startsWith("/v1/forecast?"), qPrintable(path));
        QCOMPARE(weather->property("tip").toString(), QString("Testville: Light rain, 7°F"));
    }
};

QTEST_MAIN(TestWidgets)
#include "tst_widgets.moc"
