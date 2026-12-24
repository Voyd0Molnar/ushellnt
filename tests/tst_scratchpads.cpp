// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Scratchpads on a running shell with the mock's windows/1.2: a key's work
// done through `ushellnt msg scratchpad` (Host::command) - the app started
// when it does not run, its window placed, put away (hidden: no button),
// brought back, brought to the front when another window is in front,
// started again after it was closed; another app's window that already runs.
// Then windows/1.3: sliding in and out (the mock logs where from and how
// long), no slide in Game mode or with USHELLNT_SCRATCHPAD_ANIMATION_MS=0
// (as in the tests before), the bars' menu (each scratchpad, ticked while
// shown, a click brings or puts away) and adding one to the layout.

#include "host.h"
#include "layouteditor.h"
#include "layoutio.h"
#include "modes.h"
#include "scratchpadlist.h"
#include "scratchpads.h"
#include "serviceregistry.h"
#include "theme.h"
#include "testtime.h"

#include <QAbstractItemModel>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QElapsedTimer>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include "surface.h"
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
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-scratchpads-state").toUtf8());
    return true;
}();

class TestScratchpads : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString log() const { return m_dir.filePath("mock.log"); }
    QString run(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    // The mock's windows/1.2, as the core's own code sees it.
    QObject *windows()
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(qmlEngine(s->contentItem()), "windows", 1) : nullptr;
        return proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    }
    // "1 2 3" - the windows with a button.
    QString shown()
    {
        QStringList ids;
        auto *model = windows()->property("windows").value<QAbstractItemModel *>();
        const int role = model->roleNames().key("windowId");
        for (int i = 0; i < model->rowCount(); ++i)
            ids << QString::number(model->data(model->index(i, 0), role).toULongLong());
        return ids.join(' ');
    }
    QString hidden()
    {
        QStringList ids;
        for (const QVariant &v : windows()->property("hiddenWindows").toList())
            ids << QString::number(v.toMap().value("windowId").toULongLong());
        return ids.join(' ');
    }
    quint64 active() { return windows()->property("activeWindowId").toULongLong(); }
    QStringList logLines(const QString &kind)
    {
        QFile f(log());
        const QStringList all = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts)
                                                            : QStringList();
        return all.filter(QRegularExpression("^" + kind + " "));
    }
    // "place <id> <x> <y> <w> <h>" (and " from <x> <y> <ms>" for a slide in).
    QStringList places() { return logLines("place"); }
    // "away <id> <x> <y> <ms>": slid out.
    QStringList aways() { return logLines("away"); }

    // The bar's menu as a right click on an empty part of the dock opens it.
    QQuickItem *controls()
    {
        Surface *s = m_host->surfaces().value(0);
        return s ? findItem(s->contentItem(), "editControls") : nullptr;
    }
    static QQuickItem *findItem(QQuickItem *in, const QString &name)
    {
        if (!in)
            return nullptr;
        if (in->objectName() == name)
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = findItem(c, name))
                return found;
        return nullptr;
    }
    QObject *openBarMenu()
    {
        Surface *s = m_host->surfaces().value(0);
        QQuickItem *c = controls();
        if (!s || !c || !c->parentItem())
            return nullptr;
        QQuickItem *parent = c->parentItem();
        const int y = s->height() / 2;
        for (int x = 3; x < s->width() - 3; x += 6) {
            QVariant over;
            const QPointF q = parent->mapFromScene(QPointF(x, y));
            if (!QMetaObject::invokeMethod(c, "overWidget", Q_RETURN_ARG(QVariant, over),
                                           Q_ARG(QVariant, QVariant::fromValue(parent)), Q_ARG(QVariant, QVariant(q)))
                || over.toBool())
                continue;
            QTest::mouseClick(s, Qt::RightButton, Qt::NoModifier, QPoint(x, y));
            // (No QTRY here: it returns from a function that returns nothing.)
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < TestTime::ms(5000)) {
                if (QObject *menu = TestItems::findChild<QObject *>(c, "scratchpadsItem"))
                    return menu;
                QTest::qWait(20);
            }
            return nullptr;
        }
        return nullptr;
    }
    void closeBarMenu(QObject *submenu)
    {
        QObject *menu = submenu ? submenu->parent() : nullptr;
        while (menu && !menu->inherits("QQuickMenu"))
            menu = menu->parent();
        if (menu)
            QMetaObject::invokeMethod(menu, "close");
        // Destroyed a second after it closed (onClosed: destroy(1000)).
        QTRY_VERIFY_WITH_TIMEOUT(!TestItems::findChild<QObject *>(controls(), "scratchpadsItem"), TestTime::ms(5000));
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_MOCK_LOG", log().toUtf8());
        // No slides until slides() turns them on; modes in a dry run.
        qputenv("USHELLNT_SCRATCHPAD_ANIMATION_MS", "0");
        qputenv("USHELLNT_MODES_DRYRUN", m_dir.filePath("modes.log").toUtf8());
        QJsonObject layout = QJsonDocument::fromJson("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"center\": [\n"
            "            { \"plugin\": \"ushellnt.widget.apps\" } ] } } ] }").object();
        layout.insert("scratchpads", QJsonArray{
            QJsonObject{{"name", "term"}, {"app", "app.t"}, {"key", "Ctrl+Alt+F11"}, {"size", QJsonArray{50, 40}}, {"place", "top"}},
            QJsonObject{{"name", "b"}, {"app", "app.b"}, {"place", "center"}},
            QJsonObject{{"name", "two"}, {"title", "a TWO"}, {"place", "right"}},
            QJsonObject{{"name", "ghost"}, {"title", "Nothing like it"}},
        });
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(layout).toJson());
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        // Rows arrive empty and fill in a moment later (seen on Windows).
        QTRY_VERIFY(windows());
        QTRY_COMPARE(shown(), QString("1 2 3"));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void listAndUnknown()
    {
        QCOMPARE(run({"scratchpad"}), QString("term: app.t (Ctrl+Alt+F11) - not open\nb: app.b - not open\n"
                                              "two: \u201ca TWO\u201d - not open\nghost: \u201cNothing like it\u201d - not open"));
        bool ok = true;
        QCOMPARE(run({"scratchpad", "nope"}, &ok), QString("no scratchpad \"nope\" (term, b, two, ghost)"));
        QVERIFY(!ok);
    }

    // Not running: started, then its new window placed at the top, 50 % x 40 %.
    void startsPlacesHidesBrings()
    {
        QCOMPARE(shown(), QString("1 2 3"));
        bool ok = false;
        QCOMPARE(run({"scratchpad", "term"}, &ok), QString("ok"));
        QVERIFY(ok);
        QTRY_COMPARE(places().size(), 1);
        QCOMPARE(shown(), QString("1 2 3 4"));
        const QStringList p = places().first().split(' ');
        QCOMPARE(p.value(1), QString("4"));
        const QRect got(p.value(2).toInt(), p.value(3).toInt(), p.value(4).toInt(), p.value(5).toInt());
        bool onAScreen = false;
        for (QScreen *s : QGuiApplication::screens())
            onAScreen = onAScreen || got == Scratchpads::geometryFor(s, "top", 50, 40);
        QVERIFY2(onAScreen, qPrintable(places().first()));
        QTRY_COMPARE(active(), quint64(4));
        QVERIFY(run({"scratchpad"}).contains("term: app.t (Ctrl+Alt+F11) - shown"));

        // In front: the key puts it away - no button, in hiddenWindows.
        run({"scratchpad", "term"});
        QTRY_COMPARE(shown(), QString("1 2 3"));
        QCOMPARE(hidden(), QString("4"));
        QVERIFY(run({"scratchpad"}).contains("term: app.t (Ctrl+Alt+F11) - put away"));

        // Again: back and in front, placed again.
        run({"scratchpad", "term"});
        QTRY_COMPARE(shown(), QString("1 2 3 4"));
        QCOMPARE(hidden(), QString());
        QTRY_COMPARE(places().size(), 2);
        QTRY_COMPARE(active(), quint64(4));
    }

    // An app that runs already: its window is the scratchpad's; another
    // window in front - the key brings the scratchpad to the front, not away.
    void runningAppAndBackToFront()
    {
        run({"scratchpad", "b"});
        QTRY_COMPARE(places().size(), 3);
        QVERIFY(places().last().startsWith("place 3 "));
        QTRY_COMPARE(active(), quint64(3));

        run({"scratchpad", "term"}); // visible, not in front
        QTRY_COMPARE(places().size(), 4);
        QVERIFY(places().last().startsWith("place 4 "));
        QTRY_COMPARE(active(), quint64(4));
        QCOMPARE(hidden(), QString());
    }

    // Its window closed: the key starts the app again.
    void closedStartsAgain()
    {
        QMetaObject::invokeMethod(windows(), "close", Q_ARG(quint64, 4));
        QTRY_COMPARE(shown(), QString("1 2 3"));
        run({"scratchpad", "term"});
        QTRY_COMPARE(places().size(), 5);
        QVERIFY2(places().last().startsWith("place 5 "), qPrintable(places().last()));
    }

    // A window chosen by its title, of any app that runs ("A two" of
    // app.a, not "A one"); none with that title: nothing started, an error.
    void byTitle()
    {
        const int before = places().size();
        run({"scratchpad", "two"});
        QTRY_COMPARE(places().size(), before + 1);
        QVERIFY2(places().last().startsWith("place 2 "), qPrintable(places().last()));
        QTRY_COMPARE(active(), quint64(2));
        QVERIFY(run({"scratchpad"}).contains("two: \u201ca TWO\u201d - shown"));
        run({"scratchpad", "two"}); // in front: put away
        QTRY_COMPARE(hidden(), QString("2"));
        run({"scratchpad", "two"}); // put away: back
        QTRY_COMPARE(hidden(), QString());

        const QString windowsBefore = shown();
        bool ok = true;
        const QString why = run({"scratchpad", "ghost"}, &ok);
        QVERIFY(!ok);
        QVERIFY2(why.contains("no open window has"), qPrintable(why));
        QTest::qWait(300);
        QCOMPARE(shown(), windowsBefore); // nothing started
    }

    // Slides off (USHELLNT_SCRATCHPAD_ANIMATION_MS=0) so far: no slide was
    // asked for. The bar's menu: every scratchpad with its key, ticked
    // while shown; a click on a shown one puts it away (the bar has the
    // click, so "in front" cannot be asked), on another one brings it.
    void barMenu()
    {
        QVERIFY(!places().join('\n').contains(" from "));
        QVERIFY(aways().isEmpty());
        QCOMPARE(active(), quint64(2)); // "two", from byTitle; term's window 5 shown behind it
        QCOMPARE(hidden(), QString());

        QObject *menu = openBarMenu();
        QVERIFY(menu);
        QObject *term = TestItems::findChild<QObject *>(controls(), "scratchpad:term");
        QVERIFY(term);
        QCOMPARE(term->property("text").toString(), QString("term (Ctrl+Alt+F11)"));
        QVERIFY(term->property("checked").toBool());
        QVERIFY(TestItems::findChild<QObject *>(controls(), "scratchpad:b"));
        QVERIFY(TestItems::findChild<QObject *>(controls(), "scratchpad:two"));
        QObject *ghost = TestItems::findChild<QObject *>(controls(), "scratchpad:ghost");
        QVERIFY(ghost);
        QCOMPARE(ghost->property("text").toString(), QString("ghost"));
        QVERIFY(!ghost->property("checked").toBool());
        QVERIFY(TestItems::findChild<QObject *>(controls(), "addScratchpadItem")->property("enabled").toBool());
        QMetaObject::invokeMethod(term, "triggered");
        QTRY_COMPARE(hidden(), QString("5"));
        closeBarMenu(menu);

        menu = openBarMenu();
        QVERIFY(menu);
        term = TestItems::findChild<QObject *>(controls(), "scratchpad:term");
        QVERIFY(!term->property("checked").toBool());
        const int before = places().size();
        QMetaObject::invokeMethod(term, "triggered");
        QTRY_COMPARE(hidden(), QString());
        QTRY_COMPARE(places().size(), before + 1);
        QVERIFY(places().last().startsWith("place 5 "));
        QTRY_COMPARE(active(), quint64(5));
        closeBarMenu(menu);
    }

    // Slides on: in from above the screen for "top" (same x, its lower
    // edge at the screen's top), out the same way, back in from there.
    void slides()
    {
        qputenv("USHELLNT_SCRATCHPAD_ANIMATION_MS", "150");
        QCOMPARE(active(), quint64(5));
        run({"scratchpad", "term"}); // in front: slides away
        QTRY_COMPARE(aways().size(), 1);
        QTRY_COMPARE(hidden(), QString("5"));
        const QStringList a = aways().last().split(' ');
        QCOMPARE(a.value(1), QString("5"));
        QCOMPARE(a.value(4), QString("150"));

        const int before = places().size();
        run({"scratchpad", "term"}); // put away: slides in
        QTRY_COMPARE(places().size(), before + 1);
        const QStringList p = places().last().split(' ');
        // place <id> <x> <y> <w> <h> from <x> <y> <ms>
        QCOMPARE(p.value(1), QString("5"));
        QCOMPARE(p.value(6), QString("from"));
        QCOMPARE(p.value(9), QString("150"));
        const int x = p.value(2).toInt(), y = p.value(3).toInt(), h = p.value(5).toInt();
        const int fromX = p.value(7).toInt(), fromY = p.value(8).toInt();
        QCOMPARE(fromX, x);
        QVERIFY2(fromY + h <= y, qPrintable(places().last()));
        // Both past the top edge of a screen, the scratchpad's size there.
        bool inFrom = false, outTo = false;
        for (QScreen *s : QGuiApplication::screens()) {
            const QRect g = Scratchpads::geometryFor(s, "top", 50, 40);
            const QPoint edge = Scratchpads::slideEdge(s, "top", g);
            inFrom = inFrom || (g == QRect(x, y, p.value(4).toInt(), h) && edge == QPoint(fromX, fromY));
            outTo = outTo || edge == QPoint(a.value(2).toInt(), a.value(3).toInt());
        }
        QVERIFY2(inFrom, qPrintable(places().last()));
        QVERIFY2(outTo, qPrintable(aways().last()));
        QTRY_COMPARE(active(), quint64(5));
        QCOMPARE(hidden(), QString());
    }

    // Game mode: no slide, even with the time not forced - the theme's
    // motion is off and the mode is quiet.
    void gameShowsWithoutSlide()
    {
        qunsetenv("USHELLNT_SCRATCHPAD_ANIMATION_MS");
        // The theme's motion, outside a mode (none when Windows' "Animation
        // effects" are off on this machine).
        const bool moves = Theme::instance()->motion().value("fast").toInt() > 0;
        QCOMPARE(Scratchpads::slideMs() > 0, moves);
        bool ok = false;
        run({"mode", "game"}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY(Modes::instance()->quiet());
        QCOMPARE(Scratchpads::slideMs(), 0);

        const int awaysBefore = aways().size();
        const int placesBefore = places().size();
        QCOMPARE(active(), quint64(5));
        // In front: put away at once. (VM run 11 saw nothing hidden here:
        // the answer and the log say which way toggle() went next time.)
        const QString answer = run({"scratchpad", "term"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QTRY_VERIFY2(hidden() == QString("5"),
                     qPrintable(QString("hidden \"%1\", active %2, places %3, aways %4")
                                    .arg(hidden()).arg(active()).arg(places().size() - placesBefore)
                                    .arg(aways().size() - awaysBefore)));
        QCOMPARE(aways().size(), awaysBefore);
        run({"scratchpad", "term"});
        QTRY_COMPARE(places().size(), placesBefore + 1);
        QVERIFY2(!places().last().contains(" from "), qPrintable(places().last()));
        QTRY_COMPARE(active(), quint64(5));

        run({"mode", "off"}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY(!Modes::instance()->quiet());
        QTRY_COMPARE(Scratchpads::slideMs() > 0, moves);
        qputenv("USHELLNT_SCRATCHPAD_ANIMATION_MS", "0");
    }

    // "Add a scratchpad…": into the layout as one undo step; a bad entry
    // and a locked layout refused.
    void addOne()
    {
        ScratchpadList list;
        QCOMPARE(list.canAdd(), QString());
        QCOMPARE(list.add({{"name", "notes"}, {"title", "Notes"}, {"key", "Ctrl+Alt+F10"}, {"place", "right"}}), QString());
        QTRY_VERIFY(run({"scratchpad"}).contains("notes: \u201cNotes\u201d (Ctrl+Alt+F10) - not open"));
        QCOMPARE(list.list().size(), 5);
        QCOMPARE(list.add({{"name", "Notes"}, {"app", "app.b"}}), QString("exists"));
        QCOMPARE(list.add({{"name", "x"}}), QString("what"));
        QCOMPARE(list.add({{"name", ""}, {"app", "app.b"}}), QString("name"));
        QCOMPARE(list.add({{"name", "x"}, {"app", "app.b"}, {"key", "Ctrl+X, Ctrl+Y"}}), QString("key"));
        QCOMPARE(list.add({{"name", "x"}, {"app", "app.b"}, {"place", "nowhere"}}), QString("place"));

        QVERIFY(LayoutEditor::instance()->undo());
        QTRY_VERIFY(!run({"scratchpad"}).contains("notes:"));
        QCOMPARE(list.list().size(), 4);

        QVERIFY(LayoutIO::setLocked(true));
        QCOMPARE(list.canAdd(), QString("locked"));
        QCOMPARE(list.add({{"name", "y"}, {"app", "app.b"}}), QString("locked"));
        QVERIFY(LayoutIO::setLocked(false));
    }
};

QTEST_MAIN(TestScratchpads)
#include "tst_scratchpads.moc"
