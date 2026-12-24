// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// plugins/ushellnt.command.dates: dates.js in a bare QJSEngine, with today
// fixed to 2026-12-22 (a Tuesday).

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QTest>

class TestCommandDates : public QObject
{
    Q_OBJECT

    QJSEngine m_js;

    QJSValue answer(const QString &query)
    {
        m_js.globalObject().setProperty("INPUT", query);
        return m_js.evaluate("answer(INPUT, { y: 2026, m: 12, d: 22 })");
    }

private slots:
    void initTestCase()
    {
        QFile f(TEST_SOURCE "/plugins/ushellnt.command.dates/dates.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(f.readAll()).replace(".pragma library", "");
        const QJSValue loaded = m_js.evaluate(code);
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
    }

    // "date <ISO>" or "days <n>".
    void sums_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("days") << "2027-03-01 + 90 days" << "date 2027-05-30";
        QTest::newRow("weeks") << "today + 6 weeks" << "date 2027-02-02";
        QTest::newRow("months back") << "today - 3 months" << "date 2026-09-22";
        QTest::newRow("a year") << "today + 1 year" << "date 2027-12-22";
        QTest::newRow("no spaces, capitals") << "TODAY+10D" << "date 2027-01-01";
        QTest::newRow("short week") << "today - 1w" << "date 2026-12-15";

        QTest::newRow("polish") << "dziś + 2 tygodnie" << "date 2027-01-05";
        QTest::newRow("polish capitals") << "DZIŚ + 1 MIESIĄC" << "date 2027-01-22";
        QTest::newRow("polish plain") << "dzisiaj - 5 dni" << "date 2026-12-17";
        QTest::newRow("german") << "heute + 3 Wochen" << "date 2027-01-12";
        QTest::newRow("german years") << "heute + 2 Jahre" << "date 2028-12-22";
        QTest::newRow("danish") << "i dag + 1 uge" << "date 2026-12-29";
        QTest::newRow("danish one word") << "idag + 2 måneder" << "date 2027-02-22";
        QTest::newRow("russian") << "сегодня + 5 дней" << "date 2026-12-27";
        QTest::newRow("russian years") << "Сегодня - 5 лет" << "date 2021-12-22";

        QTest::newRow("month end") << "2027-01-31 + 1 month" << "date 2027-02-28";
        QTest::newRow("month end, leap") << "2028-01-31 + 1 month" << "date 2028-02-29";
        QTest::newRow("month end back") << "2027-03-31 - 1 month" << "date 2027-02-28";
        QTest::newRow("month end over a year") << "2026-12-31 + 2 months" << "date 2027-02-28";
        QTest::newRow("leap day and a year") << "2028-02-29 + 1 year" << "date 2029-02-28";
        QTest::newRow("leap day exists") << "2000-02-29 + 1 day" << "date 2000-03-01";
        QTest::newRow("spring clock change") << "2027-03-28 + 1 day" << "date 2027-03-29";
        QTest::newRow("autumn clock change") << "2027-10-31 + 1 day" << "date 2027-11-01";
        QTest::newRow("largest amount") << "1900-01-01 + 100000 days" << "date 2173-10-16";

        QTest::newRow("until") << "2027-03-01 - today" << "days 69";
        QTest::newRow("between") << "2027-03-01 - 2026-12-24" << "days 67";
        QTest::newRow("negative") << "today - 2027-03-01" << "days -69";
        QTest::newRow("same day") << "today-today" << "days 0";
    }
    void sums()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const QJSValue r = answer(input);
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
        QVERIFY2(r.property("ok").toBool(), qPrintable(input));
        const QString kind = r.property("kind").toString();
        const QString got = kind == "days"
            ? QString("days %1").arg(r.property("days").toInt())
            : QString("%1 %2-%3-%4").arg(kind).arg(r.property("y").toInt())
                  .arg(r.property("m").toInt(), 2, 10, QChar('0'))
                  .arg(r.property("d").toInt(), 2, 10, QChar('0'));
        QCOMPARE(got, expected);
    }

    // A date alone: ISO week, weekday (1 = Monday), days from today.
    void dates_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("week");
        QTest::addColumn<int>("weekday");
        QTest::addColumn<int>("days");
        QTest::newRow("today in full") << "2026-12-22" << 52 << 2 << 0;
        QTest::newRow("yesterday") << "2026-12-21" << 52 << 1 << -1;
        QTest::newRow("week 53") << "2026-12-31" << 53 << 4 << 9;
        QTest::newRow("week of the old year") << "2027-01-01" << 53 << 5 << 10;
        QTest::newRow("week 1") << "2027-01-04" << 1 << 1 << 13;
        QTest::newRow("march") << " 2027-03-01 " << 9 << 1 << 69;
    }
    void dates()
    {
        QFETCH(QString, input);
        QFETCH(int, week);
        QFETCH(int, weekday);
        QFETCH(int, days);
        const QJSValue r = answer(input);
        QVERIFY2(r.property("ok").toBool(), qPrintable(input));
        QCOMPARE(r.property("kind").toString(), QString("date"));
        QCOMPARE(r.property("week").toInt(), week);
        QCOMPARE(r.property("weekday").toInt(), weekday);
        QCOMPARE(r.property("days").toInt(), days);
    }

    void refuses_data()
    {
        QTest::addColumn<QString>("input");
        QTest::newRow("empty") << "";
        QTest::newRow("today alone") << "today";
        QTest::newRow("a year alone") << "2027";
        QTest::newRow("no such month") << "2027-13-01";
        QTest::newRow("no such day") << "2027-02-30";
        QTest::newRow("not a leap year") << "2100-02-29";
        QTest::newRow("too early") << "1899-12-31";
        QTest::newRow("too late") << "2201-01-01";
        QTest::newRow("runs past the end") << "2200-12-31 + 1 day";
        QTest::newRow("runs before the start") << "1900-01-01 - 1 day";
        QTest::newRow("amount too large") << "1900-01-01 + 100001 days";
        QTest::newRow("a sum") << "2027 - 3";
        QTest::newRow("a longer sum") << "10 - 3 - 1";
        QTest::newRow("spaces inside a date") << "2027 - 03 - 01";
        QTest::newRow("short date") << "2027-3-1";
        QTest::newRow("an app") << "notepad";
        QTest::newRow("half typed") << "today +";
        QTest::newRow("no unit") << "today + 5";
        QTest::newRow("half a unit") << "today + 5 we";
        QTest::newRow("single m") << "today + 5 m";
        QTest::newRow("single y") << "today + 5 y";
        QTest::newRow("unknown unit") << "today + 5 constructor";
        QTest::newRow("adding dates") << "today + 2027-03-01";
        QTest::newRow("words before") << "notes today + 1 day";
    }
    void refuses()
    {
        QFETCH(QString, input);
        const QJSValue r = answer(input);
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
        QVERIFY2(!r.property("ok").toBool(), qPrintable(input));
    }
};

QTEST_GUILESS_MAIN(TestCommandDates)
#include "tst_command_dates.moc"
