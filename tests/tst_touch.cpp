// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Touch (docs/touch.md), with a made-up touch screen on a real dock and the
// mock provider, offscreen: a tap is a click; a finger held is the right
// click - the clock's menu, an app's menu at its button, the bar's menu on
// an empty part of it, an edit-mode tile's menu; a widget with only a
// tooltip shows it for the finger (no hover), held again the bar's menu; a
// swipe scrolls a long popover (the mixer); a mouse held down still opens
// nothing. And `msg geometry`, which tools/winvm/touch-tour.ps1 aims by.

#include "host.h"
#include "testtime.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "geometrydump.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointingDevice>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
#include <qpa/qwindowsysteminterface.h>
#include <qpa/qwindowsysteminterface_p.h>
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
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-touch-state").toUtf8());
    // A long mixer, to swipe through (read when the mock provider starts).
    qputenv("USHELLNT_MOCK_AUDIO_APPS", "30");
    return true;
}();

class TestTouch : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QPointingDevice *m_finger = nullptr;

    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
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
    // The tile a widget sits in ("tile:<instance>").
    static QQuickItem *tileOf(QQuickItem *widget)
    {
        for (QQuickItem *i = widget; i; i = i->parentItem())
            if (i->objectName().startsWith(QLatin1String("tile:")))
                return i;
        return nullptr;
    }
    // Where an item is once it rests (the dock centres itself as widgets
    // arrive), in its window; a null point when it never rests.
    static QPoint resting(QQuickItem *item)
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
    // A point on the left dock with no widget under it (the bar's own test).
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
    // The popup open in the left dock, tooltips aside (menus made per hold
    // are children of their widget; one closing still lingers a second).
    QObject *openPopup()
    {
        const QList<QObject *> all = TestItems::findChildren<QObject *>(left()->contentItem());
        for (QObject *o : all)
            if (o->inherits("QQuickPopup") && !o->inherits("QQuickToolTip") && o->property("visible").toBool())
                return o;
        return nullptr;
    }
    static QQuickItem *entry(QObject *menu, const QString &name)
    {
        auto *content = menu ? menu->property("contentItem").value<QQuickItem *>() : nullptr;
        return content ? find(content, [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
    }
    // The bar's own menu (it has "Hide automatically"), not a widget's.
    // The slot's tooltip for a finger, when one shows.
    QObject *shownTouchTip()
    {
        for (QObject *t : TestItems::findChildren<QObject *>(left()->contentItem(), "touchTip"))
            if (t->property("opened").toBool())
                return t;
        return nullptr;
    }
    // A visible app button of the apps widget.
    static QQuickItem *appButton(QQuickItem *apps)
    {
        return find(apps, [](QQuickItem *i) {
            return i->objectName().startsWith(QLatin1String("app:")) && i->isVisible() && i->width() > 0;
        });
    }
    static bool isBarMenu(QObject *menu)
    {
        return entry(menu, "lockItem") != nullptr;
    }
    void closeAll()
    {
        while (QObject *popup = openPopup()) {
            QMetaObject::invokeMethod(popup, "close");
            QTRY_VERIFY(!popup->property("visible").toBool());
        }
        for (QObject *tip : TestItems::findChildren<QObject *>(left()->contentItem(), "touchTip"))
            QMetaObject::invokeMethod(tip, "close");
        // Not a double tap on the next one.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
    }

    // The finger: a tap, a hold (past the system's press-and-hold time),
    // a swipe in small steps. Points in `w`'s own coordinates.
    static int holdMs() { return QGuiApplication::styleHints()->mousePressAndHoldInterval() + 400; }
    void tap(QWindow *w, QPoint p)
    {
        QTest::touchEvent(w, m_finger).press(0, p, w);
        QTest::qWait(30);
        QTest::touchEvent(w, m_finger).release(0, p, w);
        QTest::qWait(30);
    }
    void hold(QWindow *w, QPoint p)
    {
        QTest::touchEvent(w, m_finger).press(0, p, w);
        QTest::qWait(holdMs());
        QTest::touchEvent(w, m_finger).release(0, p, w);
        QTest::qWait(250); // a menu clicks its entry 100 ms after a release over it
    }
    void swipe(QWindow *w, QPoint from, QPoint to)
    {
        constexpr int steps = 16;
        QTest::touchEvent(w, m_finger).press(0, from, w);
        for (int i = 1; i <= steps; ++i) {
            QTest::qWait(16);
            QTest::touchEvent(w, m_finger).move(0, from + (to - from) * i / steps, w);
        }
        QTest::touchEvent(w, m_finger).release(0, to, w);
        QTest::qWait(30);
    }

    // What Windows sends after a finger for programs that know only the mouse
    // (seen in the VM with touch-tour.ps1): a left click after a tap, a right
    // click after a hold, marked as made by the system, from the touch
    // screen, at the finger (Qt 6.8's QWindowsPointerHandler).
    void systemClick(QWindow *w, QPoint p, Qt::MouseButton button)
    {
        const QPointF global = w->mapToGlobal(QPointF(p));
        const auto send = [&](Qt::MouseButtons state, QEvent::Type type) {
            QWindowSystemInterface::handleMouseEvent<QWindowSystemInterface::SynchronousDelivery>(
                w, ulong(QWindowSystemInterfacePrivate::eventTime.elapsed()), m_finger, p, global, state, button, type,
                Qt::NoModifier, Qt::MouseEventSynthesizedBySystem);
        };
        send(button, QEvent::MouseButtonPress);
        send(Qt::NoButton, QEvent::MouseButtonRelease);
        QTest::qWait(300);
    }
    // Every menu open in the left dock.
    QList<QObject *> openMenus()
    {
        QList<QObject *> out;
        for (QObject *o : TestItems::findChildren<QObject *>(left()->contentItem()))
            if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                out << o;
        return out;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_finger = QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen);
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\","
                "               \"settings\": { \"style\": \"taskbar\", \"combine\": \"always\" } } ],"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" },"
                "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY(left());
        QTRY_VERIFY(holderOf("calendarCard"));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }
    void cleanup()
    {
        if (m_host && left())
            closeAll();
    }

    // A tap on the clock opens its card, as a click does.
    void tapOpensTheClocksCard()
    {
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock);
        QObject *card = clock->findChild<QObject *>("calendarCard", Qt::FindDirectChildrenOnly);
        QVERIFY(card);
        const QPoint at = resting(clock);
        QVERIFY(!at.isNull());
        tap(left(), at);
        QTRY_VERIFY(card->property("opened").toBool());
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("opened").toBool());
    }

    // A handler for the right button hears a finger's tap too, unless it
    // leaves touch screens out (Qt: a finger has no buttons). A tap on the
    // clock opened its menu over its card, and each closed the other.
    void tapIsNoRightClick()
    {
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock);
        QObject *card = clock->findChild<QObject *>("calendarCard", Qt::FindDirectChildrenOnly);
        QVERIFY(card);
        const QPoint at = resting(clock);
        QVERIFY(!at.isNull());
        tap(left(), at);
        QTRY_VERIFY(card->property("opened").toBool());
        QTest::qWait(300);
        QVERIFY2(openMenus().isEmpty(), "a tap opened the clock's menu too");
        QVERIFY(card->property("opened").toBool());
        closeAll();

        const QPoint spot = emptySpot();
        if (spot.isNull())
            QSKIP("no empty part of the dock in this layout");
        tap(left(), spot);
        QTest::qWait(300);
        QVERIFY2(!openPopup(), "a tap on an empty part of the bar does nothing");
    }

    // With a card open, one tap on another widget closes it and opens that
    // widget's, as one click does (tst_popover2, clickPastTheCard).
    void tapPastAnOpenCard()
    {
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock);
        QObject *card = clock->findChild<QObject *>("calendarCard", Qt::FindDirectChildrenOnly);
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QObject *mixer = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(card && mixer);
        const QPoint on = resting(clock), past = resting(volume);
        QVERIFY(!on.isNull() && !past.isNull());
        tap(left(), on);
        QTRY_VERIFY(card->property("opened").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        tap(left(), past);
        systemClick(left(), past, Qt::LeftButton);
        QTRY_VERIFY(!card->property("visible").toBool());
        QTRY_VERIFY(mixer->property("opened").toBool());
        QTest::qWait(300);
        QVERIFY(mixer->property("opened").toBool());
        closeAll();
    }

    // A second tap on the widget whose card is open only closes the card.
    void tapOnTheOpenCardsWidgetClosesIt()
    {
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QObject *mixer = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(mixer);
        const QPoint at = resting(volume);
        QVERIFY(!at.isNull());
        tap(left(), at);
        systemClick(left(), at, Qt::LeftButton);
        QTRY_VERIFY(mixer->property("opened").toBool());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        tap(left(), at);
        systemClick(left(), at, Qt::LeftButton);
        QTRY_VERIFY(!mixer->property("visible").toBool());
        QTest::qWait(300);
        QVERIFY2(!mixer->property("visible").toBool(), "the tap that closed the card opened it again");
    }

    // The mouse click Windows makes of a finger comes after the shell has
    // answered the finger itself: it closes nothing and opens nothing.
    void theSystemsOwnClickAfterAFinger()
    {
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QPoint at = resting(volume);
        QVERIFY(!at.isNull());
        tap(left(), at);
        QTRY_VERIFY(popup->property("opened").toBool());
        QSignalSpy hides(popup, SIGNAL(aboutToHide()));
        QVERIFY(hides.isValid());
        systemClick(left(), at, Qt::LeftButton);
        QVERIFY2(hides.isEmpty(), "the click after the tap closed the card");
        QVERIFY(popup->property("opened").toBool());
        closeAll();

        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock);
        at = resting(clock);
        hold(left(), at);
        QTRY_COMPARE(openMenus().size(), 1);
        QObject *menu = openMenus().constFirst();
        systemClick(left(), at, Qt::RightButton);
        QCOMPARE(openMenus(), QList<QObject *>{menu});
        closeAll();

        const QPoint spot = emptySpot();
        if (spot.isNull())
            QSKIP("no empty part of the dock in this layout");
        hold(left(), spot);
        QTRY_COMPARE(openMenus().size(), 1);
        menu = openMenus().constFirst();
        systemClick(left(), spot, Qt::RightButton);
        QCOMPARE(openMenus(), QList<QObject *>{menu});
        closeAll();

        // The mouse's own right click is none of these.
        QTest::mouseClick(left(), Qt::RightButton, {}, spot);
        QTRY_COMPARE(openMenus().size(), 1);
    }

    // Held on the clock's tile: the clock's own menu (keyboardMenu) - and
    // no card, the release after a hold being no tap.
    void holdOnATileOpensItsMenu()
    {
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock && tileOf(clock));
        QObject *card = clock->findChild<QObject *>("calendarCard", Qt::FindDirectChildrenOnly);
        const QPoint at = resting(clock);
        QVERIFY(!at.isNull());
        hold(left(), at);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY(menu->inherits("QQuickMenu"));
        QVERIFY2(!isBarMenu(menu), "the clock's menu, not the bar's");
        QVERIFY(entry(menu, "dateTimeSettings") || entry(menu, "copyDate"));
        QTest::qWait(200);
        QVERIFY(!card->property("opened").toBool());
    }

    // A widget with a tooltip and no menu (the volume): held, its tooltip
    // shows - a finger has no hover; held again while it shows, its menu.
    void holdShowsTheTipThenItsMenu()
    {
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QQuickItem *tile = tileOf(volume);
        QVERIFY(tile);
        const QString tip = volume->property("tip").toString();
        QVERIFY(!tip.isEmpty());
        const QPoint at = resting(volume);
        QVERIFY(!at.isNull());

        hold(left(), at);
        QObject *shown = nullptr;
        QTRY_VERIFY((shown = shownTouchTip()));
        QCOMPARE(shown->property("text").toString(), tip);
        QCOMPARE(shown->property("parent").value<QQuickItem *>(), tile);
        QVERIFY(!openPopup()); // no mixer: no tap after a hold

        hold(left(), at);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY2(entry(menu, "widgetRemoveItem"), "held again: the widget's menu");
        QVERIFY(!isBarMenu(menu));
        QVERIFY(!shown->property("opened").toBool());
    }

    // Held on an empty part of the bar: the bar's menu.
    void holdOnTheBarOpensItsMenu()
    {
        const QPoint spot = emptySpot();
        if (spot.isNull())
            QSKIP("no empty part of the dock in this layout");
        hold(left(), spot);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY(isBarMenu(menu));
        QVERIFY2(menu->property("opened").toBool(), "the finger's lifting chose something in the menu it opened");

        // The next finger does choose: a tap on an entry of the menu.
        QQuickItem *lock = entry(menu, "lockItem");
        QVERIFY(lock && lock->window());
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell && !shell->layoutLocked());
        auto off = qScopeGuard([&] { shell->setLayoutLocked(false); });
        tap(lock->window(), lock->mapToScene(QPointF(lock->width() / 2, lock->height() / 2)).toPoint());
        QTRY_VERIFY(shell->layoutLocked());
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    // Held on an app's button: the app's menu, at the button, marked as a
    // finger's (its "Window buttons" item can show); not the bar's.
    void holdOnAnAppOpensItsMenu()
    {
        QQuickItem *apps = widgetWith("taskbarStyle");
        QVERIFY(apps);
        QVERIFY(apps->property("handlesTouchHold").toBool());
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = appButton(apps)));
        const QPoint at = resting(button);
        QVERIFY(!at.isNull());
        hold(left(), at);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY(menu->inherits("QQuickMenu"));
        QVERIFY2(!isBarMenu(menu), "the app's menu, not the bar's");
        QVERIFY(menu->property("touch").toBool());
        QVERIFY(entry(menu, "thumbStripItem"));
        QVERIFY(entry(menu, "closeAll"));
    }

    // Edit mode: held on a tile, the tile's menu (Settings…, Move to).
    void holdOnAnEditTileOpensItsMenu()
    {
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell && shell->canEdit());
        shell->setEditMode(true);
        auto off = qScopeGuard([&] { shell->setEditMode(false); });
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock && tileOf(clock));
        const QString id = tileOf(clock)->objectName().mid(5);
        QQuickItem *edit = nullptr;
        QTRY_VERIFY((edit = named("edit:" + id)) && edit->isVisible());
        const QPoint at = resting(edit);
        QVERIFY(!at.isNull());
        hold(left(), at);
        QObject *menu = nullptr;
        QTRY_VERIFY((menu = openPopup()));
        QVERIFY(entry(menu, "settingsItem"));
        QVERIFY(!isBarMenu(menu));
    }

    // A swipe in a long popover scrolls it: the mixer with 32 rows.
    void swipeScrollsALongPopover()
    {
        QQuickItem *volume = nullptr;
        QTRY_VERIFY((volume = widgetWith("percentText")) && volume->property("ready").toBool());
        QTRY_COMPARE(volume->property("apps").toList().size(), 32);
        tap(left(), resting(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(popup->property("scrolls").toBool());
        auto *scroller = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(scroller && scroller->window());
        QCOMPARE(scroller->property("contentY").toDouble(), 0.0);
        // Along the card's left side (names, not sliders), bottom to top.
        const QPoint from = scroller->mapToScene(QPointF(6, scroller->height() * 0.85)).toPoint();
        const QPoint to = scroller->mapToScene(QPointF(6, scroller->height() * 0.15)).toPoint();
        swipe(scroller->window(), from, to);
        QTRY_VERIFY2(scroller->property("contentY").toDouble() > 20,
                     qPrintable(QString("contentY %1").arg(scroller->property("contentY").toDouble())));
        QVERIFY(popup->property("opened").toBool()); // a swipe inside is no press outside
    }

    // A mouse held down is not a finger: no menu, no card (as before).
    void mouseHoldIsUnchanged()
    {
        QQuickItem *clock = holderOf("calendarCard");
        QVERIFY(clock);
        QObject *card = clock->findChild<QObject *>("calendarCard", Qt::FindDirectChildrenOnly);
        const QPoint at = resting(clock);
        QTest::mousePress(left(), Qt::LeftButton, {}, at);
        QTest::qWait(holdMs());
        QTest::mouseRelease(left(), Qt::LeftButton, {}, at);
        QTest::qWait(300);
        QVERIFY(!openPopup());
        QVERIFY(!shownTouchTip());
        QVERIFY(!card->property("opened").toBool());
    }

    // `msg geometry`: the screens, the bars with their tiles where they
    // are, the open popovers by name; read only.
    void geometryCommand()
    {
        bool ok = false;
        const QString out = m_host->command({"geometry"}, &ok);
        QVERIFY2(ok, qPrintable(out));
        QJsonParseError error;
        const QJsonObject json = QJsonDocument::fromJson(out.toUtf8(), &error).object();
        QCOMPARE(error.error, QJsonParseError::NoError);
        QCOMPARE(json.value("screens").toArray().size(), QGuiApplication::screens().size());

        QQuickItem *clock = holderOf("calendarCard");
        QQuickItem *tile = tileOf(clock);
        QVERIFY(tile);
        resting(tile);
        const QPointF topLeft = tile->mapToGlobal(QPointF(0, 0));
        bool found = false;
        for (const QJsonValue &bar : json.value("bars").toArray()) {
            for (const QJsonValue &item : bar.toObject().value("items").toArray()) {
                const QJsonObject o = item.toObject();
                if (o.value("name").toString() != tile->objectName() || bar.toObject().value("screen").toString() != "left")
                    continue;
                found = true;
                const QJsonArray r = o.value("rect").toArray();
                QCOMPARE(r.at(0).toInt(), qRound(topLeft.x()));
                QCOMPARE(r.at(1).toInt(), qRound(topLeft.y()));
                QCOMPARE(r.at(2).toInt(), qRound(tile->width()));
                // The offscreen screens are at scale 1: the same in pixels.
                QCOMPARE(o.value("physical").toArray(), r);
            }
        }
        QVERIFY2(found, qPrintable(out.left(2000)));

        // An open popover is listed by its name.
        QQuickItem *volume = widgetWith("percentText");
        QVERIFY(volume);
        tap(left(), resting(volume));
        QObject *popup = TestItems::findChild<QObject *>(volume, "volumePopup");
        QTRY_VERIFY(popup && popup->property("opened").toBool());
        const QJsonObject again = QJsonDocument::fromJson(m_host->command({"geometry"}, &ok).toUtf8()).object();
        QVERIFY(ok);
        bool listed = false;
        for (const QJsonValue &w : again.value("windows").toArray())
            listed = listed || w.toObject().value("name").toString() == QLatin1String("volumePopup");
        QVERIFY(listed);

        QVERIFY(!m_host->command({"geometry", "now"}, &ok).isEmpty());
        QVERIFY(!ok);
    }

    // Logical to physical: a screen's top-left stays, the rest scales.
    void physicalPixels()
    {
        QScreen *s = QGuiApplication::primaryScreen();
        QVERIFY(s);
        const QPointF o = s->geometry().topLeft();
        const QRectF r = GeometryDump::toPhysical(QRectF(o + QPointF(10, 20), QSizeF(30, 40)), s);
        const qreal dpr = s->devicePixelRatio();
        QCOMPARE(r.topLeft(), o + QPointF(10, 20) * dpr);
        QCOMPARE(r.size(), QSizeF(30, 40) * dpr);
        QVERIFY(GeometryDump::isAimedAt("tile:abc"));
        QVERIFY(GeometryDump::isAimedAt("startButton"));
        QVERIFY(!GeometryDump::isAimedAt("tile:"));
        QVERIFY(!GeometryDump::isAimedAt("tileFocusRing:abc"));
    }
};

QTEST_MAIN(TestTouch)
#include "tst_touch.moc"
