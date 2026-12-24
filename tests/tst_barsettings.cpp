// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The bars' settings people otherwise patch their taskbar for: the dock's
// and the menu bar's height and icon size, icons magnified under the
// pointer, the mouse wheel anywhere on a bar turning the volume (the mock's,
// never the real one), the taskbar's labels; and the settings page built
// from a manifest (Shell.surfaceSettings / widgetSettings), each change one
// undo step, the bar changed in place, no rebuild; "Tweaks" at the top of
// the card (the bar's and its widgets' most wanted settings, refused while
// locked; the apps at the start, the Start button hidden); the Glass slider under
// it: the bars follow a drag, letting go saves "glassTint" as one undo step,
// and the least tint the theme keeps is shown. Windows' text size
// (USHELLNT_TEXT_SCALE here): the card's text and the bar's clock grow, the
// bar grows to hold it (kept to 1.5), "Follow Windows text size" turns it off.

#include "host.h"
#include "testtime.h"
#include "layouteditor.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QScopeGuard>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

#include <functional>
#include <memory>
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

class TestBarSettings : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
    void start(const QByteArray &surface)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ " + surface + " ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    // A dock on the left screen with the apps and, at its end, `end`.
    void startDock(const QByteArray &settings, const QByteArray &end = "")
    {
        start("{ \"plugin\": \"ushellnt.dock\", \"settings\": " + settings + ", \"sl" "ots\": {"
              " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"id\": \"apps\" } ],"
              " \"end\": [ " + end + " ] } }");
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    QQuickItem *named(const QString &name, QQuickItem *in = nullptr)
    {
        return find(in ? in : left()->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; });
    }
    QQuickItem *widgetWith(const char *property)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) { return i->property(property).isValid(); });
    }
    QPointF centre(QQuickItem *item) { return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)); }
    void wheel(QPointF at, int notches)
    {
        QWheelEvent e(at, left()->mapToGlobal(at), QPoint(), QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(left(), &e);
    }
    // A setting's field on a settings page, by key.
    static QVariantMap field(const QVariantList &page, const QString &key)
    {
        for (const QVariant &f : page)
            if (f.toMap().value("key").toString() == key)
                return f.toMap();
        return {};
    }
    QJsonObject dockSettings()
    {
        return LayoutEditor::instance()->json().value("surfaces").toArray().at(0).toObject().value("settings").toObject();
    }
    int thickness() { return left()->rootObject()->property("thickness").toInt(); }
    // A property of the apps widget, found anew each time: a layout change
    // can give its slot new widgets.
    QVariant appsValue(const char *property)
    {
        QQuickItem *apps = widgetWith("taskbarStyle");
        if (!apps)
            return {};
        QVariant v = apps->property(property);
        if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Float)
            return v.toDouble();
        return v.typeId() == QMetaType::Bool ? v : QVariant(v.toInt());
    }
    // A card opened from the bar's menu: its "Tweaks" form.
    QQuickItem *openTweaks()
    {
        QQuickItem *controls = named("editControls");
        if (!controls)
            return nullptr;
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        if (!card)
            return nullptr;
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        if (!QTest::qWaitFor([&] { return card->property("opened").toBool(); }, TestTime::ms(5000)))
            return nullptr;
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QQuickItem *tweaks = content ? named("tweaks", content) : nullptr;
        if (!tweaks || !QTest::qWaitFor([&] { return tweaks->isVisible(); }, TestTime::ms(5000)))
            return nullptr;
        return tweaks;
    }
    static int pixelSize(QQuickItem *text) { return text ? text->property("font").value<QFont>().pixelSize() : -1; }

private slots:
    void initTestCase()
    {
        QLocale::setDefault(QLocale(QLocale::English));
        // The sizes compared here are the theme's: Windows' own text size
        // (a machine set to 125 %) stays out of them.
        qputenv("USHELLNT_TEXT_SCALE", "1");
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // The page lists the manifest's settings in its order, with the values
    // in effect and the defaults filled in.
    void pageFromTheManifest()
    {
        startDock("{ \"size\": \"l\" }");
        const QVariantList page = shell()->surfaceSettings(left());
        QStringList keys;
        for (const QVariant &f : page)
            keys << f.toMap().value("key").toString();
        QCOMPARE(keys, QStringList({"magnification", "magnifyAmount", "size", "height", "iconSize", "style", "appsAt",
                                    "tint", "wheelVolume", "wheelStep"}));
        QCOMPARE(field(page, "height")["tweak"].toBool(), true);
        QCOMPARE(field(page, "size")["tweak"].toBool(), false);
        const QVariantMap size = field(page, "size");
        QCOMPARE(size["type"].toString(), "enum");
        QCOMPARE(size["value"].toString(), "l");
        QCOMPARE(size["default"].toString(), "m");
        QCOMPARE(size["options"].toList().size(), 3);
        const QVariantMap height = field(page, "height");
        QCOMPARE(height["title"].toString(), "Exact height in pixels (0: by Size)");
        QCOMPARE(height["value"].toInt(), 0);
        QCOMPARE(height["minimum"].toInt(), 0);
        QCOMPARE(height["maximum"].toInt(), 128);
        QCOMPARE(field(page, "wheelVolume")["value"].toBool(), false);

        // A widget's page: the apps' labels (the icons-only taskbar) among them.
        const QVariantList apps = shell()->widgetSettings("apps");
        QCOMPARE(field(apps, "labels")["type"].toString(), "boolean");
        QCOMPARE(field(apps, "labels")["value"].toBool(), true);
        QVERIFY(shell()->widgetSettings("nobody").isEmpty());
    }

    // Values are checked against the manifest; each change is one undo step;
    // null gives the default back.
    void valuesChecked()
    {
        startDock("{}");
        QVERIFY(shell()->setSurfaceSetting(left(), "height", 500));
        QCOMPARE(dockSettings().value("height").toInt(), 128); // kept to the maximum
        QVERIFY(!shell()->setSurfaceSetting(left(), "height", 128)); // nothing changed
        QVERIFY(!shell()->setSurfaceSetting(left(), "size", "xl"));
        QVERIFY(!shell()->setSurfaceSetting(left(), "magnification", "yes"));
        QVERIFY(!shell()->setSurfaceSetting(left(), "nothing", 1));
        QVERIFY(shell()->setSurfaceSetting(left(), "size", "s"));
        QCOMPARE(dockSettings().value("size").toString(), "s");

        QVERIFY(shell()->undo());
        QVERIFY(!dockSettings().contains("size"));
        QCOMPARE(dockSettings().value("height").toInt(), 128);
        QVERIFY(shell()->setSurfaceSetting(left(), "height", QVariant()));
        QVERIFY(!dockSettings().contains("height"));

        QVERIFY(shell()->setWidgetSetting("apps", "labels", false));
        QVERIFY(!shell()->setWidgetSetting("apps", "style", "nope"));
        QVERIFY(!shell()->setWidgetSetting("nobody", "labels", false));
        QTRY_COMPARE(appsValue("labels"), QVariant(false));
    }

    // Height and icon size: the bar changes in place (the same window) and
    // reserves its new thickness; icons larger than the shelf make it grow;
    // an exact height keeps them within it.
    void heightAndIconSizeInPlace()
    {
        startDock("{}");
        QPointer<Surface> dock = left();
        QQuickItem *root = dock->rootObject();
        QTRY_COMPARE(thickness(), 56 + 12);

        QVERIFY(shell()->setSurfaceSetting(dock, "height", 90));
        QTRY_COMPARE(thickness(), 90 + 12);
        QVERIFY(dock);
        QCOMPARE(left()->rootObject(), root); // not built again

        QVERIFY(shell()->setSurfaceSetting(dock, "height", QVariant()));
        QVERIFY(shell()->setSurfaceSetting(dock, "iconSize", 64));
        QTRY_COMPARE(thickness(), 64 + 16 + 12);
        QTRY_COMPARE(appsValue("iconSize"), QVariant(64));
        QTRY_VERIFY(named("app:app.a") && named("app:app.a")->implicitHeight() == 64 + 10);

        QVERIFY(shell()->setSurfaceSetting(dock, "height", 40));
        QTRY_COMPARE(thickness(), 40 + 12);
        QTRY_COMPARE(appsValue("iconSize"), QVariant(40 - 12));
        QCOMPARE(left()->rootObject(), root);
    }

    // The dock's window is its strip and, past it towards the middle of the
    // screen, the room its icons grow into (1.4x by default): only the
    // strip takes clicks until the pointer is on the shelf. A dock that
    // hides itself gets no room (its icons grow within its height).
    void dockGrowsOverTheDesktop()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing magnifies");
        startDock("{}");
        QQuickItem *root = left()->rootObject();
        QVERIFY(root);
        QTRY_VERIFY(root->property("overhangGranted").toInt() > 0);
        const int thickness = root->property("thickness").toInt();
        const int over = root->property("overhangGranted").toInt();
        QCOMPARE(root->property("overhang").toInt(), over);
        QTRY_COMPARE(left()->height(), thickness + over);
        const QRegion strip(0, over, left()->width(), thickness);
        QTRY_COMPARE(left()->mask(), strip);
        QTRY_VERIFY(qAbs(appsValue("magnify").toDouble() - 1.4) < 0.01);

        // On the shelf: the whole window; off it, the strip again.
        QTest::mouseMove(left(), QPoint(left()->width() / 2, over + thickness / 2 + 1));
        QTest::qWait(50);
        QTest::mouseMove(left(), QPoint(left()->width() / 2, over + thickness / 2));
        QTRY_VERIFY(left()->mask().isEmpty());
        QTest::mouseMove(left(), QPoint(2, 2));
        QTRY_COMPARE(left()->mask(), strip);

        // Hiding itself: no room past its strip.
        QVERIFY(shell()->setTweak(left(), "surface/autoHide", true));
        QTRY_COMPARE(root->property("overhangGranted").toInt(), 0);
        QTRY_COMPARE(left()->height(), thickness);
        QVERIFY(appsValue("magnify").toDouble() < 1.5);
    }
    // Magnify: the icon under the pointer grows most, its neighbours less,
    // away from the edge; the buttons keep their sizes; off, or with the
    // taskbar style, nothing grows.
    void magnifyUnderThePointer()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing magnifies");
        // Windows from both screens: app.a's two and app.b's one.
        start("{ \"plugin\": \"ushellnt.dock\", \"settings\": { \"magnifyAmount\": 150 }, \"sl" "ots\": {"
              " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"settings\": { \"screens\": \"all\" } } ] } }");
        QQuickItem *apps = widgetWith("taskbarStyle");
        QVERIFY(apps);
        // The buttons come with the windows/1 list, after the services answer.
        QTRY_VERIFY(named("app:app.a") && named("app:app.b") && named("app:app.a")->width() > 0);
        const qreal magnify = apps->property("magnify").toReal();
        QVERIFY(magnify > 1);
        QVERIFY(magnify <= 1.5); // the dock's 150 %
        // The buttons are a Repeater over a list: windows/1 answering again
        // (the second screen's windows, a title) makes them all anew, and a
        // button found before is gone - VM run 29 crashed in centre() on
        // one (Control Flow Guard, freed item). Found again for each look.
        const auto button = [this](const char *app) { return named(QString::fromLatin1(app)); };
        const auto faceOf = [&](const char *app) -> QQuickItem * {
            QQuickItem *b = button(app);
            return b ? named("face", b) : nullptr;
        };
        const auto scaleOf = [&](const char *app) {
            QQuickItem *face = faceOf(app);
            return face ? face->scale() : -1.0;
        };
        const auto pointAt = [&](const char *app) {
            QQuickItem *b = button(app);
            return b ? centre(b).toPoint() : QPoint(-1, -1);
        };
        QVERIFY(faceOf("app:app.a") && faceOf("app:app.b"));
        QCOMPARE(faceOf("app:app.a")->property("transformOrigin").toInt(), int(QQuickItem::Bottom));
        const qreal width = button("app:app.a")->width();

        // Into the window, then a pixel on: the first move into a window may
        // only enter it (VM run 28: magnifying, but the hover handler's point
        // still elsewhere - "grown 1"), and the point follows a move (as in
        // tst_eyecandy's magnifyByTheDocksAmount).
        QTest::mouseMove(left(), pointAt("app:app.a") + QPoint(1, 0));
        QTest::qWait(50);
        QTest::mouseMove(left(), pointAt("app:app.a"));
        // What the widget made of the pointer, named in a failure (VM run 19
        // failed here with nothing to go on).
        const auto state = [&] {
            QQuickItem *a = button("app:app.a");
            const QPoint at = pointAt("app:app.a");
            return QString("scale %1, grown %2, magnifying %3, at %4,%5 in a %6x%7 window at %8,%9")
                .arg(scaleOf("app:app.a"))
                .arg(a ? a->property("grown").toReal() : -1.0)
                .arg(apps->property("magnifying").toBool())
                .arg(at.x())
                .arg(at.y())
                .arg(left()->width())
                .arg(left()->height())
                .arg(left()->x())
                .arg(left()->y());
        };
        QTRY_VERIFY2(scaleOf("app:app.a") > 1.05, qPrintable(state()));
        QTRY_VERIFY(scaleOf("app:app.a") > scaleOf("app:app.b"));
        QCOMPARE(button("app:app.a")->width(), width);

        QTest::mouseMove(left(), QPoint(2, 2)); // off the apps
        QTRY_COMPARE(scaleOf("app:app.a"), 1.0);

        // A change may give the slot new widgets: find them again.
        QVERIFY(shell()->setSurfaceSetting(left(), "magnification", false));
        QTRY_COMPARE(appsValue("magnify"), QVariant(1.0));
        QTRY_VERIFY(button("app:app.a") && button("app:app.a")->width() > 0);
        QTest::mouseMove(left(), pointAt("app:app.a"));
        QTest::qWait(300);
        QTRY_VERIFY(faceOf("app:app.a"));
        QCOMPARE(scaleOf("app:app.a"), 1.0);
    }

    // The wheel anywhere on the bar turns the volume (the mock's); a widget
    // that uses the wheel takes it first; off by default and in edit mode.
    void wheelOnTheBar()
    {
        start("{ \"plugin\": \"ushellnt.dock\", \"settings\": { \"style\": \"bar\", \"wheelVolume\": true, \"wheelStep\": 10 },"
              " \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.volume\", \"settings\": { \"step\": 1 } } ] } }");
        QQuickItem *volume = widgetWith("percentText");
        QVERIFY(volume);
        QTRY_COMPARE(volume->property("percentText").toString(), "50%");
        QTRY_VERIFY(volume->width() > 0);
        // The middle of the bar: no widget there.
        const QPointF empty(left()->width() / 2.0, left()->height() / 2.0);

        wheel(empty, 1);
        QTRY_COMPARE(volume->property("percentText").toString(), "60%");
        wheel(empty, -2);
        QTRY_COMPARE(volume->property("percentText").toString(), "40%");
        wheel(centre(volume), 1); // the widget's own step, not both
        QTRY_COMPARE(volume->property("percentText").toString(), "41%");
        QTest::qWait(200);
        QCOMPARE(volume->property("percentText").toString(), "41%");

        shell()->setEditMode(true);
        wheel(empty, 1);
        QTest::qWait(300);
        QCOMPARE(volume->property("percentText").toString(), "41%");
        shell()->setEditMode(false);

        QVERIFY(shell()->setSurfaceSetting(left(), "wheelVolume", QVariant())); // the default: off
        QTRY_VERIFY(widgetWith("percentText")); // the slot's widgets may be new ones
        QTest::qWait(100);
        wheel(empty, 1);
        QTest::qWait(300);
        QCOMPARE(widgetWith("percentText")->property("percentText").toString(), "41%");
    }

    // The volume widget's step sound ("audio-volume-change", Windows'
    // ".Default" as its own volume flyout): once a burst of wheel notches has
    // settled, not once a notch; none in Game; none with shell sounds off.
    // Only the sound log: nothing plays.
    void volumeStepSound()
    {
        auto restore = qScopeGuard([] {
            qunsetenv("USHELLNT_SOUND_LOG");
            qunsetenv("USHELLNT_MODES_DRYRUN");
        });
        const QString log = m_dir.filePath("sounds.log");
        QFile::remove(log);
        qputenv("USHELLNT_SOUND_LOG", log.toUtf8());
        qputenv("USHELLNT_MODES_DRYRUN", m_dir.filePath("modes.log").toUtf8());
        auto played = [&] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).count("audio-volume-change .Default") : 0;
        };

        start("{ \"plugin\": \"ushellnt.dock\", \"settings\": { \"style\": \"bar\" },"
              " \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.volume\", \"settings\": { \"step\": 1 } } ] } }");
        bool ok = false;
        QCOMPARE(m_host->command({"sounds"}, &ok), QString("on")); // on by default
        QVERIFY(ok);
        QQuickItem *volume = widgetWith("percentText");
        QVERIFY(volume);
        QTRY_COMPARE(volume->property("percentText").toString(), "50%");
        QTRY_VERIFY(volume->width() > 0);

        for (int i = 0; i < 3; ++i)
            wheel(centre(volume), 1);
        QTRY_COMPARE(volume->property("percentText").toString(), "53%");
        QTRY_COMPARE(played(), 1);
        QTest::qWait(500);
        QCOMPARE(played(), 1); // one burst, one sound

        QVERIFY(shell()->setMode("game"));
        wheel(centre(volume), 1);
        QTRY_COMPARE(volume->property("percentText").toString(), "54%");
        QTest::qWait(600);
        QCOMPARE(played(), 1); // silent in Game
        QVERIFY(shell()->setMode(""));

        m_host->command({"sounds", "off"}, &ok);
        QVERIFY(ok);
        QCOMPARE(LayoutEditor::instance()->json().value("shellSounds").toBool(true), false);
        wheel(centre(volume), 1);
        QTRY_COMPARE(volume->property("percentText").toString(), "55%");
        QTest::qWait(600);
        QCOMPARE(played(), 1); // off: silent
        m_host->command({"sounds", "on"}, &ok);
        QVERIFY(ok);
        QVERIFY(!LayoutEditor::instance()->json().contains("shellSounds")); // on is the default: no key
    }

    // What plugins call, in the bars' own engine: IconTheme (kept for
    // compatibility) gives the app's own icon, Shell.playSound reaches
    // Windows' scheme - here only the log.
    void compatApis()
    {
        auto restore = qScopeGuard([] { qunsetenv("USHELLNT_SOUND_LOG"); });
        const QString log = m_dir.filePath("compat-sounds.log");
        QFile::remove(log);
        qputenv("USHELLNT_SOUND_LOG", log.toUtf8());
        start("{ \"plugin\": \"ushellnt.dock\", \"settings\": { \"style\": \"bar\" } }");
        QQmlComponent component(m_host->surfaces().first()->engine());
        component.setData("import QtQml\n"
                          "import UShellNT\n"
                          "import UShellNT.Theme\n"
                          "QtObject {\n"
                          "    property url icon: IconTheme.revision >= 0 ? IconTheme.forApp('a.exe', 'file:///own/icon.png', 48) : ''\n"
                          "    property url themed: IconTheme.lookup('firefox', 48)\n"
                          "    property string name: IconTheme.name\n"
                          "    property bool bell: Shell.playSound('bell')\n"
                          "    property bool unknown: Shell.playSound('no-such-sound')\n"
                          "}\n", QUrl("qrc:/compat.qml"));
        std::unique_ptr<QObject> o(component.create());
        QVERIFY2(o, qPrintable(component.errorString()));
        QCOMPARE(o->property("icon").toUrl(), QUrl("file:///own/icon.png"));
        QVERIFY(o->property("themed").toUrl().isEmpty());
        QVERIFY(o->property("name").toString().isEmpty());
        QVERIFY(o->property("bell").toBool());
        QVERIFY(!o->property("unknown").toBool());
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        // Line ends as the platform writes them (\r\n on Windows).
        QCOMPARE(QString::fromUtf8(f.readAll()).replace("\r\n", "\n"), QString("bell Notification.Reminder\n"));
    }

    // The menu bar's height and the tray's icons follow its icon size.
    void menuBarHeight()
    {
        start("{ \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\" }");
        QTRY_COMPARE(thickness(), 30);
        QVERIFY(shell()->setSurfaceSetting(left(), "height", 44));
        QTRY_COMPARE(thickness(), 44);
        QVERIFY(shell()->setSurfaceSetting(left(), "height", 10));
        QTRY_COMPARE(thickness(), 20); // the setting's minimum is 0; the bar keeps 20
        QVERIFY(shell()->setSurfaceSetting(left(), "height", QVariant()));
        QVERIFY(shell()->setSurfaceSetting(left(), "iconSize", 28));
        QTRY_COMPARE(thickness(), 38);
        QCOMPARE(named("slot:end")->property("iconSize").toInt(), 28);
    }

    // The card in the bar's menu: one spin of the height is one change the
    // bar shows at once while the card stays open; undo takes it back.
    void settingsCard()
    {
        startDock("{}");
        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        QVERIFY(card);
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        // A tweak: in the card's "Tweaks" (the bar's own list leaves it out).
        QQuickItem *row = named("setting:bar/height", content);
        QVERIFY(row);
        auto spinIn = [](QQuickItem *in) {
            return find(in, [](QQuickItem *i) {
                return i->objectName() == "control" && i->isVisible() && i->metaObject()->indexOfSignal("valueModified()") >= 0;
            });
        };
        QQuickItem *spin = spinIn(row);
        QVERIFY(spin);
        QCOMPARE(spin->property("to").toInt(), 128);
        spin->setProperty("value", 72);
        QMetaObject::invokeMethod(spin, "valueModified");
        QTRY_COMPARE(thickness(), 72 + 12);
        QVERIFY(card->property("opened").toBool());
        QCOMPARE(named("setting:bar/height", content), row); // the same row, kept
        QTRY_VERIFY(named("reset", row)->isEnabled());

        QVERIFY(shell()->undo());
        QTRY_COMPARE(thickness(), 56 + 12);
        QVERIFY(!shell()->canUndo()); // one change, one step
        QCOMPARE(field(shell()->surfaceSettings(left()), "height")["value"].toInt(), 0);
        QTRY_VERIFY(!named("reset", named("setting:bar/height", content))->isEnabled());

        // 0 is "by Size". A step up from it starts at that size: it was 1,
        // and the dock as small as it goes. Under the smallest is 0 again;
        // a number typed in between is the smallest, in the field too.
        const auto step = [&](int from, int to) {
            QVERIFY(shell()->setSurfaceSetting(left(), "height", from ? QVariant(from) : QVariant()));
            QTRY_VERIFY((spin = spinIn(named("setting:bar/height", content))) && spin->property("value").toInt() == from);
            spin->setProperty("value", to);
            QMetaObject::invokeMethod(spin, "valueModified");
        };
        const auto height = [&] { return field(shell()->surfaceSettings(left()), "height")["value"].toInt(); };
        shell()->setSurfaceSetting(left(), "height", 60); // so that "from" is always a change
        step(0, 1);
        QTRY_COMPARE(height(), 56);
        QTRY_COMPARE(spin->property("value").toInt(), 56);
        QTRY_COMPARE(thickness(), 56 + 12);
        step(32, 31);
        QTRY_COMPARE(height(), 0);
        QTRY_COMPARE(spin->property("value").toInt(), 0);
        step(32, 5);
        QTRY_COMPARE(spin->property("value").toInt(), 32);
        QCOMPARE(height(), 32);
    }

    // "Tweaks": the settings people look for first, from the bar and the
    // widgets on it, in one list; each changes the live bar, one undo step;
    // a locked layout refuses them.
    void tweaksInOnePlace()
    {
        startDock("{ \"style\": \"bar\" }",
                  "{ \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock\", \"settings\": { \"format\": \"24h\" } },"
                  " { \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock2\" }");
        QPointer<Surface> dock = left();
        QQuickItem *root = dock->rootObject();
        const QVariantList tweaks = shell()->tweakSettings(dock);
        QStringList keys;
        for (const QVariant &f : tweaks)
            keys << f.toMap().value("key").toString();
        QCOMPARE(keys, QStringList({"surface/autoHide", "look/followTextScale", "bar/magnification", "bar/magnifyAmount", "bar/height", "bar/iconSize", "bar/appsAt",
                                    "bar/wheelVolume", "widget/apps/combine", "widget/apps/labels",
                                    "widget/apps/showStart", "widget/apps/middleClick", "widget/apps/wheelCycles",
                                    "widget/clock/showSeconds", "widget/clock2/showSeconds"}));
        // The second clock's row says which.
        QVERIFY(field(tweaks, "widget/clock2/showSeconds")["title"].toString().endsWith("(2)"));
        QVERIFY(!field(tweaks, "widget/clock/showSeconds")["title"].toString().endsWith(")"));
        QVERIFY(!shell()->setTweak(dock, "nothing", 1));
        QVERIFY(!shell()->setTweak(dock, "widget/nobody/labels", false));
        QVERIFY(!shell()->setTweak(dock, "bar/size-of-nothing", 1));
        QVERIFY(!shell()->canUndo());

        // Each one: shown at once, the same bar, one step back.
        auto oneStep = [&](const QString &key, const QVariant &value, const std::function<bool()> &shown) {
            QVERIFY2(!shown(), qPrintable(key));
            QVERIFY2(shell()->setTweak(dock, key, value), qPrintable(key));
            QTRY_VERIFY2(shown(), qPrintable(key));
            QCOMPARE(left()->rootObject(), root); // not built again
            QVERIFY(shell()->undo());
            QVERIFY2(!shell()->canUndo(), qPrintable(key)); // one change, one step
            QTRY_VERIFY2(!shown(), qPrintable(key));
        };
        oneStep("bar/height", 90, [&] { return thickness() == 90 + 12; });
        oneStep("bar/iconSize", 40, [&] { return appsValue("iconSize") == QVariant(40); });
        oneStep("bar/wheelVolume", true, [&] {
            QObject *wheel = TestItems::findChild<QObject *>(left()->rootObject(), "wheelVolume"); // a handler, not an item
            return wheel && wheel->property("enabled").toBool();
        });
        oneStep("widget/apps/labels", false, [&] { return appsValue("labels") == QVariant(false); });
        oneStep("widget/apps/combine", "never", [&] {
            QQuickItem *apps = widgetWith("taskbarStyle");
            return apps && apps->property("combine").toString() == "never";
        });
        // The Start button only shows on Windows: there, gone; anywhere, saved
        // in the apps widget's own settings.
        oneStep("widget/apps/showStart", false, [&] {
            QQuickItem *apps = widgetWith("taskbarStyle");
            QQuickItem *start = named("startButton");
            return apps && apps->property("settings").toMap().value("showStart") == QVariant(false)
                   && (!start || !start->isVisible());
        });
        oneStep("widget/clock/showSeconds", true, [&] {
            QQuickItem *clock = widgetWith("calendarCount");
            return clock && clock->property("timeFormat").toString() == "HH:mm:ss";
        });
        // The bar shape with the apps at the start: right after the start
        // group (empty here, so at the edge), not centred.
        QTRY_VERIFY(named("island:center") && named("island:center")->width() > 0);
        oneStep("bar/appsAt", "start", [&] {
            QQuickItem *center = named("island:center");
            return center && center->x() < left()->width() / 4.0;
        });
        // Magnify: the dock shape only, so a dock of its own.
        if (!Theme::instance()->reduceMotion()) {
            delete m_host;
            m_host = nullptr;
            startDock("{}");
            dock = left();
            root = dock->rootObject();
            QTRY_VERIFY(appsValue("magnify").toDouble() > 1);
            oneStep("bar/magnification", false, [&] { return appsValue("magnify") == QVariant(1.0); });
        }

        // Locked: refused, nothing changed.
        QVERIFY(shell()->setLayoutLocked(true));
        auto unlock = qScopeGuard([this] { shell()->setLayoutLocked(false); });
        const QJsonObject before = LayoutEditor::instance()->json();
        QVERIFY(!shell()->setTweak(dock, "bar/height", 90));
        QVERIFY(!shell()->setTweak(dock, "widget/apps/labels", false));
        QCOMPARE(LayoutEditor::instance()->json(), before);
    }

    // Windows' text size at 1.5: a label in the card is 1.5 times the
    // theme's size, its row holds it and the form is taller than at 1.0.
    // The tweak off: the theme's sizes again, at once.
    void textScaleGrowsCards()
    {
        qputenv("USHELLNT_TEXT_SCALE", "1.5");
        auto unset = qScopeGuard([] { qputenv("USHELLNT_TEXT_SCALE", "1"); });
        startDock("{}");
        QTRY_COMPARE(Theme::instance()->textScale(), 1.5);
        QQuickItem *tweaks = openTweaks();
        QVERIFY(tweaks);
        QQuickItem *row = named("setting:look/followTextScale", tweaks);
        QVERIFY(row);
        // The title is the row's first item, a Text that wraps.
        QQuickItem *label = row->childItems().value(0);
        QVERIFY(label && label->property("wrapMode").isValid());
        QCOMPARE(pixelSize(label), 20); // 13 * 1.5
        QTRY_VERIFY(row->height() >= label->implicitHeight()); // nothing cut off
        const qreal labelBig = label->implicitHeight();
        const qreal rowBig = row->height();
        const qreal formBig = tweaks->height();

        // Off from the card's own switch: one change, the theme's sizes.
        QQuickItem *toggle = find(row, [](QQuickItem *i) {
            return i->objectName() == "control" && i->isVisible() && i->metaObject()->indexOfSignal("toggled()") >= 0;
        });
        QVERIFY(toggle);
        QCOMPARE(toggle->property("checked").toBool(), true);
        toggle->setProperty("checked", false);
        QMetaObject::invokeMethod(toggle, "toggled");
        QTRY_COMPARE(Theme::instance()->textScale(), 1.0);
        row = named("setting:look/followTextScale", tweaks);
        QVERIFY(row);
        label = row->childItems().value(0);
        QTRY_COMPARE(pixelSize(label), 13);
        QTRY_VERIFY(label->implicitHeight() < labelBig);
        QTRY_VERIFY(row->height() <= rowBig);
        QTRY_VERIFY(tweaks->height() < formBig);
        QVERIFY(shell()->undo());
        QVERIFY(!shell()->canUndo());
        QTRY_COMPARE(pixelSize(row->childItems().value(0)), 20);
    }

    // The menu bar's clock grows with the text size and the bar with it, so
    // the clock stays inside; past 1.5 the bars keep 1.5 while the panels
    // take the whole factor; the tweak off puts 30 px back.
    void barGrowsWithTextScale()
    {
        const QByteArray bar = "{ \"plugin\": \"ushellnt.menubar\", \"edge\": \"top\", \"sl" "ots\": {"
                               " \"end\": [ { \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock\" } ] } }";
        auto unset = qScopeGuard([] { qputenv("USHELLNT_TEXT_SCALE", "1"); });
        // At 1.0 first: the sizes to compare with.
        start(bar);
        QTRY_COMPARE(thickness(), 30);
        QTRY_VERIFY(named("time"));
        const int small = pixelSize(named("time"));
        QVERIFY(small > 0);
        delete m_host;
        m_host = nullptr;

        qputenv("USHELLNT_TEXT_SCALE", "1.5");
        start(bar);
        QTRY_COMPARE(Theme::instance()->barTextScale(), 1.5);
        QTRY_COMPARE(thickness(), 45); // 30 and its half
        QTRY_VERIFY(named("time"));
        QQuickItem *time = named("time");
        QCOMPARE(pixelSize(time), qRound(small * 1.5));
        // The clock's text inside the bar, top to bottom.
        QTRY_VERIFY(time->implicitHeight() <= thickness());
        const QRectF shown = time->mapRectToScene(QRectF(0, 0, time->width(), time->implicitHeight()));
        QVERIFY2(shown.top() >= -0.5 && shown.bottom() <= left()->height() + 0.5,
                 qPrintable(QString("%1..%2 in %3").arg(shown.top()).arg(shown.bottom()).arg(left()->height())));

        // Off: the bar and its clock as at 1.0; undo: grown again.
        QVERIFY(shell()->setTweak(left(), "look/followTextScale", false));
        QCOMPARE(LayoutEditor::instance()->json().value("followTextScale"), QJsonValue(false));
        QTRY_COMPARE(thickness(), 30);
        QTRY_COMPARE(pixelSize(named("time")), small);
        QVERIFY(shell()->undo());
        QVERIFY(!LayoutEditor::instance()->json().contains("followTextScale")); // on: not in the file
        QTRY_COMPARE(thickness(), 45);
        delete m_host;
        m_host = nullptr;

        // Windows' largest: the panels 2.25, the bar still 1.5.
        qputenv("USHELLNT_TEXT_SCALE", "2.25");
        start(bar);
        QTRY_COMPARE(Theme::instance()->textScale(), 2.25);
        QCOMPARE(Theme::instance()->barTextScale(), 1.5);
        QTRY_COMPARE(thickness(), 45);
        QTRY_COMPARE(pixelSize(named("time")), qRound(small * 1.5));
    }

    // "Follow Windows text size": on by default, a boolean only, one undo
    // step, refused while the layout is locked.
    void followTextScaleTweak()
    {
        qputenv("USHELLNT_TEXT_SCALE", "1.5");
        auto unset = qScopeGuard([] { qputenv("USHELLNT_TEXT_SCALE", "1"); });
        startDock("{}");
        const QVariantMap tweak = field(shell()->tweakSettings(left()), "look/followTextScale");
        QCOMPARE(tweak["type"].toString(), QString("boolean"));
        QCOMPARE(tweak["value"], QVariant(true));
        QCOMPARE(tweak["default"], QVariant(true));
        QVERIFY(!tweak["title"].toString().isEmpty());
        QTRY_COMPARE(Theme::instance()->textScale(), 1.5);
        QVERIFY(!shell()->setTweak(left(), "look/followTextScale", 1)); // not a boolean
        QVERIFY(!shell()->setTweak(left(), "look/followTextScale", true)); // already on
        QVERIFY(!shell()->canUndo());

        QVERIFY(shell()->setTweak(left(), "look/followTextScale", false));
        QTRY_COMPARE(Theme::instance()->textScale(), 1.0);
        QCOMPARE(Theme::instance()->barTextScale(), 1.0);
        QCOMPARE(field(shell()->tweakSettings(left()), "look/followTextScale")["value"], QVariant(false));
        QVERIFY(shell()->undo());
        QVERIFY(!shell()->canUndo()); // one change, one step
        QTRY_COMPARE(Theme::instance()->textScale(), 1.5);

        QVERIFY(shell()->setLayoutLocked(true));
        auto unlock = qScopeGuard([this] { shell()->setLayoutLocked(false); });
        const QJsonObject before = LayoutEditor::instance()->json();
        QVERIFY(!shell()->setTweak(left(), "look/followTextScale", false));
        QCOMPARE(LayoutEditor::instance()->json(), before);
        QCOMPARE(Theme::instance()->textScale(), 1.5);
    }

    // Controls with no size of their own take the application's font: it
    // grows with the text size from the system's font, and is the system's
    // again with the tweak off (not scaled twice, nor left behind).
    void applicationFontFollowsTextScale()
    {
        qputenv("USHELLNT_TEXT_SCALE", "1.5");
        auto unset = qScopeGuard([] { qputenv("USHELLNT_TEXT_SCALE", "1"); });
        startDock("{}");
        QTRY_COMPARE(Theme::instance()->textScale(), 1.5);
        if (!qFuzzyCompare(Theme::instance()->systemPrefs().systemTextScale, 1.0))
            QSKIP("Windows' own text size is not 100 %: its fonts carry part of it");
        const QFont base = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
        auto size = [](const QFont &f) { return f.pixelSize() > 0 ? double(f.pixelSize()) : f.pointSizeF(); };
        QVERIFY(size(base) > 0);
        QTRY_VERIFY(qAbs(size(QGuiApplication::font()) - size(base) * 1.5) < 1.0);
        QCOMPARE(QGuiApplication::font().family(), base.family());
        // Another host in the same process: still once, not 1.5 * 1.5.
        delete m_host;
        m_host = nullptr;
        startDock("{}");
        QTRY_COMPARE(Theme::instance()->textScale(), 1.5);
        QTRY_VERIFY(qAbs(size(QGuiApplication::font()) - size(base) * 1.5) < 1.0);

        QVERIFY(shell()->setTweak(left(), "look/followTextScale", false));
        QTRY_VERIFY(qAbs(size(QGuiApplication::font()) - size(base)) < 0.5);
        QVERIFY(shell()->undo());
        QTRY_VERIFY(qAbs(size(QGuiApplication::font()) - size(base) * 1.5) < 1.0);
    }

    // The card lists them under "Tweaks"; the bar's own list below leaves
    // them out (no row twice); a change from the card is one undo step.
    void tweaksInTheCard()
    {
        startDock("{}");
        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        QVERIFY(card);
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *tweaks = named("tweaks", content);
        QQuickItem *own = named("barOwnSettings", content);
        QVERIFY(tweaks && own);
        QTRY_VERIFY(tweaks->isVisible());
        QVERIFY(named("setting:bar/height", tweaks));
        QVERIFY(named("setting:widget/apps/labels", tweaks));
        QVERIFY(!named("setting:height", own));
        QVERIFY(named("setting:size", own));

        QQuickItem *row = named("setting:widget/apps/labels", tweaks);
        QQuickItem *toggle = find(row, [](QQuickItem *i) {
            return i->objectName() == "control" && i->isVisible() && i->metaObject()->indexOfSignal("toggled()") >= 0;
        });
        QVERIFY(toggle);
        QCOMPARE(toggle->property("checked").toBool(), true);
        toggle->setProperty("checked", false);
        QMetaObject::invokeMethod(toggle, "toggled");
        QTRY_COMPARE(appsValue("labels"), QVariant(false));
        QVERIFY(card->property("opened").toBool());
        QVERIFY(shell()->undo());
        QVERIFY(!shell()->canUndo());
        QTRY_COMPARE(appsValue("labels"), QVariant(true));
    }

    // What Narrator calls a control: Accessible.name, else what Qt Quick
    // Controls give it themselves (the text of a button or a check box, a
    // field's placeholder). A combo box's shown item is not a name: it says
    // what is chosen, not what is being chosen.
    static QString accessibleName(QQuickItem *item)
    {
        QQmlContext *context = qmlContext(item);
        const QString own = context ? QQmlProperty(item, QStringLiteral("Accessible.name"), context).read().toString()
                                    : QString();
        if (!own.isEmpty())
            return own;
        for (const char *p : {"text", "placeholderText"}) {
            const QString s = item->property(p).toString().trimmed();
            // A lone symbol (↺, ✕, +) is not a name either.
            if (s.size() > 2)
                return s;
        }
        return QString();
    }
    // Every control Tab reaches in `root`, shown and enabled, without a name.
    // The parts inside a control (a spin box's text, an editable combo's
    // field) count as the control's.
    static QStringList unnamedControls(QQuickItem *root)
    {
        QStringList missing;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (!item->isVisible())
                return;
            if (item->activeFocusOnTab() && item->isEnabled()) {
                if (accessibleName(item).isEmpty())
                    missing << QStringLiteral("%1 \"%2\"").arg(QString::fromLatin1(item->metaObject()->className()),
                                                              item->objectName());
                return; // its parts are its own
            }
            for (QQuickItem *c : item->childItems())
                walk(c);
        };
        walk(root);
        return missing;
    }

    // The bar's settings card - the tweaks, the bar's own settings, the glass
    // slider - has a name on every control Narrator lands on.
    void everyControlInTheCardHasAName()
    {
        startDock("{}");
        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        QVERIFY(card);
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QTRY_VERIFY(named("tweaks", content) && named("tweaks", content)->isVisible());
        const QStringList missing = unnamedControls(content);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(", ")));
        // And the name is the setting's title, not the row's key.
        QQuickItem *row = named("setting:widget/apps/labels", named("tweaks", content));
        QVERIFY(row);
        QQuickItem *toggle = find(row, [](QQuickItem *i) { return i->objectName() == "control" && i->isVisible(); });
        QVERIFY(toggle);
        QVERIFY(!accessibleName(toggle).isEmpty());
        QVERIFY(accessibleName(toggle) != "widget/apps/labels");
    }

    // The Glass slider: a drag shows on the bars and saves nothing; letting
    // go saves "glassTint" - one undo step for the whole drag; undo puts the
    // theme's tint back. The floor line says what the theme keeps.
    void glassSlider()
    {
        startDock("{}");
        Theme *theme = Theme::instance();
        QQuickItem *controls = named("editControls");
        QVERIFY(controls);
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        QVERIFY(card);
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *slider = named("glassSlider", content);
        QVERIFY(slider);
        QVERIFY(slider->isEnabled());
        QCOMPARE(slider->property("value").toDouble(), 0.5);

        // Dragged: the bars follow, nothing saved.
        slider->setProperty("pressed", true);
        for (const double v : {0.4, 0.3, 0.2}) {
            slider->setProperty("value", v);
            QMetaObject::invokeMethod(slider, "moved");
            QCOMPARE(theme->glass().value("tint").toDouble(), v);
        }
        QVERIFY(!shell()->canUndo());
        QVERIFY(!LayoutEditor::instance()->json().contains("glassTint"));
        // Let go: saved, once.
        slider->setProperty("pressed", false);
        QTRY_COMPARE(LayoutEditor::instance()->json().value("glassTint").toDouble(), 0.2);
        QCOMPARE(theme->glass().value("tint").toDouble(), 0.2);
        QVERIFY(shell()->canUndo());
        QVERIFY(shell()->undo());
        QVERIFY(!shell()->canUndo()); // the whole drag was one step
        QTRY_COMPARE(theme->glass().value("tint").toDouble(), 0.5);
        QTRY_COMPARE(slider->property("value").toDouble(), 0.5);

        // Closed mid-drag: the saved tint comes back, nothing saved.
        slider->setProperty("pressed", true);
        slider->setProperty("value", 0.9);
        QMetaObject::invokeMethod(slider, "moved");
        QCOMPARE(theme->glass().value("tint").toDouble(), 0.9);
        QMetaObject::invokeMethod(card, "close");
        QTRY_COMPARE(theme->glass().value("tint").toDouble(), 0.5);
        QVERIFY(!shell()->canUndo());

        // The Shell calls on their own.
        shell()->previewGlassTint(0.7);
        QCOMPARE(theme->glass().value("tint").toDouble(), 0.7);
        QVERIFY(!shell()->canUndo());
        QVERIFY(shell()->setGlassTint(0.734));
        QCOMPARE(LayoutEditor::instance()->json().value("glassTint").toDouble(), 0.73); // whole percent
        QVERIFY(!shell()->setGlassTint(0.73)); // nothing changed
        QCOMPARE(shell()->glassTintSetting().value("value").toDouble(), 0.73);

        // The floor: shown when the theme keeps a tint, with its number.
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        QQuickItem *floorLine = named("glassFloor", content);
        QVERIFY(floorLine);
        const double floor = theme->tintFloorOver(0, 1); // a dock that overlays: anything behind
        if (floor > 0.005)
            QTRY_VERIFY(floorLine->property("text").toString().contains(QString::number(qRound(floor * 100))));
        else
            QCOMPARE(floorLine->property("text").toString(), QString());

        // Solid on its own: the line says why, and the slider waits.
        Theme::SystemPrefs p = theme->systemPrefs();
        p.energySaver = true;
        theme->setSystemPrefs(p);
        QTRY_VERIFY(floorLine->property("text").toString().contains("energy saver"));
        QVERIFY(!slider->isEnabled());
        p.energySaver = false;
        p.reduceTransparency = true;
        theme->setSystemPrefs(p);
        QTRY_VERIFY(floorLine->property("text").toString().contains("transparency effects are off"));
        theme->setSystemPrefs({});
        QTRY_VERIFY(slider->isEnabled());
    }
};

QTEST_MAIN(TestBarSettings)
#include "tst_barsettings.moc"
