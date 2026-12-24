// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Narrator and the keyboard alone (docs/accessibility.md): every control
// Tab reaches in the panels has a role and a name; Tab goes round the
// Control Center and comes back to where it started, with no trap; a bar
// widget's tile says what the widget shows and Enter opens it, Esc gives
// the keyboard back to the tile; Esc closes a panel; the OSD's words.
// The mock providers stand in for the machine (never the user's volume,
// brightness or battery).

#include "barfocus.h"
#include "testtime.h"
#include "host.h"
#include "layoutio.h"
#include "osd.h"
#include "panels.h"
#include "serviceregistry.h"
#include "surface.h"

#include <QAccessible>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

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

class TestA11y2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    // A dock with `widgets` (a JSON list) in its end slot.
    void start(const QByteArray &widgets)
    {
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": " + widgets + " } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    QString msg(const QStringList &args)
    {
        bool ok = false;
        return m_host->command(args, &ok);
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
    static QQuickItem *named(QQuickItem *root, const QString &name)
    {
        return find(root, [&](QQuickItem *i) { return i->objectName() == name; });
    }
    Surface *bar()
    {
        return m_host->surfaces().isEmpty() ? nullptr : m_host->surfaces().constFirst();
    }
    QQuickItem *panel(const QString &id)
    {
        QQuickView *w = m_host->panels()->window(id);
        return w ? w->rootObject() : nullptr;
    }
    static QString attached(QQuickItem *item, const char *name)
    {
        QQmlContext *context = qmlContext(item);
        return context ? QQmlProperty(item, QString::fromLatin1(name), context).read().toString() : QString();
    }
    // The tile (WidgetSlot's item with the keyboard ring) round a widget.
    static QQuickItem *tileOf(QQuickItem *widget)
    {
        auto hasRing = [](QQuickItem *i) {
            for (QQuickItem *c : i->childItems())
                if (c->objectName().startsWith("tileFocusRing:"))
                    return true;
            return false;
        };
        QQuickItem *tile = widget;
        while (tile && !hasRing(tile))
            tile = tile->parentItem();
        return tile;
    }
    // Every visible control Tab reaches under `root` without a role or a
    // name for Narrator. The name: Accessible.name, else what Qt Quick
    // Controls name a control by (a text longer than a lone symbol, a
    // placeholder); the role through QAccessible where the platform makes
    // interfaces (it may not offscreen: then the name alone is checked).
    static QStringList unreachable(QQuickItem *root)
    {
        QStringList missing;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (!item->isVisible())
                return;
            if (item->activeFocusOnTab() && item->isEnabled()) {
                QString name = attached(item, "Accessible.name");
                for (const char *p : {"text", "placeholderText"}) {
                    if (!name.isEmpty())
                        break;
                    const QString s = item->property(p).toString().trimmed();
                    if (s.size() > 2)
                        name = s;
                }
                if (QAccessibleInterface *a = QAccessible::queryAccessibleInterface(item)) {
                    if (name.isEmpty())
                        name = a->text(QAccessible::Name);
                    const QAccessible::Role role = a->role();
                    if (role == QAccessible::NoRole || role == QAccessible::Client)
                        missing << QString("%1 \"%2\": no role").arg(item->metaObject()->className(), item->objectName());
                }
                if (name.isEmpty())
                    missing << QString("%1 \"%2\": no name").arg(item->metaObject()->className(), item->objectName());
                return; // a control's parts are its own
            }
            for (QQuickItem *c : item->childItems())
                walk(c);
        };
        walk(root);
        return missing;
    }

    // What a screen reader is told of each control under `root`: a field, a
    // button or a list's entry with an empty name. Not guessed from the QML
    // as in unreachable(): a field's placeholder is no name for Windows.
    static QStringList unnamed(QQuickItem *root)
    {
        static const QList<QAccessible::Role> controls{QAccessible::Button, QAccessible::CheckBox, QAccessible::RadioButton,
                                                       QAccessible::EditableText, QAccessible::ListItem, QAccessible::ComboBox,
                                                       QAccessible::Slider, QAccessible::SpinBox, QAccessible::PageTab,
                                                       QAccessible::Link};
        QStringList missing;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (!item->isVisible() || item->width() <= 0 || item->height() <= 0)
                return;
            if (QAccessibleInterface *a = QAccessible::queryAccessibleInterface(item); a && controls.contains(a->role())) {
                // A button's own words name it too, once a screen reader
                // runs (Qt Quick Controls; none does here).
                const QString words = a->role() == QAccessible::EditableText ? QString() : item->property("text").toString();
                if (a->text(QAccessible::Name).trimmed().isEmpty() && words.trimmed().size() < 2)
                    missing << QString("%1 \"%2\"").arg(item->metaObject()->className(), item->objectName());
                if (a->role() == QAccessible::ComboBox || a->role() == QAccessible::SpinBox)
                    return; // its field and arrows are its own
            }
            for (QQuickItem *c : item->childItems())
                walk(c);
        };
        walk(root);
        return missing;
    }

private slots:
    void initTestCase()
    {
        // Qt Quick makes accessible interfaces only while accessibility is on.
        QAccessible::setActive(true);
        // Fresh every time: the page the Settings window was left at (what
        // settingsSayWhatIsChosen does) is kept in the state dir, and the
        // next run would open there instead of at Home.
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
    }
    void cleanup()
    {
        BarFocus::instance()->giveBack(false);
        delete m_host;
        m_host = nullptr;
        LayoutIO::setLocked(false);
    }

    // The panels a user reaches from the bar and the palette: every
    // control the keyboard reaches has a role and a name.
    void panelsNameTheirControls_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("ready"); // an object the page has once it is built
        QTest::newRow("control center") << QString("ushellnt.panel.control") << QString("volumeCard");
        QTest::newRow("palette") << QString("ushellnt.panel.palette") << QString();
        QTest::newRow("keys") << QString("ushellnt.panel.keys") << QString();
        QTest::newRow("plugins") << QString("ushellnt.panel.plugins") << QString();
        QTest::newRow("presets") << QString("ushellnt.panel.presets") << QString();
        QTest::newRow("fonts") << QString("ushellnt.panel.fonts") << QString();
        QTest::newRow("settings") << QString("ushellnt.panel.settings") << QString("homePage");
        QTest::newRow("kiosk") << QString("ushellnt.panel.kiosk") << QString();
        QTest::newRow("tasks") << QString("ushellnt.panel.tasks") << QString();
        QTest::newRow("get apps") << QString("ushellnt.panel.getapps") << QString();
        QTest::newRow("welcome") << QString("ushellnt.panel.welcome") << QString();
    }
    void panelsNameTheirControls()
    {
        QFETCH(QString, id);
        QFETCH(QString, ready);
        start("[ { \"plugin\": \"ushellnt.widget.volume\" }, { \"plugin\": \"ushellnt.widget.control\" } ]");
        QVERIFY(m_host->panels()->open(id, nullptr, false));
        QTRY_VERIFY_WITH_TIMEOUT(panel(id), TestTime::ms(10000));
        QQuickItem *root = panel(id);
        if (!ready.isEmpty())
            QTRY_VERIFY_WITH_TIMEOUT(named(root, ready), TestTime::ms(10000));
        QTest::qWait(TestTime::ms(300)); // Loaders and Repeaters fill in
        const QStringList missing = unreachable(root);
        QVERIFY2(missing.isEmpty(), qPrintable(id + ": " + missing.join(", ")));
        const QStringList nameless = unnamed(root);
        QVERIFY2(nameless.isEmpty(), qPrintable(id + ", no name for Narrator: " + nameless.join(", ")));
        m_host->panels()->close(id);
    }

    // The Settings window says which page is open and which theme is on, not
    // only shows it.
    void settingsSayWhatIsChosen()
    {
        start("[ { \"plugin\": \"ushellnt.widget.volume\" } ]");
        QCOMPARE(msg({"settings", "look"}).isEmpty(), false);
        QTRY_VERIFY(panel("ushellnt.panel.settings"));
        QQuickItem *root = panel("ushellnt.panel.settings");
        QTRY_VERIFY(named(root, "lookPage"));
        const auto state = [&](const QString &name) {
            QQuickItem *item = named(root, name);
            QAccessibleInterface *a = item ? QAccessible::queryAccessibleInterface(item) : nullptr;
            return a ? a->state() : QAccessible::State();
        };
        if (!QAccessible::queryAccessibleInterface(named(root, "page:look")))
            QSKIP("no accessible interfaces on this platform");
        QTRY_VERIFY(state("page:look").selected);
        QVERIFY(!state("page:home").selected);
        const QString now = Theme::instance()->id();
        QVERIFY(!now.isEmpty());
        QTRY_VERIFY2(state("theme:" + now).checked, qPrintable(now));
        const QString other = now.endsWith("nacre") ? QString("ushellnt.theme.jig") : QString("ushellnt.theme.nacre");
        QVERIFY(!state("theme:" + other).checked);
        QVERIFY(QMetaObject::invokeMethod(named(root, "theme:" + other), "clicked"));
        QTRY_COMPARE(Theme::instance()->id(), other);
        QTRY_VERIFY(state("theme:" + other).checked);
        QTRY_VERIFY(!state("theme:" + now).checked);
        m_host->panels()->close("ushellnt.panel.settings");
    }

    // Tab goes round every control of the Control Center and comes back
    // to the first: nothing keeps it (no trap), nothing is met twice on
    // the way, and it never leaves the panel's window.
    void tabGoesRoundTheControlCenter()
    {
        start("[ { \"plugin\": \"ushellnt.widget.volume\" }, { \"plugin\": \"ushellnt.widget.control\" } ]");
        QCOMPARE(msg({"control", "open"}), QString("open"));
        QTRY_VERIFY(panel("ushellnt.panel.control"));
        QQuickView *w = m_host->panels()->window("ushellnt.panel.control");
        QQuickItem *root = w->rootObject();
        QTRY_VERIFY(named(root, "volumeCard"));
        w->requestActivate();

        QQuickItem *first = root->nextItemInFocusChain(true);
        QVERIFY(first);
        first->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(first->hasActiveFocus());
        QList<QQuickItem *> seen{first};
        for (int i = 0; i < 200; ++i) {
            QTest::keyClick(w, Qt::Key_Tab);
            QQuickItem *now = w->activeFocusItem();
            QVERIFY2(now, "the keyboard left the panel");
            // A control's own inner item (a field's text input) counts as it.
            while (now && !now->activeFocusOnTab() && now->parentItem())
                now = now->parentItem();
            if (now == first || first->hasActiveFocus())
                return; // round and back
            QVERIFY2(!seen.contains(now), qPrintable(QString("met twice before coming back: %1 \"%2\"")
                                                       .arg(now->metaObject()->className(), now->objectName())));
            seen << now;
        }
        QFAIL("Tab did not come back to the first control in 200 presses");
    }

    // A widget on the bar: its tile says what it shows (the brightness, the
    // battery) and Enter opens its card with the keyboard in it; Esc closes
    // the card and the keyboard is on the tile again.
    void tileSaysAndEnterOpensEscReturns()
    {
        start("[ { \"plugin\": \"ushellnt.widget.brightness\" }, { \"plugin\": \"ushellnt.widget.battery\" } ]");
        QVERIFY(bar());
        QQuickItem *brightness = nullptr;
        QTRY_VERIFY((brightness = find(bar()->contentItem(), [](QQuickItem *i) {
            return i->findChild<QObject *>("brightnessCard", Qt::FindDirectChildrenOnly) != nullptr;
        })));
        QQuickItem *tile = tileOf(brightness);
        QVERIFY(tile);
        // The tile's description is the widget's own words.
        QTRY_VERIFY2(!attached(tile, "Accessible.description").isEmpty(), "the brightness tile says nothing");

        QVERIFY(BarFocus::instance()->take(tile));
        QTRY_VERIFY(tile->hasActiveFocus());
        QObject *card = TestItems::findChild<QObject *>(brightness, "brightnessCard");
        QVERIFY(card);
        QTest::keyClick(bar(), Qt::Key_Return);
        QTRY_VERIFY(card->property("visible").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        // The card's slider is named for the display it sets.
        QQuickItem *slider = nullptr;
        QTRY_VERIFY((slider = named(content, "brightnessSlider")));
        QVERIFY2(attached(slider, "Accessible.name").startsWith("Brightness of"),
                 qPrintable(attached(slider, "Accessible.name")));
        QQuickWindow *cardWindow = slider->window();
        QVERIFY(cardWindow);
        QTest::keyClick(cardWindow, Qt::Key_Escape);
        QTRY_VERIFY(!card->property("visible").toBool());
        QTRY_VERIFY(tile->hasActiveFocus());

        // The battery says its state in words, not in colour alone.
        QQuickItem *battery = nullptr;
        QTRY_VERIFY((battery = named(bar()->contentItem(), "batteryPercent")));
        QQuickItem *batteryTile = tileOf(battery);
        QVERIFY(batteryTile);
        QTRY_VERIFY2(attached(batteryTile, "Accessible.description").startsWith("Battery "),
                     qPrintable(attached(batteryTile, "Accessible.description")));
    }

    // Narrator's "press" on a tile does what Enter does.
    void tilePressActionOpens()
    {
        start("[ { \"plugin\": \"ushellnt.widget.brightness\" } ]");
        QQuickItem *brightness = nullptr;
        QTRY_VERIFY((brightness = find(bar()->contentItem(), [](QQuickItem *i) {
            return i->findChild<QObject *>("brightnessCard", Qt::FindDirectChildrenOnly) != nullptr;
        })));
        QQuickItem *tile = tileOf(brightness);
        QVERIFY(tile);
        QAccessibleInterface *a = QAccessible::queryAccessibleInterface(tile);
        if (!a || !a->actionInterface())
            QSKIP("no accessible interfaces on this platform");
        QVERIFY(a->actionInterface()->actionNames().contains(QAccessibleActionInterface::pressAction()));
        a->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QObject *card = TestItems::findChild<QObject *>(brightness, "brightnessCard");
        QTRY_VERIFY(card->property("visible").toBool());
    }

    // Esc in a panel that nothing inside took: the panel closes.
    void escClosesAPanel_data()
    {
        QTest::addColumn<QString>("id");
        QTest::newRow("fonts") << QString("ushellnt.panel.fonts");
        QTest::newRow("plugins") << QString("ushellnt.panel.plugins");
        QTest::newRow("presets") << QString("ushellnt.panel.presets");
        QTest::newRow("settings") << QString("ushellnt.panel.settings");
    }
    void escClosesAPanel()
    {
        QFETCH(QString, id);
        start("[ { \"plugin\": \"ushellnt.widget.volume\" } ]");
        QVERIFY(m_host->panels()->open(id, nullptr, false));
        QTRY_VERIFY(panel(id));
        QQuickView *w = m_host->panels()->window(id);
        QVERIFY(w);
        // Active first: an item takes the keyboard only in the active
        // window, and asked before the activation has arrived nothing had it
        // and Esc went to nothing (VM runs 19 and 23, Qt 6.8).
        w->requestActivate();
        QTRY_VERIFY2(w->isActive(), qPrintable(QString("the %1 window never became active").arg(id)));
        // Wherever the keyboard is in it (or on the page itself).
        // The window's own root item is not "in it": no handler of the
        // panel's is there (VM run 24: "Esc went to QQuickRootItem").
        QQuickItem *focused = w->activeFocusItem();
        if (!focused || focused == w->contentItem())
            focused = w->rootObject();
        focused->forceActiveFocus();
        QTRY_VERIFY2(w->activeFocusItem(), qPrintable(QString("nothing in the %1 window took the keyboard").arg(id)));
        // Who had the keyboard, named in a failure (VM run 19: the fonts
        // panel stayed open, and nothing said where Esc went).
        const auto who = [](QQuickItem *i) {
            return i ? QString("%1 \"%2\"").arg(QString::fromLatin1(i->metaObject()->className()), i->objectName())
                     : QString("nothing");
        };
        const QString had = who(w->activeFocusItem());
        QTest::keyClick(w, Qt::Key_Escape);
        // The fonts panel draws every family of a Windows machine in its own
        // face: on the VM's software renderer its first frames are slow.
        QTRY_VERIFY2_WITH_TIMEOUT(!m_host->panels()->isOpen(id),
                                  qPrintable(QString("Esc went to %1 (window active: %2)").arg(had).arg(w->isActive())),
                                  TestTime::ms(15000));
    }

    // The OSD's words for Narrator: the level, and "muted" said, not drawn
    // only as an empty bar.
    void osdSaysTheLevel()
    {
        start("[ { \"plugin\": \"ushellnt.widget.volume\" } ]");
        QVERIFY(m_host->osd());
        QQuickItem *root = m_host->osd()->window()->rootObject();
        QVERIFY(root);
        root->setProperty("kind", QString("volume"));
        root->setProperty("label", QString());
        root->setProperty("muted", false);
        root->setProperty("value", 0.4);
        QCOMPARE(root->property("spoken").toString(), QString("Volume 40%"));
        root->setProperty("muted", true);
        QCOMPARE(root->property("spoken").toString(), QString("Volume muted"));
        root->setProperty("kind", QString("brightness"));
        root->setProperty("muted", false);
        root->setProperty("value", 0.7);
        QCOMPARE(root->property("spoken").toString(), QString("Brightness 70%"));
        QCOMPARE(attached(root, "Accessible.name"), QString("Brightness 70%"));
    }
};

QTEST_MAIN(TestA11y2)
#include "tst_a11y2.moc"
