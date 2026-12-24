// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// LogRedact: what a log line or a report's text file must not carry - the
// home folder, the user's and the machine's names, secrets, addresses.

#include "logredact.h"

#include <QTest>

class TestLogRedact : public QObject
{
    Q_OBJECT

    static LogRedact::Context windows()
    {
        LogRedact::Context c;
        c.homes = {QString("C:/Users/annika")};
        c.user = QString("annika");
        c.machine = QString("DESKTOP-7Q2K9ZX");
        return c;
    }

private slots:
    void cleans_data()
    {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("out");
        // Who and where.
        QTest::addRow("home, backslashes") << QString("C:\\Users\\annika\\AppData\\Local\\uShellNT\\guard.log")
                                           << QString("%USERPROFILE%\\AppData\\Local\\uShellNT\\guard.log");
        QTest::addRow("home, slashes, other case") << QString("C:/Users/Annika/x") << QString("%USERPROFILE%/x");
        QTest::addRow("home in JSON") << QString("\"C:\\\\Users\\\\annika\\\\Documents\"")
                                      << QString("\"%USERPROFILE%\\\\Documents\"");
        QTest::addRow("another user's folder") << QString("C:\\Users\\annika2\\x") << QString("C:\\Users\\annika2\\x");
        QTest::addRow("user and machine") << QString("signed in as annika on DESKTOP-7Q2K9ZX")
                                          << QString("signed in as <user> on <machine>");
        // Secrets by name: the name stays.
        QTest::addRow("key=value") << QString("asked with apiKey=abc123def") << QString("asked with apiKey=<removed>");
        QTest::addRow("JSON token") << QString("{\"token\": \"t0k3n\", \"city\": \"Warsaw\"}")
                                    << QString("{\"token\": \"<removed>\", \"city\": \"Warsaw\"}");
        QTest::addRow("authorization") << QString("Authorization: Basic dXNlcjpwYXNz") << QString("Authorization: <removed>");
        QTest::addRow("bearer") << QString("sent Bearer abc.def.ghi to the service") << QString("sent Bearer <removed> to the service");
        QTest::addRow("kiosk code") << QString("msg: kiosk off 4711") << QString("msg: kiosk off <removed>");
        QTest::addRow("password field") << QString("password = hunter2") << QString("password = <removed>");
        // Secrets by shape.
        QTest::addRow("api key") << QString("answer for sk-proj-AbCdEf0123456789XyZ") << QString("answer for <removed>");
        QTest::addRow("github token") << QString("ghp_0123456789abcdefABCDEF0123") << QString("<removed>");
        QTest::addRow("long hex") << QString("hash 0123456789abcdef0123456789abcdef01234567 kept")
                                  << QString("hash <removed> kept");
        // Addresses.
        QTest::addRow("web address") << QString("GET https://calendar.example.com/private/abc/basic.ics?x=1 failed")
                                     << QString("GET https://calendar.example.com/<removed> failed");
        QTest::addRow("bare host") << QString("answer from https://api.example.com") << QString("answer from https://api.example.com");
        QTest::addRow("e-mail") << QString("account jan.kowalski@example.org added") << QString("account <e-mail> added");
        QTest::addRow("ip") << QString("connected to 192.168.1.20 now") << QString("connected to <ip> now");
        QTest::addRow("mac") << QString("adapter aa:bb:cc:dd:ee:ff up") << QString("adapter <mac> up");
        // What stays: the bug is found by it.
        QTest::addRow("qml file") << QString("file:///C:/Qt/qml/Popover.qml:12: TypeError")
                                  << QString("file:///C:/Qt/qml/Popover.qml:12: TypeError");
        QTest::addRow("loopback") << QString("listening on 127.0.0.1") << QString("listening on 127.0.0.1");
        QTest::addRow("versions") << QString("Qt 6.8.3 on 10.0.26100.1") << QString("Qt 6.8.3 on 10.0.26100.1");
        QTest::addRow("keyboard") << QString("keyboard: pl") << QString("keyboard: pl");
        QTest::addRow("secret's name only") << QString("ushellnt.secrets: apikey of ushellnt.aiusage set")
                                            << QString("ushellnt.secrets: apikey of ushellnt.aiusage set");
        QTest::addRow("authentication") << QString("failed authentication: late answer")
                                        << QString("failed authentication: late answer");
        QTest::addRow("hotkey") << QString("ushellnt.hotkey: not listening for Ctrl+Alt+F11")
                                << QString("ushellnt.hotkey: not listening for Ctrl+Alt+F11");
    }
    void cleans()
    {
        QFETCH(QString, in);
        QFETCH(QString, out);
        QCOMPARE(LogRedact::text(in, windows()), out);
        // A report cleans lines cleaned when they were logged: no change.
        QCOMPARE(LogRedact::text(out, windows()), out);
    }

    void linuxHome()
    {
        LogRedact::Context c;
        c.homes = {QString("/home/anna")};
        c.user = QString("anna");
        QCOMPARE(LogRedact::text(QString("state in /home/anna/.local/share/uShellNT"), c),
                 QString("state in %USERPROFILE%/.local/share/uShellNT"));
        QCOMPARE(LogRedact::text(QString("anna's rosanna"), c), QString("<user>'s rosanna"));
    }

    // Too short a name, or none: nothing replaced by it.
    void noNames()
    {
        LogRedact::Context c;
        c.user = QString("al");
        QCOMPARE(LogRedact::text(QString("al is here"), c), QString("al is here"));
    }

    void longLinesAreCut()
    {
        const QString line(LogRedact::kLineMax + 500, QChar('x'));
        const QString cut = LogRedact::capped(line);
        QVERIFY(cut.startsWith(QString(LogRedact::kLineMax, QChar('x'))));
        QVERIFY(cut.endsWith(QString("(cut: 500 characters)")));
        QCOMPARE(LogRedact::capped(QString("short")), QString("short"));
    }

    // This computer's own names, as the shell uses them.
    void thisComputer()
    {
        const LogRedact::Context &c = LogRedact::current();
        for (const QString &home : c.homes)
            QVERIFY2(!LogRedact::text(home + QString("/Documents/a.txt")).contains(home, Qt::CaseInsensitive), qPrintable(home));
    }
};

QTEST_GUILESS_MAIN(TestLogRedact)
#include "tst_logredact.moc"
