// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// This machine at a glance (machine/1.2): the real machine provider in its
// own process reading a made-up system (USHELLNT_MACHINE_ROOT in front of
// /proc, /sys, /etc and /run) and made-up values (USHELLNT_MACHINE_FAKE),
// and the "This machine" widget in a dock.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTest>

#ifndef Q_OS_WIN
#  include <utmp.h>
#  include <cstring>
#endif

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

class TestMachine : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    const qint64 m_logon = QDateTime(QDate(2026, 12, 11), QTime(8, 15)).toMSecsSinceEpoch();

    QString root() const { return m_dir.filePath("root"); }
    // A file of the made-up system, its folders made as needed.
    void put(const QString &path, const QByteArray &content)
    {
        const QString full = root() + path;
        QVERIFY(QDir().mkpath(QFileInfo(full).absolutePath()));
        QFile f(full);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(content);
    }
#ifndef Q_OS_WIN
    // wtmp records: type, terminal, user, host, when (ms).
    struct Record { short type; const char *line; QByteArray user; const char *host; qint64 at; };
    void putWtmp(const QList<Record> &records)
    {
        QByteArray data;
        for (const Record &r : records) {
            struct utmp u;
            memset(&u, 0, sizeof u);
            u.ut_type = r.type;
            strncpy(u.ut_line, r.line, sizeof u.ut_line - 1);
            strncpy(u.ut_user, r.user.constData(), sizeof u.ut_user - 1);
            strncpy(u.ut_host, r.host, sizeof u.ut_host - 1);
            u.ut_tv.tv_sec = decltype(u.ut_tv.tv_sec)(r.at / 1000);
            data.append(reinterpret_cast<const char *>(&u), sizeof u);
        }
        put("/var/log/wtmp", data);
    }
#endif
    void setFake(const QJsonObject &o)
    {
        QFile f(m_dir.filePath("machine.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(o).toJson());
    }
    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    QQuickItem *named(const QString &name)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; });
    }
    QQuickItem *widget()
    {
        return find(left()->contentItem(), [](QQuickItem *i) { return i->property("summary").isValid(); });
    }
    QString summary() { return widget() ? widget()->property("summary").toString() : QString(); }
    // One "Label: value" line of the card, or "" without it.
    QString fact(const QString &label)
    {
        for (const QString &line : summary().split('\n'))
            if (line.startsWith(label + ": "))
                return line.mid(label.size() + 2);
        return {};
    }

private slots:
    void initTestCase()
    {
#ifdef Q_OS_WIN
        QSKIP("the made-up system is Linux's");
#endif
        // A logind session, a system behind it, and no made-up values yet
        // (the fake only makes the provider read every 300 ms).
        qputenv("XDG_SESSION_ID", "t1");
        qputenv("USHELLNT_MACHINE_ROOT", root().toLocal8Bit());
        qputenv("USHELLNT_MACHINE_FAKE", m_dir.filePath("machine.json").toLocal8Bit());
        setFake({});
        put("/etc/os-release", "NAME=\"Test\"\nPRETTY_NAME=\"Test Linux 1.0\"\n");
        put("/proc/stat", "cpu  1 2 3 4\nbtime 1765400000\n");
        put("/sys/class/dmi/id/sys_vendor", "LENOVO\n");
        put("/sys/class/dmi/id/product_name", "20NJ0011PB\n");
        put("/sys/class/dmi/id/product_version", "ThinkPad T495\n");
        put("/run/systemd/sessions/t1", "UID=1000\nUSER=ana\nREALTIME=" + QByteArray::number(m_logon * 1000)
                                            + "\nMONOTONIC=12345\n");
        // 192.168.2.1 by wlan0 (little-endian hex), a network of its own beside it.
        put("/proc/net/route",
            "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
            "wlan0\t00000000\t0102A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n"
            "wlan0\t0002A8C0\t00000000\t0001\t0\t0\t600\t00FFFFFF\t0\t0\t0\n");
        put("/proc/net/ipv6_route",
            "00000000000000000000000000000000 00 00000000000000000000000000000000 00 20010db8000000000000000000000001 "
            "00000400 00000001 00000000 00000003 wlan0\n"
            "00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 "
            "ffffffff 00000001 00000000 00200200 lo\n");
        // systemd-resolved: its stub in resolv.conf, the real servers behind it.
        put("/etc/resolv.conf", "# stub\nnameserver 127.0.0.53\noptions edns0 trust-ad\n");
        put("/run/systemd/resolve/resolv.conf", "nameserver 192.168.2.1\nnameserver 2001:db8::53\n");
        // Debian's reboot-required with its packages, and the running kernel's modules gone.
        put("/run/reboot-required", "*** System restart required ***\n");
        put("/run/reboot-required.pkgs", "linux-image-6.12\nsystemd\nlinux-image-6.12\n");
        QVERIFY(QDir().mkpath(root() + "/usr/lib/modules/0.0.0-other"));
#ifndef Q_OS_WIN
        // Sign-ins: a console three days ago, SSH from 10.0.0.5 yesterday, a
        // terminal window an hour ago (not a sign-in), someone else, and this one.
        const QByteArray me = qgetenv("USER");
        const qint64 day = 24 * 3600000LL;
        putWtmp({{USER_PROCESS, "tty1", me, "", m_logon - 3 * day},
                 {USER_PROCESS, "pts/3", me, "10.0.0.5", m_logon - day},
                 {DEAD_PROCESS, "pts/3", "", "", m_logon - day + 600000},
                 {USER_PROCESS, "pts/0", me, ":0", m_logon - 3600000},
                 {USER_PROCESS, "tty3", "someone", "", m_logon - 1800000},
                 {USER_PROCESS, "tty2", me, "", m_logon + 2000}});
#endif

        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.machine\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY_WITH_TIMEOUT(widget() && !summary().isEmpty(), TestTime::ms(10000));
    }
    void cleanupTestCase()
    {
        delete m_host;
        qunsetenv("XDG_SESSION_ID");
        qunsetenv("USHELLNT_MACHINE_ROOT");
        qunsetenv("USHELLNT_MACHINE_FAKE");
    }

    // What the provider reads from the system, on the card.
    void readsTheSystem()
    {
        QTRY_COMPARE(fact("Model"), QString("LENOVO ThinkPad T495"));
        QCOMPARE(fact("System"), QString("Test Linux 1.0 (%1)").arg(QSysInfo::kernelVersion()));
        QCOMPARE(fact("Gateways"), QString("192.168.2.1, 2001:db8::1"));
        QCOMPARE(fact("DNS"), QString("192.168.2.1, 2001:db8::53"));
        QVERIFY2(fact("Signed in").contains(QLocale().toString(QTime(8, 15), QLocale::ShortFormat)),
                 qPrintable(summary()));
        QVERIFY2(fact("Up for").contains("since"), qPrintable(summary()));
        // Why, then that it waits: the last two lines.
        QVERIFY2(summary().endsWith("Restart for: Packages: linux-image-6.12, systemd, Kernel updated\n"
                                    "Restart: waiting - an update needs it"),
                 qPrintable(summary()));
        QVERIFY(named("rebootDot")->isVisible());
        QVERIFY(widget()->property("tip").toString().endsWith(
            "A restart is waiting: Packages: linux-image-6.12, systemd, Kernel updated"));
    }

    // The sign-in before this one: yesterday's SSH, not the terminal
    // window, not someone else's, not this one.
    void lastSignIn()
    {
#ifndef Q_OS_WIN
        const QString at = QLocale().toString(QDateTime::fromMSecsSinceEpoch(m_logon - 24 * 3600000LL).time(),
                                              QLocale::ShortFormat);
        QTRY_VERIFY2(fact("Last sign-in").endsWith("  from 10.0.0.5"), qPrintable(summary()));
        QVERIFY2(fact("Last sign-in").contains(at), qPrintable(summary()));
        QVERIFY(fact("Last sign-in") != fact("Signed in")); // the day before
        // Only this sign-in on record: no row.
        putWtmp({{USER_PROCESS, "tty2", qgetenv("USER"), "", m_logon}});
        QTRY_VERIFY2(fact("Last sign-in").isEmpty(), qPrintable(summary()));
        // A console sign-in before it says the terminal.
        putWtmp({{USER_PROCESS, "tty1", qgetenv("USER"), "", m_logon - 7200000},
                 {USER_PROCESS, "tty2", qgetenv("USER"), "", m_logon}});
        QTRY_VERIFY2(fact("Last sign-in").endsWith("  from tty1"), qPrintable(summary()));
        // Made up (as on Windows, where only the time is known).
        setFake({{"lastLogonTime", double(m_logon - 3600000)}, {"lastLogonFrom", ""}});
        QTRY_VERIFY2(!fact("Last sign-in").contains("from"), qPrintable(summary()));
        QVERIFY(!fact("Last sign-in").isEmpty());
        setFake({});
#endif
    }

    // The restart done: no dot, no reasons; one gateway says "Gateway".
    void restartDoneAndOneGateway()
    {
        QVERIFY(QFile::remove(root() + "/run/reboot-required"));
        QVERIFY(QDir(root() + "/usr/lib/modules").removeRecursively());
        put("/proc/net/ipv6_route", "");
        QTRY_VERIFY(!named("rebootDot")->isVisible());
        QVERIFY(fact("Restart").isEmpty());
        QVERIFY(fact("Restart for").isEmpty());
        QTRY_COMPARE(fact("Gateway"), QString("192.168.2.1"));
        QVERIFY(fact("Gateways").isEmpty());
        // Without systemd-resolved: the servers in resolv.conf as they are.
        put("/etc/resolv.conf", "nameserver 1.1.1.1\nnameserver 9.9.9.9\n");
        QTRY_COMPARE(fact("DNS"), QString("1.1.1.1, 9.9.9.9"));
    }

    // The firmware's placeholders are no model; a maker alone is.
    void modelPlaceholders()
    {
        put("/sys/class/dmi/id/sys_vendor", "To Be Filled By O.E.M.\n");
        put("/sys/class/dmi/id/product_name", "To Be Filled By O.E.M.\n");
        QTRY_VERIFY(fact("Model").isEmpty());
        put("/sys/class/dmi/id/sys_vendor", "QEMU\n");
        put("/sys/class/dmi/id/product_name", "QEMU Standard PC (Q35 + ICH9, 2009)\n");
        put("/sys/class/dmi/id/product_version", "pc-q35-9.0\n");
        QTRY_COMPARE(fact("Model"), QString("QEMU Standard PC (Q35 + ICH9, 2009)")); // the maker said once
    }

    // Made-up values win, the reasons with the restart they explain.
    void fakeValues()
    {
        setFake({{"model", "Contoso Book 3"}, {"gateways", QJsonArray{"10.0.0.1"}},
                 {"rebootReasons", QJsonArray{"Windows Update", "Component servicing"}}});
        QTRY_COMPARE(fact("Model"), QString("Contoso Book 3"));
        QCOMPARE(fact("Gateway"), QString("10.0.0.1"));
        QTRY_COMPARE(fact("Restart for"), QString("Windows Update, Component servicing")); // the restart follows
        QVERIFY(named("rebootDot")->isVisible());

        // A made-up restart without reasons: none of the system's are shown.
        QVERIFY(QFile::remove(root() + "/run/reboot-required.pkgs"));
        put("/run/reboot-required", "");
        setFake({{"rebootPending", true}});
        QTRY_VERIFY(fact("Restart for").isEmpty());
        QCOMPARE(fact("Restart"), QString("waiting - an update needs it"));
        setFake({{"rebootPending", false}});
        QTRY_VERIFY(!named("rebootDot")->isVisible());
        QVERIFY(fact("Restart").isEmpty());
        setFake({});
        QTRY_COMPARE(fact("Restart for"), QString("An update")); // reboot-required without its .pkgs
    }
};

QTEST_MAIN(TestMachine)
#include "tst_machine.moc"
