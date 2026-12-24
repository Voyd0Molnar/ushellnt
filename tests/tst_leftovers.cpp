// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// What a shell gone for good left behind, given back by the guard
// (core/common/leftovers.h): which records mean what, what is left alone,
// and that every record is cleared. USHELLNT_LEFTOVERS_DRYRUN keeps the
// screen, the taskbar and the power plan untouched; the state folder is a
// temporary one (USHELLNT_STATE_DIR).

#include "leftovers.h"
#include "shellstate.h"
#include "taskbar.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

class TestLeftovers : public QObject
{
    Q_OBJECT

    QTemporaryDir m_state;

    QString path(const char *name) const { return QDir(m_state.path()).absoluteFilePath(QLatin1String(name)); }

    void write(const char *name, const QByteArray &bytes)
    {
        QFile f(path(name));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
        QCOMPARE(QDir(ShellState::dir()).absolutePath(), QDir(m_state.path()).absolutePath());
    }

    void init()
    {
        for (const QString &name : QDir(m_state.path()).entryList(QDir::Files))
            QFile::remove(QDir(m_state.path()).absoluteFilePath(name));
        qunsetenv("USHELLNT_LEFTOVERS_DRYRUN_POWER");
    }

    void nothingLeftNothingDone()
    {
        QVERIFY(Leftovers::giveBack().isEmpty());
        QVERIFY(QDir(m_state.path()).entryList(QDir::Files).isEmpty());
    }

    void hiddenTaskbarComesBack()
    {
        write("taskbar.txt", "3");
        QVERIFY(Taskbar::hiddenByUs());
        QCOMPARE(Leftovers::giveBack(), QStringList{QStringLiteral("taskbar")});
        QVERIFY(!Taskbar::hiddenByUs());
        // Once: given back, it is not given back again.
        QVERIFY(Leftovers::giveBack().isEmpty());
    }

    // Explorer's taskbar, never the first window of its class: the tray
    // provider has one of its own, always on top. Read only here - the
    // stand-in window has a class of its own, so no app's tray icon finds it.
    void explorersTaskbarNeverALookalike()
    {
        QFile f(QStringLiteral(TASKBAR_SOURCE));
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
        const QByteArray source = f.readAll();
        QVERIFY(source.contains("explorersWindow(L\"Shell_TrayWnd\")")); // the right file
        QVERIFY(!source.contains("FindWindowW("));
#ifdef Q_OS_WIN
        const wchar_t kLookalike[] = L"ushellnt-tst-leftovers-tray";
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kLookalike;
        QVERIFY(RegisterClassW(&wc));
        const HWND ours = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kLookalike, L"", WS_POPUP, 0, 0, 1, 1,
                                          nullptr, nullptr, wc.hInstance, nullptr); // never shown
        QVERIFY(ours);
        QVERIFY(FindWindowW(kLookalike, nullptr) == ours); // what the code once did
        QVERIFY(!Taskbar::explorersWindow(kLookalike));
        DestroyWindow(ours);
        // Explorer's desktop is found (when there is an Explorer).
        if (const HWND desktop = GetShellWindow()) {
            wchar_t name[64] = {};
            QVERIFY(GetClassNameW(desktop, name, 64));
            QVERIFY(Taskbar::explorersWindow(name));
        }
#endif
    }

    void oldCursorRecordsAreLeftAlone()
    {
        // A record of the cursor themes an earlier build had: nothing to
        // give back now, and it stays where it is.
        write("cursors.json", "{\"theme\": \"Bibata\", \"size\": 32}");
        QVERIFY(Leftovers::giveBack().isEmpty());
        QVERIFY(QFile::exists(path("cursors.json")));
    }

    void modePowerPlanComesBack()
    {
        write("mode.json", "{\"mode\": \"focus\", \"powerBefore\": \"381b4222-f694-41f0-9685-ff5bb260df2e\","
                           " \"powerDuring\": \"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c\"}");
        qputenv("USHELLNT_LEFTOVERS_DRYRUN_POWER", "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c");
        QCOMPARE(Leftovers::giveBack(), QStringList{QStringLiteral("power plan")});
        QVERIFY(!QFile::exists(path("mode.json")));
    }

    void modePlanTheUserChangedStays()
    {
        write("mode.json", "{\"mode\": \"focus\", \"powerBefore\": \"381b4222-f694-41f0-9685-ff5bb260df2e\","
                           " \"powerDuring\": \"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c\"}");
        qputenv("USHELLNT_LEFTOVERS_DRYRUN_POWER", "a1841308-3541-4fab-bc81-f71556f20b4a");
        QVERIFY(Leftovers::giveBack().isEmpty());
        // The record goes all the same: it has nothing more to say.
        QVERIFY(!QFile::exists(path("mode.json")));
    }

    void modeUndoRules()
    {
        const QByteArray both = "{\"powerBefore\": \"b\", \"powerDuring\": \"d\", \"presentationSettings\": true}";
        Leftovers::ModeUndo undo = Leftovers::modeUndo(both, QStringLiteral("d"));
        QCOMPARE(undo.plan, QStringLiteral("b"));
        QVERIFY(undo.presentationOff);
        // GUIDs are compared without regard to case.
        undo = Leftovers::modeUndo("{\"powerBefore\": \"b\", \"powerDuring\": \"ABC\"}", QStringLiteral("abc"));
        QCOMPARE(undo.plan, QStringLiteral("b"));
        // The plan now is not the mode's: the user changed it, it stays.
        undo = Leftovers::modeUndo(both, QStringLiteral("x"));
        QVERIFY(undo.plan.isEmpty());
        QVERIFY(undo.presentationOff);
        // Not known now (no answer from Windows): left alone.
        QVERIFY(Leftovers::modeUndo(both, QString()).plan.isEmpty());
        // Presentation only (cinema with no plan of its own), and rubbish.
        undo = Leftovers::modeUndo("{\"mode\": \"cinema\", \"presentationSettings\": true}", QStringLiteral("d"));
        QVERIFY(undo.plan.isEmpty());
        QVERIFY(undo.presentationOff);
        undo = Leftovers::modeUndo("not json", QStringLiteral("d"));
        QVERIFY(undo.plan.isEmpty());
        QVERIFY(!undo.presentationOff);
    }

    void presentationSettingsGoOff()
    {
        write("mode.json", "{\"mode\": \"cinema\", \"presentationSettings\": true}");
        QCOMPARE(Leftovers::giveBack(), QStringList{QStringLiteral("presentation settings")});
        QVERIFY(!QFile::exists(path("mode.json")));
    }

    void hiddenWindowLines()
    {
        QCOMPARE(Leftovers::hiddenWindowLine(132456, 4242), QByteArray("132456 4242"));
        QCOMPARE(Leftovers::hiddenWindowsFile(), path("hidden-windows.txt"));
    }

    void hiddenWindowsOfTheSameProcessOnly()
    {
        const QByteArray record = "100 7\n200 8\n\n300 9\n";
        const auto alive = [](quint64 handle, quint32 pid) {
            // 100 is still process 7's; 200 is a window of another process
            // now (8 closed, the number was used again); 300 is gone.
            return (handle == 100 && pid == 7) || (handle == 200 && pid == 99);
        };
        QCOMPARE(Leftovers::hiddenWindowsToShow(record, 2000000, 1000000, alive), QList<quint64>{100});
    }

    void hiddenWindowsOfAnEarlierBootStay()
    {
        const auto any = [](quint64, quint32) { return true; };
        // Written an hour before Windows started: another boot's numbers.
        const qint64 boot = 10 * 3600 * 1000;
        QVERIFY(Leftovers::hiddenWindowsToShow("100 7", boot - 3600 * 1000, boot, any).isEmpty());
        // A little before (a clock that moved): still this boot's.
        QCOMPARE(Leftovers::hiddenWindowsToShow("100 7", boot - 30 * 1000, boot, any), QList<quint64>{100});
        // No boot time known: not checked.
        QCOMPARE(Leftovers::hiddenWindowsToShow("100 7", 0, 0, any), QList<quint64>{100});
    }

    void hiddenWindowsOlderLinesAndRubbish()
    {
        QList<quint32> pids;
        const auto record = [&pids](quint64, quint32 pid) {
            pids << pid;
            return true;
        };
        // An older provider's line has the handle alone (pid 0); a line that
        // is not numbers, or a handle 0, is skipped.
        const QList<quint64> shown = Leftovers::hiddenWindowsToShow("100\nabc 1\n0 5\n200 x\n300 3", 0, 0, record);
        QCOMPARE(shown, (QList<quint64>{100, 300}));
        QCOMPARE(pids, (QList<quint32>{0, 3}));
    }

    void hiddenWindowsRecordIsCleared()
    {
        write("hidden-windows.txt", "100 7\n200 8");
        QCOMPARE(Leftovers::giveBack(), QStringList{QStringLiteral("windows")});
        QVERIFY(!QFile::exists(path("hidden-windows.txt")));
        // An empty record: nothing shown, still cleared.
        write("hidden-windows.txt", "");
        QCOMPARE(Leftovers::showHiddenWindows(), 0);
        QVERIFY(!QFile::exists(path("hidden-windows.txt")));
    }

    // The bars' room without Explorer (AppBar): noted once, given back once.
    void workArea()
    {
        QVERIFY(Leftovers::giveBack().isEmpty());
        Leftovers::noteWorkArea(true);
        Leftovers::noteWorkArea(true);
        QVERIFY(QFile::exists(path("work-area.txt")));
        QCOMPARE(Leftovers::giveBack(), QStringList{QStringLiteral("work area")});
        QVERIFY(!QFile::exists(path("work-area.txt")));
        QVERIFY(Leftovers::giveBack().isEmpty());
        // The bars gave it back themselves: nothing left over.
        Leftovers::noteWorkArea(true);
        Leftovers::noteWorkArea(false);
        QVERIFY(Leftovers::giveBack().isEmpty());
    }

    void everythingAtOnce()
    {
        write("taskbar.txt", "2");
        write("mode.json", "{\"powerBefore\": \"b\", \"powerDuring\": \"d\", \"presentationSettings\": true}");
        write("hidden-windows.txt", "100 7");
        qputenv("USHELLNT_LEFTOVERS_DRYRUN_POWER", "d");
        QCOMPARE(Leftovers::giveBack(), (QStringList{QStringLiteral("taskbar"), QStringLiteral("power plan"),
                                                     QStringLiteral("presentation settings"), QStringLiteral("windows")}));
        QVERIFY(QDir(m_state.path()).entryList(QDir::Files).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLeftovers)
#include "tst_leftovers.moc"
