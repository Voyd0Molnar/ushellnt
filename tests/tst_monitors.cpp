// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Bars kept to their monitor: found again by serial, model and place
// whatever order the monitors come back in (ScreenSpec), waiting while their
// monitor is away, never leaving the shell with nothing on screen; and
// "Show this bar on" in the bar's menu.

#include "appbar.h"
#include "host.h"
#include "testtime.h"
#include "layout.h"
#include "layouteditor.h"
#include "notices.h"
#include "osd.h"
#include "screenplace.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "theme.h"
#include "trial.h"

#include <memory>

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QPointer>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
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

static ScreenInfo screen(const QString &name, const QString &model, const QString &serial, QPoint at,
                         bool primary = false, const QString &device = QString())
{
    ScreenInfo s;
    s.name = name;
    s.device = device.isEmpty() ? name : device;
    s.manufacturer = model.isEmpty() ? QString() : QStringLiteral("DEL");
    s.model = model;
    s.serial = serial;
    s.at = at;
    s.primary = primary;
    return s;
}

static ScreenSpec spec(const char *json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray("[") + json + "]");
    return ScreenSpec::fromJson(doc.array().at(0));
}

class TestMonitors : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    // The screens (by name) each surface of `plugin` is on, sorted.
    QStringList on(const QString &plugin) const
    {
        QStringList names;
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin)
                names.append(s->screen()->name());
        names.sort();
        return names;
    }
    Surface *surfaceOn(const QString &plugin, const QString &screenName) const
    {
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin && s->screen()->name() == screenName)
                return s;
        return nullptr;
    }
    // By the screen each bar was built for (Surface::home), not where its
    // window is now.
    Surface *homeOn(const QString &plugin, QScreen *screen) const
    {
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin && s->home() == screen)
                return s;
        return nullptr;
    }
    QStringList homes(const QString &plugin) const
    {
        QStringList names;
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin)
                names.append(s->home() ? s->home()->name() : QStringLiteral("(gone)"));
        names.sort();
        return names;
    }
    static QScreen *screenNamed(const QString &name)
    {
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name)
                return s;
        return nullptr;
    }
    static QString primaryName() { return QGuiApplication::primaryScreen()->name(); }
    static QJsonArray surfaces() { return LayoutEditor::instance()->json().value("surfaces").toArray(); }
    static void setSurfaces(const QJsonArray &list)
    {
        QVERIFY(LayoutEditor::instance()->setValues(QJsonObject{{"surfaces", list}}));
        QTest::qWait(100); // deleteLater of the bars that left
    }
    // The default layout's start: one dock on the main screen, and the
    // question about the other screens open.
    static void askAboutOtherScreens()
    {
        QVERIFY(LayoutEditor::instance()->setValues(QJsonObject{
            {"offerOtherScreens", true},
            {"surfaces", QJsonArray{QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"screens", "primary"}}}}}));
        QTest::qWait(100);
    }

private slots:
    // --- the matching, without real monitors ---

    // Two monitors of the same model, unplugged and plugged back in the
    // other order: each bar follows its own serial.
    void serialWinsOverOrder()
    {
        const ScreenSpec a = spec("{ \"serial\": \"AAA111\", \"model\": \"U2720Q\", \"name\": \"DELL U2720Q\", \"x\": 0, \"y\": 0 }");
        const ScreenSpec b = spec("{ \"serial\": \"BBB222\", \"model\": \"U2720Q\", \"name\": \"DELL U2720Q\", \"x\": 2560, \"y\": 0 }");
        QList<ScreenInfo> before{screen("DELL U2720Q", "U2720Q", "AAA111", {0, 0}, true, "\\\\.\\DISPLAY1"),
                                 screen("DELL U2720Q", "U2720Q", "BBB222", {2560, 0}, false, "\\\\.\\DISPLAY2")};
        QCOMPARE(a.match(before), QList<int>{0});
        QCOMPARE(b.match(before), QList<int>{1});
        // Swapped cables: DISPLAY1 is now the other unit, and at the right.
        QList<ScreenInfo> after{screen("DELL U2720Q", "U2720Q", "BBB222", {0, 0}, true, "\\\\.\\DISPLAY1"),
                                screen("DELL U2720Q", "U2720Q", "AAA111", {2560, 0}, false, "\\\\.\\DISPLAY2")};
        QCOMPARE(a.match(after), QList<int>{1});
        QCOMPARE(b.match(after), QList<int>{0});
    }

    // Another unit of the same model (its own serial) is not this monitor:
    // the bar waits.
    void anotherUnitIsNotIt()
    {
        const ScreenSpec a = spec("{ \"serial\": \"AAA111\", \"model\": \"U2720Q\", \"x\": 0, \"y\": 0 }");
        QVERIFY(a.match({screen("DELL U2720Q", "U2720Q", "CCC333", {0, 0})}).isEmpty());
        // ... but a unit whose EDID has no serial (or zeros) can be it.
        QCOMPARE(a.match({screen("DELL U2720Q", "U2720Q", "0000000", {0, 0})}), QList<int>{0});
    }

    // No serials (cheap monitors): the same model, the nearest to where it was.
    void positionBreaksTies()
    {
        const ScreenSpec right = spec("{ \"model\": \"VG27\", \"x\": 1920, \"y\": 0 }");
        QList<ScreenInfo> list{screen("Generic", "VG27", "", {0, 0}), screen("Generic", "VG27", "", {1920, 0}),
                               screen("Laptop", "", "", {-1920, 0})};
        QCOMPARE(right.match(list), QList<int>{1});
        // Moved a little in the display settings: still the nearest.
        list[1].at = QPoint(1920, 200);
        QCOMPARE(right.match(list), QList<int>{1});
    }

    // Away: nothing; and a model or serial never falls back to the name of
    // some other monitor.
    void awayWaits()
    {
        const ScreenSpec a = spec("{ \"serial\": \"AAA111\", \"model\": \"U2720Q\", \"name\": \"left\", \"x\": 0, \"y\": 0 }");
        QVERIFY(a.match({screen("left", "", "", {0, 0})}).isEmpty());
        QVERIFY(a.match({}).isEmpty());
        // Only a name (no EDID at all): found by name, then by device name.
        QCOMPARE(spec("{ \"name\": \"right\" }").match({screen("left", "", "", {0, 0}), screen("right", "", "", {1, 0})}),
                 QList<int>{1});
        QCOMPARE(spec("{ \"name\": \"gone\", \"device\": \"\\\\\\\\.\\\\DISPLAY2\" }")
                     .match({screen("a", "", "", {0, 0}, false, "\\\\.\\DISPLAY1"),
                             screen("b", "", "", {1, 0}, false, "\\\\.\\DISPLAY2")}),
                 QList<int>{1});
    }

    // Older layouts read as before: one string names every screen it fits
    // (serial first, then model, name, device); a number is the n-th screen.
    void olderLayouts()
    {
        const QList<ScreenInfo> list{screen("DELL U2720Q", "U2720Q", "AAA111", {0, 0}, true),
                                     screen("DELL U2720Q", "U2720Q", "BBB222", {2560, 0})};
        QCOMPARE(spec("\"U2720Q\"").match(list), (QList<int>{0, 1}));
        QCOMPARE(spec("\"BBB222\"").match(list), QList<int>{1});
        QCOMPARE(spec("\"nope\"").match(list), QList<int>{});
        QCOMPARE(spec("1").match(list), QList<int>{1});
        QCOMPARE(spec("5").match(list), QList<int>{});
        QCOMPARE(spec("\"primary\"").match(list), QList<int>{0});
        QCOMPARE(spec("\"all\"").match(list), (QList<int>{0, 1}));
        QCOMPARE(ScreenSpec::fromJson(QJsonValue()).kind, ScreenSpec::All); // no "screens": every screen
        // Written back unchanged.
        for (const char *json : {"\"all\"", "\"primary\"", "\"others\"", "\"U2720Q\"", "1"})
            QCOMPARE(QJsonDocument(QJsonArray{spec(json).toJson()}).toJson(QJsonDocument::Compact),
                     QByteArray("[") + json + "]");
    }

    // What "Keep on this monitor" writes: who it is and where; a serial of
    // zeros is left out.
    void writtenIdentity()
    {
        const QJsonObject o = ScreenSpec::of(screen("DELL U2720Q", "U2720Q", "000000", {2560, 0}, true, "\\\\.\\DISPLAY2"))
                                  .toJson()
                                  .toObject();
        QVERIFY(!o.contains("serial"));
        QCOMPARE(o["model"].toString(), QString("U2720Q"));
        QCOMPARE(o["manufacturer"].toString(), QString("DEL"));
        QCOMPARE(o["device"].toString(), QString("\\\\.\\DISPLAY2"));
        QCOMPARE(o["x"].toInt(), 2560);
        QVERIFY(!o.contains("primary"));
        QCOMPARE(ScreenSpec::fromJson(o), ScreenSpec::of(screen("DELL U2720Q", "U2720Q", "", {2560, 0}, false, "\\\\.\\DISPLAY2")));
        QCOMPARE(screen("\\\\.\\DISPLAY2", "U2720Q", "", {0, 0}).label(), QString("U2720Q"));
        QCOMPARE(screen("DELL U2720Q", "U2720Q", "", {0, 0}).label(), QString("DELL U2720Q"));
    }

    // --- the shell, on the two offscreen screens "left" and "right" ---

    void initTestCase()
    {
        QCOMPARE(QGuiApplication::screens().size(), 2);
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit());
        // The dock kept on "right"; the menu bar on a monitor that is away.
        write(m_dir.filePath("layout.json"),
              "{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [\n"
                  "                   { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"screens\": { \"name\": \"right\" } },\n"
                  "                   { \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\",\n"
                  "                     \"screens\": { \"serial\": \"GONE42\", \"model\": \"Away 27\", \"x\": 5000, \"y\": 0 } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTest::qWait(200);
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    void keptOnItsMonitor()
    {
        QCOMPARE(on("ushellnt.dock"), QStringList{"right"});
        QCOMPARE(on("ushellnt.menubar"), QStringList{}); // waits for its monitor
    }

    // The bar's menu: every screen, then only the monitor it was opened on
    // (written by its identity, one undo step), then undone.
    void showThisBarOn()
    {
        Surface *dock = surfaceOn("ushellnt.dock", "right");
        QVERIFY(dock);
        QVariantMap where = shell()->surfaceScreens(dock);
        QCOMPARE(where["kind"].toString(), QString("monitor"));
        QCOMPARE(where["here"].toString(), QString("right"));
        QCOMPARE(where["monitor"].toString(), QString("right"));
        QVERIFY(where["pinnedHere"].toBool());

        QVERIFY(shell()->setSurfaceScreens(dock, "all"));
        QTest::qWait(100);
        QCOMPARE(on("ushellnt.dock"), (QStringList{"left", "right"}));
        QVERIFY(surfaceOn("ushellnt.dock", "right") == dock); // the same window, not built again
        QCOMPARE(surfaces().at(0).toObject()["screens"].toString(), QString("all"));

        Surface *left = surfaceOn("ushellnt.dock", "left");
        QVERIFY(left);
        QVERIFY(shell()->setSurfaceScreens(left, "here"));
        QTest::qWait(100);
        QCOMPARE(on("ushellnt.dock"), QStringList{"left"});
        const QJsonObject written = surfaces().at(0).toObject()["screens"].toObject();
        QCOMPARE(written["name"].toString(), QString("left"));
        QCOMPARE(written["x"].toInt(), 0);
        // On trial (safe apply), both choices one trial: Back would go to the
        // monitor it was kept on first.
        QVERIFY(Trial::instance()->active());
        QCOMPARE(Trial::instance()->description(), QString("Bar only on left"));
        QVERIFY(shell()->surfaceScreens(surfaceOn("ushellnt.dock", "left"))["pinnedHere"].toBool());
        QVERIFY(!shell()->setSurfaceScreens(surfaceOn("ushellnt.dock", "left"), "here")); // nothing changed
        QVERIFY(!shell()->setSurfaceScreens(surfaceOn("ushellnt.dock", "left"), "nowhere"));

        QVERIFY(LayoutEditor::instance()->undo());
        QTest::qWait(100);
        QCOMPARE(on("ushellnt.dock"), (QStringList{"left", "right"}));
        // "Move to" names a bar kept on a monitor by that monitor.
        QVERIFY(LayoutEditor::instance()->redo());
        QTest::qWait(100);
        const QVariantList list = shell()->surfaceList();
        QCOMPARE(list.at(0).toMap()["monitor"].toString(), QString("left"));
        QCOMPARE(list.at(1).toMap()["monitor"].toString(), QString("Away 27"));
        Trial::instance()->keep(); // the tests after start from here
    }

    // Safe apply: a bar moved to other screens and no answer, or Back - it
    // is where it was; chosen again meanwhile another way, Back leaves it.
    void barMovedGoesBack()
    {
        Surface *dock = surfaceOn("ushellnt.dock", "left");
        QVERIFY(dock);
        const QJsonValue before = surfaces().at(0).toObject()["screens"];
        QVERIFY(before.isObject()); // kept on the left monitor

        QVERIFY(shell()->setSurfaceScreens(dock, "all"));
        QTest::qWait(100);
        QCOMPARE(on("ushellnt.dock"), (QStringList{"left", "right"}));
        QVERIFY(Trial::instance()->active());
        QCOMPARE(Trial::instance()->description(), QString("Bar on every screen"));
        QTRY_VERIFY(Trial::instance()->window() && Trial::instance()->window()->isVisible());
        QCOMPARE(shell()->trialText(), QString("Bar on every screen"));
        Trial::instance()->revert();
        QTest::qWait(100);
        QVERIFY(surfaces().at(0).toObject()["screens"] == before);
        QCOMPARE(on("ushellnt.dock"), QStringList{"left"});

        // No answer: back by itself when the time is up.
        QVERIFY(shell()->setSurfaceScreens(surfaceOn("ushellnt.dock", "left"), "primary"));
        QTRY_VERIFY_WITH_TIMEOUT(!Trial::instance()->active(), TestTime::ms(17000));
        QTest::qWait(100);
        QVERIFY(surfaces().at(0).toObject()["screens"] == before);

        // Changed meanwhile by another way (an edit, a preset kept): Back
        // leaves the user's choice alone.
        QVERIFY(shell()->setSurfaceScreens(surfaceOn("ushellnt.dock", "left"), "all"));
        QJsonArray list = surfaces();
        QJsonObject so = list.at(0).toObject();
        so["screens"] = "others";
        list.replace(0, so);
        QVERIFY(LayoutEditor::instance()->setValues({{"surfaces", list}}));
        Trial::instance()->revert();
        QCOMPARE(surfaces().at(0).toObject()["screens"].toString(), QString("others"));

        list = surfaces();
        so = list.at(0).toObject();
        so["screens"] = before;
        list.replace(0, so);
        QVERIFY(LayoutEditor::instance()->setValues({{"surfaces", list}}));
        QTest::qWait(100);
        QCOMPARE(on("ushellnt.dock"), QStringList{"left"});
    }

    // "otherwise": "primary" - shown on the main screen while its monitor is
    // away; the layout keeps the monitor.
    void otherwiseOnTheMainScreen()
    {
        QJsonArray list = surfaces();
        QJsonObject menubar = list.at(1).toObject();
        menubar["otherwise"] = "primary";
        list.replace(1, menubar);
        setSurfaces(list);
        QCOMPARE(on("ushellnt.menubar"), QStringList{primaryName()});
        QCOMPARE(surfaces().at(1).toObject()["screens"].toObject()["serial"].toString(), QString("GONE42"));
    }

    // Every bar waiting for a monitor that is away: they show on the main
    // screen meanwhile, never a shell with nothing on screen.
    void neverNothingOnScreen()
    {
        const QJsonObject away{{"serial", "NOPE1"}, {"model", "Elsewhere"}};
        setSurfaces(QJsonArray{QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"screens", away}},
                               QJsonObject{{"plugin", "ushellnt.menubar"}, {"edge", "top"}, {"screens", away}}});
        QCOMPARE(on("ushellnt.dock"), QStringList{primaryName()});
        QCOMPARE(on("ushellnt.menubar"), QStringList{primaryName()});
        // One of them back on a screen that is there: the other waits again.
        QJsonArray list = surfaces();
        QJsonObject dock = list.at(0).toObject();
        dock["screens"] = QJsonObject{{"name", "right"}};
        list.replace(0, dock);
        setSurfaces(list);
        QCOMPARE(on("ushellnt.dock"), QStringList{"right"});
        QCOMPARE(on("ushellnt.menubar"), QStringList{});
    }

    // "others": the screens no other bar names - the monitor-kept dock's
    // screen is left out.
    void othersSkipKeptMonitors()
    {
        setSurfaces(QJsonArray{
            QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"screens", QJsonObject{{"name", "right"}}}},
            QJsonObject{{"plugin", "ushellnt.menubar"}, {"edge", "top"}, {"screens", "others"}}});
        QCOMPARE(on("ushellnt.menubar"), QStringList{"left"});
    }

    // --- the default layout: the main screen, the others offered once ---

    // The default layout: a bar on top and a dock (the design accepted on
    // 2026-12-19), both on the main screen, with the tray and the clock in
    // them, kept to no screen of their own; and it asks about the others.
    void defaultLayoutOnThePrimaryScreen()
    {
        QFile f(TEST_SOURCE "/core/host/default-layout.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject layout = QJsonDocument::fromJson(f.readAll()).object();
        QVERIFY(layout["offerOtherScreens"].toBool());
        const QJsonArray bars = layout["surfaces"].toArray();
        QCOMPARE(bars.size(), 2);
        QCOMPARE(bars.at(0).toObject()["plugin"].toString(), QString("ushellnt.menubar"));
        QCOMPARE(bars.at(1).toObject()["plugin"].toString(), QString("ushellnt.dock"));
        QStringList plugins;
        for (const QJsonValue &bar : bars) {
            QCOMPARE(bar.toObject()["screens"].toString(), QString("primary"));
            const QJsonObject slotMap = bar.toObject()["sl" "ots"].toObject();
            for (const QString &name : slotMap.keys())
                for (const QJsonValue &v : slotMap[name].toArray()) {
                    plugins.append(v.toObject()["plugin"].toString());
                    QVERIFY(!v.toObject().contains("screens"));
                }
        }
        for (const char *wanted : {"ushellnt.widget.tray", "ushellnt.widget.clock", "ushellnt.widget.apps",
                                   "ushellnt.widget.activeapp", "ushellnt.widget.control"})
            QVERIFY2(plugins.contains(wanted), wanted);
        // Asked only with more than one screen, while the layout asks, and
        // only while a bar is kept to the main screen.
        QVERIFY(!Shell::offersOtherScreens(layout, 1));
        QVERIFY(Shell::offersOtherScreens(layout, 2));
        QJsonObject answered = layout;
        answered.remove("offerOtherScreens");
        QVERIFY(!Shell::offersOtherScreens(answered, 2));
        QJsonObject everywhere = layout;
        QJsonArray list = everywhere["surfaces"].toArray();
        for (int i = 0; i < list.size(); ++i) {
            QJsonObject bar = list.at(i).toObject();
            bar["screens"] = "all";
            list.replace(i, bar);
        }
        everywhere["surfaces"] = list;
        QVERIFY(!Shell::offersOtherScreens(everywhere, 2));
    }

    // The default layout's question on two screens: one notice, never a
    // second; Yes puts the bar on both screens on trial, Back puts it back
    // on the main screen, and the question stays answered.
    void otherScreensYes()
    {
        if (Trial::instance()->active())
            Trial::instance()->keep();
        const QJsonArray before = surfaces();
        auto restore = qScopeGuard([before] {
            if (Trial::instance()->active())
                Trial::instance()->keep();
            setSurfaces(before);
        });
        QSettings welcome(QDir(ShellState::dir()).absoluteFilePath("welcome.ini"), QSettings::IniFormat);
        welcome.remove("otherScreensOffered");
        welcome.sync();
        askAboutOtherScreens();
        QCOMPARE(on("ushellnt.dock"), QStringList{primaryName()});
        QVERIFY(shell()->otherScreensAsked());

        Notices *notices = m_host->notices();
        notices->setTimeout(60000);
        const int offers = m_host->otherScreensOffers();
        m_host->maybeOfferOtherScreens();
        QCOMPARE(m_host->otherScreensOffers(), offers + 1);
        QTRY_VERIFY(notices->isShowing());
        QQuickItem *card = notices->window()->rootObject();
        QVERIFY(card);
        QCOMPARE(card->property("title").toString(), QStringLiteral("Show µShellNT's bars on the other screens too?"));
        QCOMPARE(card->property("actions").toList().size(), 2);
        // Never a second notice, whatever happens next.
        m_host->maybeOfferOtherScreens();
        QCOMPARE(m_host->otherScreensOffers(), offers + 1);
        QVERIFY(QSettings(QDir(ShellState::dir()).absoluteFilePath("welcome.ini"), QSettings::IniFormat)
                    .value("otherScreensOffered").toBool());

        QVERIFY(QMetaObject::invokeMethod(card, "chosen", Q_ARG(QString, QStringLiteral("yes"))));
        QTRY_COMPARE(on("ushellnt.dock"), (QStringList{"left", "right"}));
        QVERIFY(!LayoutEditor::instance()->json().contains("offerOtherScreens"));
        QVERIFY(!shell()->otherScreensAsked());
        QVERIFY(Trial::instance()->active());
        QCOMPARE(Trial::instance()->description(), QString("Bars on every screen"));

        Trial::instance()->revert();
        QTRY_COMPARE(on("ushellnt.dock"), QStringList{primaryName()});
        QVERIFY(!LayoutEditor::instance()->json().contains("offerOtherScreens"));
        QVERIFY(!shell()->otherScreensAsked());
        notices->setTimeout(6000);
    }

    // No: the bar stays on the main screen, nothing is asked again - not
    // by the notice, not by the welcome - even when the screens change.
    void otherScreensNo()
    {
        if (Trial::instance()->active())
            Trial::instance()->keep();
        const QJsonArray before = surfaces();
        auto restore = qScopeGuard([before] { setSurfaces(before); });
        QSettings welcome(QDir(ShellState::dir()).absoluteFilePath("welcome.ini"), QSettings::IniFormat);
        welcome.remove("otherScreensOffered");
        welcome.sync();
        askAboutOtherScreens();
        // The welcome's Start page answers the same way as the notice.
        QCOMPARE(shell()->answerOtherScreens(false), QString());
        QVERIFY(!Trial::instance()->active());
        QVERIFY(!LayoutEditor::instance()->json().contains("offerOtherScreens"));
        QVERIFY(!shell()->otherScreensAsked());
        QCOMPARE(on("ushellnt.dock"), QStringList{primaryName()});

        // Monitors changed (the same path a plugged-in screen takes): the
        // choice holds, no notice.
        const int offers = m_host->otherScreensOffers();
        m_host->resync(QStringLiteral("test: screens changed"));
        QTest::qWait(200);
        m_host->maybeOfferOtherScreens();
        QCOMPARE(m_host->otherScreensOffers(), offers);
        QCOMPARE(on("ushellnt.dock"), QStringList{primaryName()});
    }

    void widgetWantedRules()
    {
        QVERIFY(Surface::widgetWanted("all", true, 2));
        QVERIFY(Surface::widgetWanted("all", false, 2));
        QVERIFY(Surface::widgetWanted("primary", true, 2));
        QVERIFY(!Surface::widgetWanted("primary", false, 2));
        QVERIFY(!Surface::widgetWanted("others", true, 2));
        QVERIFY(Surface::widgetWanted("others", false, 2));
        QVERIFY(Surface::widgetWanted("others", true, 1)); // never on no screen at all
    }

    // A bar on both screens carries the tray and the clock on each; one
    // widget kept to the main screen, then to the others, then back - each
    // one undo step.
    void trayAndClockOnBothScreens()
    {
        setSurfaces(QJsonArray{QJsonObject{
            {"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"screens", "all"},
            {"sl" "ots", QJsonObject{{"end", QJsonArray{
                QJsonObject{{"id", "tray"}, {"plugin", "ushellnt.widget.tray"}, {"size", "2x1"}},
                QJsonObject{{"id", "clock"}, {"plugin", "ushellnt.widget.clock"}, {"size", "1x1"}}}}}}}});
        QCOMPARE(on("ushellnt.dock"), (QStringList{"left", "right"}));
        const QString other = primaryName() == "left" ? QStringLiteral("right") : QStringLiteral("left");
        auto ids = [this](const QString &screenName) {
            QStringList list;
            if (Surface *s = surfaceOn("ushellnt.dock", screenName))
                for (const QVariant &v : s->widgets("end"))
                    list.append(v.toMap()["instanceId"].toString());
            return list;
        };
        QCOMPARE(ids(primaryName()), (QStringList{"tray", "clock"}));
        QCOMPARE(ids(other), (QStringList{"tray", "clock"}));
        QCOMPARE(shell()->widgetScreens("tray"), QString("all"));

        QVERIFY(shell()->setWidgetScreens("tray", "primary"));
        QTest::qWait(100);
        QCOMPARE(shell()->widgetScreens("tray"), QString("primary"));
        QCOMPARE(ids(primaryName()), (QStringList{"tray", "clock"}));
        QCOMPARE(ids(other), QStringList{"clock"});

        QVERIFY(shell()->setWidgetScreens("tray", "others"));
        QTest::qWait(100);
        QCOMPARE(ids(primaryName()), QStringList{"clock"});
        QCOMPARE(ids(other), (QStringList{"tray", "clock"}));

        QVERIFY(!shell()->setWidgetScreens("tray", "somewhere"));
        QVERIFY(!shell()->setWidgetScreens("no-such-widget", "all"));
        QCOMPARE(shell()->widgetScreens("no-such-widget"), QString());

        QVERIFY(LayoutEditor::instance()->undo());
        QTest::qWait(100);
        QCOMPARE(shell()->widgetScreens("tray"), QString("primary"));
        QVERIFY(shell()->setWidgetScreens("tray", "all"));
        QTest::qWait(100);
        // "all" is the default: written as no key at all.
        const QJsonObject tray = surfaces().at(0).toObject()["sl" "ots"].toObject()["end"].toArray().at(0).toObject();
        QVERIFY(!tray.contains("screens"));
        QCOMPARE(ids(other), (QStringList{"tray", "clock"}));
    }

    // --- screens changing while the shell runs ---

    // Windows or Qt moves a bar onto the other screen (a monitor rearranged
    // in Display settings, or its own about to leave): it still belongs to
    // its own screen. Placed back there, and a resync keeps both bars - the
    // same windows, each with its own screen's name - instead of keeping
    // the stray one in place of the other screen's own bar.
    void movedBarKeepsItsScreen()
    {
        setSurfaces(QJsonArray{QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"screens", "all"}}});
        QScreen *left = screenNamed("left");
        QScreen *right = screenNamed("right");
        QVERIFY(left && right);
        QPointer<Surface> own = homeOn("ushellnt.dock", left);
        QPointer<Surface> other = homeOn("ushellnt.dock", right);
        QVERIFY(own && other && own != other);
        QVERIFY(own->appBar());
        QCOMPARE(own->appBar()->screen(), left);

        own->setScreen(right);
        QTest::qWait(50);
        QCOMPARE(own->home(), left); // never changes
        QTRY_VERIFY(left->geometry().contains(own->geometry().center())); // placed back

        m_host->resync("asked");
        QTest::qWait(100);
        QVERIFY(own && other); // neither rebuilt
        QCOMPARE(homes("ushellnt.dock"), (QStringList{"left", "right"}));
        QVERIFY(homeOn("ushellnt.dock", left) == own.data());
        QVERIFY(homeOn("ushellnt.dock", right) == other.data());
        QVERIFY(own->rootObject());
        QCOMPARE(own->rootObject()->property("screenName").toString(), QString("left"));
        QCOMPARE(other->rootObject()->property("screenName").toString(), QString("right"));
        // "Keep on this monitor" names the bar's own monitor.
        QCOMPARE(shell()->surfaceScreens(own)["here"].toString(), QString("left"));
    }

    // Its screen leaving (Host::removeSurfacesOn): the bar is hidden and its
    // edge given back at once. Qt then moves the window to the main screen -
    // it must not show there or take that screen's edge a second time. A
    // resync takes it away and builds the screen's bar again.
    void retiredBarStaysAway()
    {
        QScreen *left = screenNamed("left");
        QScreen *right = screenNamed("right");
        QPointer<Surface> own = homeOn("ushellnt.dock", left);
        QVERIFY(own && own->appBar());
        QTRY_VERIFY(own->appBar()->placedNow());

        own->retire();
        QVERIFY(own->retired());
        QVERIFY(!own->isVisible());
        QVERIFY(!own->appBar()->placedNow());

        own->setScreen(right); // what Qt does with what is left on a screen that left
        QTest::qWait(50);
        QVERIFY(!own->isVisible());
        QVERIFY(!own->appBar()->placedNow());
        own->resync(); // a wake or a display change on its way meanwhile
        QVERIFY(!own->isVisible());
        QVERIFY(!own->appBar()->placedNow());
        own->setHidden(true);
        own->setHidden(false); // a mode ending
        QVERIFY(!own->isVisible());

        m_host->resync("asked");
        QTRY_VERIFY(!own);
        Surface *again = homeOn("ushellnt.dock", left);
        QVERIFY(again);
        QVERIFY(!again->retired());
        QTRY_VERIFY(again->isVisible());
        QCOMPARE(homes("ushellnt.dock"), (QStringList{"left", "right"}));
    }

    // The mode's pill sits in the main screen's corner, and is put there
    // again whenever the screens change (a projector plugged in for the
    // presentation).
    void modePillOnTheMainScreen()
    {
        auto pill = []() -> QQuickView * {
            for (QWindow *w : QGuiApplication::topLevelWindows())
                if (auto *v = qobject_cast<QQuickView *>(w); v && v->source().toString().endsWith("ModePill.qml"))
                    return v;
            return nullptr;
        };
        m_host->showModePill(true);
        QQuickView *view = pill();
        QVERIFY(view);
        QScreen *primary = QGuiApplication::primaryScreen();
        QCOMPARE(view->screen(), primary);
        QVERIFY(primary->availableGeometry().contains(view->position()));
        view->setPosition(-5000, -5000); // left where a screen that went away was
        m_host->resync("asked");
        QTest::qWait(50);
        QVERIFY(primary->availableGeometry().contains(view->position()));
        m_host->showModePill(false);
        QVERIFY(!pill());
    }

    // --- Popover kept to its monitor: a card taller than the room scrolls ---

    // A 400 x 40 "bar" at the bottom of "left" with a widget and a tall
    // built-when-wanted card of `rows` buttons, each 40 px at text size 1.
    QQuickWindow *popoverScene(int rows)
    {
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        component.setData(QByteArray(
            "import QtQuick\n"
            "import QtQuick.Controls\n"
            "import UShellNT.Theme\n"
            "Window {\n"
            "    id: win\n"
            "    property int rows: ") + QByteArray::number(rows) + QByteArray("\n"
            "    x: 100; y: 1040; width: 400; height: 40\n"
            "    flags: Qt.FramelessWindowHint\n"
            "    visible: true\n"
            "    Rectangle { objectName: \"other\"; width: 40; height: 40 }\n"
            "    Rectangle { id: anchor; objectName: \"anchor\"; x: 180; width: 40; height: 40 }\n"
            "    Popover {\n"
            "        objectName: \"tallPopover\"\n"
            "        prewarmAfter: 0\n"
            "        content: Component {\n"
            "            Column {\n"
            "                Repeater {\n"
            "                    model: win.rows\n"
            "                    delegate: Button {\n"
            "                        objectName: \"row\" + index\n"
            "                        text: \"Row \" + index\n"
            "                        width: 200\n"
            "                        height: Math.round(40 * Theme.textScale)\n"
            "                        activeFocusOnTab: true\n"
            "                    }\n"
            "                }\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "}\n"),
            QUrl(QStringLiteral("qrc:/tst_monitors/PopoverScene.qml")));
        QObject *made = component.create();
        if (!made)
            qWarning() << component.errors();
        auto *window = qobject_cast<QQuickWindow *>(made);
        if (!window)
            delete made;
        return window;
    }
    static QQuickItem *named(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        const QList<QQuickItem *> children = root->childItems();
        for (QQuickItem *child : children)
            if (QQuickItem *found = named(child, name))
                return found;
        return nullptr;
    }
    // The room above the widget on its monitor (Popover.place: the free
    // area less the 8 px margin, up to the widget less the 6 px gap).
    static double roomAbove(QQuickItem *anchor)
    {
        const QPointF at = anchor->mapToGlobal(QPointF(0, 0));
        QScreen *screen = QGuiApplication::screenAt(anchor->mapToGlobal(QPointF(20, 20)).toPoint());
        const QRect area = screen ? screen->availableGeometry() : QRect();
        return at.y() - 6 - (area.top() + 8);
    }
    static bool openNear(QObject *pop, QQuickItem *anchor, bool fromKeyboard)
    {
        return QMetaObject::invokeMethod(pop, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(anchor)),
                                         Q_ARG(QVariant, fromKeyboard ? QVariant(true) : QVariant()));
    }

    void popoverKeptToItsRoom()
    {
        std::unique_ptr<QQuickWindow> window(popoverScene(40));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("tallPopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QCOMPARE(QGuiApplication::screenAt(anchor->mapToGlobal(QPointF(20, 20)).toPoint())->name(), QString("left"));

        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        // 40 rows of 40 px: taller than the room above the widget - kept to
        // it, and the card scrolls.
        const double room = roomAbove(anchor);
        QVERIFY(pop->property("naturalHeight").toDouble() > room); // implicitHeight is kept to the room
        QVERIFY2(pop->property("height").toDouble() <= room + 0.5,
                 qPrintable(QStringLiteral("height %1, room %2").arg(pop->property("height").toDouble()).arg(room)));
        QVERIFY(pop->property("scrolls").toBool());
        QCOMPARE(pop->property("screenName").toString(), QString("left"));
        auto *scroller = pop->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        QCOMPARE(scroller->objectName(), QString("popoverScroller"));
        QVERIFY(scroller->property("contentHeight").toDouble() > scroller->height());
        QCOMPARE(scroller->property("contentY").toDouble(), 0.0);
        // Wholly in the monitor's free area, above the widget.
        QQuickItem *row0 = named(scroller, QStringLiteral("row0"));
        QVERIFY(row0);
        const QRect area = QGuiApplication::screenAt(anchor->mapToGlobal(QPointF(20, 20)).toPoint())->availableGeometry();
        const QPointF top = scroller->mapToGlobal(QPointF(0, 0));
        QVERIFY(top.y() >= area.top());
        QVERIFY(top.y() + scroller->height() <= anchor->mapToGlobal(QPointF(0, 0)).y());
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void popoverKeyboardScrolls()
    {
        std::unique_ptr<QQuickWindow> window(popoverScene(40));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("tallPopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, true));
        QTRY_VERIFY(pop->property("opened").toBool());
        auto *scroller = pop->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        QQuickItem *row0 = named(scroller, QStringLiteral("row0"));
        QQuickItem *last = named(scroller, QStringLiteral("row39"));
        QVERIFY(row0 && last);
        QTRY_VERIFY(row0->hasActiveFocus()); // the keyboard in the card, at its top
        QCOMPARE(scroller->property("contentY").toDouble(), 0.0);

        // The keyboard on the last row: scrolled into view.
        last->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(last->hasActiveFocus());
        QTRY_VERIFY(scroller->property("contentY").toDouble() > 0);
        const double y = last->mapToItem(scroller, QPointF(0, 0)).y();
        QVERIFY2(y >= 0 && y + last->height() <= scroller->height() + 0.5,
                 qPrintable(QStringLiteral("row at %1 in %2").arg(y).arg(scroller->height())));

        // PageUp and PageDown page through it.
        const double bottom = scroller->property("contentY").toDouble();
        QTest::keyClick(last->window(), Qt::Key_PageUp);
        QTRY_VERIFY(scroller->property("contentY").toDouble() < bottom);
        const double paged = scroller->property("contentY").toDouble();
        QTest::keyClick(last->window(), Qt::Key_PageDown);
        QTRY_VERIFY(scroller->property("contentY").toDouble() > paged);
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void popoverFollowsTheTextSize()
    {
        Theme *theme = Theme::instance();
        const Theme::SystemPrefs before = theme->systemPrefs();
        auto restore = qScopeGuard([&] { theme->setSystemPrefs(before); });
        Theme::SystemPrefs one = before;
        one.textScale = 1.0;
        theme->setSystemPrefs(one);

        // 14 rows: 560 px fits the room at text size 1, 1120 px at 2 does not.
        std::unique_ptr<QQuickWindow> window(popoverScene(14));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("tallPopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        const double room = roomAbove(anchor);
        QVERIFY(room > 600 && room < 1100);
        QVERIFY(!pop->property("scrolls").toBool());
        QCOMPARE(pop->property("height").toDouble(), pop->property("implicitHeight").toDouble());

        Theme::SystemPrefs two = before;
        two.textScale = 2.0;
        theme->setSystemPrefs(two);
        QCOMPARE(theme->textScale(), 2.0);
        // Grown, then kept to the room again and placed above the widget.
        QTRY_VERIFY(pop->property("naturalHeight").toDouble() > room); // implicitHeight is kept to the room
        QTRY_VERIFY(pop->property("scrolls").toBool());
        QVERIFY(pop->property("height").toDouble() <= room + 0.5);
        auto *scroller = pop->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        QTRY_VERIFY(scroller->mapToGlobal(QPointF(0, scroller->height())).y() <= anchor->mapToGlobal(QPointF(0, 0)).y());
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    // A card that becomes lower while it opens (a form whose words take
    // their lines a frame later) stands by its widget, not where its first
    // height put it.
    void popoverLowerWhileOpening()
    {
        std::unique_ptr<QQuickWindow> window(popoverScene(12));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("tallPopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, false));
        QVERIFY(pop->property("visible").toBool());
        QVERIFY(window->setProperty("rows", 4));
        QTRY_VERIFY(pop->property("opened").toBool());
        const double gap = pop->property("gap").toDouble();
        QTRY_COMPARE(qRound(pop->property("y").toDouble() + pop->property("height").toDouble() + gap), qRound(anchor->y()));
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void popoverClosesWithItsScreen()
    {
        std::unique_ptr<QQuickWindow> window(popoverScene(40));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("tallPopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QQuickItem *other = named(window->contentItem(), QStringLiteral("other"));
        QVERIFY(pop && anchor && other);
        other->forceActiveFocus();
        QVERIFY(!anchor->hasFocus());
        QVERIFY(openNear(pop, anchor, true));
        QTRY_VERIFY(pop->property("opened").toBool());

        // Its monitor still there (by name): stays open.
        QVariantMap left;
        left.insert(QStringLiteral("name"), QStringLiteral("left"));
        QVERIFY(QMetaObject::invokeMethod(pop, "keepToScreens", Q_ARG(QVariant, QVariantList{left})));
        QTest::qWait(400);
        QVERIFY(pop->property("opened").toBool());

        // Gone: closed calmly, the keyboard back on the widget it came from.
        QVariantMap right;
        right.insert(QStringLiteral("name"), QStringLiteral("right"));
        QVERIFY(QMetaObject::invokeMethod(pop, "keepToScreens", Q_ARG(QVariant, QVariantList{right})));
        QTRY_VERIFY(!pop->property("visible").toBool());
        QTRY_VERIFY(anchor->hasFocus());
        QVERIFY(!other->hasFocus());
        QVERIFY(!pop->property("followedScreen").value<QObject *>());
    }

    // A "bar" window at `bar` on "left" with a 40 x 40 widget at `at` in it
    // and a tall built-when-wanted card of `rows` 40 px buttons; `made`
    // counts how many cards were built.
    QQuickWindow *edgeScene(QRect bar, QPoint at, int rows)
    {
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        const QByteArray n = QByteArray::number(rows);
        component.setData(QByteArray(
            "import QtQuick\n"
            "import QtQuick.Controls\n"
            "import UShellNT.Theme\n"
            "Window {\n"
            "    id: win\n"
            "    property int made: 0\n"
            "    x: ") + QByteArray::number(bar.x()) + "; y: " + QByteArray::number(bar.y())
            + "; width: " + QByteArray::number(bar.width()) + "; height: " + QByteArray::number(bar.height()) + QByteArray("\n"
            "    flags: Qt.FramelessWindowHint\n"
            "    visible: true\n"
            "    Rectangle { id: anchor; objectName: \"anchor\"; x: ") + QByteArray::number(at.x())
            + "; y: " + QByteArray::number(at.y()) + QByteArray("; width: 40; height: 40 }\n"
            "    Popover {\n"
            "        objectName: \"edgePopover\"\n"
            "        prewarmAfter: 0\n"
            "        content: Component {\n"
            "            Column {\n"
            "                Component.onCompleted: win.made += 1\n"
            "                Repeater {\n"
            "                    model: ") + n + QByteArray("\n"
            "                    delegate: Button { text: \"Row \" + index; width: 200; height: 40 }\n"
            "                }\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "}\n"),
            QUrl(QStringLiteral("qrc:/tst_monitors/EdgeScene.qml")));
        QObject *made = component.create();
        if (!made)
            qWarning() << component.errors();
        auto *window = qobject_cast<QQuickWindow *>(made);
        if (!window)
            delete made;
        return window;
    }
    static QRect leftArea()
    {
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == QLatin1String("left"))
                return s->availableGeometry();
        return QRect();
    }

    // Bars that keep their room free: the monitor's area ends at the bar,
    // and the card is 6 px off it - not the 8 px it keeps from the edges of
    // the screen, which won there (seen in the installed package).
    void popoverSixOffItsBar()
    {
        const QRect area = leftArea();
        for (const bool top : {true, false}) {
            // The bar just outside the area, its widget 3 px from the area.
            const QRect bar(100, top ? area.top() - 40 : area.bottom() + 1, 400, 40);
            std::unique_ptr<QQuickWindow> window(edgeScene(bar, QPoint(180, top ? -3 : 3), 3));
            QVERIFY(window);
            QTRY_VERIFY(window->isExposed());
            QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("edgePopover"));
            QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
            QVERIFY(pop && anchor);
            QVERIFY(openNear(pop, anchor, false));
            QTRY_VERIFY(pop->property("opened").toBool());
            QCOMPARE(pop->property("edge").toString(), top ? QString("top") : QString("bottom"));
            auto *card = pop->property("background").value<QQuickItem *>();
            QVERIFY(card);
            const auto gap = [&] {
                const double y = card->mapToGlobal(QPointF(0, 0)).y();
                return top ? y - area.top() : area.bottom() + 1 - (y + card->height());
            };
            QTRY_VERIFY2(qAbs(gap() - 6) <= 0.5, qPrintable(QStringLiteral("%1 px off the %2 bar").arg(gap()).arg(top ? "top" : "bottom")));
            QMetaObject::invokeMethod(pop, "close");
            QTRY_VERIFY(!pop->property("visible").toBool());
        }
    }

    // A menu bar at the top: the card opens below the widget, kept to the
    // room between it and the bottom of the monitor, and scrolls.
    void popoverOnATopBar()
    {
        std::unique_ptr<QQuickWindow> window(edgeScene(QRect(100, 0, 400, 40), QPoint(180, 0), 40));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("edgePopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QCOMPARE(pop->property("edge").toString(), QString("top"));
        const QRect area = leftArea();
        const double below = anchor->mapToGlobal(QPointF(0, anchor->height())).y() + 6;
        const double room = area.bottom() + 1 - 8 - below;
        QVERIFY(pop->property("height").toDouble() <= room + 0.5);
        QVERIFY(pop->property("scrolls").toBool());
        auto *scroller = pop->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        const QPointF top = scroller->mapToGlobal(QPointF(0, 0));
        QVERIFY2(top.y() >= anchor->mapToGlobal(QPointF(0, anchor->height())).y(),
                 qPrintable(QStringLiteral("card at %1, widget ends at %2").arg(top.y())
                                .arg(anchor->mapToGlobal(QPointF(0, anchor->height())).y())));
        QVERIFY(top.y() + scroller->height() <= area.bottom() + 1);
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    // A vertical bar on the left edge: the card opens to the right of the
    // widget, kept to the monitor's height, and scrolls.
    void popoverOnALeftBar()
    {
        std::unique_ptr<QQuickWindow> window(edgeScene(QRect(0, 200, 40, 600), QPoint(0, 280), 40));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("edgePopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QCOMPARE(pop->property("edge").toString(), QString("left"));
        const QRect area = leftArea();
        QVERIFY(pop->property("height").toDouble() <= area.height() - 16 + 0.5);
        QVERIFY(pop->property("scrolls").toBool());
        auto *scroller = pop->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller);
        const QPointF top = scroller->mapToGlobal(QPointF(0, 0));
        QVERIFY2(top.x() >= anchor->mapToGlobal(QPointF(anchor->width(), 0)).x(),
                 qPrintable(QStringLiteral("card at x %1").arg(top.x())));
        QVERIFY(top.y() >= area.top());
        QVERIFY(top.y() + scroller->height() <= area.bottom() + 1);
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    // Opened while its background build (prewarm) is still going: one card,
    // finished at once, never a second one.
    void openingDuringPrewarmMakesOneCard()
    {
        std::unique_ptr<QQuickWindow> window(edgeScene(QRect(100, 1040, 400, 40), QPoint(180, 0), 30));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("edgePopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QCOMPARE(window->property("made").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(pop, "prewarm"));
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QVERIFY(pop->property("madeItem").value<QQuickItem *>());
        QCOMPARE(window->property("made").toInt(), 1);
        QTest::qWait(300);
        QCOMPARE(window->property("made").toInt(), 1);
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QCOMPARE(window->property("made").toInt(), 1); // kept, not built again
    }

    // Its widget taken away while open: closed, letting go of its monitor;
    // the whole bar destroyed while it is open: no script errors after.
    void popoverGoneWithItsBar()
    {
        // A script error from the popover (a timer or a screen signal reaching
        // it after it is gone) fails the test.
        QTest::failOnWarning(QRegularExpression(QStringLiteral("TypeError|ReferenceError|Cannot read property")));

        std::unique_ptr<QQuickWindow> window(edgeScene(QRect(100, 1040, 400, 40), QPoint(180, 0), 30));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("edgePopover"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor, false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QVERIFY(pop->property("followedScreen").value<QObject *>());
        delete anchor;
        QTRY_VERIFY(!pop->property("visible").toBool());
        QVERIFY(!pop->property("followedScreen").value<QObject *>());

        // Open again near the window's own content, then the bar goes.
        QVERIFY(openNear(pop, window->contentItem(), false));
        QTRY_VERIFY(pop->property("opened").toBool());
        QPointer<QObject> watched(pop);
        window.reset();
        QTRY_VERIFY(watched.isNull());
        QTest::qWait(400); // past the popover's 250 ms placing timer
    }

    // --- The windows that show themselves follow their screen ---

    // The rule itself: a spot of the free area, kept inside a small one.
    void screenPlaceSpots()
    {
        const QRect area(100, 50, 1000, 600);
        QCOMPARE(ScreenPlace::position(area, QSize(200, 40), ScreenPlace::Spot::TopCenter, 24), QPoint(500, 74));
        QCOMPARE(ScreenPlace::position(area, QSize(200, 40), ScreenPlace::Spot::BottomCenter, 24), QPoint(500, 586));
        QCOMPARE(ScreenPlace::position(area, QSize(200, 40), ScreenPlace::Spot::TopRight, 16), QPoint(884, 66));
        // Bigger than the room: the top-left corner stays on the screen.
        QCOMPARE(ScreenPlace::position(area, QSize(1200, 700), ScreenPlace::Spot::TopRight, 16), QPoint(100, 50));
    }

    // A notice showing on "right" goes to that screen's corner again when
    // the screen changes, and to the main screen's corner when it leaves -
    // without taking the keyboard.
    void noticeFollowsItsScreen()
    {
        Notices *notices = m_host->notices();
        QVERIFY(notices);
        notices->setTimeout(20000);
        auto restore = qScopeGuard([notices] {
            ScreenPlace::setAreaForTests({});
            ScreenPlace::screensSettled();
            if (notices->window())
                notices->window()->hide();
            notices->setTimeout(6000);
        });
        notices->post(QStringLiteral("Followed"), QStringLiteral("the corner of its screen"));
        QTRY_VERIFY(notices->isShowing());
        QQuickView *view = notices->window();
        QVERIFY(view && notices->follower());
        // Never the keyboard: asked of the window system by the flag (and on
        // Windows by NoActivate). The offscreen platform of Qt 6.8 still
        // hands a shown window the focus, through a queued event that came
        // after this point (VM run 24: "from none to the notice"), so the
        // focus is taken once that has settled; what is tested below is that
        // following its screen never moves the keyboard.
        QVERIFY(view->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QTest::qWait(100);
        QWindow *focusBefore = QGuiApplication::focusWindow();

        QScreen *right = screenNamed("right");
        QVERIFY(right);
        view->setScreen(right);
        view->setPosition(right->geometry().left() + 5, right->geometry().bottom() - 100); // where Windows left it
        // The free area of "right" smaller (a bar reserved its top): placed again there.
        const QRect smaller = right->availableGeometry().adjusted(0, 40, 0, 0);
        ScreenPlace::setAreaForTests([right, smaller](QScreen *s) { return s == right ? smaller : QRect(); });
        ScreenPlace::screensSettled();
        const QPoint onRight = ScreenPlace::position(smaller, view->size(), ScreenPlace::Spot::TopRight, 16);
        QTRY_COMPARE(view->position(), onRight);
        // Screens and windows by name in a failure (VM run 23 said only
        // "Compared QObject pointers are not the same").
        const auto screenName = [](QScreen *s) { return s ? s->name() : QStringLiteral("none"); };
        const auto windowName = [](QWindow *w) {
            return w ? QStringLiteral("%1 \"%2\"").arg(QString::fromLatin1(w->metaObject()->className()), w->title())
                     : QStringLiteral("none");
        };
        QVERIFY2(view->screen() == right, qPrintable("on " + screenName(view->screen()) + ", not on right"));
        QVERIFY(notices->isShowing());

        // "right" unplugged while it shows: the main screen's corner.
        notices->follower()->screenGone(right);
        QScreen *primary = QGuiApplication::primaryScreen();
        QVERIFY(primary != right);
        const QPoint onPrimary
            = ScreenPlace::position(ScreenPlace::area(primary), view->size(), ScreenPlace::Spot::TopRight, 16);
        QTRY_VERIFY2(view->screen() == primary,
                     qPrintable("on " + screenName(view->screen()) + ", not on the main screen " + screenName(primary)));
        QTRY_COMPARE(view->position(), onPrimary);
        QVERIFY(notices->isShowing());
        QVERIFY2(QGuiApplication::focusWindow() == focusBefore,
                 qPrintable("the keyboard went from " + windowName(focusBefore) + " to "
                            + windowName(QGuiApplication::focusWindow())));
    }

    // The OSD at the bottom follows the free area when a bar reserves the
    // bottom edge while it shows; its screen leaving takes it away.
    void osdFollowsTheFreeArea()
    {
        Osd *osd = m_host->osd();
        QVERIFY(osd);
        osd->setPlace(QStringLiteral("bottom"));
        osd->setTimeout(20000);
        auto restore = qScopeGuard([osd] {
            ScreenPlace::setAreaForTests({});
            ScreenPlace::screensSettled();
            if (osd->prepared())
                osd->window()->hide();
            osd->setTimeout(1500);
            osd->setPlace(QString());
        });
        QVERIFY(QMetaObject::invokeMethod(osd, "show", Q_ARG(QString, QStringLiteral("volume")), Q_ARG(double, 0.5),
                                          Q_ARG(bool, false), Q_ARG(QString, QString())));
        QTRY_VERIFY(osd->isShowing());
        QQuickView *view = osd->window();
        QVERIFY(view && osd->follower());
        QScreen *screen = view->screen();
        QVERIFY(screen);
        const QRect full = ScreenPlace::area(screen);
        QVERIFY(view->position().y() + view->height() <= full.top() + full.height());
        QWindow *focusBefore = QGuiApplication::focusWindow();

        // A 48 px bar reserved the bottom edge.
        const QRect reserved = full.adjusted(0, 0, 0, -48);
        ScreenPlace::setAreaForTests([screen, reserved](QScreen *s) { return s == screen ? reserved : QRect(); });
        ScreenPlace::screensSettled();
        const QPoint expected = ScreenPlace::position(reserved, view->size(), ScreenPlace::Spot::BottomCenter,
                                                      qMax(24, reserved.height() / 12));
        QTRY_COMPARE(view->position(), expected);
        QVERIFY(view->position().y() + view->height() <= reserved.top() + reserved.height());
        QVERIFY(osd->follower()->placed() > 0);
        QCOMPARE(QGuiApplication::focusWindow(), focusBefore);

        // Its screen left: it says something only for a moment, so it goes.
        osd->follower()->screenGone(screen);
        QTRY_VERIFY(!osd->isShowing());
        QCOMPARE(QGuiApplication::focusWindow(), focusBefore);
    }
};

QTEST_MAIN(TestMonitors)
#include "tst_monitors.moc"
