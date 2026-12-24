// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The rules files dropped on an app button are held to before the windows
// provider passes them on (core/common/droppaths.h): what a path must look
// like, how it is quoted on the program's command line, which programs get
// files. No Windows needed: the paths are only strings here.

#include "droppaths.h"

#include <QTest>

using namespace DropPaths;

class TestDropPaths : public QObject
{
    Q_OBJECT

private slots:
    void absolutePathsPass()
    {
        QVERIFY(hasDroppableShape(QStringLiteral("C:\\Users\\me\\notes.txt")));
        QVERIFY(hasDroppableShape(QStringLiteral("d:\\")));
        QVERIFY(hasDroppableShape(QStringLiteral("\\\\server\\share\\report.pdf")));
        // Characters a file name may have, cmd.exe's included.
        QVERIFY(hasDroppableShape(QStringLiteral("C:\\a & b\\100% (copy) #2 ^x.txt")));
        QVERIFY(hasDroppableShape(QStringLiteral("C:\\-dash\\file.txt")));
    }

    void otherPathsAreRefused()
    {
        QVERIFY(!hasDroppableShape(QString()));
        QVERIFY(!hasDroppableShape(QStringLiteral("notes.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("..\\notes.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("-x")));
        QVERIFY(!hasDroppableShape(QStringLiteral("/x")));
        QVERIFY(!hasDroppableShape(QStringLiteral("\\notes.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:notes.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("\\\\\\server")));
        // Devices and paths that skip the path rules.
        QVERIFY(!hasDroppableShape(QStringLiteral("\\\\?\\C:\\notes.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("\\\\.\\PhysicalDrive0")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\temp\\NUL")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\temp\\con.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\temp\\COM1")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\temp\\lpt9.log")));
        QVERIFY(hasDroppableShape(QStringLiteral("C:\\temp\\COM10.txt"))); // not a device
        QVERIFY(hasDroppableShape(QStringLiteral("C:\\temp\\console.txt")));
        // An alternate data stream.
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\temp\\a.txt:hidden")));
        // A quote or a control character could close the quotes it goes in.
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\a\" --evil \"b.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\a\nb.txt")));
        QVERIFY(!hasDroppableShape(QStringLiteral("C:\\a\tb.txt")));
        QVERIFY(!hasDroppableShape(QString(40000, QLatin1Char('a')).prepend(QStringLiteral("C:\\"))));
    }

    void argumentsAreQuoted()
    {
        QCOMPARE(quotedArgument(QStringLiteral("C:\\a b\\c.txt")), QStringLiteral("\"C:\\a b\\c.txt\""));
        // Trailing backslashes doubled, so the closing quote stays one.
        QCOMPARE(quotedArgument(QStringLiteral("C:\\")), QStringLiteral("\"C:\\\\\""));
        QCOMPARE(quotedArgument(QStringLiteral("C:\\dir\\\\")), QStringLiteral("\"C:\\dir\\\\\\\\\""));
        // Backslashes inside stay as they are.
        QCOMPARE(quotedArgument(QStringLiteral("\\\\srv\\s\\f")), QStringLiteral("\"\\\\srv\\s\\f\""));
    }

    void onlyProgramsGetFiles()
    {
        QVERIFY(isProgram(QStringLiteral("C:\\Windows\\notepad.exe")));
        QVERIFY(isProgram(QStringLiteral("C:\\Tools\\APP.EXE")));
        QVERIFY(!isProgram(QStringLiteral("C:\\Tools\\run.cmd")));
        QVERIFY(!isProgram(QStringLiteral("C:\\Tools\\run.bat")));
        QVERIFY(!isProgram(QStringLiteral("C:\\Tools\\script.ps1")));
        QVERIFY(!isProgram(QStringLiteral("C:\\Tools\\link.lnk")));
    }
};

QTEST_GUILESS_MAIN(TestDropPaths)

#include "tst_droppaths.moc"
