// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Where my day went (timeuse/1 and its widget) on a running shell, the app
// in front made up (USHELLNT_TIMEUSE_FAKE): off at first - nothing counted,
// nothing kept, "Off" on the bar; on - the app in front counted, not while
// idle; the day's file; the last seven days with an older day in them; a
// day older than 30 deleted; kept over a restart; forget; off again.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDate>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TIMEUSE_TICK_MS", "50");
    return true;
}();

class TestTimeUse : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString dataDir() const { return m_dir.filePath("state/timeuse"); }
    QString dayFile(const QDate &d) const { return dataDir() + "/" + d.toString(Qt::ISODate) + ".json"; }
    void front(const QByteArray &line)
    {
        QFile f(m_dir.filePath("front.txt"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(line);
    }
    static void writeJson(const QString &path, const QJsonObject &o)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(o).toJson());
    }
    void start()
    {
        delete m_host;
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.timeuse\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        // A cold start in the Windows VM can take long; if it never comes, say which.
        for (QDeadlineTimer cold(60000); !m_host->services()->allAvailable() && !cold.hasExpired();)
            QTest::qWait(50);
        QVERIFY2(m_host->services()->allAvailable(), qPrintable(m_host->services()->status().join('\n')));
        QTRY_VERIFY(service());
    }
    QObject *service()
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(qmlEngine(s->contentItem()), "timeuse", 1) : nullptr;
        QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
        return r && r->property("day").toString() != "" ? r : nullptr;
    }
    static QQuickItem *findItem(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (test(in))
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = findItem(c, test))
                return found;
        return nullptr;
    }
    QString label()
    {
        QQuickItem *l = findItem(m_host->surfaces().value(0)->contentItem(), [](QQuickItem *i) { return i->objectName() == "timeuseLabel"; });
        return l ? l->property("text").toString() : "(no label)";
    }
    int secondsOf(const QString &appId)
    {
        for (const QVariant &v : service()->property("today").toList())
            if (v.toMap().value("appId").toString() == appId)
                return v.toMap().value("seconds").toInt();
        return 0;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_TIMEUSE_FAKE", m_dir.filePath("front.txt").toLocal8Bit());
        front("app.x\tEditor");
        // Three days ago: in the week. Forty days ago: deleted.
        writeJson(dayFile(QDate::currentDate().addDays(-3)), {{"app.y", QJsonObject{{"name", "Mail"}, {"seconds", 3600}}}});
        writeJson(dayFile(QDate::currentDate().addDays(-40)), {{"app.y", QJsonObject{{"name", "Mail"}, {"seconds", 60}}}});
        start();
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void offAtFirst()
    {
        QObject *s = service();
        QVERIFY(s->property("supported").toBool());
        QVERIFY(!s->property("enabled").toBool());
        QTest::qWait(300);
        QCOMPARE(s->property("today").toList().size(), 0);
        QVERIFY(!QFile::exists(dayFile(QDate::currentDate())));
        QTRY_COMPARE(label(), QString("Off"));
        QVERIFY(!QFile::exists(dayFile(QDate::currentDate().addDays(-40))));
        const QVariantList week = s->property("week").toList();
        QCOMPARE(week.size(), 7);
        QCOMPARE(week.last().toMap().value("day").toString(), QDate::currentDate().toString(Qt::ISODate));
        QCOMPARE(week.at(3).toMap().value("seconds").toInt(), 3600);
    }

    void countsTheAppInFront()
    {
        QMetaObject::invokeMethod(service(), "enable", Q_ARG(bool, true));
        QTRY_VERIFY(service()->property("enabled").toBool());
        QVERIFY(QFile::exists(dataDir() + "/enabled"));
        QTRY_VERIFY(secondsOf("app.x") >= 60);
        QTRY_VERIFY(label().endsWith("min"));
        QCOMPARE(service()->property("today").toList().first().toMap().value("appName").toString(), QString("Editor"));

        // Idle: not counted. Then another app.
        front("app.x\tEditor\t500");
        QTest::qWait(150);
        const int idleFrom = secondsOf("app.x");
        QTest::qWait(300);
        QCOMPARE(secondsOf("app.x"), idleFrom);
        front("app.z\tBrowser");
        QTRY_VERIFY(secondsOf("app.z") > 0);
        QCOMPARE(secondsOf("app.x"), idleFrom);

        // Kept in today's file.
        QTRY_VERIFY(QFile::exists(dayFile(QDate::currentDate())));
        QFile f(dayFile(QDate::currentDate()));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject kept = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(kept.value("app.x").toObject().value("name").toString(), QString("Editor"));
        QVERIFY(kept.value("app.x").toObject().value("seconds").toInt() >= idleFrom);
        front("");
    }

    void keptOverARestart()
    {
        QTest::qWait(100);
        const int before = secondsOf("app.x");
        QVERIFY(before > 0);
        start();
        QVERIFY(service()->property("enabled").toBool());
        QCOMPARE(secondsOf("app.x"), before);
    }

    void forgetAndOff()
    {
        QMetaObject::invokeMethod(service(), "forget");
        QTRY_COMPARE(service()->property("today").toList().size(), 0);
        QVERIFY(QDir(dataDir()).entryList({"*.json"}, QDir::Files).isEmpty());
        QMetaObject::invokeMethod(service(), "enable", Q_ARG(bool, false));
        QTRY_VERIFY(!service()->property("enabled").toBool());
        QVERIFY(!QFile::exists(dataDir() + "/enabled"));
        front("app.x\tEditor");
        QTest::qWait(300);
        QCOMPARE(service()->property("today").toList().size(), 0);
        QTRY_COMPARE(label(), QString("Off"));
    }
};

QTEST_MAIN(TestTimeUse)
#include "tst_timeuse.moc"
