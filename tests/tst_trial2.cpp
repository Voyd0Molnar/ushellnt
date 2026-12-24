// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A bar moved to another monitor goes on trial (docs/presets.md, "On
// trial"): Keep / Back shows on the bar's new screen, no answer puts it
// back where it was, Keep keeps it; a monitor of the trial unplugged while
// it counts puts it back too - never onto the monitor that is gone (the bar
// then shows on the main screen until it returns) - and says so in a
// notice; Enter and Esc answer it from the keyboard. Three offscreen
// screens (main, mirror, side). Screens cannot be unplugged offscreen: the
// trial is told which monitors are connected (Trial::setConnectedScreens)
// and Qt's own screenRemoved is sent for a screen that stays.

#include "host.h"
#include "layouteditor.h"
#include "notices.h"
#include "shell.h"
#include "surface.h"
#include "taskbar.h"
#include "testtime.h"
#include "trial.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest;
// never the real taskbar either. Trials of 2 s, not 15.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/mirrored-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
    qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
    qputenv("USHELLNT_TRIAL_SECONDS", "2");
    qputenv("USHELLNT_SCREEN_SETTLE_MS", "50");
    return true;
}();

class TestTrial2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QTemporaryDir m_state;

    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    static QScreen *screenNamed(const QString &name)
    {
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name)
                return s;
        return nullptr;
    }
    // "screen:<n>" for the screen called `name` (from 1, Qt's order).
    static QString screenArg(const QString &name)
    {
        return QStringLiteral("screen:%1").arg(QGuiApplication::screens().indexOf(screenNamed(name)) + 1);
    }
    // The screens (by name) the dock is on, sorted.
    QStringList dockOn() const
    {
        QStringList names;
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == QLatin1String("ushellnt.dock") && !s->retired())
                names.append(s->home() ? s->home()->name() : QStringLiteral("(gone)"));
        names.sort();
        return names;
    }
    static QJsonObject dockEntry()
    {
        return LayoutEditor::instance()->json().value("surfaces").toArray().at(0).toObject();
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *f = find(c, name))
                return f;
        return nullptr;
    }
    // Every screen but the one called `name`, as the trial sees them.
    static QList<ScreenInfo> without(const QString &name)
    {
        QList<ScreenInfo> list;
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() != name)
                list.append(Surface::screenInfo(s));
        return list;
    }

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
        // One dock, on the main screen. A plain string: moc reads the word
        // "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\","
                " \"screens\": \"primary\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(Trial::instance());
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("main")});
    }

    void cleanup()
    {
        if (Trial::instance()) {
            Trial::instance()->setConnectedScreens({});
            Trial::instance()->keep();
        }
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        Taskbar::restore();
    }

    // `msg bar 0 screens` alone lists where it shows and the screens there are.
    void listsTheScreens()
    {
        bool ok = false;
        const QString answer = msg({"bar", "0", "screens"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.startsWith("shows on: primary"), qPrintable(answer));
        QVERIFY2(answer.contains(screenArg("side") + " side"), qPrintable(answer));
        QVERIFY2(answer.contains("main (main)"), qPrintable(answer));
        msg({"bar", "7", "screens"}, &ok);
        QVERIFY(!ok); // no such bar
        msg({"bar", "0", "screens", "screen:99"}, &ok);
        QVERIFY(!ok); // no such screen
    }

    // Moved to the side screen: on trial, its Keep / Back on the side
    // screen (where the bar now is), kept as that monitor - never by number.
    void movedBarTrialShowsOnTheNewScreen()
    {
        bool ok = false;
        const QString answer = msg({"bar", "0", "screens", screenArg("side")}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        Trial *trial = Trial::instance();
        QVERIFY(trial->active());
        QVERIFY2(trial->description().contains("side"), qPrintable(trial->description()));
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("side")});
        QTRY_COMPARE(trial->screen(), screenNamed("side"));
        const QJsonValue screens = dockEntry().value("screens");
        QVERIFY(screens.isObject()); // the monitor itself
        QCOMPARE(screens.toObject().value("name").toString(), QString("side"));
        trial->keep();
        QVERIFY(!trial->active());
        QCOMPARE(dockOn(), QStringList{QStringLiteral("side")});
    }

    // The window is as wide as its words at once, in the middle of the
    // screen - also for a second trial with a longer text than the first,
    // whose "Back" was cut in half.
    void thePillFitsItsWords()
    {
        Trial *trial = Trial::instance();
        for (const char *what : {"Dock", "A much longer thing that is being tried on for now", "Bars"}) {
            trial->start(QString::fromLatin1(what), [] {}, 15);
            QQuickView *w = trial->window();
            QVERIFY(w && w->isVisible());
            const QQuickItem *root = w->rootObject();
            const QQuickItem *back = find(w->rootObject(), "back");
            QVERIFY(root && back);
            const auto fits = [&] { return qRound(root->implicitWidth()) == w->width(); };
            QVERIFY2(fits(), qPrintable(QString("%1: %2 of %3").arg(QLatin1String(what)).arg(w->width()).arg(root->implicitWidth())));
            QTRY_VERIFY2(back->width() > 0 && back->mapRectToItem(root, back->boundingRect()).right() <= w->width() - 8,
                         qPrintable(QString("%1: Back ends at %2 of %3").arg(QLatin1String(what))
                                        .arg(back->mapRectToItem(root, back->boundingRect()).right()).arg(w->width())));
            const QRect area = w->screen()->availableGeometry();
            QVERIFY2(qAbs(w->geometry().center().x() - area.center().x()) <= 1,
                     qPrintable(QString("%1: the middle at %2, not %3").arg(QLatin1String(what)).arg(w->geometry().center().x())
                                    .arg(area.center().x())));
            trial->keep();
        }
    }

    // No answer: back where it was when the time is up.
    void timeRunsOutAndItGoesBack()
    {
        QVERIFY(shell()->setBarScreens(0, "primary"));
        Trial::instance()->keep();
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("main")});

        QVERIFY(shell()->setBarScreens(0, screenArg("side")));
        QVERIFY(Trial::instance()->active());
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("side")});
        QTRY_VERIFY_WITH_TIMEOUT(!Trial::instance()->active(), TestTime::ms(5000));
        QCOMPARE(dockEntry().value("screens").toString(), QString("primary"));
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("main")});
    }

    // The arrangement changes but the trial's monitors are all still there:
    // it counts on.
    void otherChangesLeaveItCounting()
    {
        QVERIFY(shell()->setBarScreens(0, screenArg("side")));
        QVERIFY(Trial::instance()->active());
        Trial::instance()->setConnectedScreens([] { return without(QStringLiteral("mirror")); });
        emit qApp->screenRemoved(screenNamed("mirror")); // not one of the trial's
        Trial::instance()->checkScreens();
        QVERIFY(Trial::instance()->active());
        Trial::instance()->revert();
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("main")});
    }

    // The monitor it came from is unplugged while it counts: back - but
    // shown on the main screen until that monitor returns, with a notice.
    void homeMonitorGoneGoesBackToTheMainScreen()
    {
        // Kept on the side monitor first, then moved to the main screen.
        QVERIFY(shell()->setBarScreens(0, screenArg("side")));
        Trial::instance()->keep();
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("side")});
        const QJsonValue sideSpec = dockEntry().value("screens");
        QVERIFY(sideSpec.isObject());

        QVERIFY(shell()->setBarScreens(0, screenArg("main")));
        QVERIFY(Trial::instance()->active());
        QTRY_COMPARE(Trial::instance()->screen(), screenNamed("main"));
        QSignalSpy posted(Notices::instance(), &Notices::posted);

        Trial::instance()->setConnectedScreens([] { return without(QStringLiteral("side")); });
        emit qApp->screenRemoved(screenNamed("side"));
        QTRY_VERIFY_WITH_TIMEOUT(!Trial::instance()->active(), TestTime::ms(2000));
        QCOMPARE(posted.size(), 1);
        QCOMPARE(posted.first().at(0).toString(), QString("A screen was disconnected"));
        // Its own monitor again - the layout never loses it - shown on the
        // main screen while that monitor is away.
        QCOMPARE(dockEntry().value("screens"), sideSpec);
        QCOMPARE(dockEntry().value("otherwise").toString(), QString("primary"));
    }

    // Enter keeps, Esc goes back - and a new trial is said once.
    void keyboardAnswersThePill()
    {
        Trial::instance()->setConnectedScreens({});
        QVERIFY(shell()->setBarScreens(0, "primary"));
        Trial::instance()->keep();

        QSignalSpy started(shell(), &Shell::trialStarted);
        QVERIFY(shell()->setBarScreens(0, screenArg("side")));
        QCOMPARE(started.size(), 1);
        QQuickView *pill = Trial::instance()->window();
        QVERIFY(pill);
        QTRY_VERIFY(pill->isVisible());
        QQuickItem *bar = find(pill->contentItem(), QStringLiteral("trialBar"));
        QVERIFY(bar);
        QTest::qWait(TestTime::ms(100)); // a second's tick is no new start
        QCOMPARE(started.size(), 1);

        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(bar, &esc);
        QVERIFY(!Trial::instance()->active());
        QCOMPARE(dockEntry().value("screens").toString(), QString("primary"));

        QVERIFY(shell()->setBarScreens(0, screenArg("side")));
        QVERIFY(Trial::instance()->active());
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(bar, &enter);
        QVERIFY(!Trial::instance()->active());
        QVERIFY(dockEntry().value("screens").isObject()); // kept on the side monitor
        QTRY_COMPARE(dockOn(), QStringList{QStringLiteral("side")});
    }
};

QTEST_MAIN(TestTrial2)
#include "tst_trial2.moc"
