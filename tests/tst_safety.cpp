// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// 1.0 on hardware nobody saw (docs/known-limits.md, docs/support.md):
//
// - The plain look (core/host/plainlook.h): the reasons in their order,
//   "effects": "always", USHELLNT_PLAIN_LOOK and test runs; the frame-time
//   watch (a median, not one long frame; once slow, slow); the theme in the
//   plain look - solid glass, no blur behind popovers, every motion 0.
// - A shell drawing in software keeps to the plain look; one in safe mode
//   too, from before its first frame.
// - A bar on no screen (ScreenRescue): placed again, else moved to the
//   primary screen along its edge.
// - `msg safe-mode`: the shell leaves for safe mode (exit code 77, no crash
//   counted by the guard - tst_guardpolicy), not when it is in safe mode.
// - The problem report's summary.txt: the issue form's fields in their
//   order, the screens with their pixels and scale, touch and power in words.
//
// Offscreen, on the mock provider, two screens (two-screens.json); the
// software scene graph, as every host test.

#include "bugreport.h"
#include "host.h"
#include "plainlook.h"
#include "screenrescue.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlEngineExtensionPlugin>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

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

class TestSafety : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    void startHost(bool safeMode)
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        o.safeMode = safeMode;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }

    static QList<QRect> screenRects()
    {
        QList<QRect> rects;
        for (QScreen *s : QGuiApplication::screens())
            rects << s->geometry();
        return rects;
    }

    static void verifyPlain(const QString &why)
    {
        Theme *t = Theme::instance();
        QCOMPARE(t->plainLook(), why);
        QVERIFY(t->reduceTransparency());
        QVERIFY(t->reduceMotion());
        QVERIFY(!t->systemBackdrop());
        const QVariantMap motion = t->motion();
        QVERIFY(!motion.isEmpty());
        for (auto it = motion.cbegin(); it != motion.cend(); ++it)
            QVERIFY2(it.value().toDouble() == 0, qPrintable(it.key()));
        QCOMPARE(t->glass().value("blur").toDouble(), 0.0);
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_INSTANCE", "tst-safety");
        qputenv("USHELLNT_REPORT_DIR", m_dir.filePath("reports").toLocal8Bit());
        // Leaving (msg safe-mode) only remembered, the test goes on.
        qputenv("USHELLNT_QUIT_DRYRUN", "1");
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_PLAIN_LOOK");
    }

    // ---- the decision, on its own ----

    void plainLookReasons()
    {
        using PlainLook::Inputs;
        QCOMPARE(PlainLook::decide(Inputs{}), QString());
        Inputs in;
        in.safeMode = true;
        in.softwareSceneGraph = true;
        in.cpuDevice = true;
        in.slowFrames = true;
        QCOMPARE(PlainLook::decide(in), QString("safeMode")); // safe mode first, whatever else
        in.safeMode = false;
        QCOMPARE(PlainLook::decide(in), QString("software"));
        in.softwareSceneGraph = false;
        QCOMPARE(PlainLook::decide(in), QString("software")); // a CPU device
        in.cpuDevice = false;
        QCOMPARE(PlainLook::decide(in), QString("slowFrames"));
        // "always" keeps the effects on a CPU device and with slow frames ...
        in.effects = "always";
        QCOMPARE(PlainLook::decide(in), QString());
        in.cpuDevice = true;
        QCOMPARE(PlainLook::decide(in), QString());
        // ... never in the software scene graph (no shaders) or in safe mode.
        in.softwareSceneGraph = true;
        QCOMPARE(PlainLook::decide(in), QString("software"));
        in.safeMode = true;
        QCOMPARE(PlainLook::decide(in), QString("safeMode"));
    }

    void plainLookOverride()
    {
        // A user's machine: as decided.
        QCOMPARE(PlainLook::withOverride("software", QByteArray(), false), QString("software"));
        // A test run draws in software on purpose: never, unless asked.
        QCOMPARE(PlainLook::withOverride("software", QByteArray(), true), QString());
        QCOMPARE(PlainLook::withOverride("software", "auto", true), QString("software"));
        QCOMPARE(PlainLook::withOverride("software", "off", false), QString());
        QCOMPARE(PlainLook::withOverride(QString(), "slowFrames", true), QString("slowFrames"));
        QCOMPARE(PlainLook::withOverride(QString(), "safeMode", false), QString("safeMode"));
        // Not a reason: as if not set.
        QCOMPARE(PlainLook::withOverride("software", "sparkly", false), QString("software"));
    }

    void frameWatchIsAMedian()
    {
        PlainLook::FrameWatch w;
        for (int i = 0; i < PlainLook::FrameWatch::kMinSamples - 1; ++i)
            w.add(30);
        QVERIFY(!w.slow()); // too few to say
        w.add(30);
        QVERIFY(w.slow());

        // Long frames now and then (a theme switch): not slow.
        PlainLook::FrameWatch mixed;
        for (int i = 0; i < PlainLook::FrameWatch::kSamples; ++i)
            mixed.add(i % 3 == 0 ? 50 : 4);
        QVERIFY(!mixed.slow());
        QCOMPARE(mixed.count(), PlainLook::FrameWatch::kSamples);
        // Only the last kSamples count: fast frames after slow ones win.
        for (int i = 0; i < PlainLook::FrameWatch::kSamples; ++i)
            w.add(3);
        QVERIFY(!w.slow());
    }

    void frameMonitorTellsOnce()
    {
        PlainLook::FrameMonitor m;
        QSignalSpy slow(&m, &PlainLook::FrameMonitor::becameSlow);
        for (int i = 0; i < PlainLook::FrameWatch::kMinSamples; ++i)
            m.addFrame(PlainLook::FrameWatch::kSlowMs * 2);
        QTRY_COMPARE(slow.count(), 1);
        QVERIFY(m.slow());
        // Once slow, slow until the next start: fast frames change nothing.
        for (int i = 0; i < PlainLook::FrameWatch::kSamples; ++i)
            m.addFrame(1);
        QTest::qWait(50);
        QCOMPARE(slow.count(), 1);
        QVERIFY(m.slow());
    }

    void describeSaysSoftware()
    {
        PlainLook::Gpu gpu;
        gpu.name = "Microsoft Basic Render Driver";
        gpu.api = "Direct3D 11";
        gpu.cpuDevice = true;
        QCOMPARE(PlainLook::describe(gpu), QString("Microsoft Basic Render Driver (Direct3D 11), software-rendered: yes"));
        gpu.cpuDevice = false;
        gpu.name = "Some Discrete Adapter";
        QVERIFY(PlainLook::describe(gpu).endsWith("software-rendered: no"));
        QVERIFY(PlainLook::describe(PlainLook::Gpu{}).startsWith("unknown adapter"));
    }

    // ---- bars on no screen ----

    void rescueGeometry()
    {
        const QList<QRect> screens{QRect(0, 0, 1920, 1080), QRect(1920, 0, 1707, 960)};
        QVERIFY(ScreenRescue::onSomeScreen(QRect(0, 1032, 1920, 48), screens));
        QVERIFY(ScreenRescue::onSomeScreen(QRect(1915, 500, 20, 20), screens)); // across the seam
        QVERIFY(!ScreenRescue::onSomeScreen(QRect(-3000, 2000, 1920, 48), screens));
        // A sliver of fewer than kMinVisible pixels does not count.
        QVERIFY(!ScreenRescue::onSomeScreen(QRect(0, 1076, 1920, 48), screens));
        QVERIFY(!ScreenRescue::onSomeScreen(QRect(), screens));

        const QRect primary(0, 0, 1920, 1080);
        QCOMPARE(ScreenRescue::placedOn(QRect(-3000, 2000, 1000, 48), primary, "bottom"), QRect(460, 1032, 1000, 48));
        QCOMPARE(ScreenRescue::placedOn(QRect(-3000, 2000, 1000, 32), primary, "top"), QRect(460, 0, 1000, 32));
        QCOMPARE(ScreenRescue::placedOn(QRect(5000, 0, 56, 2000), primary, "left"), QRect(0, 0, 56, 1080));
        QCOMPARE(ScreenRescue::placedOn(QRect(5000, 0, 56, 600), primary, "right"), QRect(1864, 240, 56, 600));
        // Longer than the screen: as long as the screen.
        QCOMPARE(ScreenRescue::placedOn(QRect(0, 0, 4000, 48), primary, "bottom").width(), 1920);
        // Not an edge: the bottom.
        QCOMPARE(ScreenRescue::placedOn(QRect(0, 0, 100, 40), primary, "middle").bottom(), primary.bottom());
    }

    // ---- the report's summary on its own ----

    void summaryFieldsInOrder()
    {
        BugReport::Summary s;
        s.version = "1.0.0";
        s.edition = "store";
        s.windowsBuild = "10.0.26100 (Windows 11, x86_64)";
        s.safeMode = true;
        s.blamedPlugin = "example.widget";
        s.plainLook = "safeMode";
        s.gpu = "Microsoft Basic Render Driver (Direct3D 11), software-rendered: yes";
        s.screens = {"left (primary): 1920x1080, scale 100%, 60 Hz", "right: 2560x1440, scale 150%, 60 Hz"};
        s.touch = "none";
        s.power = "mains, no battery";
        const QStringList lines = BugReport::summaryText(s).split('\n', Qt::SkipEmptyParts);
        const QStringList fields = BugReport::summaryFields();
        QCOMPARE(fields, QStringList({"Version", "Edition", "Windows build", "Safe mode", "Plain look", "GPU",
                                      "Screens", "Touch", "Power"}));
        QStringList names;
        for (const QString &line : lines)
            if (!line.startsWith("  "))
                names << line.section(':', 0, 0);
        QCOMPARE(names, fields);
        QCOMPARE(lines.at(3), QString("Safe mode: yes (last loading: example.widget)"));
        QCOMPARE(lines.at(6), QString("Screens: 2"));
        QCOMPARE(lines.at(7), QString("  left (primary): 1920x1080, scale 100%, 60 Hz"));
        QCOMPARE(lines.at(8), QString("  right: 2560x1440, scale 150%, 60 Hz"));
        // Nothing known reads "unknown", never an empty value.
        const QString empty = BugReport::summaryText(BugReport::Summary{});
        QVERIFY(empty.contains("Version: unknown"));
        QVERIFY(empty.contains("Safe mode: no"));
        QVERIFY(empty.contains("Plain look: no"));
        QVERIFY(empty.contains("Screens: 0"));
    }

    void touchAndPowerInWords()
    {
        QCOMPARE(BugReport::touchText(0, 0), QString("none"));
        QCOMPARE(BugReport::touchText(0x01 | 0x80, 10), QString("integrated touch screen (10 touch points), ready"));
        QCOMPARE(BugReport::touchText(0x01 | 0x04 | 0x80, 10),
                 QString("integrated touch screen (10 touch points), integrated pen, ready"));
        QCOMPARE(BugReport::touchText(0x02, 5), QString("external touch screen (5 touch points)"));
        QCOMPARE(BugReport::touchText(0x08, 0), QString("external pen"));

        QCOMPARE(BugReport::powerText(1, 128, 255), QString("mains, no battery"));
        QCOMPARE(BugReport::powerText(1, 8, 80), QString("mains, battery 80%"));
        QCOMPARE(BugReport::powerText(0, 0, 54), QString("battery, 54%"));
        QCOMPARE(BugReport::powerText(0, 0, 255), QString("battery"));
        QCOMPARE(BugReport::powerText(255, 255, 255), QString("unknown"));
    }

    // ---- a running shell ----

    // Drawn in software (the test's own scene graph): the plain look once
    // the first frame says what draws - also with "effects": "always",
    // which the software scene graph cannot honour.
    void softwareMeansPlain()
    {
        qputenv("USHELLNT_PLAIN_LOOK", "auto"); // a test run, deciding as on a user's machine
        startHost(false);
        QTRY_VERIFY_WITH_TIMEOUT(m_host->gpu().softwareSceneGraph, TestTime::ms(10000));
        QTRY_COMPARE_WITH_TIMEOUT(m_host->plainLook(), QString("software"), TestTime::ms(5000));
        verifyPlain("software");
    }

    // A test run without USHELLNT_PLAIN_LOOK: the whole look, as every
    // other test expects it.
    void testRunKeepsTheLook()
    {
        startHost(false);
        QTest::qWait(300); // the first frame
        QCOMPARE(m_host->plainLook(), QString());
        QCOMPARE(Theme::instance()->plainLook(), QString());
    }

    void barOffEveryScreenComesBack()
    {
        startHost(false);
        QTRY_VERIFY(!m_host->surfaces().isEmpty());
        QTest::qWait(300);
        Surface *bar = m_host->surfaces().first();
        QVERIFY(ScreenRescue::onSomeScreen(bar->geometry(), screenRects()));
        bar->setGeometry(QRect(QPoint(-6000, -6000), bar->geometry().size()));
        QVERIFY(!ScreenRescue::onSomeScreen(bar->geometry(), screenRects()));
        m_host->keepBarsOnScreen();
        QTRY_VERIFY(ScreenRescue::onSomeScreen(bar->geometry(), screenRects()));
        // A bar on a screen is left where it is.
        const QRect where = bar->geometry();
        m_host->keepBarsOnScreen();
        QCOMPARE(bar->geometry(), where);
    }

    void msgSafeModeLeavesForSafeMode()
    {
        startHost(false);
        bool ok = false;
        QCOMPARE(m_host->command({"safe-mode"}, &ok), QString("restarting in safe mode"));
        QVERIFY(ok);
        QCOMPARE(Host::lastLeave(), QString("safe-mode"));
        QCOMPARE(ShellState::kExitSafeMode, 77);
    }

    void reportHasTheSummary()
    {
        startHost(false);
        // What draws is known once the first frame is out.
        QTRY_VERIFY_WITH_TIMEOUT(m_host->gpu().softwareSceneGraph, TestTime::ms(10000));
        bool ok = false;
        const QString folder = m_host->command({"bug"}, &ok);
        QVERIFY2(ok, qPrintable(folder));
        const QByteArray summary = read(QDir(folder).filePath("summary.txt"));
        QVERIFY(!summary.isEmpty());
        const QStringList lines = QString::fromUtf8(summary).split('\n', Qt::SkipEmptyParts);
        QStringList names;
        for (const QString &line : lines)
            if (!line.startsWith("  "))
                names << line.section(':', 0, 0);
        QCOMPARE(names, BugReport::summaryFields());
        QVERIFY(summary.contains("Version: " USHELLNT_VERSION));
        QVERIFY(summary.contains("Safe mode: no"));
        QVERIFY(summary.contains("Screens: 2"));
        QVERIFY(summary.contains("left (primary): 1920x1080, scale 100%"));
        QVERIFY(summary.contains("scale 150%"));
        QVERIFY(summary.contains("software-rendered: yes"));
        QVERIFY(read(QDir(folder).filePath("README.txt")).contains("summary.txt"));
    }

    // Safe mode keeps to the plain look from the start (before any frame).
    void safeModeIsPlain()
    {
        qputenv("USHELLNT_PLAIN_LOOK", "auto");
        startHost(true);
        QCOMPARE(m_host->plainLook(), QString("safeMode"));
        verifyPlain("safeMode");
        bool ok = false;
        QCOMPARE(m_host->command({"safe-mode"}, &ok), QString("already in safe mode"));
    }
};

QTEST_MAIN(TestSafety)
#include "tst_safety.moc"
