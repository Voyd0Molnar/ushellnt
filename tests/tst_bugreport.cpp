// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// "Report a problem": a running shell writes its report folder - versions,
// plugins, services, the layout without its secrets, the log, each bar.

#include "bugreport.h"
#include "host.h"
#include "notices.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestBugReport : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

private slots:
    void initTestCase()
    {
        BugReport::installLogBuffer();
        qputenv("USHELLNT_REPORT_DIR", m_dir.filePath("reports").toLocal8Bit());
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.sysmon\" }, "
                "{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"apiKey\": \"abc123\", \"city\": \"Warsaw\", "
                "\"accounts\": [ { \"token\": \"t0k3n\", \"name\": \"work\" } ] } } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    void secretsAreRemoved()
    {
        const QJsonObject in = QJsonDocument::fromJson(
            "{\"apiKey\": \"a\", \"city\": \"Warsaw\", \"nested\": {\"password\": \"p\", \"on\": true},\n"
                "                \"list\": [{\"token\": \"t\", \"name\": \"n\"}], \"keyboard\": \"pl\",\n"
                "                \"calendars\": [\"https://calendar.example.com/private/abc/basic.ics\", \"Work\"],\n"
                "                \"command\": \"notepad.exe C:\\\\notes.txt\"}").object();
        const QJsonObject out = BugReport::redacted(in);
        QCOMPARE(out["apiKey"].toString(), QString("<removed>"));
        QCOMPARE(out["city"].toString(), QString("Warsaw"));
        QCOMPARE(out["nested"].toObject()["password"].toString(), QString("<removed>"));
        QCOMPARE(out["nested"].toObject()["on"].toBool(), true);
        QCOMPARE(out["list"].toArray()[0].toObject()["token"].toString(), QString("<removed>"));
        QCOMPARE(out["list"].toArray()[0].toObject()["name"].toString(), QString("n"));
        QCOMPARE(out["keyboard"].toString(), QString("<removed>")); // "key" in a name: better too much than too little
        // A calendar's secret link is an address: marked too, the list's shape kept.
        QCOMPARE(out["calendars"].toArray()[0].toString(), QString("<removed>"));
        QCOMPARE(out["calendars"].toArray()[1].toString(), QString("Work"));
        // Commands and paths stay in a report: they may be the problem.
        QCOMPARE(out["command"].toString(), QString("notepad.exe C:\\notes.txt"));
    }

    // From QML, as the bar's menu does it.
    void reportFromTheShell()
    {
        QTest::qWait(300); // the bars draw
        qWarning("bug-report-test-marker");
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        Shell *shell = engine->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        const QString folder = shell->reportProblem();
        QVERIFY(!folder.isEmpty());
        QVERIFY(folder.startsWith(m_dir.filePath("reports")));
        const QDir dir(folder);
        for (const char *file : {"README.txt", "system.txt", "plugins.txt", "services.txt", "layout.json", "log.txt"})
            QVERIFY2(dir.exists(file), file);
        QVERIFY(read(dir.filePath("system.txt")).contains("µShellNT " USHELLNT_VERSION));
        QVERIFY(read(dir.filePath("system.txt")).contains("Screens: 2"));
        QVERIFY(read(dir.filePath("plugins.txt")).contains("ushellnt.widget.clock"));
        QVERIFY(read(dir.filePath("services.txt")).contains("sysstats"));
        const QByteArray layout = read(dir.filePath("layout.json"));
        QVERIFY(layout.contains("Warsaw"));
        QVERIFY(!layout.contains("abc123"));
        QVERIFY(!layout.contains("t0k3n"));
        QVERIFY(read(dir.filePath("log.txt")).contains("bug-report-test-marker"));
        QCOMPARE(dir.entryList({"bar-*.png"}).size(), 2); // a dock on each screen
    }

    // What the log must not hand on: a key in a service's answer, a
    // notification's text (someone's message, a document's name), the home
    // folder (the user's name).
    void reportLeavesPrivateThingsOut()
    {
        qWarning("aiusage answer: apiKey=sk-test-0123456789abcdefABCDEF");
        m_host->notices()->post(QString("Invoice 2026-12.pdf - from Anna"), QString("the secret meeting text"));
        const QString home = QDir::homePath();
        qInfo("opened %s", qPrintable(QDir::toNativeSeparators(home + QString("/Documents/private.txt"))));
        const QString folder = BugReport::create(m_dir.filePath("private-reports"));
        QVERIFY(!folder.isEmpty());
        const QByteArray log = read(QDir(folder).filePath("log.txt"));
        QVERIFY(!log.contains("sk-test-0123456789abcdefABCDEF"));
        QVERIFY(log.contains("apiKey=<removed>"));
        QVERIFY(!log.contains("Invoice 2026-12.pdf"));
        QVERIFY(!log.contains("secret meeting"));
        QVERIFY(log.contains("Documents"));
        if (home.size() >= 4) {
            QVERIFY(!log.contains(home.toUtf8()));
            QVERIFY(!log.contains(QDir::toNativeSeparators(home).toUtf8()));
            QVERIFY(log.contains("%USERPROFILE%"));
        }
        // And nothing of the home folder in the report's other text files.
        for (const char *file : {"system.txt", "plugins.txt", "services.txt", "layout.json"})
            if (home.size() >= 4)
                QVERIFY2(!read(QDir(folder).filePath(file)).contains(QDir::toNativeSeparators(home).toUtf8()), file);
    }

    // `ushellnt msg bug` answers with the folder; two in one second do not collide.
    void reportFromMsg()
    {
        bool ok = false;
        const QString first = m_host->command({"bug"}, &ok);
        QVERIFY(ok);
        const QString second = m_host->command({"bug"}, &ok);
        QVERIFY(ok);
        QVERIFY(first != second);
        QVERIFY(QDir(QDir::fromNativeSeparators(first)).exists("README.txt"));
        QVERIFY(QDir(QDir::fromNativeSeparators(second)).exists("README.txt"));
    }
};

QTEST_MAIN(TestBugReport)
#include "tst_bugreport.moc"
