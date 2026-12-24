// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// `ushellnt msg`'s channel as something else on the computer sees it: the
// socket only this user opens, a request too long or not a request at
// all, a client that says nothing, an unknown command, and a locked
// layout that stays locked whatever arrives through the pipe.

#include "control.h"
#include "host.h"
#include "testtime.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlEngineExtensionPlugin>
#include <QTemporaryDir>
#include <QThread>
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

// A standalone Control on a name of its own for one test, the suite's
// name back afterwards.
class OwnName
{
public:
    explicit OwnName(const QByteArray &suffix) : m_old(qgetenv("USHELLNT_CONTROL"))
    {
        qputenv("USHELLNT_CONTROL", m_old + "-" + suffix);
    }
    ~OwnName() { qputenv("USHELLNT_CONTROL", m_old); }

private:
    QByteArray m_old;
};

class TestControlChannel : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // One raw request; the answer line, empty when the shell hung up.
    // The client waits blocking (like `ushellnt msg`), so on a thread of
    // its own: the server answers on this one, whose events go on meanwhile
    // - blocking here, the shell could never answer.
    static QJsonObject raw(const QByteArray &bytes)
    {
        QJsonObject reply;
        QThread *client = QThread::create([&reply, bytes] {
            QLocalSocket socket;
            if (!Control::connectToShell(socket, TestTime::ms(3000))) {
                reply = QJsonObject{{"connected", false}};
                return;
            }
            socket.write(bytes);
            socket.flush();
            QByteArray line;
            while (!line.endsWith('\n')
                   && (socket.bytesAvailable() > 0 || socket.waitForReadyRead(TestTime::ms(10000))))
                line += socket.readAll();
            reply = QJsonDocument::fromJson(line).object();
        });
        client->start();
        while (!client->wait(QDeadlineTimer(5)))
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        delete client;
        return reply;
    }
    static QJsonObject msg(const QStringList &args)
    {
        return raw(QJsonDocument(QJsonObject{{"args", QJsonArray::fromStringList(args)}}).toJson(QJsonDocument::Compact) + '\n');
    }

private slots:
    void initTestCase()
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // Locked from the start: nothing over the pipe may change it.
        f.write("{ \"locked\": true, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        QFile other(m_dir.filePath("other.json"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        other.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(msg({"ping"}).value("output").toString() == "pong", TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // The server's socket: this user only (on Windows a pipe whose access
    // list has no other user, no app container, nothing below medium).
    void socketIsThisUsersOnly()
    {
        QCOMPARE(Control::socketOptions(), QLocalServer::SocketOptions(QLocalServer::UserAccessOption));
        OwnName name("options");
        Control control([](const QStringList &, bool *ok) {
            *ok = true;
            return QString("pong");
        });
        QVERIFY(control.listening());
    }

    // Longer than kMaxRequest without a line end: dropped, the handler
    // never called, and the shell still answers the next one.
    void tooLongIsDropped()
    {
        OwnName name("long");
        int calls = 0;
        Control control([&calls](const QStringList &, bool *ok) {
            ++calls;
            *ok = true;
            return QString("pong");
        });
        QVERIFY(control.listening());
        QLocalSocket socket;
        QVERIFY(Control::connectToShell(socket, TestTime::ms(3000)));
        socket.write(QByteArray("{\"args\": [\"") + QByteArray(Control::kMaxRequest + 1024, 'a'));
        socket.flush();
        QTRY_VERIFY_WITH_TIMEOUT(socket.state() == QLocalSocket::UnconnectedState, TestTime::ms(5000));
        QCOMPARE(calls, 0);
        QTRY_COMPARE_WITH_TIMEOUT(control.clients(), 0, TestTime::ms(5000));
        // A line within the limit is answered.
        QCOMPARE(raw("{\"args\": [\"ping\"]}\n").value("output").toString(), QString("pong"));
        QCOMPARE(calls, 1);
    }

    // Not JSON, no "args", an argument that is not a string: refused
    // without reaching the handler.
    void notARequestIsRefused()
    {
        OwnName name("garbage");
        int calls = 0;
        Control control([&calls](const QStringList &, bool *ok) {
            ++calls;
            *ok = true;
            return QString("pong");
        });
        QVERIFY(control.listening());
        for (const QByteArray &bad : {QByteArray("not json\n"), QByteArray("{\"argv\": [\"ping\"]}\n"),
                                      QByteArray("{\"args\": [\"ping\", 7]}\n"), QByteArray("[\"ping\"]\n")}) {
            const QJsonObject reply = raw(bad);
            QVERIFY2(!reply.value("ok").toBool(), bad.constData());
            QVERIFY2(reply.value("output").toString().startsWith("not a request"), bad.constData());
        }
        QCOMPARE(calls, 0);
    }

    // A client that connects and says nothing is dropped after kIdleMs.
    void silentClientIsDropped()
    {
        OwnName name("silent");
        Control control([](const QStringList &, bool *ok) {
            *ok = true;
            return QString("pong");
        });
        QVERIFY(control.listening());
        QLocalSocket socket;
        QVERIFY(Control::connectToShell(socket, TestTime::ms(3000)));
        QTRY_COMPARE_WITH_TIMEOUT(control.clients(), 1, TestTime::ms(3000));
        QTRY_VERIFY_WITH_TIMEOUT(socket.state() == QLocalSocket::UnconnectedState, Control::kIdleMs + TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(control.clients(), 0, TestTime::ms(5000));
    }

    // The log never shows a kiosk code (problem reports carry the log).
    void logHidesTheKioskCode()
    {
        QCOMPARE(Control::forLog({"kiosk", "off", "1234"}), QString("kiosk off <code>"));
        QCOMPARE(Control::forLog({"kiosk", "on", "1234", "app.one"}), QString("kiosk on <code> app.one"));
        QCOMPARE(Control::forLog({"kiosk", "limits"}), QString("kiosk limits"));
        QVERIFY(Control::forLog({QString(1000, 'x')}).size() < 310);
    }

    void unknownCommandIsRefused()
    {
        const QJsonObject reply = msg({"frobnicate", "now"});
        QVERIFY(!reply.value("ok").toBool());
        QVERIFY2(reply.value("output").toString().startsWith("unknown command \"frobnicate\""),
                 qPrintable(reply.value("output").toString()));
        QVERIFY(!msg({}).value("ok").toBool());
    }

    // The layout is locked: the pipe changes nothing in it.
    void lockedLayoutRefusesChanges()
    {
        QCOMPARE(msg({"layout"}).value("output").toString(), QString("locked"));
        const QString other = QDir::toNativeSeparators(m_dir.filePath("other.json"));
        const QList<QStringList> changes{{"layout", "import", other},
                                         {"layout", "import-yasb", other},
                                         {"preset", "save", "mine"},
                                         {"font", "ui", "theme"}};
        for (const QStringList &args : changes) {
            const QJsonObject reply = msg(args);
            QVERIFY2(!reply.value("ok").toBool(), qPrintable(args.join(' ')));
            QVERIFY2(reply.value("output").toString().contains("locked"), qPrintable(reply.value("output").toString()));
        }
        const QJsonObject edit = msg({"edit", "on"});
        QVERIFY(!edit.value("ok").toBool());
        // Says what keeps it off, and the way out.
        QVERIFY2(edit.value("output").toString().contains("layout unlock"), qPrintable(edit.value("output").toString()));
        // Still locked, and the layout file still says so.
        QCOMPARE(msg({"layout"}).value("output").toString(), QString("locked"));
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(f.readAll()).object().value("locked").toBool());
    }
};

QTEST_MAIN(TestControlChannel)
#include "tst_controlchannel.moc"
