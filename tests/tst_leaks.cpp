// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A shell runs for weeks without a restart: what it does over and over
// must leave nothing behind.
//
// - The edit tile's menu, opened and closed 200 times with a real right
//   click: no Menu (and no object of one) stays under the tile.
// - A capped cache (sdk/include/ushellnt/lrucache.h), 10,000 keys in: still
//   at its cap, the entries used lately kept.
// - 50 resyncs, each with `msg colors`: no watcher, connection or object
//   added per call (applyColors added a file watcher each time).
// - `msg reload`: the old bars are gone (a QPointer to each, and to its QML
//   root, is null), and as many windows are left as before.
//
// Offscreen, on the mock provider, in the test's own state folder
// (USHELLNT_HERMETIC=1 from the suite): nothing of the real desktop.

#include "host.h"
#include "leakwatch.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <ushellnt/lrucache.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QHash>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <functional>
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

class TestLeaks : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // A dock with a clock and a volume, on the mock provider.
    void start()
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[{ \"plugin\": \"ushellnt.widget.clock\" }, { \"plugin\": \"ushellnt.widget.volume\" }] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    Surface *left() const
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen() && s->screen()->name() == "left")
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
    QQuickItem *named(const QString &name) const
    {
        Surface *s = left();
        return s ? find(s->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
    }
    static QPoint centre(QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }
    static QList<QObject *> menusUnder(QObject *root)
    {
        QList<QObject *> menus;
        if (!root)
            return menus;
        for (QObject *o : TestItems::findChildren<QObject *>(root))
            if (o->inherits("QQuickMenu"))
                menus << o;
        return menus;
    }
    // Objects under `root` by class (the walk of tests/testitems.h, close to
    // LeakWatch's), to name what a count that grew is made of.
    static QHash<QString, int> classesUnder(QObject *root)
    {
        QHash<QString, int> n;
        if (!root)
            return n;
        for (QObject *o : TestItems::findChildren<QObject *>(root))
            ++n[QString::fromLatin1(o->metaObject()->className())];
        return n;
    }
    // "QQuickText +40, QQuickRectangle +12, ..." - the eight that grew most.
    static QString grownClasses(const QHash<QString, int> &before, const QHash<QString, int> &after)
    {
        QList<QPair<int, QString>> grown;
        for (auto it = after.cbegin(); it != after.cend(); ++it)
            if (const int d = it.value() - before.value(it.key()); d > 0)
                grown.append({d, it.key()});
        std::sort(grown.begin(), grown.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        QStringList out;
        for (qsizetype i = 0; i < grown.size() && i < 8; ++i)
            out << QString("%1 +%2").arg(grown.at(i).second).arg(grown.at(i).first);
        return out.isEmpty() ? QString("nothing") : out.join(", ");
    }
    static QObject *openMenuUnder(QObject *root)
    {
        for (QObject *menu : menusUnder(root))
            if (menu->property("opened").toBool())
                return menu;
        return nullptr;
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // A unit check first: no host needed.
    void cacheStaysAtItsCap()
    {
        UShellNT::LruCache<QString, int> cache(256);
        QCOMPARE(cache.cap(), 256);
        cache.insert(QString("kept"), -1);
        int made = 0;
        for (int i = 0; i < 10000; ++i) {
            cache.insert(QString("app-%1").arg(i), i);
            QVERIFY(cache.size() <= cache.cap());
            if (i % 50 == 0)
                QCOMPARE(cache.value(QString("kept")), -1); // used lately: never the one to go
        }
        QCOMPARE(cache.size(), 256);
        QVERIFY(cache.contains(QString("kept")));
        QVERIFY(!cache.contains(QString("app-0")));    // the oldest went
        QVERIFY(cache.contains(QString("app-9999")));  // the newest stayed
        QCOMPARE(cache.value(QString("app-9999")), 9999);
        QCOMPARE(cache.value(QString("app-1"), 7), 7); // gone: the default
        // get(): made once, then from the cache - and still capped.
        for (int round = 0; round < 3; ++round)
            QCOMPARE(cache.get(QString("made"), [&] { return ++made; }), 1);
        QCOMPARE(made, 1);
        QCOMPARE(cache.size(), 256);
        cache.insert(QString("made"), 5); // a new value for a key there: no growth
        QCOMPARE(cache.size(), 256);
        QCOMPARE(cache.value(QString("made")), 5);
    }

    // WidgetSlot's tile menu is made with createObject on each right click:
    // it must go again once closed (onClosed: destroy()).
    void tileMenuOpenedAndClosed200Times()
    {
        start();
        QVERIFY(left());
        Shell *shell = left()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        const auto back = qScopeGuard([shell] { shell->setEditMode(false); });
        const QString clock = "ushellnt.widget.clock-1";
        QTRY_VERIFY(named("tile:" + clock));
        shell->setEditMode(true);
        QTRY_VERIFY(named("edit:" + clock) && named("edit:" + clock)->isVisible());
        QTest::qWait(400); // the bar lays itself out again for the tiles
        QPointer<QQuickItem> tile = named("tile:" + clock);
        QQuickItem *edit = named("edit:" + clock);
        QVERIFY(tile && edit);
        const int menusBefore = int(menusUnder(tile).size());
        auto openAndClose = [&](int i) {
            QTest::mouseClick(left(), Qt::RightButton, {}, centre(edit));
            QPointer<QObject> menu;
            QTRY_VERIFY2_WITH_TIMEOUT((menu = openMenuUnder(tile)), qPrintable(QString("open %1").arg(i)),
                                      TestTime::ms(5000));
            QMetaObject::invokeMethod(menu.data(), "close");
            QTRY_VERIFY_WITH_TIMEOUT(!menu || !menu->property("visible").toBool(), TestTime::ms(5000));
        };
        // Once first: what the first open makes for good (a style's
        // delegate, a cached component) is not counted as left behind.
        openAndClose(-1);
        if (QTest::currentTestFailed())
            return;
        // And a rest over the tile, as the pauses below make: the clock's
        // tooltip (a popup window of its own, hundreds of objects that Qt
        // keeps for the next showing) is made the first time the pointer
        // stays, which the quick warm-up click never did - VM run 23 counted
        // 79 objects before and 562 after the first hundred, none more after
        // the second.
        QTest::mouseMove(left(), centre(edit));
        QTest::qWait(TestTime::ms(1500));
        QTest::mouseMove(left(), QPoint(1, 1));
        QTest::qWait(TestTime::ms(300));
        // Then fifty more, with the same pause as below: VM run 26 still
        // counted 79 objects before and 562 after the first hundred (more
        // QQuickAccessibleAttached), none more after the second - made once
        // on the way, not one warm-up click's worth. What a leak adds goes
        // on growing, so it still shows past the warm-up.
        for (int i = 0; i < 50; ++i) {
            openAndClose(-2 - i);
            if (QTest::currentTestFailed())
                return;
            if (i % 50 == 49)
                QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
        }
        QTRY_COMPARE_WITH_TIMEOUT(int(menusUnder(tile).size()), menusBefore, TestTime::ms(15000));
        QTest::qWait(200); // what the first close leaves to the event loop
        const int objectsBefore = LeakWatch::countObjects(tile);
        const QHash<QString, int> classesBefore = classesUnder(tile);

        // 200 openings in two halves. What Qt makes once on the way (Qt 6.8
        // makes some of a tile's pointer-handler and accessibility objects
        // on first need, not on the warm-up's click: 42 in VM run 19) lands
        // in the first half; a leak goes on growing in the second. So the
        // second hundred must add (almost) nothing, and the whole stays well
        // under one object an opening.
        const auto hundred = [&](int from) {
            for (int i = from; i < from + 100; ++i) {
                openAndClose(i);
                if (QTest::currentTestFailed())
                    return;
                // Now and then apart in time from the last click, should the
                // platform count two quick ones as a double click.
                if (i % 50 == 49)
                    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
            }
        };
        const auto settled = [&] {
            // Each goes a moment after it closed: then none is left.
            QTRY_COMPARE_WITH_TIMEOUT(int(menusUnder(tile).size()), menusBefore, TestTime::ms(15000));
            QTest::qWait(200);
        };
        hundred(0);
        if (QTest::currentTestFailed())
            return;
        QVERIFY(tile);
        settled();
        if (QTest::currentTestFailed())
            return;
        const int objectsHalfway = LeakWatch::countObjects(tile);
        hundred(100);
        if (QTest::currentTestFailed())
            return;
        QVERIFY(tile);
        settled();
        if (QTest::currentTestFailed())
            return;
        const auto message = [&] {
            const int now = LeakWatch::countObjects(tile);
            return QString("objects under the tile: %1 before, %2 after 100 menus, %3 after 200; more of: %4")
                .arg(objectsBefore).arg(objectsHalfway).arg(now).arg(grownClasses(classesBefore, classesUnder(tile)));
        };
        QTRY_VERIFY2_WITH_TIMEOUT(LeakWatch::countObjects(tile) - objectsHalfway < 5, qPrintable(message()),
                                  TestTime::ms(5000));
        QVERIFY2(LeakWatch::countObjects(tile) - objectsBefore < 100, qPrintable(message()));
    }

    // Resyncs come after every resume, unlock and resolution change; a
    // colour scheme after every `msg colors` and layout edit. Neither may
    // add a connection (or the object one hangs on) each time.
    void resyncsDoNotMultiplyConnections()
    {
        start();
        QVERIFY(left());
        QFile scheme(m_dir.filePath("leak-test.json"));
        QVERIFY(scheme.open(QIODevice::WriteOnly));
        scheme.write("{ \"name\": \"Leak test\" }");
        scheme.close();
        const QString schemePath = QFileInfo(scheme).absoluteFilePath();
        const QList<QPointer<Surface>> bars = [this] {
            QList<QPointer<Surface>> list;
            for (Surface *s : m_host->surfaces())
                list << s;
            return list;
        }();
        auto round = [&] {
            m_host->resync(QString("asked"));
            bool ok = false;
            m_host->command({QString("colors"), schemePath}, &ok);
            QVERIFY(ok);
        };
        round();
        QTest::qWait(300);
        const int watchersBefore = int(m_host->findChildren<QFileSystemWatcher *>().size());
        const int objectsBefore = LeakWatch::countObjects(m_host);
        for (int i = 0; i < 50; ++i)
            round();
        QTest::qWait(300); // what the rounds put off (deleteLater, queued calls) done
        // The colour scheme's watcher is replaced, never added to.
        QCOMPARE(int(m_host->findChildren<QFileSystemWatcher *>().size()), watchersBefore);
        // Nothing per round: a little slack for what comes and goes by itself
        // (a provider's pending call), far below one object per round.
        const int objectsAfter = LeakWatch::countObjects(m_host);
        QVERIFY2(objectsAfter <= objectsBefore + 10,
                 qPrintable(QString("%1 objects under the host, %2 before 50 resyncs").arg(objectsAfter).arg(objectsBefore)));
        // The same bars: a resync places them again, never makes them anew.
        QCOMPARE(m_host->surfaces().size(), bars.size());
        for (const QPointer<Surface> &s : bars)
            QVERIFY(s);
        bool ok = false;
        m_host->command({QString("colors"), QString("theme")}, &ok);
        QVERIFY(ok);
    }

    // `msg reload` builds every bar anew: the old ones must be gone, with
    // their QML, not only hidden.
    void reloadFreesOldSurfaces()
    {
        start();
        QVERIFY(left());
        QList<QPointer<Surface>> oldBars;
        QList<QPointer<QQuickItem>> oldRoots;
        for (Surface *s : m_host->surfaces()) {
            oldBars << s;
            oldRoots << s->rootObject();
        }
        QVERIFY(!oldBars.isEmpty());
        const qsizetype windowsBefore = QGuiApplication::topLevelWindows().size();

        bool ok = false;
        const QString answer = m_host->command({QString("reload")}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QTRY_VERIFY_WITH_TIMEOUT(std::none_of(oldBars.cbegin(), oldBars.cend(), [](const QPointer<Surface> &s) { return !s.isNull(); }),
                                 TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(std::none_of(oldRoots.cbegin(), oldRoots.cend(), [](const QPointer<QQuickItem> &r) { return !r.isNull(); }),
                                 TestTime::ms(5000));
        // New bars in their place, as many, and no window more than before.
        QCOMPARE(m_host->surfaces().size(), oldBars.size());
        for (Surface *s : m_host->surfaces())
            QVERIFY(!oldBars.contains(s));
        QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::topLevelWindows().size(), windowsBefore, TestTime::ms(5000));

        // A second and third reload: still as many windows.
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!m_host->command({QString("reload")}, &ok).isEmpty() && ok);
            QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::topLevelWindows().size(), windowsBefore, TestTime::ms(5000));
        }
    }
};

QTEST_MAIN(TestLeaks)
#include "tst_leaks.moc"
