// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The screens changing under the shell (docs/system-changes.md): a mirrored
// screen gets no second set of bars; a burst of screen changes lays the
// bars out once; a screen that leaves takes its bar at once and gets it
// back when it returns, the layout untouched; a bar's popover goes with the
// bar; and no bar for a moment while the screens change is not yet a reason
// to give Explorer's taskbar back; and screens leaving never end the shell.
// Three offscreen screens, "mirror" with the same rectangle as the main
// one; the taskbar is the dry-run stand-in.
// Screens cannot be plugged in or out offscreen: the tests send Qt's own
// signals (screenAdded, screenRemoved, primaryScreenChanged) for screens
// that stay, as Windows does in a burst.

#include "host.h"
#include "layouteditor.h"
#include "surface.h"
#include "taskbar.h"
#include "testtime.h"

#include <memory>

#include <QCloseEvent>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest;
// never the real taskbar either.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/mirrored-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
    qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
    return true;
}();

class TestScreens2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QTemporaryDir m_state;

    static QScreen *screenNamed(const QString &name)
    {
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name)
                return s;
        return nullptr;
    }
    QStringList homes(const QString &plugin) const
    {
        QStringList names;
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin && !s->retired())
                names.append(s->home() ? s->home()->name() : QStringLiteral("(gone)"));
        names.sort();
        return names;
    }
    Surface *homeOn(const QString &plugin, QScreen *screen) const
    {
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == plugin && s->home() == screen && !s->retired())
                return s;
        return nullptr;
    }
    static QByteArray layoutJson() { return QJsonDocument(LayoutEditor::instance()->json()).toJson(QJsonDocument::Compact); }

private slots:
    void initTestCase()
    {
        QCOMPARE(QGuiApplication::screens().size(), 3);
        QVERIFY(m_dir.isValid());
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath(QStringLiteral("config")).toLocal8Bit());
        const QString path = m_dir.filePath(QStringLiteral("layout.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A dock on every screen. A plain string: moc reads the word
        // "slots" in a raw string literal as Qt's.
        f.write("{ \"replaceTaskbar\": true, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\","
                " \"screens\": \"all\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(!m_host->surfaces().isEmpty());
        QTest::qWait(200);
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        Taskbar::restore();
    }

    // "Duplicate these displays": the mirror shows the main screen, so
    // "all" puts one dock on the main screen and one on the side screen -
    // never a second one stacked on the first.
    void mirroredScreenGetsNoBars()
    {
        QScreen *main = screenNamed(QStringLiteral("main"));
        QScreen *mirror = screenNamed(QStringLiteral("mirror"));
        QScreen *side = screenNamed(QStringLiteral("side"));
        QVERIFY(main && mirror && side);
        QCOMPARE(QGuiApplication::primaryScreen(), main);
        QVERIFY(Host::mirrored(mirror));
        QVERIFY(!Host::mirrored(main));
        QVERIFY(!Host::mirrored(side));
        QVERIFY(!Host::mirrored(nullptr));
        QCOMPARE(homes(QStringLiteral("ushellnt.dock")), (QStringList{QStringLiteral("main"), QStringLiteral("side")}));

        // Still so after the screens are looked at again.
        m_host->resync(QStringLiteral("asked"));
        QTest::qWait(200);
        QCOMPARE(homes(QStringLiteral("ushellnt.dock")), (QStringList{QStringLiteral("main"), QStringLiteral("side")}));
    }

    // A dock station or a resume: screens added, the main one switched,
    // several times within a moment - the bars are laid out once, after
    // the burst, and stay the same bars.
    void burstGivesOneSync()
    {
        QScreen *main = screenNamed(QStringLiteral("main"));
        QScreen *side = screenNamed(QStringLiteral("side"));
        QPointer<Surface> onMain = homeOn(QStringLiteral("ushellnt.dock"), main);
        QPointer<Surface> onSide = homeOn(QStringLiteral("ushellnt.dock"), side);
        QVERIFY(onMain && onSide);
        const int before = m_host->screenSyncs();
        // Back to back: one burst, whatever the machine's speed.
        for (int i = 0; i < 3; ++i) {
            emit qApp->screenAdded(side);
            emit qApp->primaryScreenChanged(main);
        }
        QTRY_COMPARE_WITH_TIMEOUT(m_host->screenSyncs(), before + 1, TestTime::ms(5000));
        QTest::qWait(Host::kScreenSettleMs * 3);
        QCOMPARE(m_host->screenSyncs(), before + 1);
        QVERIFY(onMain && onSide); // nothing to change: the same bars
        QCOMPARE(homes(QStringLiteral("ushellnt.dock")), (QStringList{QStringLiteral("main"), QStringLiteral("side")}));
    }

    // A screen leaving (a KVM switch, a cable): its bar goes at once, its
    // edge given back; when the screen is back after the burst, so is its
    // bar. The layout - what the user set for that screen - is the same
    // throughout: nothing is forgotten while a screen is away.
    void screenAwayKeepsItsLayout()
    {
        QScreen *side = screenNamed(QStringLiteral("side"));
        QPointer<Surface> onSide = homeOn(QStringLiteral("ushellnt.dock"), side);
        QVERIFY(onSide);
        const QByteArray layout = layoutJson();

        emit qApp->screenRemoved(side);
        QVERIFY(!onSide || onSide->retired()); // at once, before the burst settles
        QCOMPARE(layoutJson(), layout);

        // "Back" (it never left here): rebuilt once the burst settled.
        emit qApp->screenAdded(side);
        QTRY_VERIFY_WITH_TIMEOUT(homeOn(QStringLiteral("ushellnt.dock"), side), TestTime::ms(5000));
        QTRY_VERIFY(!onSide);
        QCOMPARE(homes(QStringLiteral("ushellnt.dock")), (QStringList{QStringLiteral("main"), QStringLiteral("side")}));
        QCOMPARE(layoutJson(), layout);
    }

    // The bar holding an open popover goes (its screen left): the popover
    // goes with it - nothing left open off-screen, nothing pointing at the
    // bar after it is gone.
    void popoverGoesWithItsBar()
    {
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        component.setData(QByteArray(
            "import QtQuick\n"
            "import QtQuick.Controls\n"
            "import UShellNT.Theme\n"
            "Window {\n"
            "    x: 2000; y: 980; width: 400; height: 40\n"
            "    flags: Qt.FramelessWindowHint\n"
            "    visible: true\n"
            "    Rectangle { id: anchor; objectName: \"anchor\"; x: 180; width: 40; height: 40 }\n"
            "    Popover {\n"
            "        objectName: \"barPopover\"\n"
            "        prewarmAfter: 0\n"
            "        content: Component { Button { text: \"Row\"; width: 200; height: 40 } }\n"
            "    }\n"
            "}\n"),
            QUrl(QStringLiteral("qrc:/tst_screens2/BarScene.qml")));
        std::unique_ptr<QObject> made(component.create());
        if (!made)
            qWarning() << component.errors();
        auto *window = qobject_cast<QQuickWindow *>(made.get());
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QPointer<QObject> pop = TestItems::findChild<QObject *>(window, QStringLiteral("barPopover"));
        QQuickItem *anchor = nullptr;
        for (QQuickItem *child : window->contentItem()->childItems())
            if (child->objectName() == QLatin1String("anchor"))
                anchor = child;
        QVERIFY(pop && anchor);
        QVERIFY(QMetaObject::invokeMethod(pop, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(anchor)),
                                          Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(pop->property("opened").toBool());

        made.reset(); // the bar deleted with its popover open
        QVERIFY(!pop);
        QTest::qWait(200); // a placement queued for it finds nothing
        for (QWindow *w : QGuiApplication::topLevelWindows())
            QVERIFY2(!w->isVisible() || !w->title().contains(QLatin1String("barPopover")), qPrintable(w->title()));
    }

    // Monitors in flux (a resume, Remote Desktop, a dock station): no bar
    // for longer than kNoBarsMs is still no reason to give the taskbar
    // back while the screens may be coming back; after the grace it is.
    void noTaskbarBackDuringTheGrace()
    {
        QVERIFY(Taskbar::hiddenByUs());
        QVERIFY(!m_host->noBarsShown());
        m_host->noteTopologyChange();
        for (Surface *s : m_host->surfaces())
            s->retire();
        m_host->checkBarsShown();
        // Past kNoBarsMs, well within the grace (not scaled: an upper bound).
        QTest::qWait(Host::kNoBarsMs + 1000);
        QVERIFY(!m_host->noBarsShown());
        QVERIFY(Taskbar::hiddenByUs());
        // The grace over and still no bar: given back.
        QTRY_VERIFY_WITH_TIMEOUT(m_host->noBarsShown(), TestTime::ms(Host::kTopologyGraceMs * 2));
        QVERIFY(!Taskbar::hiddenByUs());

        // The bars back: hidden again.
        bool ok = false;
        m_host->command({QStringLiteral("resync")}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->noBarsShown(), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(Taskbar::hiddenByUs(), TestTime::ms(5000));
    }

    // Without a screen change, the plain kNoBarsMs still holds (the grace
    // is not a delay for every case).
    void noGraceWithoutAChange()
    {
        // Let any grace from the tests above run out.
        QTest::qWait(Host::kTopologyGraceMs + 500);
        for (Surface *s : m_host->surfaces())
            s->retire();
        m_host->checkBarsShown();
        QTRY_VERIFY_WITH_TIMEOUT(m_host->noBarsShown(), TestTime::ms(Host::kNoBarsMs * 4));
        bool ok = false;
        m_host->command({QStringLiteral("resync")}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->noBarsShown(), TestTime::ms(10000));
    }

    // Every screen with a bar leaves at once (a monitor unplugged, the main
    // display switched to another): the bars are retired, and a close a
    // retired bar gets on its way out never ends the shell - it once quit
    // there, and crashed taking itself apart. The host still answers and
    // the bars come back once the screens are looked at again.
    void screenLeavingNeverEndsTheShell()
    {
        QScreen *main = screenNamed(QStringLiteral("main"));
        QScreen *side = screenNamed(QStringLiteral("side"));
        QVERIFY(main && side);
        QList<QPointer<Surface>> before;
        for (Surface *s : m_host->surfaces())
            before.append(s);
        QVERIFY(!before.isEmpty());
        QTest::failOnWarning(QRegularExpression(QStringLiteral("was asked to close - ending the shell")));

        emit qApp->screenRemoved(side);
        emit qApp->screenRemoved(main);
        for (const QPointer<Surface> &s : std::as_const(before)) {
            if (!s)
                continue;
            QVERIFY(s->retired());
            QCloseEvent close;
            QCoreApplication::sendEvent(s.data(), &close);
        }

        bool ok = false;
        m_host->command({QStringLiteral("resync")}, &ok);
        QVERIFY(ok);
        QTRY_COMPARE_WITH_TIMEOUT(homes(QStringLiteral("ushellnt.dock")), (QStringList{QStringLiteral("main"), QStringLiteral("side")}),
                                  TestTime::ms(10000));
        for (const QPointer<Surface> &s : std::as_const(before))
            QTRY_VERIFY(!s); // the retired bars deleted, not left over
    }
};

QTEST_MAIN(TestScreens2)
#include "tst_screens2.moc"
