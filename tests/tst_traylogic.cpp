// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The tray provider's decisions that need no Windows
// (plugins/ushellnt.win.tray/traylogic.h): an icon that blinks and one that
// draws a meter, balloons an app may show, an app's tooltip made plain, and
// a second copy's icon id.

#include "traylogic.h"

#include <QSet>
#include <QTest>

using namespace TrayLogic;

class TestTrayLogic : public QObject
{
    Q_OBJECT

    static QList<IconChange> changes(const QList<QPair<qint64, const char *>> &list)
    {
        QList<IconChange> out;
        for (const auto &c : list)
            addChange(out, c.first, QByteArray(c.second));
        return out;
    }

private slots:
    void blinkingIsBackAndForth()
    {
        // The icon and a blank one, four times within 3 s.
        QVERIFY(isBlinking(changes({{0, "A"}, {700, "B"}, {1400, "A"}, {2100, "B"}})));
        // Two colours, also with more changes before.
        QVERIFY(isBlinking(changes({{0, "X"}, {100, "Y"}, {500, "A"}, {1000, "B"}, {1500, "A"}, {2000, "B"}})));
    }
    void meterIsNoBlinking()
    {
        // A CPU meter: a new picture every second, each one different.
        QVERIFY(!isBlinking(changes({{0, "A"}, {1000, "B"}, {2000, "C"}, {2900, "D"}})));
        // Back to an earlier value is still not two pictures only.
        QVERIFY(!isBlinking(changes({{0, "A"}, {900, "B"}, {1800, "C"}, {2700, "A"}})));
    }
    void slowOrFewChangesAreNoBlinking()
    {
        QVERIFY(!isBlinking(changes({{0, "A"}, {700, "B"}, {1400, "A"}})));
        QVERIFY(!isBlinking(changes({{0, "A"}, {1500, "B"}, {3000, "A"}, {4500, "B"}})));
        // The same picture twice in a row (an app that sets it again) is no change.
        QVERIFY(!isBlinking(changes({{0, "A"}, {500, "A"}, {1000, "B"}, {1500, "A"}})));
    }
    void addChangeKeepsTheLastFew()
    {
        QList<IconChange> c;
        for (int i = 0; i < 10; ++i)
            addChange(c, i, QByteArray::number(i));
        QCOMPARE(c.size(), kBlinkChanges);
        QCOMPARE(c.first().at, qint64(10 - kBlinkChanges));
    }

    void balloonsAreRateLimited()
    {
        QList<qint64> times;
        QVERIFY(balloonAllowed(times, 0));
        QVERIFY(balloonAllowed(times, 100));
        QVERIFY(balloonAllowed(times, 200));
        QVERIFY(!balloonAllowed(times, 300)); // a fourth within 10 s
        QVERIFY(!balloonAllowed(times, 9999));
        QCOMPARE(times.size(), 3); // refused ones are not counted
        QVERIFY(balloonAllowed(times, 10000)); // the first one is 10 s old
        QVERIFY(!balloonAllowed(times, 10050));
        QVERIFY(balloonAllowed(times, 30000)); // all old: a fresh start
        QCOMPARE(times.size(), 1);
    }

    void tooltipMadePlain()
    {
        QCOMPARE(normalisedTip("Line one\r\nLine two\rthree"), QString("Line one\nLine two\nthree"));
        QCOMPARE(normalisedTip(QString("Tab\there") + QChar(0x07) + "bell"), QString("Tab here bell"));
        QCOMPARE(normalisedTip("Fish & Chips <b>bold</b>  \r\n"), QString("Fish & Chips <b>bold</b>"));
        QCOMPARE(normalisedTip(QString()), QString());
    }

    void secondCopiesGetANumber()
    {
        QSet<QString> taken;
        auto isTaken = [&](const QString &id) { return taken.contains(id); };
        const QString base = "c:\\progra~1\\app\\app.exe#1"; // a short 8.3 path has a ~ of its own
        QCOMPARE(uniqueId(base, isTaken), base);
        taken << base;
        QCOMPARE(uniqueId(base, isTaken), base + "~2");
        taken << base + "~2";
        QCOMPARE(uniqueId(base, isTaken), base + "~3");
    }
};

QTEST_GUILESS_MAIN(TestTrayLogic)

#include "tst_traylogic.moc"
