// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The start-up's order (docs/lightness.md, "Cold start"): the bars are
// built and draw their first frame without waiting for a provider - the
// mock made slow on purpose (USHELLNT_MOCK_START_DELAY_MS) - and fill in
// once it answers; no panel and no window nobody sees yet (the OSD's QML)
// is made before that first frame; a widget's card and the edit toolbar
// are made when first wanted (or, the card, a while after the bar shows).

#include "host.h"
#include "noactivate.h"
#include "osd.h"
#include "panels.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QFile>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRemoteObjectReplica>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

#include <functional>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestStartup : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        return TestItems::findItem(root, match);
    }
    QQuickItem *inBars(const QString &name) const
    {
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *i = find(s->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; }))
                return i;
        return nullptr;
    }

    // A dock with the apps (windows/1), the volume (audio/1) and the clock:
    // the mock serves both services, no real provider starts.
    QString layout()
    {
        const QString path = m_dir.filePath("layout.json");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QString();
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\" } ],"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" },"
                "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        return path;
    }

    void start()
    {
        const QString path = layout();
        QVERIFY(!path.isEmpty());
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }

    // The first object called `name` under the bars (popovers are objects,
    // not items, under their widget).
    QObject *underBars(const QString &name) const
    {
        // By the item tree, each item's own objects beside it: a Repeater's
        // delegates (the slots' tiles) are child items only, not QObject
        // children of the bar (Qt 6.8; VM runs 18 and 19 found no calendar
        // card this way).
        for (Surface *s : m_host->surfaces()) {
            QObject *found = nullptr;
            find(s->contentItem(), [&](QQuickItem *i) {
                if (i->objectName() == name)
                    found = i;
                else
                    found = i->findChild<QObject *>(name, Qt::FindDirectChildrenOnly);
                return found != nullptr;
            });
            if (found)
                return found;
        }
        return nullptr;
    }

    // The replica behind a service the bars already use (asking again makes
    // nothing new: the same handle).
    QRemoteObjectReplica *replica(const char *name) const
    {
        if (!m_host->services()->inUse(QString::fromLatin1(name), 1) || m_host->surfaces().isEmpty())
            return nullptr;
        QObject *proxy = m_host->services()->get(m_host->surfaces().first()->engine(), QString::fromLatin1(name), 1);
        return proxy ? qobject_cast<QRemoteObjectReplica *>(proxy->property("replica").value<QObject *>()) : nullptr;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
    }

    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_MOCK_START_DELAY_MS");
    }

    // The provider sleeps before it offers anything: inside start() the bars
    // are built and shown, they draw their first frame while it still
    // sleeps, and the apps fill in once it answers.
    void barsBeforeProviders()
    {
        const int delay = qMin(TestTime::ms(4000), 10000);
        qputenv("USHELLNT_MOCK_START_DELAY_MS", QByteArray::number(delay));
        start();
        QVERIFY(!m_host->surfaces().isEmpty());
        QRemoteObjectReplica *windows = replica("windows");
        QVERIFY2(windows, "the apps widget asked for windows/1 while the bar was built");
        QVERIFY(windows->state() != QRemoteObjectReplica::Valid);

        QObject frames; // the connections go with it
        bool drawn = false;
        for (Surface *s : m_host->surfaces())
            connect(s, &QQuickWindow::frameSwapped, &frames, [&drawn] { drawn = true; }, Qt::QueuedConnection);
        for (Surface *s : m_host->surfaces()) {
            QTRY_COMPARE_WITH_TIMEOUT(s->status(), QQuickView::Ready, TestTime::ms(3000));
            QTRY_VERIFY2_WITH_TIMEOUT(s->isVisible(), qPrintable(s->title() + " is not shown"), TestTime::ms(3000));
        }
        QTRY_VERIFY_WITH_TIMEOUT(drawn, TestTime::ms(3000));
        QVERIFY2(windows->state() != QRemoteObjectReplica::Valid, "the provider answered before the bar drew: slow it more");
        QTRY_VERIFY(m_host->firstFrameOut());
        QVERIFY(m_host->firstFrameMs() >= 0);

        // ... and then it answers, and the bar fills in.
        QTRY_VERIFY_WITH_TIMEOUT(windows->state() == QRemoteObjectReplica::Valid, TestTime::ms(20000));
        QTRY_VERIFY_WITH_TIMEOUT(inBars(QStringLiteral("app:app.a")), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(10000));
    }

    // At the end of start() nothing is made that the first frame does not
    // show: no panel, not the OSD's window; the bars are the only windows
    // shown. Once the first frame is out the OSD is ready (hidden) and the
    // panels are still not made - each comes when it is opened.
    void panelsNotMadeAtStart()
    {
        start();
        QVERIFY(!m_host->firstFrameOut()); // no event loop ran yet
        const QList<const Manifest *> panels = m_host->registry().ofKind(QStringLiteral("panel"));
        QVERIFY(panels.size() >= 5);
        for (const Manifest *m : panels) {
            QVERIFY2(!m_host->panels()->isOpen(m->id), qPrintable(m->id));
            QVERIFY2(!m_host->panels()->window(m->id), qPrintable(m->id + " was made at start"));
        }
        QVERIFY(m_host->osd());
        QVERIFY2(!m_host->osd()->prepared(), "the OSD's QML was loaded before the bars' first frame");
        const QList<Surface *> bars = m_host->surfaces();
        for (QWindow *w : QGuiApplication::topLevelWindows()) {
            if (!w->isVisible())
                continue;
            bool isBar = false;
            for (Surface *s : bars)
                isBar = isBar || s == w;
            QVERIFY2(isBar, qPrintable(w->title() + " is shown at start besides the bars"));
        }

        QTRY_VERIFY_WITH_TIMEOUT(m_host->firstFrameOut(), TestTime::ms(Host::kFirstFrameWaitMs + 4000));
        QVERIFY(m_host->osd()->prepared());
        QVERIFY(!m_host->osd()->isShowing());
        for (const Manifest *m : panels)
            QVERIFY2(!m_host->panels()->window(m->id), qPrintable(m->id + " was made without being opened"));

        // Opened, it is made then.
        QVERIFY(m_host->panels()->open(QStringLiteral("ushellnt.panel.presets")));
        QVERIFY(m_host->panels()->window(QStringLiteral("ushellnt.panel.presets")));
    }

    // A widget's card is not built with its widget: the calendar's grid
    // does not exist until the card opens (or its prewarm, seconds after
    // the bar shows); the bar's edit toolbar - a window of its own - not
    // until edit mode starts, and then it still never takes the keyboard.
    void cardsMadeWhenWanted()
    {
        start();
        for (Surface *s : m_host->surfaces())
            QTRY_COMPARE_WITH_TIMEOUT(s->status(), QQuickView::Ready, TestTime::ms(3000));

        QObject *card = nullptr;
        // On failure: the tiles each bar has (VM run 18 found no calendar
        // card under the bars on the 800 px offscreen screen).
        const auto bars = [this] {
            QStringList out;
            for (Surface *s : m_host->surfaces()) {
                QStringList tiles;
                find(s->contentItem(), [&tiles](QQuickItem *i) {
                    if (i->objectName().startsWith(QLatin1String("tile:")))
                        tiles << i->objectName().mid(5) + (i->isVisible() ? QString() : QStringLiteral(" (hidden)"));
                    return false; // every item
                });
                out << QStringLiteral("%1x%2: %3").arg(s->width()).arg(s->height()).arg(tiles.join(QLatin1String(", ")));
            }
            return out.join(QLatin1String("; "));
        };
        QTRY_VERIFY2_WITH_TIMEOUT((card = underBars(QStringLiteral("calendarCard"))), qPrintable(bars()),
                                  TestTime::ms(5000));
        QVERIFY2(!card->property("made").toBool(), "the calendar card was built with its widget");
        QVERIFY(!card->property("madeItem").value<QQuickItem *>());
        QVERIFY(!inBars(QStringLiteral("dayGrid")));
        QVERIFY(!TestItems::findChild<QObject *>(card, QStringLiteral("dayGrid")));

        QQuickItem *controls = inBars(QStringLiteral("editControls"));
        QVERIFY(controls);
        QVERIFY2(!TestItems::findChild<QObject *>(controls, QStringLiteral("editToolbar")), "the edit toolbar was made before edit mode");
        QVERIFY(!controls->property("toolbar").value<QObject *>());
        // The bar's settings card is there to open, its page is not.
        QObject *barSettings = TestItems::findChild<QObject *>(controls, QStringLiteral("barSettings"));
        QVERIFY(barSettings);
        QVERIFY(!barSettings->property("made").toBool());
        QVERIFY(!TestItems::findChild<QObject *>(controls, QStringLiteral("tweaks")));

        // Opened: built then, and kept after it closes.
        auto *clock = card->property("parent").value<QQuickItem *>();
        QVERIFY(clock);
        QVERIFY(QMetaObject::invokeMethod(card, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(clock)),
                                          Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(card->property("opened").toBool());
        QVERIFY(card->property("made").toBool());
        auto *content = card->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QVERIFY(find(content, [](QQuickItem *i) { return i->objectName() == QLatin1String("dayGrid"); }));
        QVERIFY(content->implicitWidth() > 0); // measured with its page in it
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(card->property("madeItem").value<QQuickItem *>());

        // Edit mode: the toolbar is made, shown, and never activates.
        Shell *shell = m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        shell->setEditMode(true);
        auto *toolbar = qobject_cast<QQuickWindow *>(TestItems::findChild<QObject *>(controls, QStringLiteral("editToolbar")));
        QVERIFY2(toolbar, "edit mode did not make the toolbar");
        QCOMPARE(controls->property("toolbar").value<QObject *>(), toolbar);
        QTRY_VERIFY(toolbar->isVisible());
        QVERIFY(toolbar->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(NoActivate::refuses(toolbar));
        QVERIFY(find(toolbar->contentItem(), [](QQuickItem *i) { return i->objectName() == QLatin1String("undo"); }));
        shell->setEditMode(false);
        QTRY_VERIFY(!toolbar->isVisible());
        // Kept for the next time.
        QCOMPARE(TestItems::findChild<QObject *>(controls, QStringLiteral("editToolbar")), toolbar);
    }

    // Left alone, a card on a shown bar is built anyway a few seconds on,
    // at low priority, so that its first opening is instant too.
    void cardsPrewarmed()
    {
        start();
        QObject *card = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((card = underBars(QStringLiteral("calendarCard"))), TestTime::ms(5000));
        QVERIFY(card->property("prewarmAfter").toInt() > 0);
        QVERIFY(!card->property("opened").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(card->property("madeItem").value<QQuickItem *>(),
                                 TestTime::ms(card->property("prewarmAfter").toInt() + 8000));
        QVERIFY(!card->property("opened").toBool()); // built, not shown
        QVERIFY(TestItems::findChild<QObject *>(card, QStringLiteral("dayGrid")));
    }
};

QTEST_MAIN(TestStartup)
#include "tst_startup.moc"
