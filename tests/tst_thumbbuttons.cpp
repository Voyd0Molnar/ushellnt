// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Thumbnail buttons (windows/1.4: a media player's previous, play/pause and
// next) in the Apps widget of a real dock, with the mock provider in its own
// process: shown in the strip a hovered button opens and in a combined
// button's window list, a click reaching the window (the mock logs it), a
// hidden one not drawn, a disabled one not passing clicks on, an update
// changing the picture - and a provider of windows/1.3 still served, with
// no buttons. Also each window's own progress and badge in that list
// (windows/1.1), and the layout's "progressNextToExplorer" reaching the
// provider (windows/1.5), one undo step, refused while locked. And the
// strip's preview cards: a card per window, over to the next button, closed
// and brought up from there, names alone when there are many.

#include "edition.h"
#include "host.h"
#include "layouteditor.h"
#include "layoutio.h"
#include "noactivate.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"
#include "windowpreview.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QJSValue>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlProperty>
#include <QQuickItem>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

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
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-thumbbuttons-state").toUtf8());
    return true;
}();

// In place of Windows' desktop composition: a picture of every window.
class FakePainter : public WindowPreview::Painter
{
public:
    QHash<quintptr, quint64> pictures;
    quintptr last = 0;
    quintptr attach(QQuickWindow *, quint64 windowId) override
    {
        pictures.insert(++last, windowId);
        return last;
    }
    void detach(quintptr picture) override { pictures.remove(picture); }
    QSize sourceSize(quintptr) override { return QSize(1640, 1020); }
    bool update(quintptr, const QRect &, const QRect &, qreal, bool) override { return true; }
    QList<quint64> shown() const
    {
        QList<quint64> ids = pictures.values();
        std::sort(ids.begin(), ids.end());
        return ids;
    }
};

class TestThumbButtons : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QString m_log;
    FakePainter m_painter;

    void start(const QByteArray &settings, const QStringList &extraRoots = {})
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QFile in(QStringLiteral(TEST_SOURCE "/tests/apps-layout.json.in"));
        QVERIFY(in.open(QIODevice::ReadOnly));
        f.write(in.readAll().replace("%SETTINGS%", settings));
        f.close();
        // The mock writes a click on a thumbnail button here ("thumb <window> <button>").
        QFile::remove(m_log);
        qputenv("USHELLNT_MOCK_LOG", m_log.toUtf8());
        Host::Options o;
        o.pluginRoots = extraRoots + QStringList{TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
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
    static QList<QQuickItem *> findAll(QQuickItem *root, const QString &prefix)
    {
        QList<QQuickItem *> found;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *i) {
            if (i->objectName().startsWith(prefix) && i->isVisible())
                found << i;
            for (QQuickItem *c : i->childItems())
                walk(c);
        };
        if (root)
            walk(root);
        return found;
    }
    QQuickItem *apps(const QString &screen)
    {
        return findItem(surface(screen)->contentItem(),
                        [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); });
    }
    QQuickItem *button(const QString &screen, const QString &appId)
    {
        return findItem(surface(screen)->contentItem(), [&](QQuickItem *i) { return i->objectName() == "app:" + appId; });
    }
    // Where appId's button is once it has stopped moving; (-1, -1) if it never does.
    QPointF resting(const QString &screen, const QString &appId)
    {
        QPointF p, last;
        int still = 0;
        QElapsedTimer timer;
        timer.start();
        while (still < 4 && timer.elapsed() < TestTime::ms(5000)) {
            QTest::qWait(40);
            QQuickItem *b = button(screen, appId);
            if (!b) {
                still = 0;
                continue;
            }
            p = b->mapToScene(QPointF(b->width() / 2, b->height() / 2));
            still = p == last ? still + 1 : 0;
            last = p;
        }
        return still >= 4 ? p : QPointF(-1, -1);
    }
    QString summary(const QString &screen)
    {
        QStringList parts;
        for (const QVariant &v : apps(screen)->property("buttons").value<QJSValue>().toVariant().toList()) {
            const QVariantMap b = v.toMap();
            parts << QString("%1:%2").arg(b["appId"].toString()).arg(b["windows"].toList().size());
        }
        return parts.join(' ');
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
    QString log() const
    {
        QFile f(m_log);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }
    // The strip of app.a's button, open; null when it does not open.
    QObject *openStrip()
    {
        QVariant strip;
        QMetaObject::invokeMethod(apps("left"), "openThumbStripFor", Q_RETURN_ARG(QVariant, strip),
                                  Q_ARG(QVariant, QStringLiteral("app.a")));
        QObject *o = strip.value<QObject *>();
        if (!o)
            return nullptr;
        QElapsedTimer timer;
        timer.start();
        while (!o->property("opened").toBool() && timer.elapsed() < TestTime::ms(3000))
            QTest::qWait(20);
        return o->property("opened").toBool() ? o : nullptr;
    }
    static QQuickItem *content(QObject *popup)
    {
        return popup ? popup->property("contentItem").value<QQuickItem *>() : nullptr;
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    // app.a's window list (combined taskbar button), open; null when it does not open.
    QObject *openWindowList()
    {
        const QPointF at = resting("left", "app.a");
        if (at.x() < 0)
            return nullptr;
        QTest::mouseClick(surface("left"), Qt::LeftButton, {}, at.toPoint());
        QObject *list = nullptr;
        QElapsedTimer timer;
        timer.start();
        while (!((list = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList")) && list->property("opened").toBool())
               && timer.elapsed() < TestTime::ms(3000))
            QTest::qWait(20);
        return list && list->property("opened").toBool() ? list : nullptr;
    }
    static QQuickItem *named(QQuickItem *root, const QString &name)
    {
        return findItem(root, [&](QQuickItem *i) { return i->objectName() == name; });
    }
    QObject *strip() { return apps("left")->property("thumbStrip").value<QObject *>(); }
    // The pointer rests on appId's button until its strip is there. Moved
    // again then: the offscreen platform says it entered the strip's new
    // window at (10, 10), so the strip took it for gone and closed.
    QObject *hoverStrip(const QString &appId)
    {
        const QPointF on = resting("left", appId);
        if (on.x() < 0)
            return nullptr;
        QTest::mouseMove(surface("left"), on.toPoint() + QPoint(1, 0));
        QTest::mouseMove(surface("left"), on.toPoint());
        QElapsedTimer timer;
        timer.start();
        while (!strip() && timer.elapsed() < TestTime::ms(3000))
            QTest::qWait(5);
        QTest::mouseMove(surface("left"), on.toPoint() + QPoint(1, 0));
        while (!(strip() && strip()->property("opened").toBool()) && timer.elapsed() < TestTime::ms(3000))
            QTest::qWait(20);
        return strip();
    }
    static QString cardNames(QObject *popup)
    {
        QStringList names;
        for (QQuickItem *card : findAll(content(popup), "preview:"))
            names << card->property("name").toString();
        return names.join(" | ");
    }
    int windowState(int id)
    {
        for (const QVariant &v : apps("left")->property("buttons").value<QJSValue>().toVariant().toList())
            for (const QVariant &w : v.toMap()["windows"].toList())
                if (w.toMap()["windowId"].toInt() == id)
                    return w.toMap()["active"].toBool() ? 1 : 0;
        return -1; // gone
    }
    static QQuickItem *thumb(QObject *popup, int id)
    {
        return findItem(content(popup), [id](QQuickItem *i) { return i->objectName() == QString("thumb:%1").arg(id); });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_log = m_dir.filePath("mock.log");
        WindowPreview::setPainter(&m_painter);
    }
    void cleanupTestCase() { WindowPreview::setPainter(nullptr); }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_MOCK_LOG");
    }

    // A player's three buttons in the strip of its app's button, in its
    // order, with their tooltips; a click on Play reaches window 1.
    void stripShowsButtonsAndClickReachesWindow()
    {
        start("{\"previews\":false}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(!button("left", "app.a")->property("hasThumbs").toBool());
        QVERIFY(!openStrip()); // nothing to show yet

        call("windows", "s.launch('mock:thumbs:1:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());
        QObject *strip = openStrip();
        QVERIFY(strip);
        QTRY_COMPARE(findAll(content(strip), "thumb:").size(), 3);
        QList<QQuickItem *> buttons = findAll(content(strip), "thumb:");
        QCOMPARE(buttons.at(0)->objectName(), QString("thumb:1"));
        QCOMPARE(buttons.at(2)->objectName(), QString("thumb:3"));
        QCOMPARE(thumb(strip, 2)->property("modelData").toMap()["tooltip"].toString(), QString("Play"));
        QVERIFY(QQmlProperty(thumb(strip, 2), "icon.source").read().toUrl().isLocalFile());
        // Reached by the keyboard.
        QCOMPARE(thumb(strip, 2)->property("focusPolicy").toInt(), int(Qt::StrongFocus));

        QMetaObject::invokeMethod(thumb(strip, 2), "clicked");
        QTRY_VERIFY2(log().contains("thumb 1 2"), qPrintable(log()));
        QVERIFY(strip->property("opened").toBool()); // not a "dismiss" button: the strip stays
    }

    // Hidden: not drawn, no place kept. Disabled: drawn, a click goes nowhere.
    void hiddenAndDisabled()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:thumbs:1:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());
        QObject *strip = openStrip();
        QVERIFY(strip);
        QTRY_COMPARE(findAll(content(strip), "thumb:").size(), 3);

        call("windows", "s.launch('mock:thumbs:1:hide:3')");
        QTRY_COMPARE(findAll(content(strip), "thumb:").size(), 2);
        QVERIFY(!thumb(strip, 3));

        call("windows", "s.launch('mock:thumbs:1:disable:2')");
        QTRY_VERIFY(!thumb(strip, 2)->isEnabled());
        QMetaObject::invokeMethod(thumb(strip, 2), "clicked");
        QMetaObject::invokeMethod(thumb(strip, 1), "clicked"); // a working one, to know the log is read
        QTRY_VERIFY2(log().contains("thumb 1 1"), qPrintable(log()));
        QVERIFY2(!log().contains("thumb 1 2"), qPrintable(log()));
    }

    // ThumbBarUpdateButtons: a new picture (a player's Play becoming Pause)
    // and a new tooltip show in place.
    void updateChangesTheIcon()
    {
        start("{\"previews\":false}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:thumbs:1:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());
        QObject *strip = openStrip();
        QVERIFY(strip);
        QTRY_VERIFY(thumb(strip, 2));
        const QUrl before = QQmlProperty(thumb(strip, 2), "icon.source").read().toUrl();
        QVERIFY(!before.isEmpty());

        call("windows", "s.launch('mock:thumbs:1:icon:2:red')");
        call("windows", "s.launch('mock:thumbs:1:tip:2:Pause')");
        QTRY_VERIFY(thumb(strip, 2) && QQmlProperty(thumb(strip, 2), "icon.source").read().toUrl() != before);
        QTRY_COMPARE(thumb(strip, 2)->property("modelData").toMap()["tooltip"].toString(), QString("Pause"));

        // The window closes: its buttons go with it, and the strip.
        call("windows", "s.close(1)");
        QTRY_VERIFY(!button("left", "app.a")->property("hasThumbs").toBool());
        QTRY_VERIFY(!strip || !strip->property("opened").toBool());
    }

    // Under the pointer for a moment, the strip opens by itself; it goes
    // when the pointer has left the button and the strip.
    void hoverOpensTheStrip()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:thumbs:2:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());
        QQuickItem *b = button("left", "app.a");
        QWindow *w = surface("left");
        const QPointF on = resting("left", "app.a");
        QVERIFY(on.x() >= 0);
        QTest::mouseMove(w, on.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(apps("left")->property("thumbStrip").value<QObject *>(), TestTime::ms(3000));
        QObject *strip = apps("left")->property("thumbStrip").value<QObject *>();
        QTRY_VERIFY(strip->property("opened").toBool());
        QTRY_VERIFY(thumb(strip, 1));
        QCOMPARE(b->property("tip").toString().isEmpty(), false); // the tooltip's text is kept, only hidden

        QTest::mouseMove(w, QPoint(2, 2)); // off the button, not over the strip
        QTRY_VERIFY_WITH_TIMEOUT(!apps("left")->property("thumbStrip").value<QObject *>(), TestTime::ms(3000));
    }

    // Under the pointer: a card for each window, with its name and picture
    // (and a player's buttons). A click brings the window up, x closes it.
    void previewCards()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(!button("left", "app.a")->property("hasThumbs").toBool());
        QObject *cards = hoverStrip("app.a");
        QVERIFY(cards && cards->property("opened").toBool());
        QVERIFY(cards->property("pictures").toBool());
        QTRY_COMPARE(findAll(content(cards), "preview:").size(), 2);
        QTRY_COMPARE(m_painter.shown(), (QList<quint64>{1, 2}));
        QQuickItem *one = named(content(cards), "preview:1");
        QQuickItem *two = named(content(cards), "preview:2");
        QVERIFY(one && two);
        QCOMPARE(one->property("name").toString(), QString("A one"));
        QCOMPARE(one->y(), two->y()); // beside each other, all in the card
        QVERIFY(qAbs(one->x() - two->x()) >= one->width());
        QVERIFY(content(cards)->width() >= one->width() + two->width());
        // Its own margins, narrower than a card of words has (each side
        // set: the shell's style ignores `padding`, this test's does not).
        for (const char *side : {"leftPadding", "rightPadding", "topPadding", "bottomPadding"})
            QCOMPARE(cards->property(side).toDouble(), 8.0);
        QCOMPARE(cards->property("implicitWidth").toDouble(), content(cards)->implicitWidth() + 16);
        QQuickItem *picture = named(one, "previewPicture");
        QTRY_VERIFY(picture->property("showing").toBool());
        QVERIFY(!named(one, "previewIcon")->isVisible());
        // The name keeps off x, x off the picture.
        QQuickItem *close = named(two, "previewClose");
        QVERIFY(!close->isVisible());
        QWindow *w = two->window();
        // Come with the pointer: the app the user types in keeps the
        // keyboard. No Qt::Popup, which takes the front when shown.
        QVERIFY(w != surface("left"));
        QCOMPARE(w->flags() & Qt::WindowType_Mask, Qt::WindowFlags(Qt::ToolTip));
        QVERIFY(NoActivate::refuses(w));
        const auto at = [](QQuickItem *i) { return i->mapToScene(QPointF(i->width() / 2, i->height() / 2)).toPoint(); };
        QTest::mouseMove(w, at(two));
        QTRY_VERIFY(close->isVisible());
        QQuickItem *name = named(two, "previewName");
        QVERIFY(name->x() + name->width() <= close->x());
        QVERIFY(close->mapToItem(two, QPointF(0, close->height())).y()
                <= named(two, "previewPicture")->mapToItem(two, QPointF()).y());

        // A title and a player's buttons that come while it is open keep
        // the cards and their pictures as they are.
        const quintptr pictures = m_painter.last;
        call("windows", "s.launch('mock:title:1:A renamed')");
        call("windows", "s.launch('mock:thumbs:2:media')");
        QTRY_COMPARE(one->property("name").toString(), QString("A renamed"));
        QTRY_COMPARE(findAll(two, "thumb:").size(), 3);
        QCOMPARE(findAll(one, "thumb:").size(), 0);
        QCOMPARE(named(content(cards), "preview:2"), two);
        QCOMPARE(m_painter.last, pictures);

        // x: that window alone.
        QTest::mouseMove(w, at(two));
        QTRY_VERIFY(close->isVisible());
        QTest::mouseClick(w, Qt::LeftButton, {}, at(close));
        QTRY_COMPARE(windowState(2), -1);
        QTRY_COMPARE(cardNames(cards), QString("A renamed"));
        // It draws in, maybe from under the pointer: there a while longer.
        QTRY_VERIFY(content(cards)->window()->width() < 250);
        QTest::mouseMove(w, QPoint(-80, 40));
        QTest::qWait(700);
        QVERIFY(strip() == cards && cards->property("opened").toBool());
        QTRY_COMPARE(m_painter.shown(), (QList<quint64>{1}));

        // A click on a card: its window comes up, the cards go.
        call("windows", "s.minimize(1)");
        QTRY_COMPARE(windowState(1), 0);
        QTRY_VERIFY((one = named(content(cards), "preview:1")));
        QTest::mouseClick(w, Qt::LeftButton, {}, at(one));
        QTRY_COMPARE(windowState(1), 1);
        QTRY_VERIFY(!strip());
        QTRY_VERIFY(m_painter.pictures.isEmpty());
    }

    // Windows' list is written anew as windows come, go and change places:
    // its rows are in the shell a moment before what is in them. The apps'
    // buttons and the cards over one stay (seen live: closing a window from
    // its card took all the cards away, and every running app's button for
    // some 50 ms).
    void rowsBeforeTheirContents()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        const QPointer<QObject> cards = hoverStrip("app.a");
        QVERIFY(cards && cards->property("opened").toBool());
        QTRY_COMPARE(findAll(content(cards), "preview:").size(), 2);
        QTRY_COMPARE(m_painter.shown(), (QList<quint64>{1, 2}));
        const QPointer<QQuickItem> one = named(content(cards), "preview:1");
        for (int i = 0; i < 4; ++i) {
            call("windows", "s.launch('mock:relist:0')");
            QTest::qWait(150);
            QVERIFY(cards && strip() == cards && cards->property("opened").toBool());
            QVERIFY(one && named(content(cards), "preview:1") == one); // not even made anew
        }
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:relist:2')");
        QTRY_VERIFY(cards && cardNames(cards) == "A one");
        QTest::qWait(300);
        QVERIFY(cards && strip() == cards && cards->property("opened").toBool());
        QCOMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:1"));
    }

    // Over to the next button: the same strip goes there.
    void previewsGoToTheNextButton()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        const QPointer<QObject> cards = hoverStrip("app.a");
        QVERIFY(cards && cards->property("opened").toBool());
        QTRY_COMPARE(findAll(content(cards), "preview:").size(), 2);
        QTest::qWait(500); // stays while the pointer does
        QVERIFY(cards && strip() == cards);
        QWindow *own = content(cards)->window();
        QVERIFY(own != surface("left"));

        const QPointF next = resting("left", "app.b");
        // The cards' window holds nothing of the pointer's: the bar hears it.
        QTest::mouseMove(surface("left"), next.toPoint());
        QTRY_VERIFY(cards && cardNames(cards) == "B");
        QTest::qWait(500); // the same strip, moved: not a fading one with other words
        QVERIFY(cards && strip() == cards && cards->property("opened").toBool());
        QCOMPARE(cards->property("anchorItem").value<QQuickItem *>(), button("left", "app.b"));
        QTRY_COMPARE(m_painter.shown(), (QList<quint64>{3}));

        // Off both: it goes.
        QTest::mouseMove(surface("left"), QPoint(2, 2));
        QTRY_VERIFY_WITH_TIMEOUT(!strip(), TestTime::ms(3000));
    }

    // On to another button just as the cards are fading away: new ones,
    // not the going ones moved there (seen live: nothing showed).
    void previewsWhileTheLastOnesGo()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        QPointer<QObject> old = openStrip(); // app.a's
        QVERIFY(old);
        const QPointF next = resting("left", "app.b"); // kept there, so it stays
        QTest::mouseMove(surface("left"), next.toPoint());
        QMetaObject::invokeMethod(old, "close");
        QVERIFY2(old->property("visible").toBool(), "fades: nothing is tested without");
        QVariant opened;
        QMetaObject::invokeMethod(apps("left"), "openThumbStripFor", Q_RETURN_ARG(QVariant, opened),
                                  Q_ARG(QVariant, QStringLiteral("app.b")));
        QVERIFY(opened.value<QObject *>() && opened.value<QObject *>() != old); // the pointer resting there would ask again
        QTRY_VERIFY(!old || !old->property("visible").toBool());
        QTRY_VERIFY(strip() && strip()->property("opened").toBool());
        QCOMPARE(cardNames(strip()), QString("B"));
    }

    // A click on the button is for the app: the cards go and do not come
    // back until the pointer has been elsewhere.
    void clickOnTheButtonPutsThemAway()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY(hoverStrip("app.a"));
        const QPoint at = resting("left", "app.a").toPoint();
        QTest::mouseClick(surface("left"), Qt::LeftButton, {}, at);
        QTRY_VERIFY(!strip());
        QTest::qWait(700); // longer than the hover takes
        QVERIFY(!strip());
        QTest::mouseMove(surface("left"), QPoint(2, 2));
        QTRY_VERIFY(!button("left", "app.a")->property("hovered").toBool());
        QVERIFY(hoverStrip("app.a"));
    }

    // More than five: their names, one under another, no pictures.
    void manyWindowsAreNamesAlone()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        for (int i = 0; i < 4; ++i)
            call("windows", "s.launch('app.a')");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:6"));
        QObject *cards = hoverStrip("app.a");
        QVERIFY(cards && cards->property("opened").toBool());
        QTRY_COMPARE(findAll(content(cards), "preview:").size(), 6);
        QVERIFY(!cards->property("pictures").toBool());
        QVERIFY(m_painter.pictures.isEmpty());
        const QList<QQuickItem *> rows = findAll(content(cards), "preview:");
        QCOMPARE(rows.at(0)->x(), rows.at(1)->x());
        QVERIFY(rows.at(1)->y() >= rows.at(0)->y() + rows.at(0)->height());
        // One fewer: pictures.
        call("windows", "s.close(1)");
        QTRY_VERIFY(cards->property("pictures").toBool());
        QTRY_COMPARE(m_painter.shown().size(), 5);
    }

    // "previews": false: nothing for an app without a player's buttons.
    void previewsOff()
    {
        start("{\"previews\":false}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        const QPoint at = resting("left", "app.a").toPoint();
        QTest::mouseMove(surface("left"), at + QPoint(1, 0));
        QTest::mouseMove(surface("left"), at);
        QTRY_VERIFY(button("left", "app.a")->property("hovered").toBool());
        QTest::qWait(900);
        QVERIFY(!strip());
        QVERIFY(m_painter.pictures.isEmpty());
    }

    // A combined taskbar button's window list: each window's buttons under
    // its title; a click there reaches that window.
    void windowListShowsButtons()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:thumbs:2:media')");
        QTRY_VERIFY(button("left", "app.a")->property("hasThumbs").toBool());

        const QPointF at = resting("left", "app.a");
        QVERIFY(at.x() >= 0);
        QTest::mouseClick(surface("left"), Qt::LeftButton, {}, at.toPoint()); // a combined button: its list
        QObject *list = nullptr;
        QTRY_VERIFY((list = TestItems::findChild<QObject *>(button("left", "app.a"), "windowList"))
                    && list->property("opened").toBool());
        QQuickItem *row2 = findItem(content(list), [](QQuickItem *i) { return i->objectName() == "window:2"; });
        QQuickItem *row1 = findItem(content(list), [](QQuickItem *i) { return i->objectName() == "window:1"; });
        QVERIFY(row1 && row2);
        QTRY_COMPARE(findAll(row2, "thumb:").size(), 3);
        QCOMPARE(findAll(row1, "thumb:").size(), 0);
        QVERIFY(row2->height() > row1->height()); // the buttons have their own line

        QQuickItem *next = findItem(row2, [](QQuickItem *i) { return i->objectName() == "thumb:3"; });
        QMetaObject::invokeMethod(next, "clicked");
        QTRY_VERIFY2(log().contains("thumb 2 3"), qPrintable(log()));
    }

    // A combined button's window list: each row its own window's progress
    // (a thin bar under the title, in each state) and badge - not the
    // app's most pressing, as on the button.
    void windowListRowsShowProgressAndBadge()
    {
        start("{\"style\":\"taskbar\",\"screens\":\"all\",\"combine\":\"always\"}");
        QTRY_COMPARE(summary("left"), QString("app.b:1 app.p:0 app.a:2"));
        call("windows", "s.launch('mock:progress:2:normal:40')");
        call("windows", "s.launch('mock:badge:1:3 unread')");
        QQuickItem *bar = named(button("left", "app.a"), "progress");
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible());

        QObject *list = openWindowList();
        QVERIFY(list);
        QQuickItem *row1 = named(content(list), "window:1");
        QQuickItem *row2 = named(content(list), "window:2");
        QVERIFY(row1 && row2);
        QQuickItem *line1 = named(row1, "rowProgress");
        QQuickItem *line2 = named(row2, "rowProgress");
        QVERIFY(line1 && line2);
        QTRY_VERIFY(line2->isVisible());
        QVERIFY(!line1->isVisible()); // window 1 has no progress
        QCOMPARE(line2->property("kind").toString(), QString("normal"));
        QTRY_COMPARE(qRound(line2->property("value").toDouble() * 100), 40);
        QVERIFY(line2->height() <= 3);               // thin, under the title
        QVERIFY(line2->y() + line2->height() <= 32); // above the thumbnail buttons' line
        QQuickItem *fill2 = named(line2, "progressFill");
        QVERIFY(fill2);
        QTRY_VERIFY(qAbs(fill2->width() - line2->width() * 0.4) < 1.5);
        const QColor normal = fill2->property("color").value<QColor>();

        QQuickItem *badge1 = named(row1, "rowBadge");
        QQuickItem *badge2 = named(row2, "rowBadge");
        QVERIFY(badge1 && badge2);
        QTRY_VERIFY(badge1->isVisible());
        QVERIFY(!badge2->isVisible());
        QVERIFY(QQmlProperty(badge1, "source").read().toUrl().isLocalFile());
        QVariant badge = badge1->property("badge");
        if (badge.metaType() == QMetaType::fromType<QJSValue>())
            badge = badge.value<QJSValue>().toVariant();
        QCOMPARE(badge.toMap().value("description").toString(), QString("3 unread")); // its tooltip

        // The states, as on the button: their own colours, and the sliding piece.
        call("windows", "s.launch('mock:progress:2:paused:60')");
        QTRY_COMPARE(line2->property("kind").toString(), QString("paused"));
        const QColor paused = fill2->property("color").value<QColor>();
        QVERIFY(paused != normal);
        call("windows", "s.launch('mock:progress:2:error:60')");
        QTRY_COMPARE(line2->property("kind").toString(), QString("error"));
        const QColor error = fill2->property("color").value<QColor>();
        QVERIFY(error != normal && error != paused);
        QTRY_COMPARE(named(bar, "progressFill")->property("color").value<QColor>(), error); // the button's red
        call("windows", "s.launch('mock:progress:2:indeterminate:0')");
        QTRY_COMPARE(line2->property("kind").toString(), QString("indeterminate"));
        QVERIFY(fill2->property("sliding").toBool());
        QVERIFY(fill2->width() > 0);

        // Gone again: no bar, no badge.
        call("windows", "s.launch('mock:progress:2:none:0')");
        call("windows", "s.launch('mock:badge:1:')");
        QTRY_VERIFY(!line2->isVisible());
        QTRY_VERIFY(!badge1->isVisible());
    }

    // "progressNextToExplorer": off by default; the switch reaches the
    // provider (windows/1.5, served as 1.7), is one undo step and is refused while the
    // layout is locked. The GitHub edition's alone: the Store's refuses it.
    void progressNextToExplorerSetting()
    {
        start("{}");
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        QVERIFY2(m_host->services()->status().join('\n').contains("windows/1.7"),
                 qPrintable(m_host->services()->status().join('\n')));
        QVERIFY(!shell()->progressNextToExplorer());
        QTRY_VERIFY2(log().contains("next-to-explorer off"), qPrintable(log())); // told once it connects

        if (!Edition::kGitHub) {
            // The Store's edition (docs/store-compliance.md): refused, and
            // a key a GitHub edition left in the layout means nothing - the
            // provider never hears "on".
            QCOMPARE(shell()->edition(), QString("store"));
            QVERIFY(!shell()->editionAllows("explorer-taskband"));
            QVERIFY(!shell()->setProgressNextToExplorer(true));
            QVERIFY(!LayoutEditor::instance()->json().contains("progressNextToExplorer"));
            QVERIFY(LayoutEditor::instance()->setValue("progressNextToExplorer", true));
            QVERIFY(!shell()->progressNextToExplorer());
            QTest::qWait(500);
            QVERIFY2(!log().contains("next-to-explorer on"), qPrintable(log()));
            return;
        }
        QCOMPARE(shell()->edition(), QString("github"));
        QVERIFY(shell()->editionAllows("explorer-taskband"));
        QVERIFY(shell()->setProgressNextToExplorer(true));
        QVERIFY(shell()->progressNextToExplorer());
        QCOMPARE(LayoutEditor::instance()->json().value("progressNextToExplorer").toBool(), true);
        QTRY_VERIFY2(log().contains("next-to-explorer on"), qPrintable(log()));
        QVERIFY(!shell()->setProgressNextToExplorer(true)); // nothing to change

        QVERIFY(shell()->undo()); // one undo step
        QVERIFY(!shell()->progressNextToExplorer());
        QVERIFY(!LayoutEditor::instance()->json().contains("progressNextToExplorer")); // off: no key
        QTRY_VERIFY2(log().count("next-to-explorer off") == 2, qPrintable(log()));

        QVERIFY(LayoutIO::setLocked(true));
        QVERIFY(!shell()->setProgressNextToExplorer(true));
        QVERIFY(!shell()->progressNextToExplorer());
        QVERIFY(LayoutIO::setLocked(false));
    }

    // A provider that offers windows/1.3 only: the core takes 1.3 from it,
    // the dock works as before, and no button shows (1.3 has none).
    void olderProviderStillServed()
    {
        QTemporaryDir roots;
        QVERIFY(roots.isValid());
        QVERIFY(QDir(roots.path()).mkpath("test.mock13"));
        QFile manifest(roots.filePath("test.mock13/plugin.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        // The same library (found next to the program): it publishes 1.0 to
        // 1.5, the manifest promises 1.3, so the core asks for 1.3.
        manifest.write("{\n"
            "  \"manifest\": 1,\n"
            "  \"id\": \"test.mock13\",\n"
            "  \"name\": \"Mock windows/1.3\",\n"
            "  \"version\": \"0.1.0\",\n"
            "  \"api\": \"^0.1\",\n"
            "  \"license\": \"MPL-2.0\",\n"
            "  \"kind\": \"provider\",\n"
            "  \"entry\": { \"library\": \"ushellnt_test_mock\" },\n"
            "  \"provides\": [ { \"service\": \"windows\", \"version\": \"1.3\", \"priority\": 2000 } ]\n"
            "}");
        manifest.close();

        start("{\"previews\":false}", {roots.path()});
        QTRY_COMPARE(summary("left"), QString("app.b:0 app.p:0 app.a:2"));
        const QStringList status = m_host->services()->status();
        QVERIFY2(status.join('\n').contains("windows/1.3"), qPrintable(status.join('\n')));
        QVERIFY2(status.join('\n').contains("test.mock13"), qPrintable(status.join('\n')));

        call("windows", "s.launch('mock:thumbs:1:media')");
        call("windows", "s.launch('mock:progress:1:normal:40')"); // 1.1's progress still arrives
        QQuickItem *bar = findItem(button("left", "app.a"), [](QQuickItem *i) { return i->objectName() == "progress"; });
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible());
        QVERIFY(!button("left", "app.a")->property("hasThumbs").toBool());
        QVariant strip;
        QMetaObject::invokeMethod(apps("left"), "openThumbStripFor", Q_RETURN_ARG(QVariant, strip),
                                  Q_ARG(QVariant, QStringLiteral("app.a")));
        QVERIFY(!strip.value<QObject *>());
    }
};

QTEST_MAIN(TestThumbButtons)
#include "tst_thumbbuttons.moc"
