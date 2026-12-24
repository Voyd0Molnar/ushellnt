// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// windows/1.1 in a window list's rows: each window's own progress and
// badge drawn in its row and told to screen readers ("In progress, 40%",
// "3 unread messages"), and the app's button telling the most pressing
// one. The mock windows/1 provider in its own process, a real taskbar on
// two virtual screens. (Jump lists' pinned files and the file type icon
// cache are in tst_recent.)

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QAccessible>
#include <QDir>
#include <QElapsedTimer>
#include <QJSValue>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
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
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-recent2-state").toUtf8());
    return true;
}();

class TestRecent2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void start(const QByteArray &settings)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QFile in(QStringLiteral(TEST_SOURCE "/tests/apps-layout.json.in"));
        QVERIFY(in.open(QIODevice::ReadOnly));
        f.write(in.readAll().replace("%SETTINGS%", settings));
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    Surface *surface(const QString &screen)
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == screen)
                return s;
        return nullptr;
    }
    static QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (!root)
            return nullptr;
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = findItem(c, match))
                return found;
        return nullptr;
    }
    QQuickItem *apps(const QString &screen)
    {
        Surface *s = surface(screen);
        return s ? findItem(s->contentItem(), [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); })
                 : nullptr;
    }
    QQuickItem *button(const QString &screen, const QString &appId)
    {
        Surface *s = surface(screen);
        return s ? findItem(s->contentItem(), [&](QQuickItem *i) { return i->objectName() == "app:" + appId; })
                 : nullptr;
    }
    int windowCount(const QString &appId)
    {
        QQuickItem *a = apps("left");
        if (!a)
            return -1;
        for (const QVariant &v : a->property("buttons").value<QJSValue>().toVariant().toList())
            if (v.toMap()["appId"] == appId)
                return v.toMap()["windows"].toList().size();
        return -1;
    }
    // Calls a method of a service as a widget would.
    void call(const char *service, const QString &js)
    {
        QQmlEngine *engine = qmlEngine(apps("left"));
        QObject *o = m_host->services()->get(engine, QString::fromLatin1(service), 1);
        QVERIFY(o);
        QJSValue f = engine->evaluate("(function(s) { " + js + " })");
        const QJSValue r = f.call({engine->newQObject(o)});
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
    }
    // The apps widget's stateWords(progress, badge), as QML calls it.
    QString words(const QString &progressJs, const QString &badgeJs)
    {
        QQuickItem *a = apps("left");
        QQmlEngine *engine = qmlEngine(a);
        QJSValue self = engine->newQObject(a);
        QJSValue f = engine->evaluate("(function(w) { return w.stateWords(" + progressJs + ", " + badgeJs + ") })");
        const QJSValue r = f.call({self});
        return r.isError() ? QStringLiteral("error: ") + r.toString() : r.toString();
    }
    // A plain click opens a combined button's list of windows. The button is
    // looked up at each use: pins and windows arrive one by one, and the
    // dock makes all its buttons again when their number changes - one kept
    // across the wait is then a freed item (VM runs r230649 and r234714
    // ended here with 0xc0000409).
    QObject *openList(const QString &appId)
    {
        // Where the button rests: the dock settles as windows arrive.
        QPointF p, last(-1, -1);
        int still = 0;
        QElapsedTimer timer;
        timer.start();
        while (still < 4 && timer.elapsed() < TestTime::ms(5000)) {
            QTest::qWait(40);
            QQuickItem *b = button("left", appId);
            if (!b) {
                still = 0;
                continue;
            }
            p = b->mapToScene(QPointF(b->width() / 2, b->height() / 2));
            still = p == last ? still + 1 : 0;
            last = p;
        }
        if (still < 4)
            return nullptr;
        QTest::mouseClick(surface("left"), Qt::LeftButton, {}, p.toPoint());
        timer.restart();
        while (timer.elapsed() < TestTime::ms(3000)) {
            QObject *list = TestItems::findChild<QObject *>(button("left", appId), "windowList");
            if (list && list->property("opened").toBool())
                return list;
            QTest::qWait(20);
        }
        return nullptr;
    }
    static QQuickItem *row(QObject *list, int windowId)
    {
        return findItem(list->property("contentItem").value<QQuickItem *>(), [windowId](QQuickItem *i) {
            return i->objectName() == QStringLiteral("window:%1").arg(windowId);
        });
    }
    static QQuickItem *child(QQuickItem *parent, const char *name)
    {
        return findItem(parent, [name](QQuickItem *i) { return i->objectName() == QLatin1String(name); });
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // What a screen reader hears, for each kind of progress and a badge.
    void stateWords()
    {
        start("{}");
        QTRY_VERIFY(apps("left"));
        QCOMPARE(words("null", "null"), QString());
        QCOMPARE(words("({ state: 'normal', value: 0.4 })", "null"), QString("In progress, 40%"));
        QCOMPARE(words("({ state: 'paused', value: 0.255 })", "null"), QString("Paused, 26%"));
        QCOMPARE(words("({ state: 'error', value: 0.1 })", "null"), QString("Stopped by an error"));
        QCOMPARE(words("({ state: 'indeterminate', value: 0 })", "null"), QString("Working"));
        QCOMPARE(words("({ state: 'normal', value: 7 })", "null"), QString("In progress, 100%")); // kept to 0..1
        QCOMPARE(words("null", "({ iconUrl: '', description: '3 unread messages' })"), QString("3 unread messages"));
        QCOMPARE(words("null", "({ iconUrl: '' })"), QString("Has a badge"));
        QCOMPARE(words("({ state: 'normal', value: 0.5 })", "({ description: 'Away' })"),
                 QString("In progress, 50%, Away"));
    }

    // Each row of the list draws its own window's progress and badge - not
    // the app's most pressing one - and says them.
    void rowsShowTheirOwnProgressAndBadge()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(windowCount("app.a"), 2);
        call("windows", "s.launch('mock:progress:1:normal:40')");
        call("windows", "s.launch('mock:badge:2:3 unread messages')");
        QTRY_VERIFY(child(button("left", "app.a"), "badge") && child(button("left", "app.a"), "badge")->isVisible());
        // The pin too: arriving later it makes the buttons again, and an
        // open list goes with its button.
        QTRY_VERIFY(button("left", "app.p"));

        // Every item looked up again at each use: the list and the
        // buttons are remade when the windows service answers again, and a
        // pointer kept across a wait would point at a freed item (the
        // 0xc0000409 fast fail of VM run r230649).
        QPointer<QObject> list = openList("app.a");
        QVERIFY(list);
        auto rowItem = [&](int id) -> QQuickItem * { return list ? row(list, id) : nullptr; };
        auto part = [&](int id, const char *name) -> QQuickItem * {
            QQuickItem *r = rowItem(id);
            return r ? child(r, name) : nullptr;
        };
        auto shown = [&](int id, const char *name) {
            QQuickItem *i = part(id, name);
            return i && i->isVisible();
        };
        auto said = [&](int id) {
            QQuickItem *r = rowItem(id);
            QAccessibleInterface *a = r ? QAccessible::queryAccessibleInterface(r) : nullptr;
            return a ? a->text(QAccessible::Description) : QString("(no interface)");
        };
        QTRY_VERIFY(rowItem(1) && rowItem(2));
        QVERIFY(part(1, "rowProgress") && part(2, "rowProgress"));
        QTRY_VERIFY(shown(1, "rowProgress"));
        QCOMPARE(part(1, "rowProgress")->property("kind").toString(), QString("normal"));
        QVERIFY(!shown(2, "rowProgress"));
        QTRY_VERIFY([&] {
            QQuickItem *bar = part(1, "rowProgress");
            QQuickItem *fill = bar ? child(bar, "progressFill") : nullptr;
            return fill && qAbs(fill->width() - bar->width() * 0.4) < 1;
        }());

        QVERIFY(part(1, "rowBadge") && part(2, "rowBadge"));
        QVERIFY(!shown(1, "rowBadge"));
        QTRY_VERIFY(shown(2, "rowBadge"));

        // What Narrator reads with each row.
        if (said(1) == QLatin1String("(no interface)"))
            QSKIP("no accessible interfaces on this platform");
        QTRY_COMPARE(said(1), QString("In progress, 40%"));
        QTRY_COMPARE(said(2), QString("3 unread messages"));

        // The progress ends: the row says nothing more and draws no bar.
        call("windows", "s.launch('mock:progress:1:none:0')");
        QTRY_VERIFY(!shown(1, "rowProgress"));
        QTRY_COMPARE(said(1), QString());
    }

    // The app's button says the most pressing progress of its windows and
    // its badge.
    void buttonSaysTheMostPressing()
    {
        start("{}");
        QTRY_COMPARE(windowCount("app.a"), 2);
        call("windows", "s.launch('mock:progress:1:normal:40')");
        call("windows", "s.launch('mock:progress:2:error:10')");
        call("windows", "s.launch('mock:badge:1:3 unread messages')");
        QQuickItem *b = button("left", "app.a");
        QVERIFY(b);
        if (!QAccessible::queryAccessibleInterface(b))
            QSKIP("no accessible interfaces on this platform");
        // The button asked for anew each time: the progress and the badge
        // arrive after it was found, and the dock may make its buttons again
        // - an interface kept from before is then deleted with its item. VM
        // run 23 ended here without a word, which reading one would explain.
        auto description = [this] {
            QQuickItem *button = this->button("left", "app.a");
            QAccessibleInterface *a = button ? QAccessible::queryAccessibleInterface(button) : nullptr;
            return a ? a->text(QAccessible::Description) : QString();
        };
        QTRY_COMPARE(description(), QString("Stopped by an error, 3 unread messages"));
        call("windows", "s.launch('mock:progress:2:none:0')");
        QTRY_COMPARE(description(), QString("In progress, 40%, 3 unread messages"));
    }
};

QTEST_MAIN(TestRecent2)
#include "tst_recent2.moc"
