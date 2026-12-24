// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell's own long work (ShellWork, Shell.work) drawn the way an
// app's progress is: on the apps widget's Start button, or - without one -
// on a button of its own that shows only while something runs. The parts
// put together (the one furthest from done leads, "working" when none can
// say how far), a background job of the host's, and what a screen reader
// hears; and the beside-Explorer switch, unavailable with its note in
// the Store edition. The mock windows/1 provider, a dock on two virtual screens.

#include "edition.h"
#include "host.h"
#include "jobs.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellwork.h"
#include "surface.h"
#include "testtime.h"

#include <QAccessible>
#include <QDir>
#include <QJSValue>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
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
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-jobsprogress-state").toUtf8());
    return true;
}();

class TestJobsProgress : public QObject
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
    void stop()
    {
        delete m_host;
        m_host = nullptr;
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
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
    QQuickItem *named(const QString &screen, const QString &name)
    {
        Surface *s = surface(screen);
        return s ? findItem(s->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; }) : nullptr;
    }
    // The button's own progress bar (objectName "progress", a child of it).
    static QQuickItem *bar(QQuickItem *button)
    {
        return findItem(button, [](QQuickItem *i) { return i->objectName() == QLatin1String("progress"); });
    }
    static QString description(QQuickItem *item)
    {
        QAccessibleInterface *a = QAccessible::queryAccessibleInterface(item);
        return a ? a->text(QAccessible::Description) : QString();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
    }

    // ShellWork alone: nothing, one that cannot say how far, one that can,
    // two at once (the one furthest from done leads), all gone.
    void partsPutTogether()
    {
        ShellWork *work = ShellWork::instance();
        QVERIFY(work);
        QCOMPARE(work->work().value("busy").toBool(), false);
        QVERIFY(!work->work().value("progress").isValid());

        const int a = work->begin("Downloading a font");
        QVariantMap w = work->work();
        QCOMPARE(w.value("busy").toBool(), true);
        QCOMPARE(w.value("count").toInt(), 1);
        QCOMPARE(w.value("title").toString(), QString("Downloading a font"));
        QCOMPARE(w.value("progress").toMap().value("state").toString(), QString("indeterminate"));

        work->progress(a, 40, 100);
        w = work->work();
        QCOMPARE(w.value("progress").toMap().value("state").toString(), QString("normal"));
        QCOMPARE(w.value("progress").toMap().value("value").toDouble(), 0.4);

        const int b = work->begin("Installing a plugin");
        work->progress(b, 80, 100);
        w = work->work();
        QCOMPARE(w.value("count").toInt(), 2);
        // The bar never jumps forward because another part is nearly done.
        QCOMPARE(w.value("progress").toMap().value("value").toDouble(), 0.4);
        QVERIFY(w.value("title").toString().startsWith("Downloading a font"));
        QVERIFY(w.value("title").toString().contains("1 more"));

        work->end(a);
        QCOMPARE(work->work().value("progress").toMap().value("value").toDouble(), 0.8);
        work->end(b);
        QCOMPARE(work->work().value("busy").toBool(), false);
        work->end(b); // twice: nothing
        QCOMPARE(work->work().value("count").toInt(), 0);
    }

    // Without a Start button: a button of its own, only while something
    // runs, with the progress bar and the words a screen reader hears.
    void ownButtonWhileWorking()
    {
        start("{\"showStart\": false}");
        ShellWork *work = ShellWork::instance();
        QQuickItem *button = named("left", "shellWork");
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        QVERIFY(!shell()->work().value("busy").toBool());

        const int id = work->begin("Downloading a font");
        work->progress(id, 40, 100);
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(shell()->work().value("progress").toMap().value("state").toString(), QString("normal"));
        QQuickItem *line = bar(button);
        QVERIFY(line);
        QTRY_VERIFY(line->isVisible());
        QCOMPARE(button->property("tip").toString(), QString("Downloading a font"));
        const QString said = description(button);
        QVERIFY2(said.contains("40%") && said.contains("Downloading a font"), qPrintable(said));

        work->end(id);
        QTRY_VERIFY(!button->isVisible());
        stop();
    }

    // A background job of the host's (the palette's): "working", no "how
    // far"; gone from the button when it stops.
    void backgroundJobShows()
    {
        start("{\"showStart\": false}");
        QVERIFY(m_host->jobs());
        QQuickItem *button = named("left", "shellWork");
        QVERIFY(button);
        const QVariantMap job = QSysInfo::productType() == QLatin1String("windows")
                                    ? QVariantMap{{"script", "Start-Sleep -Seconds 60"}}
                                    : QVariantMap{{"script", "exec sleep 60"}};
        const int id = m_host->jobs()->start("Test job that waits", job);
        QVERIFY(id > 0);
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(shell()->work().value("count").toInt(), 1);
        QCOMPARE(shell()->work().value("title").toString(), QString("Test job that waits"));
        QCOMPARE(shell()->work().value("progress").toMap().value("state").toString(), QString("indeterminate"));
        QVERIFY2(description(button).contains("Working"), qPrintable(description(button)));

        m_host->jobs()->stop(id);
        QTRY_VERIFY_WITH_TIMEOUT(!button->isVisible(), TestTime::ms(10000));
        QVERIFY(!shell()->work().value("busy").toBool());
        stop();
    }

    // With a Start button (Windows): the work is drawn on it, and the own
    // button stays away.
    void startButtonCarriesIt()
    {
        if (QSysInfo::productType() != QLatin1String("windows"))
            QSKIP("The Start button is Windows' only.");
        start("{}");
        QQuickItem *startButton = named("left", "startButton");
        QQuickItem *own = named("left", "shellWork");
        QVERIFY(startButton && own);
        QTRY_VERIFY(startButton->isVisible());
        QVERIFY(!bar(startButton)->isVisible());

        ShellWork *work = ShellWork::instance();
        const int id = work->begin("Unpacking icons");
        work->progress(id, 1, 4);
        QTRY_VERIFY(bar(startButton)->isVisible());
        QVERIFY(!own->isVisible());
        QVERIFY(startButton->property("tip").toString().contains("Unpacking icons"));
        QVERIFY2(description(startButton).contains("25%"), qPrintable(description(startButton)));

        work->end(id);
        QTRY_VERIFY(!bar(startButton)->isVisible());
        QCOMPARE(startButton->property("tip").toString(), QString("Start"));
        stop();
    }

    // "Progress and badges here too" (progressNextToExplorer): the GitHub
    // edition's alone. The Store's shows it unavailable, with the note that
    // says why; the GitHub edition's can switch it, without a note.
    void besideExplorerSwitch()
    {
        start("{}");
        Surface *s = surface("left");
        QVERIFY(s);
        QQuickItem *apps = findItem(s->contentItem(), [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); });
        QVERIFY(apps);
        const bool allowed = shell()->editionAllows("explorer-taskband");
        QCOMPARE(allowed, Edition::kGitHub);
        QCOMPARE(apps->property("nextToExplorerAllowed").toBool(), allowed);
        const QString note = apps->property("nextToExplorerNote").toString();
        if (allowed)
            QVERIFY(note.isEmpty());
        else
            QVERIFY2(note.startsWith("Not in this edition") && note.contains("Windows' taskbar"), qPrintable(note));

        if (QSysInfo::productType() != QLatin1String("windows")) {
            stop();
            QSKIP("The switch is in the Start button's menu, Windows' only.");
        }
        QQuickItem *startButton = named("left", "startButton");
        QVERIFY(startButton);
        QTRY_VERIFY(startButton->isVisible());
        const QVariant rightClick = QVariantMap{{"button", int(Qt::RightButton)}}; // no braces in Q_ARG: a macro
        QVERIFY(QMetaObject::invokeMethod(startButton, "clicked", Q_ARG(QVariant, rightClick)));
        QObject *item = nullptr;
        QTRY_VERIFY((item = TestItems::findChild<QObject *>(apps, "progressNextToExplorer")) != nullptr);
        QVERIFY(item->property("visible").toBool());
        QCOMPARE(item->property("enabled").toBool(), allowed);
        const QString text = item->property("text").toString();
        QVERIFY(text.startsWith("Progress and badges here too"));
        QCOMPARE(text.contains(note) && !note.isEmpty(), !allowed);
        if (!allowed)
            QVERIFY(!item->property("checked").toBool());
        stop();
    }

    void cleanupTestCase()
    {
        stop();
    }
};

QTEST_MAIN(TestJobsProgress)
#include "tst_jobsprogress.moc"
