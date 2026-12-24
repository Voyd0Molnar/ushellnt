// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The Control Center (ushellnt.panel.control) and the shell's own volume
// and brightness display (Osd). Cards come from the plugins' manifests;
// the order and the hidden ones are the layout's, one undo step each. The
// OSD shows on a change from the mock provider - never the user's real
// volume or brightness - without taking the focus, and goes again.
// The cards themselves with the mock behind them: Sound (mute, M, a
// drag), Now Playing (previous, next, play / pause), Battery and Modes.

#include "barfocus.h"
#include "controlcenter.h"
#include "testitems.h"
#include "testtime.h"
#include "host.h"
#include "layouteditor.h"
#include "layoutio.h"
#include "manifest.h"
#include "modes.h"
#include "mycards.h"
#include "noactivate.h"
#include "notices.h"
#include "osd.h"
#include "panels.h"
#include "serviceregistry.h"
#include "surface.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointingDevice>
#include <QQmlContext>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include <QtMath>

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

class TestControlCenter : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    const QString kPanel = QStringLiteral("ushellnt.panel.control");

    void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    // A made-up plugin with two cards: a good one first of all, and one
    // whose file is outside its folder (left out).
    void madeUpPlugin()
    {
        const QString dir = m_dir.filePath("plugins/org.example.cards");
        write(dir + "/plugin.json",
              "{ \"manifest\": 1, \"id\": \"org.example.cards\", \"name\": \"Example cards\", \"version\": \"1.0.0\", "
              "\"api\": \"^0.1\", \"license\": \"MIT\", \"kind\": \"widget\", \"entry\": { \"qml\": \"W.qml\" }, "
              "\"widget\": { \"sizes\": [\"1x1\"] }, "
              "\"cards\": [ { \"id\": \"first\", \"qml\": \"First.qml\", \"name\": { \"en\": \"First of all\" }, \"order\": 1 }, "
              "{ \"id\": \"escape\", \"qml\": \"../escape.qml\", \"order\": 2 } ] }");
        write(dir + "/W.qml", "import QtQuick\nItem {}\n");
        write(dir + "/First.qml", "import QtQuick\nItem { objectName: \"firstCard\"; implicitHeight: 20 }\n");
    }
    void start(const QByteArray &extra = {})
    {
        madeUpPlugin();
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ " + extra + "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
              "[ { \"plugin\": \"ushellnt.widget.volume\" }, { \"plugin\": \"ushellnt.widget.brightness\" }, "
              "{ \"plugin\": \"ushellnt.widget.control\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {m_dir.filePath("plugins"), TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    static QStringList ids(const QVariantList &cards, bool shownOnly = false)
    {
        QStringList list;
        for (const QVariant &v : cards)
            if (!shownOnly || !v.toMap().value("hidden").toBool())
                list << v.toMap().value("id").toString();
        return list;
    }
    QString msg(const QStringList &args)
    {
        bool ok = false;
        return m_host->command(args, &ok);
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    QQuickItem *panel()
    {
        QQuickView *w = m_host->panels()->window(kPanel);
        return w ? w->rootObject() : nullptr;
    }
    // The OSD's view of a service, so a test changes the mock through it.
    QObject *osdService(const char *name)
    {
        QQuickItem *root = m_host->osd() ? m_host->osd()->window()->rootObject() : nullptr;
        return root ? root->property(name).value<QObject *>() : nullptr;
    }
    // The service behind a QML proxy: the proxy's methods are JavaScript
    // functions taking (...args), with no typed slot C++ could invoke.
    static QObject *replicaOf(QObject *proxy)
    {
        return proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        LayoutIO::setLocked(false);
    }

    // The cards the plugins offer, in their manifests' order; one whose
    // file would be outside its plugin's folder is left out.
    void cardsFromManifests()
    {
        start();
        ControlCenter cc;
        const QVariantList cards = cc.cards();
        QCOMPARE(ids(cards), QStringList({"org.example.cards/first",
                                          "ushellnt.panel.control/quick",
                                          "ushellnt.widget.volume/volume",
                                          "ushellnt.widget.brightness/brightness",
                                          "ushellnt.widget.nowplaying/now-playing",
                                          "ushellnt.widget.battery/battery",
                                          "ushellnt.panel.control/notifications"}));
        const QVariantMap first = cards.first().toMap();
        QCOMPARE(first.value("name").toString(), QString("First of all"));
        QCOMPARE(first.value("plugin").toString(), QString("org.example.cards"));
        QVERIFY(QFile::exists(first.value("url").toUrl().toLocalFile()));
        for (const QVariant &v : cards) {
            QVERIFY(!v.toMap().value("hidden").toBool());
            QVERIFY2(QFile::exists(v.toMap().value("url").toUrl().toLocalFile()), qPrintable(v.toMap().value("id").toString()));
        }
        QVERIFY(!ids(cards).contains("org.example.cards/escape"));
    }

    // Hide, show and move: the layout's "controlCenter", one undo step
    // each; refused while the layout is locked.
    void hideAndMoveWithUndo()
    {
        start();
        ControlCenter cc;
        const QStringList before = ids(cc.cards());

        QCOMPARE(cc.setHidden("ushellnt.widget.battery/battery", true), QString());
        QVERIFY(!ids(cc.cards(), true).contains("ushellnt.widget.battery/battery"));
        QCOMPARE(ids(cc.cards()), before); // still listed, for Arrange
        const QJsonObject saved = LayoutEditor::instance()->json().value("controlCenter").toObject();
        QCOMPARE(saved.value("hidden").toArray(), QJsonArray({"ushellnt.widget.battery/battery"}));
        QCOMPARE(cc.setHidden("ushellnt.widget.battery/battery", true), QString()); // so already: no step

        QCOMPARE(cc.move("ushellnt.panel.control/notifications", 0), QString());
        QCOMPARE(ids(cc.cards()).first(), QString("ushellnt.panel.control/notifications"));

        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(ids(cc.cards()), before);
        QVERIFY(!ids(cc.cards(), true).contains("ushellnt.widget.battery/battery"));
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(ids(cc.cards(), true), before);
        QCOMPARE(msg({"redo"}), QString("redo done"));
        QVERIFY(!ids(cc.cards(), true).contains("ushellnt.widget.battery/battery"));

        QCOMPARE(cc.setHidden("no.such/card", true), QString("unknown"));
        QCOMPARE(cc.move("no.such/card", 1), QString("unknown"));

        QVERIFY(LayoutIO::setLocked(true));
        QCOMPARE(cc.setHidden("ushellnt.widget.volume/volume", true), QString("locked"));
        QCOMPARE(cc.move("ushellnt.widget.volume/volume", 3), QString("locked"));
        QVERIFY(LayoutIO::setLocked(false));
    }

    // The Control Center's footer: the power button offers "Restart
    // µShellNT" and "Quit µShellNT", the same way out as `ushellnt msg
    // restart|quit` (a dry run here); the other icons arrange the cards and
    // open the Settings.
    void leaveTheShell()
    {
        qputenv("USHELLNT_QUIT_DRYRUN", "1");
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QQuickItem *footer = find(root, "footer");
        QVERIFY(footer);
        QVERIFY(footer->isVisible());
        QVERIFY(!find(footer, "restartShell")->isVisible());
        QVERIFY(find(footer, "arrange")->isVisible());
        QVERIFY(find(footer, "shellSettings")->isVisible());
        QMetaObject::invokeMethod(find(footer, "power"), "clicked");
        QTRY_VERIFY(root->property("leaving").toBool());
        QTRY_VERIFY(find(footer, "restartShell")->isVisible());
        QVERIFY(!find(footer, "arrange")->isVisible());
        QVERIFY(!find(root, "quitWarning")->isVisible()); // the taskbar is not hidden
        QMetaObject::invokeMethod(find(footer, "restartShell"), "clicked");
        QCOMPARE(Host::lastLeave(), QString("restart"));
        QMetaObject::invokeMethod(find(footer, "quitShell"), "clicked");
        QCOMPARE(Host::lastLeave(), QString("quit"));
        QVERIFY(!root->property("leaving").toBool());
        // msg goes the same way.
        QCOMPARE(msg({"restart"}), QString("restarting"));
        QCOMPARE(Host::lastLeave(), QString("restart"));
        QCOMPARE(msg({"quit"}), QString("bye"));
        QCOMPARE(Host::lastLeave(), QString("quit"));
        // Arranging hides the footer; Esc comes back from it, then closes.
        QMetaObject::invokeMethod(find(footer, "arrange"), "clicked");
        QTRY_VERIFY(!footer->isVisible());
        QVERIFY(find(root, "header")->isVisible());
        QMetaObject::invokeMethod(find(root, "back"), "clicked");
        QTRY_VERIFY(!root->property("arranging").toBool());
        QTRY_VERIFY(footer->isVisible());
        QCOMPARE(msg({"control", "close"}), QString("closed"));
        qunsetenv("USHELLNT_QUIT_DRYRUN");
    }

    void panelShowsCards()
    {
        start("\"controlCenter\": { \"hidden\": [\"ushellnt.widget.battery/battery\"] }, ");
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QTRY_VERIFY(find(root, "card:ushellnt.widget.volume/volume"));
        QTRY_VERIFY(find(root, "volumeCard"));
        QTRY_VERIFY(find(root, "firstCard"));
        QTRY_VERIFY(find(root, "notificationsNote"));
        QVERIFY(!find(root, "card:ushellnt.widget.battery/battery"));
        QVERIFY(!find(root, "noCards")->isVisible());
        // The mock's volume on the card.
        QTRY_COMPARE(find(find(root, "volumeCard"), "percent")->property("text").toString(), QString("50%"));

        // The ring round a card is the keyboard's: a click on the slider
        // drew it too.
        QQuickItem *sound = find(root, "card:ushellnt.widget.volume/volume");
        QQuickItem *slider = find(sound, "slider");
        QVERIFY(slider && slider->isEnabled());
        const auto ring = [&] {
            return find(sound, "cardBox")->property("border").value<QObject *>()->property("width").toReal();
        };
        root->window()->requestActivate();
        QTRY_VERIFY(root->window()->isActive());
        slider->forceActiveFocus(Qt::MouseFocusReason);
        QTRY_VERIFY(sound->hasActiveFocus());
        QCOMPARE(ring(), 0.0);
        find(root, "arrange")->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(!sound->hasActiveFocus());
        slider->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(sound->hasActiveFocus() && ring() > 0);

        // Arrange lists every card, the hidden one unchecked; a check shows it.
        QMetaObject::invokeMethod(find(root, "arrange"), "clicked");
        QTRY_VERIFY(root->property("arranging").toBool());
        QQuickItem *row = find(root, "arrange:ushellnt.widget.battery/battery");
        QVERIFY(row);
        QQuickItem *box = find(row, "shown");
        QCOMPARE(box->property("checked").toBool(), false);
        QMetaObject::invokeMethod(box, "toggle");
        QMetaObject::invokeMethod(box, "toggled");
        QTRY_VERIFY(ids(ControlCenter().cards(), true).contains("ushellnt.widget.battery/battery"));
        // Down moves it one place.
        QQuickItem *first = find(root, "arrange:org.example.cards/first");
        QMetaObject::invokeMethod(find(first, "down"), "clicked");
        QTRY_COMPARE(ids(ControlCenter().cards()).value(1), QString("org.example.cards/first"));

        QCOMPARE(msg({"control", "close"}), QString("closed"));
        QVERIFY(!m_host->panels()->isOpen(kPanel));
    }

    // More cards than its height holds: opened again it starts at its first
    // cards, also when it was left scrolled down. It came up at the end of
    // its list instead (0.1.0.5: the row of tiles gone from the second
    // opening on, with a few notifications).
    void opensAgainAtTheTop()
    {
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *none = nullptr;
        QTRY_VERIFY((none = find(panel(), "noCards")));
        QQuickItem *list = none->parentItem();
        QQuickItem *view = list;
        while (view && !view->property("contentY").isValid())
            view = view->parentItem();
        QVERIFY(view);
        auto *tall = new QQuickItem(list);
        tall->setSize(QSizeF(10, 2000));
        QTRY_VERIFY(view->height() > 0 && view->property("contentHeight").toDouble() > view->height() + 500);

        for (double left : {0.0, 300.0}) { // where it was when it was closed
            view->setProperty("contentY", left);
            QCOMPARE(msg({"control", "close"}), QString("closed"));
            QTRY_VERIFY(!m_host->panels()->isOpen(kPanel));
            QCOMPARE(msg({"control", "open"}), QString("open"));
            QTRY_VERIFY(panel() && panel()->window()->isActive());
            QVERIFY(view->window() == panel()->window()); // the kept one, not a new one
            QTest::qWait(100); // the keyboard's item is brought into view as the window gets it
            QCOMPARE(view->property("contentY").toDouble(), 0.0);
        }
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // Every control Tab reaches in the Control Center - the cards, Arrange's
    // rows - has a name for Narrator: its Accessible.name, else the text Qt
    // Quick Controls name it by (a button's text longer than a lone symbol,
    // a field's placeholder). Nothing is let off: an icon-only button
    // without a name is a button Narrator reads as "button".
    void everyControlHasAName()
    {
        auto nameOf = [](QQuickItem *item) {
            QQmlContext *context = qmlContext(item);
            const QString own = context ? QQmlProperty(item, "Accessible.name", context).read().toString() : QString();
            if (!own.isEmpty())
                return own;
            for (const char *p : {"text", "placeholderText"}) {
                const QString s = item->property(p).toString().trimmed();
                if (s.size() > 2)
                    return s;
            }
            return QString();
        };
        auto unnamed = [&](QQuickItem *root) {
            QStringList missing;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                if (!item->isVisible())
                    return;
                if (item->activeFocusOnTab() && item->isEnabled()) {
                    if (nameOf(item).isEmpty())
                        missing << QString("%1 \"%2\"").arg(item->metaObject()->className(), item->objectName());
                    return; // a control's parts are its own
                }
                for (QQuickItem *c : item->childItems())
                    walk(c);
            };
            walk(root);
            return missing;
        };
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QTRY_VERIFY(find(root, "volumeCard") && find(root, "notificationsNote"));
        QStringList missing = unnamed(root);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(", ")));
        // The volume slider says its value, not a bare 0..1.
        QQuickItem *slider = find(find(root, "volumeCard"), "slider");
        QVERIFY(slider);
        QCOMPARE(nameOf(slider), QString("Volume"));
        QTRY_COMPARE(QQmlProperty(slider, "Accessible.description", qmlContext(slider)).read().toString(), QString("50%"));

        QMetaObject::invokeMethod(find(root, "arrange"), "clicked");
        QTRY_VERIFY(root->property("arranging").toBool());
        missing = unnamed(root);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(", ")));
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // The OSD: nothing at the start, then a change of the mock's volume or
    // brightness shows it - without the focus, letting clicks through -
    // and it goes again; not while the Control Center is open; never with
    // "osd": "off".
    void osdShowsAndGoes()
    {
        start("\"osd\": \"bottom\", ");
        Osd *osd = m_host->osd();
        QVERIFY(osd);
        osd->setTimeout(300);
        QTest::qWait(500);
        QVERIFY(!osd->isShowing()); // the first values show nothing
        QQuickView *w = osd->window();
        QVERIFY(w->flags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(w->flags() & Qt::WindowTransparentForInput);

        QObject *audio = osdService("audio");
        QVERIFY(audio);
        QTRY_VERIFY(audio->property("available").toBool());
        // Never the keyboard: marked (selfShownWindowsLeaveTheKeyboard shows
        // the bar with the keyboard keeping it while the OSD is up).
        QVERIFY(NoActivate::refuses(w));
        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestVolume", Q_ARG(double, 0.7)));
        QTRY_VERIFY(osd->isShowing());
        QQuickItem *root = w->rootObject();
        QCOMPARE(root->property("kind").toString(), QString("volume"));
        QCOMPARE(qRound(root->property("value").toDouble() * 100), 70);
        QCOMPARE(root->property("label").toString(), QString("Mock speakers"));
        // At the bottom of the screen it shows on.
        QVERIFY(w->screen());
        QVERIFY(w->position().y() > w->screen()->availableGeometry().center().y());
        QTRY_VERIFY_WITH_TIMEOUT(!osd->isShowing(), TestTime::ms(3000));

        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestMuted", Q_ARG(bool, true)));
        QTRY_VERIFY(osd->isShowing());
        QCOMPARE(root->property("muted").toBool(), true);
        QCOMPARE(find(root, "osdValue")->property("text").toString(), QString("Muted"));
        QTRY_VERIFY_WITH_TIMEOUT(!osd->isShowing(), TestTime::ms(3000));
        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestMuted", Q_ARG(bool, false)));
        QTRY_VERIFY(osd->isShowing());
        QTRY_VERIFY_WITH_TIMEOUT(!osd->isShowing(), TestTime::ms(3000));

        QObject *brightness = osdService("brightness");
        QVERIFY(brightness);
        QTRY_VERIFY(brightness->property("available").toBool());
        QVERIFY(QMetaObject::invokeMethod(replicaOf(brightness), "setBrightness", Q_ARG(QString, "d2"), Q_ARG(double, 0.8)));
        QTRY_VERIFY(osd->isShowing());
        QCOMPARE(root->property("kind").toString(), QString("brightness"));
        QCOMPARE(root->property("label").toString(), QString("Mock right"));
        QCOMPARE(qRound(root->property("value").toDouble() * 100), 80);
        QTRY_VERIFY_WITH_TIMEOUT(!osd->isShowing(), TestTime::ms(3000));

        // The Control Center open: its sliders say it.
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestVolume", Q_ARG(double, 0.4)));
        QTest::qWait(400);
        QVERIFY(!osd->isShowing());
        QCOMPARE(msg({"control", "close"}), QString("closed"));

        // Off in the layout.
        QVERIFY(LayoutEditor::instance()->setValue("osd", "off"));
        QCOMPARE(osd->place(), QString("off"));
        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestVolume", Q_ARG(double, 0.6)));
        QTest::qWait(400);
        QVERIFY(!osd->isShowing());
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(osd->place(), QString("bottom"));
    }

    // Windows that show themselves never take the keyboard: the OSD on a
    // volume key, a notice arriving. A bar the keyboard was taken into
    // (Win+T) keeps it through both - on a platform that activates what it
    // shows (offscreen) it is handed back at once.
    void selfShownWindowsLeaveTheKeyboard()
    {
        start("\"osd\": \"bottom\", ");
        Osd *osd = m_host->osd();
        QVERIFY(osd);
        osd->setTimeout(2000);
        QQuickView *osdWindow = osd->window();
        QVERIFY(osdWindow);
        QVERIFY(NoActivate::refuses(osdWindow));
        QVERIFY(osdWindow->flags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(m_host->notices());
        QQuickView *noticeWindow = m_host->notices()->window();
        QVERIFY(noticeWindow);
        QVERIFY(NoActivate::refuses(noticeWindow));
        const QList<Surface *> bars = m_host->surfaces();
        QVERIFY(!bars.isEmpty());
        for (Surface *s : bars)
            QVERIFY(NoActivate::refuses(s));

        // The keyboard into the first bar, as Win+T does.
        Surface *bar = bars.first();
        QTRY_VERIFY(bar->isExposed());
        QQuickItem *item = bar->rootObject();
        QVERIFY(item);
        QVERIFY(BarFocus::instance()->take(item));
        QVERIFY(!NoActivate::refuses(bar)); // the flag lifted while it has it
        QTRY_VERIFY(bar->isActive());
        QTRY_VERIFY(item->hasActiveFocus());

        // A volume key: the OSD shows, the bar keeps the keyboard.
        QObject *audio = osdService("audio");
        QVERIFY(audio);
        QTRY_VERIFY(audio->property("available").toBool());
        QTest::qWait(500); // the first values show nothing
        QVERIFY(QMetaObject::invokeMethod(replicaOf(audio), "requestVolume", Q_ARG(double, 0.3)));
        QTRY_VERIFY(osd->isShowing());
        QTest::qWait(TestTime::ms(200)); // a platform's activation arrives queued
        QTRY_COMPARE(QGuiApplication::focusWindow(), static_cast<QWindow *>(bar));
        QCOMPARE(BarFocus::instance()->window(), static_cast<QWindow *>(bar));
        QTRY_VERIFY(item->hasActiveFocus());

        // A notice arrives: the same.
        bool ok = false;
        QCOMPARE(m_host->command({"notify", "Backup", "copied"}, &ok), QString("Backup"));
        QVERIFY(ok);
        QTRY_VERIFY(noticeWindow->isVisible());
        QTest::qWait(TestTime::ms(200));
        QTRY_COMPARE(QGuiApplication::focusWindow(), static_cast<QWindow *>(bar));
        QCOMPARE(BarFocus::instance()->window(), static_cast<QWindow *>(bar));
        QTRY_VERIFY(item->hasActiveFocus());

        // Given back: the bar refuses the keyboard again.
        BarFocus::instance()->giveBack(false);
        QVERIFY(!BarFocus::instance()->window());
        QVERIFY(NoActivate::refuses(bar));
    }

    // The helper by itself: the mark and the flag, lifted and put back.
    void noActivateHelper()
    {
        QWindow w;
        QVERIFY(!NoActivate::refuses(&w));
        NoActivate::apply(&w);
        QVERIFY(w.flags() & Qt::WindowDoesNotAcceptFocus);
        QVERIFY(NoActivate::refuses(&w));
        QVERIFY(w.property("_q_showWithoutActivating").toBool());
        w.setFlag(Qt::WindowDoesNotAcceptFocus, false);
        NoActivate::sync(&w);
        QVERIFY(!NoActivate::refuses(&w)); // marked, but the flag is down
        w.setFlag(Qt::WindowDoesNotAcceptFocus, true);
        NoActivate::sync(&w);
        QVERIFY(NoActivate::refuses(&w));
        // A window never marked is never refused, whatever its flags.
        QWindow plain;
        plain.setFlag(Qt::WindowDoesNotAcceptFocus, true);
        QVERIFY(!NoActivate::refuses(&plain));
        NoActivate::sync(&plain); // harmless
    }

    // The default place when the layout says nothing: the top on Windows
    // (its own flyout is at the bottom), the bottom elsewhere.
    void osdDefaultPlace()
    {
        start();
        QVERIFY(m_host->osd());
#ifdef Q_OS_WIN
        QCOMPARE(m_host->osd()->place(), QString("top"));
#else
        QCOMPARE(m_host->osd()->place(), QString("bottom"));
#endif
        QVERIFY(msg({"keys"}).contains(currentPlatform() == "windows" ? "Ctrl+Alt+Shift+Q" : "ushellnt msg control"));
    }

    // The user's own card: a mode switch and a shell button, one undo step
    // each; only what the closed list allows; refused while the layout is
    // locked; in an export without its paths; shown and working in the panel.
    void myOwnCards()
    {
        // Modes only write down what they would change - never the real power plan.
        qputenv("USHELLNT_MODES_DRYRUN", m_dir.filePath("modes.log").toLocal8Bit());
        start();
        MyCards mine;
        ControlCenter cc;

        const QVariantMap added = mine.addCard("Evening");
        QCOMPARE(added.value("reason").toString(), QString());
        const QString id = added.value("id").toString();
        QCOMPARE(id, QString("c1"));
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"label", "Cinema"}, {"state", "mode:cinema"}}), QString());
        QCOMPARE(mine.addItem(id, {{"kind", "shell"}, {"label", "Palette"}, {"action", QStringList{"palette", "open"}}}), QString());

        // Nothing outside the list: no other commands, no paths in a command,
        // no relative files, no kinds of its own.
        QCOMPARE(mine.addItem(id, {{"kind", "shell"}, {"action", QStringList{"quit"}}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "shell"}, {"action", QStringList{"layout", "export", "C:/x.json"}}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "shell"}, {"action", QStringList{"preset", "--all"}}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "open"}, {"target", "reports/x.txt"}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "open"}, {"target", "javascript:alert(1)"}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "script"}, {"label", "x"}}), QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"state", "wifi"}}), QString("invalid"));
        QCOMPARE(mine.addItem("c9", {{"kind", "switch"}, {"state", "layoutLock"}}), QString("unknown"));

        QVariantMap card = mine.card(id);
        QCOMPARE(card.value("title").toString(), QString("Evening"));
        QCOMPARE(card.value("items").toList().size(), 2);
        // In the Control Center after the plugins' cards.
        QCOMPARE(ids(cc.cards()).last(), QString("my/c1"));
        QCOMPARE(cc.cards().last().toMap().value("name").toString(), QString("Evening"));
        QVERIFY(cc.cards().last().toMap().value("mine").toBool());

        // Moving and renaming; each one step.
        QCOMPARE(mine.moveItem(id, 1, 0), QString());
        QCOMPARE(mine.card(id).value("items").toList().first().toMap().value("kind").toString(), QString("shell"));
        QCOMPARE(mine.renameCard(id, "  Night  "), QString());
        QCOMPARE(mine.card(id).value("title").toString(), QString("Night"));
        QCOMPARE(msg({"undo"}), QString("undo done")); // the name
        QCOMPARE(mine.card(id).value("title").toString(), QString("Evening"));
        QCOMPARE(msg({"undo"}), QString("undo done")); // the move
        QCOMPARE(mine.card(id).value("items").toList().first().toMap().value("kind").toString(), QString("switch"));
        QCOMPARE(msg({"undo"}), QString("undo done")); // the button
        QCOMPARE(mine.card(id).value("items").toList().size(), 1);
        QCOMPARE(msg({"redo"}), QString("redo done"));
        QCOMPARE(mine.card(id).value("items").toList().size(), 2);

        // Locked: nothing changes.
        QVERIFY(LayoutIO::setLocked(true));
        QCOMPARE(mine.addCard("Other").value("reason").toString(), QString("locked"));
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"state", "layoutLock"}}), QString("locked"));
        QCOMPARE(mine.renameCard(id, "x"), QString("locked"));
        QCOMPARE(mine.removeItem(id, 0), QString("locked"));
        QCOMPARE(mine.removeCard(id), QString("locked"));
        QVERIFY(LayoutIO::setLocked(false));

        // An export keeps the card; a file's path stays on this computer.
        const QString folder = QDir::toNativeSeparators(m_dir.filePath("reports"));
        QDir().mkpath(folder);
        QCOMPARE(mine.addItem(id, {{"kind", "open"}, {"label", "Reports"}, {"target", folder}}), QString());
        QCOMPARE(mine.card(id).value("items").toList().size(), 3);
        const QString file = m_dir.filePath("export.json");
        QString error;
        QVERIFY2(LayoutIO::exportTo(file, &error), qPrintable(error));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject layout = QJsonDocument::fromJson(f.readAll()).object().value("layout").toObject();
        const QJsonArray cards = layout.value("myCards").toArray();
        QCOMPARE(cards.size(), 1);
        QCOMPARE(cards.first().toObject().value("title").toString(), QString("Evening"));
        const QVariantMap exported = MyCards::cardsIn(layout).first().toMap();
        QCOMPARE(exported.value("items").toList().size(), 2); // the mode switch and the palette button
        QCOMPARE(exported.value("left").toInt(), 1);          // the folder, without its path
        QVERIFY(!QString::fromUtf8(QJsonDocument(layout).toJson()).contains(QDir::fromNativeSeparators(folder)));
        QCOMPARE(mine.removeItem(id, 2), QString());

        // The panel: the card shows; its switch starts the mode, its button opens the palette.
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QTRY_VERIFY(find(root, "myCard:c1"));
        QQuickItem *cardItem = find(root, "myCard:c1");
        QTRY_VERIFY(find(cardItem, "myItem:0"));
        QQuickItem *modeSwitch = find(cardItem, "myItem:0");
        QQuickItem *paletteButton = find(cardItem, "myItem:1");
        QVERIFY(paletteButton);
        QVERIFY(!modeSwitch->property("checked").toBool());
        QMetaObject::invokeMethod(modeSwitch, "clicked");
        QTRY_COMPARE(Modes::instance()->active(), QString("cinema"));
        QTRY_VERIFY(modeSwitch->property("checked").toBool());
        QMetaObject::invokeMethod(modeSwitch, "clicked");
        QTRY_COMPARE(Modes::instance()->active(), QString());
        QMetaObject::invokeMethod(paletteButton, "clicked");
        QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.palette"));

        // Arrange lists it with Edit; the editor deletes it (one step back).
        QMetaObject::invokeMethod(find(root, "arrange"), "clicked");
        QTRY_VERIFY(find(root, "arrange:my/c1"));
        QQuickItem *edit = find(find(root, "arrange:my/c1"), "edit");
        QVERIFY(edit && edit->isVisible());
        QMetaObject::invokeMethod(edit, "clicked");
        QTRY_VERIFY(find(root, "myCardEditor"));
        // The installed apps to choose from: their rows come empty and are
        // filled in a moment later.
        const auto names = [&] {
            QStringList out;
            for (const QVariant &v : find(root, "myCardEditor")->property("appList").value<QJSValue>().toVariant().toList())
                out << v.toMap().value("label").toString();
            return out.join(' ');
        };
        QTRY_COMPARE(names(), QString("Calculator Notepad"));
        QMetaObject::invokeMethod(find(root, "myCardDelete"), "clicked");
        QTRY_VERIFY(mine.cards().isEmpty());
        QVERIFY(!ids(cc.cards()).contains("my/c1"));
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(mine.cards().size(), 1);

        qunsetenv("USHELLNT_MODES_DRYRUN");
    }
    // Changing an item in place, pages of Windows' Settings, the text-size
    // switch and the limits: one undo step each, the same closed list.
    void myOwnCardsEditing()
    {
        start();
        MyCards mine;
        const QString id = mine.addCard("Desk").value("id").toString();
        QCOMPARE(id, QString("c1"));
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"label", "Cinema"}, {"state", "mode:cinema"}}), QString());

        // A page of Windows' Settings by its name only.
        QVERIFY(MyCards::allowedTarget("ms-settings:sound"));
        QVERIFY(MyCards::allowedTarget("ms-settings:privacy-microphone"));
        QVERIFY(!MyCards::allowedTarget("ms-settings:"));
        QVERIFY(!MyCards::allowedTarget("ms-settings:sound?x=1"));
        QVERIFY(!MyCards::allowedTarget("ms-settings:../../x"));
        QVERIFY(!MyCards::allowedTarget("ms-settings:a/b"));
        QVERIFY(!MyCards::allowedTarget("ms-appinstaller:?source=https://example.com/x.appinstaller"));
        QCOMPARE(mine.addItem(id, {{"kind", "open"}, {"label", "Sound"}, {"target", "ms-settings:sound"}}), QString());
        QCOMPARE(mine.card(id).value("items").toList().size(), 2);

        // Only the keys of its kind are kept.
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"label", "Text"}, {"state", "followTextScale"}, {"run", "cmd.exe"},
                                   {"args", QStringList{"/c", "x"}}}), QString());
        const QJsonArray stored = LayoutEditor::instance()->json().value("myCards").toArray().first().toObject().value("items").toArray();
        QCOMPARE(stored.size(), 3);
        QVERIFY(!stored.at(2).toObject().contains("run"));
        QVERIFY(!stored.at(2).toObject().contains("args"));

        // No program of the user's own, no state read from one.
        QCOMPARE(mine.addItem(id, {{"kind", "command"}, {"label", "x"}, {"run", "notepad.exe"}, {"args", QStringList{"a.txt"}}}),
                 QString("invalid"));
        QCOMPARE(mine.addItem(id, {{"kind", "toggle"}, {"label", "x"}, {"on", QVariantMap{{"run", "x.exe"}}}}), QString("invalid"));

        // The text-size switch follows the layout's "followTextScale".
        QVERIFY(MyCards::followsTextScale());
        QVERIFY(LayoutEditor::instance()->setValues(QJsonObject{{"followTextScale", false}}));
        QVERIFY(!MyCards::followsTextScale());
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QVERIFY(MyCards::followsTextScale());

        // Renamed in place: one step; the same again: no step.
        QCOMPARE(mine.updateItem(id, 1, {{"kind", "open"}, {"label", "Sound settings"}, {"target", "ms-settings:sound"}}), QString());
        QCOMPARE(mine.card(id).value("items").toList().at(1).toMap().value("label").toString(), QString("Sound settings"));
        QCOMPARE(mine.updateItem(id, 1, {{"kind", "open"}, {"label", "Sound settings"}, {"target", "ms-settings:sound"}}), QString());
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(mine.card(id).value("items").toList().at(1).toMap().value("label").toString(), QString("Sound"));
        // What it does changed too - within the list only.
        QCOMPARE(mine.updateItem(id, 0, {{"kind", "switch"}, {"label", "Game"}, {"state", "mode:game"}}), QString());
        QCOMPARE(mine.card(id).value("items").toList().at(0).toMap().value("state").toString(), QString("mode:game"));
        QCOMPARE(mine.updateItem(id, 0, {{"kind", "switch"}, {"label", "Wi-Fi"}, {"state", "wifi"}}), QString("invalid"));
        QCOMPARE(mine.updateItem(id, 0, {{"kind", "shell"}, {"label", "Quit"}, {"action", QStringList{"quit"}}}), QString("invalid"));
        QCOMPARE(mine.updateItem(id, 9, {{"kind", "switch"}, {"label", "x"}, {"state", "layoutLock"}}), QString("unknown"));
        QCOMPARE(mine.updateItem("c9", 0, {{"kind", "switch"}, {"label", "x"}, {"state", "layoutLock"}}), QString("unknown"));
        QVERIFY(LayoutIO::setLocked(true));
        QCOMPARE(mine.updateItem(id, 0, {{"kind", "switch"}, {"label", "Cinema"}, {"state", "mode:cinema"}}), QString("locked"));
        QVERIFY(LayoutIO::setLocked(false));

        // Adding and removing a card: one step each.
        QCOMPARE(mine.addCard("Second").value("id").toString(), QString("c2"));
        QCOMPARE(mine.cards().size(), 2);
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(mine.cards().size(), 1);
        QCOMPARE(mine.removeCard(id), QString());
        QVERIFY(mine.cards().isEmpty());
        QCOMPARE(msg({"undo"}), QString("undo done"));
        QCOMPARE(mine.cards().size(), 1);

        // The limits: 20 cards, 24 items on one, a name cut to 60 characters.
        for (int n = mine.cards().size(); n < MyCards::kMaxCards; ++n)
            QCOMPARE(mine.addCard(QString("Card %1").arg(n)).value("reason").toString(), QString());
        QCOMPARE(mine.addCard("One too many").value("reason").toString(), QString("invalid"));
        for (int n = mine.card(id).value("items").toList().size(); n < MyCards::kMaxItems; ++n)
            QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"label", QString("S%1").arg(n)}, {"state", "layoutLock"}}), QString());
        QCOMPARE(mine.addItem(id, {{"kind", "switch"}, {"label", "One too many"}, {"state", "layoutLock"}}), QString("invalid"));
        QCOMPARE(mine.renameCard(id, QString(100, QChar('x'))), QString());
        QCOMPARE(mine.card(id).value("title").toString().size(), MyCards::kMaxText);
    }

    // The Sound card with the mock's speakers: the device's name and its
    // volume; Mute mutes the device (the label says so, the button offers
    // Unmute), M on the slider unmutes it, a drag sets the volume.
    void volumeCardMuteAndKeys()
    {
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(panel(), "volumeCard")));
        QTRY_COMPARE(find(card, "device")->property("text").toString(), QString("Mock speakers"));
        QTRY_COMPARE(find(card, "percent")->property("text").toString(), QString("50%"));
        QQuickItem *mute = find(card, "mute");
        QVERIFY(mute);
        auto nameOf = [](QQuickItem *item) {
            return QQmlProperty(item, "Accessible.name", qmlContext(item)).read().toString();
        };
        QCOMPARE(nameOf(mute), QString("Mute"));

        QMetaObject::invokeMethod(mute, "clicked");
        QTRY_COMPARE(find(card, "percent")->property("text").toString(), QString("Muted"));
        QVERIFY(card->property("muted").toBool());
        QCOMPARE(nameOf(mute), QString("Unmute"));

        QQuickItem *slider = find(card, "slider");
        QVERIFY(slider);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_M, Qt::NoModifier, QString("m"));
        QCoreApplication::sendEvent(slider, &press);
        QVERIFY(press.isAccepted());
        QTRY_COMPARE(find(card, "percent")->property("text").toString(), QString("50%"));
        QVERIFY(!card->property("muted").toBool());

        slider->setProperty("value", 0.25);
        QMetaObject::invokeMethod(slider, "moved");
        QTRY_COMPARE(find(card, "percent")->property("text").toString(), QString("25%"));
        QCOMPARE(qRound(card->property("volume").toDouble() * 100), 25);
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // The Now Playing card with the mock player: the song, previous and
    // next walk the mock's three songs, play / pause follows the player.
    void nowPlayingCardButtons()
    {
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *frame = nullptr;
        QTRY_VERIFY((frame = find(panel(), "card:ushellnt.widget.nowplaying/now-playing")));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(frame, "nowPlayingCard")));
        QTRY_VERIFY_WITH_TIMEOUT(card->property("has").toBool(), TestTime::ms(10000));
        QTRY_COMPARE(find(card, "title")->property("text").toString(), QString("First song"));
        QVERIFY(card->property("playing").toBool());

        QMetaObject::invokeMethod(find(card, "previous"), "clicked");
        QTRY_COMPARE(find(card, "title")->property("text").toString(), QString("Third song"));
        QMetaObject::invokeMethod(find(card, "next"), "clicked");
        QTRY_COMPARE(find(card, "title")->property("text").toString(), QString("First song"));

        QQuickItem *playPause = find(card, "playPause");
        QVERIFY(playPause);
        QMetaObject::invokeMethod(playPause, "clicked");
        QTRY_VERIFY(!card->property("playing").toBool());
        QCOMPARE(QQmlProperty(playPause, "Accessible.name", qmlContext(playPause)).read().toString(), QString("Play"));
        QMetaObject::invokeMethod(playPause, "clicked");
        QTRY_VERIFY(card->property("playing").toBool());
        QCOMPARE(QQmlProperty(playPause, "Accessible.name", qmlContext(playPause)).read().toString(), QString("Pause"));
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // The Battery card with the mock's laptop: on battery, 15 % (a warning
    // colour at 20 % or less), an hour and a half left.
    void batteryCardShowsTheMock()
    {
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(panel(), "batteryCard")));
        QTRY_COMPARE(find(card, "percent")->property("text").toString(), QString("15%"));
        QCOMPARE(find(card, "state")->property("text").toString(), QString("On battery"));
        QQuickItem *left = find(card, "timeLeft");
        QVERIFY(left);
        QVERIFY(left->isVisible());
        QCOMPARE(left->property("text").toString(), QString("1 h 30 min left"));
        // Low and not charging: not the plain text colour.
        QVERIFY(find(card, "percent")->property("color") != find(card, "state")->property("color"));
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // The tiles' pages: the Mode tile's chevron opens the Mode page - a
    // mode's button starts it and again ends it (Cinema offers the night
    // light settings while it is on), the tile then ends it with a click;
    // the Do not disturb page turns it on for an hour, until tomorrow or
    // until turned off, and says when it ends. Back (and Esc) return to
    // the cards.
    void tilePagesStartAndEnd()
    {
        // A PC without a battery: Windows keeps its presentation settings
        // to laptops, and the page must not promise them.
        const QString modesLog = m_dir.filePath("pages.log");
        qputenv("USHELLNT_MODES_DRYRUN", modesLog.toLocal8Bit());
        QFile noBattery(modesLog + ".nobattery");
        QVERIFY(noBattery.open(QIODevice::WriteOnly));
        noBattery.close();
        auto real = qScopeGuard([] { qunsetenv("USHELLNT_MODES_DRYRUN"); });
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QQuickItem *tiles = nullptr;
        QTRY_VERIFY((tiles = find(root, "quickCard")));
        QCOMPARE(msg({"mode"}), QString("off"));

        QMetaObject::invokeMethod(find(tiles, "more:mode"), "clicked");
        QTRY_COMPARE(root->property("page").toString(), QString("mode"));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = find(root, "modePage")) && page->isVisible());
        QVERIFY(!find(root, "footer")->isVisible());
        QQuickItem *cinema = find(page, "mode:cinema");
        QVERIFY(cinema);
        QVERIFY(!cinema->property("checked").toBool());
        QVERIFY(!find(page, "nightLightSettings")->isVisible());
        QMetaObject::invokeMethod(cinema, "clicked");
        QTRY_COMPARE(msg({"mode"}).section('\n', 0, 0), QString("cinema"));
        QTRY_VERIFY(cinema->property("checked").toBool());
        QTRY_VERIFY(find(page, "nightLightSettings")->isVisible());
        QVERIFY(!find(page, "modeUntil")->isVisible()); // no end of its own
        QMetaObject::invokeMethod(cinema, "clicked");
        QTRY_COMPARE(msg({"mode"}), QString("off"));
        QTRY_VERIFY(!find(page, "nightLightSettings")->isVisible());
        QMetaObject::invokeMethod(find(page, "mode:presentation"), "clicked");
        QTRY_VERIFY2(find(page, "modeSays")->property("text").toString().contains("Windows' own still show"),
                     qPrintable(find(page, "modeSays")->property("text").toString()));
        QMetaObject::invokeMethod(find(page, "mode:presentation"), "clicked");
        QTRY_COMPARE(msg({"mode"}), QString("off"));

        // Esc: back to the cards, not closed.
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(root, &esc);
        QTRY_COMPARE(root->property("page").toString(), QString());
        QVERIFY(m_host->panels()->isOpen(kPanel));

        // A mode that is on: its tile ends it with a click.
        QCOMPARE(msg({"mode", "game"}).section('\n', 0, 0), QString("game"));
        QQuickItem *modeTile = find(tiles, "tile:mode");
        QVERIFY(modeTile);
        QMetaObject::invokeMethod(modeTile, "clicked");
        QTRY_COMPARE(msg({"mode"}), QString("off"));
        QCOMPARE(root->property("page").toString(), QString()); // no page for that
        // Off: its click opens the page.
        QMetaObject::invokeMethod(modeTile, "clicked");
        QTRY_COMPARE(root->property("page").toString(), QString("mode"));
        QMetaObject::invokeMethod(find(root, "back"), "clicked");
        QTRY_COMPARE(root->property("page").toString(), QString());

        QMetaObject::invokeMethod(find(tiles, "more:dnd"), "clicked");
        QTRY_COMPARE(root->property("page").toString(), QString("dnd"));
        QTRY_VERIFY((page = find(root, "dndPage")) && page->isVisible());
        QVERIFY(!find(page, "modeUntil")->isVisible());
        const QDateTime before = QDateTime::currentDateTime();
        QMetaObject::invokeMethod(find(page, "dndHour"), "clicked");
        QTRY_COMPARE(msg({"mode"}).section('\n', 0, 0), QString("dnd"));
        QVERIFY(Modes::instance());
        const QDateTime until = Modes::instance()->until();
        QVERIFY(until.isValid());
        QVERIFY2(qAbs(before.secsTo(until) - 3600) <= 60, qPrintable(until.toString(Qt::ISODate)));
        QTRY_VERIFY(find(page, "modeUntil")->isVisible());
        QVERIFY(find(page, "modeUntil")->property("text").toString().startsWith("Ends by itself at "));
        QVERIFY(find(page, "dndSwitch")->property("checked").toBool());

        QMetaObject::invokeMethod(find(page, "dndTomorrow"), "clicked");
        const QDateTime morning(QDate::currentDate().addDays(1), QTime(8, 0));
        QTRY_COMPARE(Modes::instance()->until(), morning);
        QMetaObject::invokeMethod(find(page, "dndOn"), "clicked");
        QTRY_VERIFY(!Modes::instance()->until().isValid());
        QCOMPARE(msg({"mode"}).section('\n', 0, 0), QString("dnd"));
        QTRY_VERIFY(!find(page, "modeUntil")->isVisible());
        QVERIFY(find(tiles, "tile:dnd"));

        QCOMPARE(msg({"mode", "off"}), QString("off"));
        QTRY_VERIFY(!find(page, "dndSwitch")->property("checked").toBool());
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // A finger on a tile: held it opens the tile's page, as a right click
    // does, and switches nothing; tapped it switches and opens nothing.
    void aFingerHeldOnATile()
    {
        qputenv("USHELLNT_MODES_DRYRUN", m_dir.filePath("held.log").toLocal8Bit());
        auto real = qScopeGuard([] { qunsetenv("USHELLNT_MODES_DRYRUN"); });
        static QPointingDevice *finger = QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen);
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *root = panel();
        QQuickItem *tiles = nullptr;
        QTRY_VERIFY((tiles = find(root, "quickCard")));
        // The tiles are made again when a service comes (the network's does
        // after the panel opened): not under the finger, and never kept.
        QTRY_VERIFY(tiles->property("netReady").toBool());
        QTest::qWait(300);
        const auto touch = [&](int ms) {
            QQuickItem *tile = find(tiles, "tile:dnd");
            QVERIFY(tile && tile->isVisible() && tile->height() > 0);
            QWindow *w = tile->window();
            const QPoint p = tile->mapToScene(QPointF(tile->width() / 2, tile->height() / 2)).toPoint();
            QTest::touchEvent(w, finger).press(0, p, w);
            QTest::qWait(ms);
            QTest::touchEvent(w, finger).release(0, p, w);
        };
        QCOMPARE(msg({"mode"}), QString("off"));
        touch(QGuiApplication::styleHints()->mousePressAndHoldInterval() + 300);
        QTRY_COMPARE(root->property("page").toString(), QString("dnd"));
        QTest::qWait(100);
        QCOMPARE(msg({"mode"}), QString("off"));

        QMetaObject::invokeMethod(find(root, "back"), "clicked");
        QTRY_COMPARE(root->property("page").toString(), QString());
        QTest::qWait(500); // the page's way back, and no double tap
        touch(40);
        QTRY_COMPARE(msg({"mode"}).section('\n', 0, 0), QString("dnd"));
        QTest::qWait(100);
        QCOMPARE(root->property("page").toString(), QString());
        QCOMPARE(msg({"mode", "off"}), QString("off"));
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // A tile's words stay inside its padding, whatever line height the
    // glyphs' font has (the state sat on the tile's bottom edge).
    void tilesKeepTheirPadding()
    {
        start();
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *tiles = nullptr;
        QTRY_VERIFY((tiles = find(panel(), "quickCard")));
        for (const char *id : {"tile:dnd", "tile:mode"}) {
            QQuickItem *tile = nullptr;
            QTRY_VERIFY2((tile = find(tiles, id)) && tile->height() > 0, id);
            QQuickItem *glyph = find(tile, "tileGlyph");
            QQuickItem *state = find(tile, "tileState");
            QVERIFY(glyph && state);
            const double padding = tile->property("bottomPadding").toDouble();
            QVERIFY(padding >= 10);
            const auto top = [&] { return glyph->mapToItem(tile, QPointF(0, 0)).y(); };
            const auto below = [&] { return tile->height() - state->mapToItem(tile, QPointF(0, state->height())).y(); };
            QTRY_VERIFY2(top() >= padding - 0.5 && below() >= padding - 0.5,
                         qPrintable(QString("%1: %2 px over the icon, %3 px under the state, tile %4 high")
                                        .arg(QLatin1String(id)).arg(top()).arg(below()).arg(tile->height())));
        }
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }

    // The button's tip would lie over the panel it opens: gone with the
    // click, not back while the panel is open, back once it is closed.
    void tipStaysOffTheOpenPanel()
    {
        start();
        QQuickItem *button = nullptr;
        for (Surface *s : m_host->surfaces())
            if (!button)
                button = find(s->rootObject(), "controlButton");
        QVERIFY(button);
        QObject *tip = TestItems::findChild<QObject *>(button, "controlTip");
        QVERIFY(tip);
        const auto shown = [tip] { return tip->property("visible").toBool(); };
        const auto centre = [button] { return button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint(); };
        const auto away = [button] {
            QTest::mouseMove(button->window(), QPoint(2, 2));
            QTest::qWait(100);
        };
        const auto over = [&] { // into the window, then on: the hover follows a move
            QTest::mouseMove(button->window(), centre() + QPoint(1, 0));
            QTest::qWait(50);
            QTest::mouseMove(button->window(), centre());
        };
        over();
        // Its key is read while the pointer waits, not as the tip opens: on
        // Windows a text that grows then ran out of the tip's window.
        const auto named = [tip] { return tip->property("text").toString().contains('('); };
        QTRY_VERIFY(named() || shown());
        QVERIFY(!shown());
        QTRY_VERIFY(shown());
        QVERIFY(named());
        auto *words = tip->property("contentItem").value<QQuickItem *>();
        QVERIFY(words);
        QTest::qWait(100);
        QVERIFY2(words->property("lineCount").toInt() == 1 && words->implicitWidth() <= words->width() + 1,
                 qPrintable(QString("%1: %2 lines, %3 px wide in %4").arg(tip->property("text").toString())
                                .arg(words->property("lineCount").toInt()).arg(words->implicitWidth()).arg(words->width())));
        QTest::mouseClick(button->window(), Qt::LeftButton, {}, centre());
        QTRY_VERIFY(m_host->panels()->isOpen(kPanel));
        QTRY_VERIFY(!shown());
        QTest::qWait(700); // longer than the tip's delay
        QVERIFY(!shown());
        away();
        over();
        QTest::qWait(700);
        QVERIFY(m_host->panels()->isOpen(kPanel));
        QVERIFY(!shown());
        QCOMPARE(msg({"control", "close"}), QString("closed"));
        away();
        over();
        QTRY_VERIFY(shown());
        away();
    }

    // Opened from the bar's control widget, the Control Center drops from
    // it, as tall as what it shows; a card with nothing to show is left
    // out (the mock has a battery, so its card is there).
    void dropsFromItsWidget()
    {
        start();
        QQuickItem *button = nullptr;
        for (Surface *s : m_host->surfaces()) {
            if (QQuickItem *b = find(s->rootObject(), "controlButton")) {
                button = b;
                break;
            }
        }
        QVERIFY(button); // the dock in start()'s layout has it
        const QRectF inScene = button->mapRectToScene(QRectF(0, 0, button->width(), button->height()));
        const QPoint at = button->window()->mapToGlobal(inScene.topLeft().toPoint());
        QMetaObject::invokeMethod(button, "keyboardActivate", Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(panel());
        QQuickView *w = m_host->panels()->window(kPanel);
        QVERIFY(w);
        QTRY_VERIFY(w->isVisible());
        QQuickItem *root = panel();
        QQuickItem *battery = nullptr;
        QTRY_VERIFY((battery = find(root, "batteryCard")));
        QTRY_VERIFY_WITH_TIMEOUT(battery->property("has").toBool(), TestTime::ms(10000)); // the mock's laptop
        // As tall as it is (the window follows the content once it settles).
        QTRY_VERIFY2(qAbs(w->height() - qCeil(root->implicitHeight())) <= 1 || w->height() >= 640,
                     qPrintable(QString("window %1, content %2").arg(w->height()).arg(root->implicitHeight())));
        // Under (or over) the widget, its middle within the panel's width.
        const int middle = at.x() + int(inScene.width() / 2);
        QVERIFY2(w->x() <= middle + 1 && middle <= w->x() + w->width() + 1 || w->x() + w->width() >= w->screen()->geometry().right() - 9,
                 qPrintable(QString("widget at %1, panel %2..%3").arg(middle).arg(w->x()).arg(w->x() + w->width())));
        // The dock is low on its screen: the panel opens over it.
        if (at.y() > w->screen()->geometry().center().y())
            QVERIFY2(w->y() + w->height() <= at.y(), qPrintable(QString("widget at y %1, panel %2..%3").arg(at.y()).arg(w->y()).arg(w->y() + w->height())));
        QTRY_VERIFY(find(root, "card:ushellnt.widget.battery/battery")->isVisible());
        QCOMPARE(msg({"control", "close"}), QString("closed"));
    }
};

QTEST_MAIN(TestControlCenter)
#include "tst_controlcenter.moc"
