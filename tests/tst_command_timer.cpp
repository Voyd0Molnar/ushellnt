// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// plugins/ushellnt.command.timer: timer.js in a bare QJSEngine - what is a
// timer in five languages, and what is not.

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QTest>

class TestCommandTimer : public QObject
{
    Q_OBJECT

    QJSEngine m_js;

    QString read(const QString &query)
    {
        m_js.globalObject().setProperty("INPUT", query);
        const QJSValue r = m_js.evaluate("read(INPUT)");
        if (r.isError())
            return r.toString();
        return r.property("ok").toBool() ? QString("%1|%2").arg(r.property("seconds").toInt()).arg(r.property("label").toString()) : QString("no");
    }

private slots:
    void initTestCase()
    {
        QFile f(TEST_SOURCE "/plugins/ushellnt.command.timer/timer.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJSValue loaded = m_js.evaluate(QString::fromUtf8(f.readAll()).replace(".pragma library", ""));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
    }

    void timers_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("time and name") << "10 min tea" << "600|tea";
        QTest::newRow("name and time") << "green tea 3 min" << "180|green tea";
        QTest::newRow("no name") << "90 s" << "90|";
        QTest::newRow("together") << "1h30min" << "5400|";
        QTest::newRow("apart") << "1 h 30 min pizza" << "5400|pizza";
        QTest::newRow("all three") << "1h 1min 1s" << "3661|";
        QTest::newRow("a half") << "1.5 h" << "5400|";
        QTest::newRow("a half, comma") << "1,5 h sen" << "5400|sen";
        QTest::newRow("said first") << "timer 5 minutes" << "300|";
        QTest::newRow("a full stop") << "5 min. tea" << "300|tea";
        QTest::newRow("a name with a number") << "4 min 2 eggs" << "240|2 eggs";
        QTest::newRow("the longest") << "24 h" << "86400|";
        QTest::newRow("polish") << "10 minut herbata" << "600|herbata";
        QTest::newRow("polish, said first") << "minutnik 1 godzinę pranie" << "3600|pranie";
        QTest::newRow("polish, for something") << "10 min na jajka" << "600|na jajka";
        QTest::newRow("danish, in something") << "45 min i ovnen" << "2700|i ovnen";
        QTest::newRow("german") << "2 Stunden Kuchen" << "7200|Kuchen";
        QTest::newRow("danish hours") << "2 timer" << "7200|";
        QTest::newRow("danish") << "10 minutter te" << "600|te";
        QTest::newRow("russian") << "10 минут чай" << "600|чай";
        QTest::newRow("russian name first") << "чай 5 мин" << "300|чай";
    }
    void timers()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        QCOMPARE(read(input), expected);
    }

    // An app's name, a sum, a conversion or a date is no timer.
    void others_data()
    {
        QTest::addColumn<QString>("input");
        for (const char *q : {"", "timer", "minutnik", "10", "10 m", "10 m to ft", "10 min to s", "10 min in h", "10 min to", "2 h in days", "1 h na min", "10 min = s",
                              "10 min + 5 min", "2 * 10 min", "0 min", "0 s tea", "25 h", "1441 min", "2027-03-01", "today + 6 weeks",
                              "7zip", "mines 3", "min 10", "10 minx", "3 sekund5", "10 min 5", "visual studio 2022", "constructor 5 min to s",
                              "5 constructor", "10 % of 5", "192.168.0.1", "9:30", "5 s/2"})
            QTest::newRow(*q ? q : "nothing") << QString::fromUtf8(q);
        QTest::newRow("too long") << "10 min " + QString(200, 'x');
    }
    void others()
    {
        QFETCH(QString, input);
        QCOMPARE(read(input), QString("no"));
    }
};

QTEST_GUILESS_MAIN(TestCommandTimer)
#include "tst_command_timer.moc"
