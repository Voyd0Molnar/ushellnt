// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The hermetic switch itself (core/common/hermetic.h): only "1" turns it on,
// so the user's shell - which never has it - keeps the real machine; a
// switch of the test's own wins over the stand-in; set-but-empty is not set;
// and the stand-ins live in the state folder. Under CTest the run is
// hermetic (cmake/UShellNTTests.cmake); started by hand it is not, and the
// checks follow whichever this process got.

#include "hermetic.h"
#include "shellstate.h"

#include <QDir>
#include <QFileInfo>
#include <QTest>

class TestHermetic : public QObject
{
    Q_OBJECT

private slots:
    void onlyOneMeansOn_data()
    {
        QTest::addColumn<QByteArray>("value");
        QTest::addColumn<bool>("on");
        QTest::newRow("1") << QByteArray("1") << true;
        QTest::newRow("unset") << QByteArray() << false;
        QTest::newRow("empty") << QByteArray("") << false;
        QTest::newRow("0") << QByteArray("0") << false;
        QTest::newRow("true") << QByteArray("true") << false;
        QTest::newRow("yes") << QByteArray("yes") << false;
        QTest::newRow("1 with a space") << QByteArray(" 1") << false;
        QTest::newRow("10") << QByteArray("10") << false;
    }

    void onlyOneMeansOn()
    {
        QFETCH(QByteArray, value);
        QFETCH(bool, on);
        QCOMPARE(Hermetic::meansOn(value), on);
    }

    void onFollowsTheEnvironment()
    {
        QCOMPARE(Hermetic::on(), Hermetic::meansOn(qgetenv("USHELLNT_HERMETIC")));
    }

    // A switch of the test's own: its value, hermetic or not.
    void ownSwitchWins()
    {
        qputenv("USHELLNT_TEST_HERMETIC_SWITCH", "C:/somewhere/own.log");
        QCOMPARE(Hermetic::file("USHELLNT_TEST_HERMETIC_SWITCH", QStringLiteral("stand-in.log")),
                 QStringLiteral("C:/somewhere/own.log"));
        QVERIFY(Hermetic::set("USHELLNT_TEST_HERMETIC_SWITCH"));
        qunsetenv("USHELLNT_TEST_HERMETIC_SWITCH");
    }

    // No switch, or an empty one: the stand-in in a hermetic run, else
    // nothing - the real machine, as in the user's shell.
    void standInOrRealMachine()
    {
        for (const bool empty : {false, true}) {
            if (empty)
                qputenv("USHELLNT_TEST_HERMETIC_SWITCH", "");
            else
                qunsetenv("USHELLNT_TEST_HERMETIC_SWITCH");
            const QString file = Hermetic::file("USHELLNT_TEST_HERMETIC_SWITCH", QStringLiteral("stand-in.log"));
            if (Hermetic::on()) {
                QCOMPARE(QFileInfo(file).fileName(), QStringLiteral("stand-in.log"));
                const QString folder = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("hermetic"));
                QCOMPARE(QFileInfo(file).absolutePath(), QDir(folder).absolutePath());
                QVERIFY(QFileInfo(folder).isDir());
            } else {
                QVERIFY(file.isEmpty());
                QVERIFY(Hermetic::path(QStringLiteral("stand-in.log")).isEmpty());
            }
        }
        qunsetenv("USHELLNT_TEST_HERMETIC_SWITCH");
        QCOMPARE(Hermetic::set("USHELLNT_TEST_HERMETIC_SWITCH"), Hermetic::on());
    }
};

QTEST_GUILESS_MAIN(TestHermetic)
#include "tst_hermetic.moc"
