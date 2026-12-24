// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Bars that hide automatically ("mode": "autohide", AutoHide): away after
// the delay, leaving a strip (a window mask) at the edge; back when the
// pointer rests on it, not for a pass; held while a popover of the bar or a
// panel opened from it is open and in edit mode; a peek for an app's
// attention, also after the windows provider restarted; only the part still
// on screen takes clicks while it slides away; over a full-screen app only
// a press against the edge shows it; no room reserved while auto-hidden;
// an unknown mode is read as reserve; "Hide automatically" under Tweaks in
// place, one undo step, refused while locked.

#include "appbar.h"
#include "autohide.h"
#include "host.h"
#include "layout.h"
#include "layouteditor.h"
#include "panels.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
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

class TestAutoHide : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // A dock at the bottom of each screen, with the apps, in `mode`.
    // Plain strings: moc reads the word "slots" in a raw string literal as Qt's.
    void startDock(const QByteArray &mode)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"mode\": \"" + mode
                + "\", \"sl" "ots\": { \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"id\": \"apps\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        // Which provider is missing, if one is: its state in the message.
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(),
                                  qPrintable(m_host->services()->status().join(QLatin1Char('\n'))), TestTime::ms(20000));
        QTRY_VERIFY(left() && left()->isVisible());
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    Surface *left()
    {
        if (!m_host)
            return nullptr;
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    QString savedMode()
    {
        return LayoutEditor::instance()->json().value("surfaces").toArray().at(0).toObject().value("mode").toString();
    }
    // All the way away: only the strip along the bottom edge is left.
    static bool away(Surface *s)
    {
        return !s->autoHide()->shown() && s->autoHide()->offset() == 1.0
               && s->mask() == AutoHide::hotStrip(AppBar::Bottom, s->width(), s->height())
               && s->mask().boundingRect().bottom() >= s->height() - 1
               && s->mask().boundingRect().height() >= AutoHide::kHotEdge
               && s->color().alpha() > 0 // the strip is still there to be touched
               && qFuzzyCompare(s->contentItem()->y(), qreal(s->height()));
    }
    // All the way out: the content in place, no mask but the resting one
    // (a magnifying dock's window takes clicks on its strip only).
    static bool out(Surface *s)
    {
        return s->autoHide()->shown() && s->autoHide()->offset() == 0.0 && s->mask() == s->autoHide()->restMask()
               && s->color().alpha() == 0 && s->contentItem()->y() == 0;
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
    QQuickItem *named(const QString &name, QQuickItem *in)
    {
        return find(in, [&](QQuickItem *i) { return i->objectName() == name; });
    }
    // A call on a service as a widget makes it: `js` gets the proxy as `s`.
    void call(const char *service, const QString &js)
    {
        QQmlEngine *engine = left()->engine();
        QObject *o = m_host->services()->get(engine, QString::fromLatin1(service), 1);
        QVERIFY(o);
        QJSValue f = engine->evaluate("(function(s) { " + js + " })");
        const QJSValue r = f.call({engine->newQObject(o)});
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
    }

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // Away after the delay; the pointer resting on the strip brings it
    // back, a pass does not; away again once the pointer left.
    void hidesAndComesBack()
    {
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        QVERIFY(a && a->enabled());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        // A pass over the strip, shorter than the show delay: stays away.
        a->pointerEntered();
        QTest::qWait(AutoHide::kShowDelay / 3);
        a->pointerLeft();
        QTest::qWait(AutoHide::kShowDelay * 2);
        QVERIFY(away(dock));

        // Resting on it: out, the mask gone at once.
        a->pointerEntered();
        QVERIFY(!a->shown()); // not before the delay
        QTRY_VERIFY(a->shown());
        QVERIFY(dock->mask().isEmpty());
        QTRY_VERIFY(out(dock));
        // The pointer on the bar keeps it.
        QTest::qWait(AutoHide::kHideDelay * 2);
        QVERIFY(out(dock));

        // Left: still out for a while, then away.
        a->pointerLeft();
        QTest::qWait(AutoHide::kHideDelay / 2);
        QVERIFY(a->shown());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        // Back on it before the hide delay ran out: stays.
        a->pointerEntered();
        QTRY_VERIFY(out(dock));
        a->pointerLeft();
        QTest::qWait(AutoHide::kHideDelay / 3);
        a->pointerEntered();
        QTest::qWait(AutoHide::kHideDelay * 2);
        QVERIFY(out(dock));
        a->pointerLeft();
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
    }

    // A popover of the bar (a window whose transient parent is the bar)
    // keeps it out after the pointer went into it; closed, the bar goes.
    // Edit mode keeps it too, and brings it out at once.
    void staysWhileHeld()
    {
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
        a->pointerEntered();
        QTRY_VERIFY(out(dock));

        QWindow popover;
        popover.setTransientParent(dock);
        popover.setGeometry(dock->x(), dock->y() - 200, 200, 180);
        popover.show();
        a->pointerLeft(); // into the popover
        QTest::qWait(AutoHide::kHideDelay * 3);
        QVERIFY(a->held());
        QVERIFY(out(dock));
        popover.hide();
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        // Edit mode: out without the pointer, and kept.
        shell()->setEditMode(true);
        auto editOff = qScopeGuard([this] { shell()->setEditMode(false); });
        QVERIFY(shell()->editMode());
        QTRY_VERIFY(out(dock));
        QTest::qWait(AutoHide::kHideDelay * 3);
        QVERIFY(out(dock));
        shell()->setEditMode(false);
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        // An attention peek: out for a moment, then away.
        a->peek(300);
        QVERIFY(a->shown());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
    }

    // A panel opened from the bar (its own window, not linked to the bar -
    // Control Center, the task manager) keeps it out; closed, the hide
    // delay starts again from then, and the bar goes.
    void panelHoldsTheBar()
    {
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
        a->pointerEntered();
        QTRY_VERIFY(out(dock));

        const QString tasks = QStringLiteral("ushellnt.panel.tasks");
        QVERIFY(shell()->openPanel(tasks, dock->contentItem()));
        auto closePanel = qScopeGuard([this, tasks] { m_host->panels()->close(tasks); });
        QCOMPARE(m_host->panels()->opener(tasks), static_cast<QWindow *>(dock));
        QVERIFY(m_host->panels()->holds(dock));
        a->pointerLeft(); // into the panel
        QTest::qWait(AutoHide::kHideDelay * 3);
        QVERIFY(a->held());
        QVERIFY(out(dock));

        // A panel from another bar (or from nowhere) holds this one not.
        QVERIFY(!m_host->panels()->holds(nullptr));

        m_host->panels()->close(tasks);
        QTRY_VERIFY(!m_host->panels()->isOpen(tasks));
        QVERIFY(!m_host->panels()->holds(dock));
        QVERIFY(!a->held());
        QTest::qWait(AutoHide::kHideDelay / 3);
        QVERIFY(a->shown()); // the delay counts from the close
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
    }

    // An app asking for attention (windows/1 attentionRequested) makes the
    // auto-hidden bar with the apps peek - also after the windows provider
    // crashed and was started again.
    void attentionPeeksAfterProviderRestart()
    {
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        QVERIFY(dock->showsApps());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        call("windows", "s.launch('mock:attention:1')");
        QTRY_VERIFY(a->shown());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        call("windows", "s.launch('mock:crash')");
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->services()->allAvailable(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(8000));
        QVERIFY(away(dock));

        call("windows", "s.launch('mock:attention:2')");
        QTRY_VERIFY(a->shown());
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
    }

    // Sliding away, only what is still on screen takes clicks (the band it
    // left lets them through), rounded outwards; at the end the strip.
    void maskWhileSlidingAway()
    {
        // Bottom: the lower part is left.
        QRegion m = AutoHide::slideMask(AppBar::Bottom, 400, 60, 0.5);
        QVERIFY(!m.contains(QPoint(10, 29)));
        QVERIFY(m.contains(QPoint(10, 30)));
        QVERIFY(m.contains(QPoint(390, 59)));
        // Top: the upper part, ceil(60 * 0.75) = 45 rows.
        m = AutoHide::slideMask(AppBar::Top, 400, 60, 0.25);
        QVERIFY(m.contains(QPoint(10, 44)));
        QVERIFY(!m.contains(QPoint(10, 45)));
        // Left and right: the part nearest the edge.
        m = AutoHide::slideMask(AppBar::Left, 60, 400, 0.5);
        QVERIFY(m.contains(QPoint(29, 10)));
        QVERIFY(!m.contains(QPoint(30, 10)));
        m = AutoHide::slideMask(AppBar::Right, 60, 400, 0.5);
        QVERIFY(m.contains(QPoint(30, 10)));
        QVERIFY(!m.contains(QPoint(29, 10)));
        // Not yet moving: all of it; all the way: the strip and no more.
        m = AutoHide::slideMask(AppBar::Bottom, 400, 60, 0.0);
        QVERIFY(m.contains(QPoint(0, 0)) && m.contains(QPoint(399, 59)));
        QCOMPARE(AutoHide::slideMask(AppBar::Bottom, 400, 60, 1.0), AutoHide::hotStrip(AppBar::Bottom, 400, 60));
        QCOMPARE(AutoHide::slideMask(AppBar::Left, 60, 400, 1.0), AutoHide::hotStrip(AppBar::Left, 60, 400));

        // A real bar: from the moment it starts going there is a mask (no
        // full window catching clicks for the whole slide).
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
        a->pointerEntered();
        QTRY_VERIFY(out(dock));
        a->pointerLeft();
        QTRY_VERIFY_WITH_TIMEOUT(!a->shown(), TestTime::ms(5000));
        QVERIFY(!dock->mask().isEmpty());
        if (a->offset() < 1.0) // still sliding
            QCOMPARE(dock->mask(), AutoHide::slideMask(AppBar::Bottom, dock->width(), dock->height(), a->offset()));
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
    }

    // A "mode" the core does not know (a typo, a newer version's) is read
    // as "reserve": the bar keeps its room and does not hide.
    void unknownModeIsReserve()
    {
        QJsonObject surface{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"mode", "autohidden"}};
        const Layout layout = Layout::fromJson(QJsonObject{{"surfaces", QJsonArray{surface}}});
        QCOMPARE(layout.surfaces.size(), 1);
        QCOMPARE(layout.surfaces.first().mode, QString("reserve"));
        for (const char *known : {"reserve", "overlay", "autohide", "window"}) {
            surface.insert("mode", QString::fromLatin1(known));
            QCOMPARE(Layout::fromJson(QJsonObject{{"surfaces", QJsonArray{surface}}}).surfaces.first().mode,
                     QString::fromLatin1(known));
        }

        startDock("sideways");
        Surface *dock = left();
        QCOMPARE(dock->mode(), QString("reserve"));
        QVERIFY(!dock->autoHide()->enabled());
        QTRY_VERIFY(dock->appBar()->placedNow());
        QVERIFY(dock->appBar()->reservingNow());
    }

    // Over a full-screen app the window goes; only the pointer pressed
    // against the edge for a while shows it, and a peek never does.
    void fullscreenOnlyByPress()
    {
        startDock("autohide");
        Surface *dock = left();
        AutoHide *a = dock->autoHide();
        bool atEdge = false;
        a->pointerAtEdge = [&atEdge] { return atEdge; };
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));

        dock->appBar()->notifyFullscreen(true);
        QTRY_VERIFY(!dock->isVisible());
        a->peek();
        QTest::qWait(300);
        QVERIFY(!dock->isVisible());
        QVERIFY(!a->shown());

        // A touch of the edge is not a press.
        atEdge = true;
        QTest::qWait(150);
        atEdge = false;
        QTest::qWait(AutoHide::kFullscreenPress + 300);
        QVERIFY(!dock->isVisible());

        // Pressed: shown on top.
        atEdge = true;
        QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible() && a->shown(), TestTime::ms(3000));
        atEdge = false;
        a->pointerEntered();
        QTRY_VERIFY(out(dock));
        a->pointerLeft();
        QTRY_VERIFY_WITH_TIMEOUT(!dock->isVisible(), TestTime::ms(5000));

        // The app closed: the strip again.
        dock->appBar()->notifyFullscreen(false);
        QTRY_VERIFY(dock->isVisible());
        QTRY_VERIFY(away(dock));
        a->pointerAtEdge = nullptr;
    }

    // Auto-hidden it takes no room from maximised windows: the edge's
    // auto-hide bar instead (AppBar test hooks); reserving again once off.
    void noReservationWhileAutoHidden()
    {
        startDock("autohide");
        Surface *dock = left();
        QTRY_VERIFY(dock->appBar()->placedNow());
        QVERIFY(!dock->appBar()->reservingNow());
        QVERIFY(dock->appBar()->autoHideNow());

        // An Explorer restart takes the registration again, still unreserved.
        dock->appBar()->explorerRestarted();
        QVERIFY(!dock->appBar()->reservingNow());
        QVERIFY(dock->appBar()->autoHideNow());

        QVERIFY(shell()->setTweak(dock, "surface/autoHide", false));
        QTRY_COMPARE(dock->mode(), QString("reserve"));
        QVERIFY(dock->appBar()->reservingNow());
        QVERIFY(!dock->appBar()->autoHideNow());
        QVERIFY(out(dock));
    }

    // "Hide automatically" under Tweaks: first, off for a reserving bar;
    // on, the same window slides away and the layout says "autohide"; one
    // undo step puts it back; refused while locked or for something not
    // a yes or no.
    void tweakAndUndo()
    {
        startDock("reserve");
        QPointer<Surface> dock = left();
        QQuickItem *root = dock->rootObject();
        QVERIFY(!dock->autoHide()->enabled());
        const QVariantList tweaks = shell()->tweakSettings(dock);
        QVERIFY(!tweaks.isEmpty());
        const QVariantMap first = tweaks.first().toMap();
        QCOMPARE(first.value("key").toString(), QString("surface/autoHide"));
        QCOMPARE(first.value("type").toString(), QString("boolean"));
        QCOMPARE(first.value("value").toBool(), false);
        QCOMPARE(first.value("title").toString(), QString("Hide automatically"));
        QVERIFY(dock->appBar()->reservingNow());

        QVERIFY(!shell()->setTweak(dock, "surface/autoHide", "yes"));
        QVERIFY(!shell()->canUndo());

        QVERIFY(shell()->setTweak(dock, "surface/autoHide", true));
        QCOMPARE(savedMode(), QString("autohide"));
        QTRY_COMPARE(dock->mode(), QString("autohide"));
        QCOMPARE(left(), dock.data()); // not built again
        QCOMPARE(dock->rootObject(), root);
        QVERIFY(dock->autoHide()->enabled());
        QVERIFY(!dock->appBar()->reservingNow());
        QCOMPARE(shell()->tweakSettings(dock).first().toMap().value("value").toBool(), true);
        QTRY_VERIFY_WITH_TIMEOUT(away(dock), TestTime::ms(5000));
        // Already on: nothing to step back to.
        QVERIFY(shell()->setTweak(dock, "surface/autoHide", true));

        QVERIFY(shell()->undo());
        QVERIFY(!shell()->canUndo()); // one change, one step
        QCOMPARE(savedMode(), QString("reserve"));
        QTRY_COMPARE(dock->mode(), QString("reserve"));
        QCOMPARE(left(), dock.data());
        QVERIFY(!dock->autoHide()->enabled());
        QVERIFY(dock->appBar()->reservingNow());
        QTRY_VERIFY(out(dock));

        // From the card: the row is there, under Tweaks.
        QQuickItem *controls = named("editControls", dock->contentItem());
        QVERIFY(controls);
        QObject *card = TestItems::findChild<QObject *>(controls, "barSettings");
        QVERIFY(card);
        card->setProperty("wanted", true);
        QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(controls)), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(card->property("opened").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QQuickItem *tweaksForm = named("tweaks", content);
        QVERIFY(tweaksForm);
        QTRY_VERIFY(named("setting:surface/autoHide", tweaksForm));
        QMetaObject::invokeMethod(card, "close");

        // Locked: refused, nothing changed.
        QVERIFY(shell()->setLayoutLocked(true));
        auto unlock = qScopeGuard([this] { shell()->setLayoutLocked(false); });
        const QJsonObject before = LayoutEditor::instance()->json();
        QVERIFY(!shell()->setTweak(dock, "surface/autoHide", true));
        QCOMPARE(LayoutEditor::instance()->json(), before);
        QCOMPARE(dock->mode(), QString("reserve"));
    }
};

QTEST_MAIN(TestAutoHide)
#include "tst_autohide.moc"
