// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// `ushellnt restore-taskbar` (core/host/rescue.h): what it does when the
// shell answers, refuses, hangs or is not there. The shell is a stand-in
// (the Ask function); USHELLNT_TASKBAR_DRYRUN and USHELLNT_LEFTOVERS_DRYRUN
// keep Explorer's taskbar and the power plan untouched; the state folder
// is a temporary one.

#include "rescue.h"
#include "shellstate.h"
#include "taskbar.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

class TestRescue : public QObject
{
    Q_OBJECT

    QTemporaryDir m_state;

    void write(const char *name, const QByteArray &bytes)
    {
        QFile f(QDir(m_state.path()).absoluteFilePath(QLatin1String(name)));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }

    // A stand-in shell that answers `answer` and remembers what it was asked.
    QStringList m_asked;
    Rescue::Ask shell(Rescue::Answer answer, const QString &output = QString())
    {
        return [this, answer, output](const QStringList &args, QString *out) {
            m_asked = args;
            *out = output;
            return answer;
        };
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
        qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
        QCOMPARE(QDir(ShellState::dir()).absolutePath(), QDir(m_state.path()).absolutePath());
    }

    void init()
    {
        m_asked.clear();
        for (const QString &name : QDir(m_state.path()).entryList(QDir::Files))
            QFile::remove(QDir(m_state.path()).absoluteFilePath(name));
    }

    void onlyItsOwnCommand()
    {
        QVERIFY(Rescue::handles(QStringLiteral("restore-taskbar")));
        QVERIFY(!Rescue::handles(QStringLiteral("taskbar")));
        QVERIFY(!Rescue::handles(QString()));
    }

    void aRunningShellGivesItBack()
    {
        write("taskbar.txt", "3");
        const Rescue::Result r = Rescue::restoreTaskbar(shell(Rescue::Answer::Done, QStringLiteral("Windows' taskbar is back")));
        QCOMPARE(m_asked, (QStringList{QStringLiteral("taskbar"), QStringLiteral("give-back")}));
        QCOMPARE(r.exitCode, 0);
        QCOMPARE(r.message, QStringLiteral("Windows' taskbar is back"));
        // The shell does it, not the client: the record is the shell's.
        QVERIFY(Taskbar::hiddenByUs());
    }

    void aRefusalIsPassedOn()
    {
        write("taskbar.txt", "3");
        const Rescue::Result r = Rescue::restoreTaskbar(shell(Rescue::Answer::Failed, QStringLiteral("not in kiosk mode")));
        QCOMPARE(r.exitCode, 1);
        QCOMPARE(r.message, QStringLiteral("not in kiosk mode"));
        // Kiosk mode keeps its lock: nothing done behind the shell's back.
        QVERIFY(Taskbar::hiddenByUs());
    }

    void aFrozenShellLosesOnlyTheTaskbar()
    {
        write("taskbar.txt", "3");
        write("mode.json", "{\"powerBefore\": \"b\", \"powerDuring\": \"d\"}");
        const Rescue::Result r = Rescue::restoreTaskbar(shell(Rescue::Answer::NoAnswer));
        QCOMPARE(r.exitCode, 0);
        QVERIFY2(r.message.contains(QStringLiteral("not answering")), qPrintable(r.message));
        QVERIFY2(r.message.contains(QStringLiteral("Task Manager")), qPrintable(r.message));
        // The record is gone, so the shell does not hide the taskbar again
        // should it wake; the rest stays the frozen shell's.
        QVERIFY(!Taskbar::hiddenByUs());
        QVERIFY(QFile::exists(QDir(m_state.path()).absoluteFilePath(QStringLiteral("mode.json"))));
    }

    void noShellEverythingComesBack()
    {
        write("taskbar.txt", "3");
        const Rescue::Result r = Rescue::restoreTaskbar(shell(Rescue::Answer::NotRunning));
        QCOMPARE(r.exitCode, 0);
        QVERIFY2(r.message.contains(QStringLiteral("Given back: taskbar")), qPrintable(r.message));
        QVERIFY(!Taskbar::hiddenByUs());
    }

    void noShellNothingLeftStillAsksForTheTaskbar()
    {
        // No record (an uninstalled package took it along): the taskbar is
        // still asked to show, and the user is told where to look next.
        const Rescue::Result r = Rescue::restoreTaskbar(shell(Rescue::Answer::NotRunning));
        QCOMPARE(r.exitCode, 0);
        QVERIFY2(r.message.contains(QStringLiteral("restart Windows Explorer")), qPrintable(r.message));
        QVERIFY(!Taskbar::hiddenByUs());
    }
};

QTEST_GUILESS_MAIN(TestRescue)
#include "tst_rescue.moc"
