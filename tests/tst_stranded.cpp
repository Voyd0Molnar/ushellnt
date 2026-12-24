// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Never a desktop with nothing on it (docs/system-changes.md, "The way
// back"): with "replace the taskbar" on, Explorer's taskbar comes back when
// no bar is left on screen and hides again with the first bar back; `msg
// taskbar give-back` (what `ushellnt restore-taskbar` asks a running shell)
// brings it back until the shell restarts; Win+L, Win+R and Win+X are never
// taken from Windows. The taskbar is the dry-run stand-in
// (USHELLNT_TASKBAR_DRYRUN: the record is kept as for real, Explorer is
// never touched), the state folder a temporary one, the screens offscreen.

#include "host.h"
#include "surface.h"
#include "taskbar.h"
#include "testtime.h"
#include "winnumbers.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlEngineExtensionPlugin>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest;
// never the real taskbar either.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
    qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
    return true;
}();

class TestStranded : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QTemporaryDir m_state;

    QString command(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        const QString path = m_dir.filePath(QStringLiteral("layout.json"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"replaceTaskbar\": true, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(!m_host->surfaces().isEmpty());
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        // The host gave it back as it went (aboutToQuit is not emitted in a
        // test; the record is cleared here so nothing outlives the run).
        Taskbar::restore();
    }

    void replacedWhileABarIsShown()
    {
        QVERIFY(Taskbar::hiddenByUs());
        QVERIFY(!m_host->noBarsShown());
        QCOMPARE(command({QStringLiteral("taskbar")}), QStringLiteral("replaced (hidden by µShellNT)"));
    }

    void noBarGivesTheTaskbarBack()
    {
        for (Surface *s : m_host->surfaces())
            s->retire();
        m_host->checkBarsShown();
        // Not at once: monitors coming and going leave no bar for a moment.
        QVERIFY(!m_host->noBarsShown());
        QVERIFY(Taskbar::hiddenByUs());
        QTRY_VERIFY_WITH_TIMEOUT(m_host->noBarsShown(), TestTime::ms(Host::kNoBarsMs * 4));
        QVERIFY(!Taskbar::hiddenByUs());
        QCOMPARE(command({QStringLiteral("taskbar")}), QStringLiteral("given back (no bar on screen)"));
    }

    void theFirstBarBackHidesItAgain()
    {
        bool ok = false;
        command({QStringLiteral("resync")}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->noBarsShown(), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(Taskbar::hiddenByUs(), TestTime::ms(5000));
    }

    void aBriefGapChangesNothing()
    {
        // No bar, and one back before kNoBarsMs: the taskbar never shows.
        const QList<Surface *> bars = m_host->surfaces();
        for (Surface *s : bars)
            s->retire();
        m_host->checkBarsShown();
        bool ok = false;
        command({QStringLiteral("resync")}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->surfaces().isEmpty() && !m_host->surfaces().first()->retired(), TestTime::ms(10000));
        QTest::qWait(Host::kNoBarsMs + 500);
        QVERIFY(!m_host->noBarsShown());
        QVERIFY(Taskbar::hiddenByUs());
    }

    void giveBackHoldsUntilRestart()
    {
        bool ok = false;
        const QString out = command({QStringLiteral("taskbar"), QStringLiteral("give-back")}, &ok);
        QVERIFY2(ok, qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("until µShellNT restarts")), qPrintable(out));
        QVERIFY(m_host->taskbarGivenBack());
        QVERIFY(!Taskbar::hiddenByUs());
        // Edits and resyncs do not hide it again this session.
        command({QStringLiteral("resync")}, &ok);
        QTest::qWait(500);
        QVERIFY(!Taskbar::hiddenByUs());
        QCOMPARE(command({QStringLiteral("taskbar")}), QStringLiteral("given back (until µShellNT restarts)"));
        command({QStringLiteral("taskbar"), QStringLiteral("nonsense")}, &ok);
        QVERIFY(!ok);
    }

    void waysOutAreNeverTaken()
    {
        const quint32 never = WinNumbers::neverTakenMask();
        QVERIFY(never & (1u << ('L' - 'A')));
        QVERIFY(never & (1u << ('R' - 'A')));
        QVERIFY(never & (1u << ('X' - 'A')));
        // The bar's own letters (Win+T, Win+B) stay takeable.
        QVERIFY(!(never & (1u << ('T' - 'A'))));
        QVERIFY(!(never & (1u << ('B' - 'A'))));
    }
};

QTEST_MAIN(TestStranded)
#include "tst_stranded.moc"
