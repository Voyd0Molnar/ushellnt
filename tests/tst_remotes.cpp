// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Remote hosts (remotes/1) from a made-up home folder (USHELLNT_REMOTES_FAKE):
// the SSH config's hosts - not its patterns, with an included file - a
// Remote Desktop file saved as UTF-16, WSL distributions as `wsl -l -v`
// prints them, Docker containers, Hyper-V's machines as Get-VM's JSON;
// then in the command palette: typed, picked, the command that would run
// (a terminal with ssh; a stopped container started first; Remote Desktop
// with the file; a stopped machine started, then its window). Hyper-V
// answering with one machine, then refusing: none, nothing asked.

#include "host.h"
#include "panels.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJSValue>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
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
    return true;
}();

class TestRemotes : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString home() const { return m_dir.filePath("home"); }
    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    QObject *service()
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(qmlEngine(s->contentItem()), "remotes", 1) : nullptr;
        return proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    }
    // "ssh:build-box=pat@10.0.0.7:2222|" ... - every host as id=detail|state.
    QStringList hosts()
    {
        QStringList out;
        for (const QVariant &v : service()->property("hosts").toList()) {
            const QVariantMap h = v.toMap();
            out << QStringLiteral("%1=%2|%3").arg(h["id"].toString(), h["detail"].toString(), h["state"].toString());
        }
        return out;
    }
    QStringList opened()
    {
        QFile f(home() + "/opened.log");
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
    }
    static QQuickItem *find(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (test(in))
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = find(c, test))
                return found;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_REMOTES_FAKE", home().toLocal8Bit());
        write(home() + "/.ssh/config",
              "Include conf.d/*\n"
              "Host build-box\n  HostName 10.0.0.7\n  User pat\n  Port 2222\n\n"
              "Host *.internal !secret.internal\n  User admin\n\n"
              "Host pi pi4\n  HostName raspberrypi.local\n\n"
              "Match host foo\n  User nobody\n");
        write(home() + "/.ssh/conf.d/work", "Host jump\n    HostName = jump.example.org\n");
        // As Remote Desktop saves it: UTF-16 LE with its mark.
        const QString rdp = "screen mode id:i:2\r\nfull address:s:desk.example.org\r\n";
        write(home() + "/Documents/Office desk.rdp",
              QByteArray("\xff\xfe") + QByteArray(reinterpret_cast<const char *>(rdp.utf16()), rdp.size() * 2));
        write(home() + "/wsl.txt", "  NAME            STATE           VERSION\n* Ubuntu-24.04    Running         2\n  Debian          Stopped         2\n");
        write(home() + "/docker.txt", "postgres\trunning\tpostgres:17\nold-web\texited\tnginx:1.27\n");
        // As the provider's Get-VM line prints it: State as text.
        write(home() + "/hyperv.json",
              "[{\"Name\":\"Win11 test\",\"Id\":\"1f2e3d4c-0000-4000-8000-000000000001\",\"State\":\"Off\"},"
              "{\"Name\":\"Build agent\",\"Id\":\"1f2e3d4c-0000-4000-8000-000000000002\",\"State\":\"Running\"},"
              "{\"Name\":\"Lab DC\",\"Id\":\"1f2e3d4c-0000-4000-8000-000000000003\",\"State\":\"Saved\"},"
              "{\"Name\":\"no id\",\"Id\":\"\",\"State\":\"Off\"}]");

        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(service() && !service()->property("hosts").toList().isEmpty(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void found()
    {
        const QString rdpId = "rdp:" + QDir(home() + "/Documents").absoluteFilePath("Office desk.rdp");
        QCOMPARE(hosts(), (QStringList{
            "ssh:build-box=pat@10.0.0.7:2222|",
            "ssh:jump=jump.example.org|",
            "ssh:pi=raspberrypi.local|",
            "ssh:pi4=raspberrypi.local|",
            rdpId + "=desk.example.org|",
            "wsl:Debian=WSL 2|stopped",
            "wsl:Ubuntu-24.04=WSL 2|running",
            "docker:old-web=nginx:1.27|stopped",
            "docker:postgres=postgres:17|running",
            "hyperv:1f2e3d4c-0000-4000-8000-000000000002=Hyper-V|running",
            "hyperv:1f2e3d4c-0000-4000-8000-000000000003=Hyper-V|stopped",
            "hyperv:1f2e3d4c-0000-4000-8000-000000000001=Hyper-V|stopped",
        }));
    }

    // In the palette: typed, picked; what would run.
    void inThePalette()
    {
        const QString id = "ushellnt.panel.palette";
        auto open = [&] {
            QVERIFY(m_host->panels()->open(id));
            QTRY_VERIFY(m_host->panels()->window(id) && m_host->panels()->window(id)->rootObject());
        };
        auto palette = [&] { return m_host->panels()->window(id)->rootObject(); };
        auto type = [&](const QString &text) {
            QQuickItem *field = find(palette(), [](QQuickItem *i) { return i->objectName() == "query"; });
            QVERIFY(field);
            field->setProperty("text", text);
        };
        auto first = [&] {
            const QVariantList r = palette()->property("results").value<QJSValue>().toVariant().toList();
            if (r.isEmpty())
                return QString();
            const QVariantMap item = r.first().toMap().value("item").toMap();
            return item.value("kind").toString() + ": " + item.value("title").toString() + " - " + item.value("subtitle").toString();
        };
        auto enter = [&] { QMetaObject::invokeMethod(palette(), "run", Q_ARG(QVariant, 0)); };

        open();
        // Not just "build": the running "Build agent" matches as well as
        // build-box and a running remote ranks a point higher (Palette.qml,
        // boost), so it came first.
        type("build-box");
        QTRY_COMPARE(first(), QString("SSH: build-box - pat@10.0.0.7:2222"));
        enter();
        QTRY_COMPARE(opened().value(0), QString("terminal ssh -- build-box"));

        open();
        type("old-web");
        QTRY_COMPARE(first(), QString("Docker: old-web - nginx:1.27 · stopped"));
        enter();
        QTRY_COMPARE(opened().size(), 3);
        QCOMPARE(opened().at(1), QString("docker start old-web"));
        QCOMPARE(opened().at(2), QString("terminal docker exec -it old-web sh"));

        open();
        type("ubuntu");
        QTRY_COMPARE(first(), QString("WSL: Ubuntu-24.04 - WSL 2 · running"));
        enter();
        QTRY_COMPARE(opened().value(3), QString("terminal wsl.exe -d Ubuntu-24.04"));

        open();
        type("office desk");
        QTRY_COMPARE(first(), QString("Remote Desktop: Office desk - desk.example.org"));
        enter();
        QTRY_VERIFY(opened().value(4).contains("Office desk.rdp"));

        // A machine that is off: started, then its window.
        open();
        type("win11");
        QTRY_COMPARE(first(), QString("Hyper-V: Win11 test - Hyper-V · stopped"));
        enter();
        QTRY_COMPARE(opened().size(), 7);
        QCOMPARE(opened().at(5), QString("Start-VM 1f2e3d4c-0000-4000-8000-000000000001"));
        QCOMPARE(opened().at(6), QString("vmconnect.exe localhost -G 1f2e3d4c-0000-4000-8000-000000000001"));

        // A running one: only its window.
        open();
        type("build agent");
        QTRY_COMPARE(first(), QString("Hyper-V: Build agent - Hyper-V · running"));
        enter();
        QTRY_COMPARE(opened().size(), 8);
        QCOMPARE(opened().at(7), QString("vmconnect.exe localhost -G 1f2e3d4c-0000-4000-8000-000000000002"));
    }

    // Get-VM's single machine comes as one object, not a list; a user
    // Hyper-V refuses gets no machines (and no prompt).
    void hyperVAnswers()
    {
        auto machines = [&] {
            QStringList out;
            for (const QString &h : hosts())
                if (h.startsWith("hyperv:"))
                    out << h;
            return out;
        };
        write(home() + "/hyperv.json", "{\"Name\":\"Only one\",\"Id\":\"{1f2e3d4c-0000-4000-8000-000000000009}\",\"State\":\"Paused\"}");
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_COMPARE(machines(), QStringList{"hyperv:1f2e3d4c-0000-4000-8000-000000000009=Hyper-V|stopped"});

        write(home() + "/hyperv.json", "denied");
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(machines().isEmpty());
        QVERIFY(hosts().contains("ssh:jump=jump.example.org|")); // the rest stays
    }
};

QTEST_MAIN(TestRemotes)
#include "tst_remotes.moc"
