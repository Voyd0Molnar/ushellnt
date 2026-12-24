// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// What is missing, the rest of it (ROADMAP 0.8, "First start"): besides
// Windows' privacy switches (tst_welcome), `msg missing` and the welcome's
// rows name
// - location a plugin asked for and Windows denies, whose button sends the
//   user to ms-settings:privacy-location (and never opens the real
//   Settings in a test: a QDesktopServices handler catches any attempt);
// - a key a plugin marks "required" that is not set, with its field in the
//   row - given there, the row goes; an optional key is not listed;
// - an address only a plugin the user turned off connects to (the plugin
//   list opens) and one only a plugin the administrator turned off does
//   (no button: only they can);
// - each plugin the administrator's policy turned off, once, and not again
//   as "not loaded";
// - nothing when everything is given.
// The About page says the way back to Windows' taskbar and where "Report a
// problem…" is, with the keys in effect.

#include "host.h"
#include "panels.h"
#include "shell.h"
#include "testtime.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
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
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
    return true;
}();

// Stands in for Windows' handler of ms-settings: - any call is a page that
// would have opened for real.
class Catcher : public QObject
{
    Q_OBJECT
public:
    QList<QUrl> opened;
public slots:
    void open(const QUrl &url) { opened << url; }
};

class TestWelcome2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    Catcher m_catcher;
    const QString m_id = QStringLiteral("ushellnt.panel.welcome");

    QString path(const QString &name) const { return m_dir.filePath(name); }
    static void write(const QString &file, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    static QByteArray widget(const char *id, const char *name, const QByteArray &extra)
    {
        return QByteArray("{ \"manifest\": 1, \"id\": \"") + id + "\", \"name\": \"" + name
               + "\", \"version\": \"0.1.0\", \"api\": \"^0.1\", \"license\": \"MPL-2.0\", \"kind\": \"widget\", "
                 "\"entry\": { \"qml\": \"W.qml\" }, \"widget\": { \"sizes\": [\"1x1\"] }, "
               + extra + " }";
    }
    void plugin(const char *id, const char *name, const QByteArray &extra)
    {
        write(path(QStringLiteral("extra/%1/plugin.json").arg(QLatin1String(id))), widget(id, name, extra));
        write(path(QStringLiteral("extra/%1/W.qml").arg(QLatin1String(id))), "import QtQuick\nItem {}\n");
    }
    void start()
    {
        delete m_host;
        Host::Options o;
        o.pluginRoots = {path("extra"), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QString msg(const QStringList &args)
    {
        bool done = false;
        return m_host->command(args, &done);
    }
    QQuickItem *panel() { return m_host->panels()->isOpen(m_id) ? m_host->panels()->window(m_id)->rootObject() : nullptr; }
    static QQuickItem *find(QQuickItem *in, const QString &name)
    {
        if (in->objectName() == name)
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    // Asks the net gate for `url` from the panel's engine: refused.
    void ask(const QString &url)
    {
        QNetworkReply *reply = qmlEngine(panel())->networkAccessManager()->get(QNetworkRequest(QUrl(url)));
        QTRY_VERIFY(reply->isFinished());
        QVERIFY(reply->error() != QNetworkReply::NoError);
        reply->deleteLater();
    }
    QVariantMap need(const QString &kind, const QString &detail = QString())
    {
        Shell shell;
        for (const QVariant &v : shell.permissionNeeds()) {
            const QVariantMap n = v.toMap();
            if (n.value("kind").toString() == kind && (detail.isEmpty() || n.value("detail").toString() == detail))
                return n;
        }
        return {};
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", path("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", path("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", path("machine").toLocal8Bit());
        qputenv("USHELLNT_SECRETS_FAKE", path("secrets.json").toLocal8Bit());
        write(path("secrets.json"), "{}");
        qputenv("USHELLNT_POLICY_FILE", path("policy.json").toLocal8Bit());
        write(path("policy.json"), "{ \"machine\": { \"disablePlugins\": [\"test.adminoff\"] } }");
        // Windows' location switch: off for this user.
        qputenv("USHELLNT_PERMISSIONS_FAKE", "location=off-user");
        QDesktopServices::setUrlHandler("ms-settings", &m_catcher, "open");

        plugin("test.locate", "Where", "\"permissions\": { \"system\": [\"location\"] }");
        plugin("test.token", "Token user",
               "\"permissions\": { \"secrets\": true }, \"settings\": { "
               "\"apiToken\": { \"type\": \"secret\", \"title\": \"API token\", \"required\": true, \"scope\": \"plugin\" }, "
               "\"extraKey\": { \"type\": \"secret\", \"title\": \"Optional key\", \"scope\": \"plugin\" } }");
        plugin("test.offhost", "Turned off", "\"permissions\": { \"network\": [\"api.offhost.example\"] }");
        plugin("test.adminoff", "Admin off", "\"permissions\": { \"network\": [\"*.adminoff.example\"] }");
        write(path("layout.json"),
              "{ \"theme\": \"ushellnt.theme.liquid\", \"disabledPlugins\": [\"test.offhost\"], "
              "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        start();
    }
    void cleanupTestCase()
    {
        QDesktopServices::unsetUrlHandler("ms-settings");
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_PERMISSIONS_FAKE");
    }

    // Location denied: in `msg missing`, and a row whose button names
    // ms-settings:privacy-location - the real Settings never opens.
    void locationDenied()
    {
        const QVariantMap n = need("location");
        // Plugins that come with the shell may ask for location too (on
        // Windows the network provider does, for the Wi-Fi networks' names).
        const QStringList plugins = n.value("plugins").toStringList();
        QVERIFY2(plugins.contains("test.locate"), qPrintable(plugins.join(", ")));
        QVERIFY2(n.value("names").toStringList().contains("Where"), qPrintable(n.value("names").toStringList().join(", ")));
        QCOMPARE(n.value("names").toStringList().size(), plugins.size());
        QCOMPARE(n.value("ok").toBool(), false);
        QCOMPARE(n.value("settings").toString(), QString("ms-settings:privacy-location"));
        const QString missing = msg({"missing"});
        static const QRegularExpression locationLine(
            QStringLiteral(R"(permission: location for [^\n]*\btest\.locate\b[^\n]* is off for you \(Settings: ms-settings:privacy-location\))"));
        QVERIFY2(missing.contains(locationLine), qPrintable(missing));

        msg({"welcome", "missing"});
        QTRY_VERIFY(panel());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(panel(), "need:location")));
        QVERIFY(find(row, "needText")->property("text").toString().contains("Where"));
        QQuickItem *open = find(row, "openSettings");
        QVERIFY(open && open->isVisible());
        QVERIFY(!find(row, "openPanel")->isVisible());
        QVERIFY(!find(row, "giveKey")->isVisible());
        QMetaObject::invokeMethod(open, "clicked");
        QCOMPARE(Shell::lastSettingsPage(), QString("ms-settings:privacy-location"));
        QVERIFY(m_catcher.opened.isEmpty());
    }

    // A required key not set: listed with its field; given in the row, the
    // row goes and `msg missing` no longer names it. The optional key is
    // never listed.
    void requiredKey()
    {
        const QVariantMap n = need("secret", "apiToken");
        QCOMPARE(n.value("state").toString(), QString("not-set"));
        QCOMPARE(n.value("title").toString(), QString("API token"));
        QCOMPARE(n.value("open").toString(), QString("secrets:test.token"));
        QVERIFY(need("secret", "extraKey").isEmpty());
        QVERIFY(msg({"missing"}).contains("secret: test.token needs \"API token\" (apiToken), which is not set"));

        QVERIFY(panel());
        QMetaObject::invokeMethod(panel(), "refresh");
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(panel(), "need:secret:apiToken")));
        QVERIFY(find(row, "needText")->property("text").toString().contains("API token"));
        QVERIFY(!find(row, "openSettings")->isVisible());
        QQuickItem *give = find(row, "giveKey");
        QVERIFY(give && give->isVisible());
        QQuickItem *form = find(row, "keyForm");
        QVERIFY(!form->isVisible());
        QMetaObject::invokeMethod(give, "clicked");
        QTRY_VERIFY(form->isVisible());
        QCOMPARE(form->property("plugin").toString(), QString("test.token"));
        // A JavaScript function: QVariant in and out.
        QVariant saved;
        QVERIFY(QMetaObject::invokeMethod(form, "save", Q_RETURN_ARG(QVariant, saved), Q_ARG(QVariant, QVariant(QString("apiToken"))),
                                          Q_ARG(QVariant, QVariant(QString("tok-123456")))));
        QVERIFY(saved.toBool());
        QTRY_VERIFY(!find(panel(), "need:secret:apiToken"));
        QCOMPARE(need("secret", "apiToken").value("ok").toBool(), true);
        QVERIFY(!msg({"missing"}).contains("secret: "));
        // The value is never in what is shown.
        QVERIFY(!msg({"missing"}).contains("tok-123456"));
    }

    // An address only a plugin the user turned off names: said so, with the
    // plugin list; one only the administrator's plugin names: no button.
    void hostsOfTurnedOffPlugins()
    {
        QVERIFY(panel());
        ask("https://api.offhost.example/v1");
        ask("https://eu.adminoff.example/v1");
        ask("https://nobody.example.net/x");

        const QVariantMap mine = need("network", "api.offhost.example");
        QCOMPARE(mine.value("state").toString(), QString("plugin-off"));
        QCOMPARE(mine.value("plugins").toStringList(), QStringList{"test.offhost"});
        QCOMPARE(mine.value("open").toString(), QString("panel:ushellnt.panel.plugins"));
        const QVariantMap theirs = need("network", "eu.adminoff.example");
        QCOMPARE(theirs.value("state").toString(), QString("off-policy"));
        QCOMPARE(theirs.value("plugins").toStringList(), QStringList{"test.adminoff"});
        QVERIFY(theirs.value("open").toString().isEmpty());
        QCOMPARE(need("network", "nobody.example.net").value("state").toString(), QString("blocked"));

        const QString missing = msg({"missing"});
        QVERIFY2(missing.contains("network: api.offhost.example was refused - only test.offhost connects to it, and it is turned off"),
                 qPrintable(missing));
        QVERIFY(missing.contains("network: eu.adminoff.example was refused - only test.adminoff connects to it, turned off by the administrator's policy"));
        QVERIFY(missing.contains("network: nobody.example.net was refused - no plugin's manifest names it"));
        // The user's own choice is not "not loaded".
        QVERIFY(!missing.contains("plugin test.offhost not loaded"));

        QMetaObject::invokeMethod(panel(), "refresh");
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(panel(), "need:network:api.offhost.example")));
        QVERIFY(find(row, "needText")->property("text").toString().contains("Turned off"));
        QQuickItem *list = find(row, "openPanel");
        QVERIFY(list && list->isVisible());
        QMetaObject::invokeMethod(list, "clicked");
        QTRY_VERIFY(m_host->panels()->isOpen("ushellnt.panel.plugins"));
        m_host->panels()->close("ushellnt.panel.plugins");
        QQuickItem *admin = find(panel(), "need:network:eu.adminoff.example");
        QVERIFY(admin);
        QVERIFY(!find(admin, "openPanel")->isVisible());
        QVERIFY(!find(admin, "openSettings")->isVisible());
    }

    // The administrator's plugin: one "policy:" line and row, no button, not
    // also a "not loaded" line.
    void turnedOffByPolicy()
    {
        const QVariantMap n = need("policy", "test.adminoff");
        QCOMPARE(n.value("state").toString(), QString("off-policy"));
        QCOMPARE(n.value("names").toStringList(), QStringList{"Admin off"});
        const QString missing = msg({"missing"});
        QCOMPARE(missing.count("policy: test.adminoff is turned off by the administrator's policy"), 1);
        QVERIFY(!missing.contains("plugin test.adminoff not loaded"));
        QVERIFY(panel()); // opened by locationDenied
        QMetaObject::invokeMethod(panel(), "refresh");
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(panel(), "need:policy:test.adminoff")));
        QVERIFY(find(row, "needText")->property("text").toString().contains("organisation"));
        QVERIFY(!find(row, "openPanel")->isVisible());
        QVERIFY(!find(row, "openSettings")->isVisible());
        QVERIFY(!find(row, "giveKey")->isVisible());
        // The text below the rows does not repeat them.
        const QString text = panel()->property("missingText").toString();
        QVERIFY(!text.contains("policy: ") && !text.contains("secret: ") && !text.contains("network: "));
    }

    // About: the way back and where to report, with the keys now.
    void aboutSaysTheWayBack()
    {
        msg({"welcome", "about"});
        QTRY_VERIFY(panel() && find(panel(), "wayBack"));
        const QString back = find(panel(), "wayBack")->property("text").toString();
        QVERIFY2(back.contains("ushellnt restore-taskbar") && back.contains(msg({"shortcut", "controlCenter"})), qPrintable(back));
        const QString report = find(panel(), "reportWhere")->property("text").toString();
        QVERIFY2(report.contains("Report a problem") && report.contains(msg({"shortcut", "bugReport"})), qPrintable(report));
    }

    // Everything given: no location row, no key row; with no plugin turned
    // off and nothing refused in a fresh run, `msg missing` lists nothing of
    // these kinds. (The refused hosts are this run's: a new host keeps them,
    // so only the kinds are checked.)
    void nothingWhenEverythingIsGiven()
    {
        qputenv("USHELLNT_PERMISSIONS_FAKE", "location=allowed,notifications=allowed");
        write(path("policy.json"), "{}");
        write(path("layout.json"),
              "{ \"theme\": \"ushellnt.theme.liquid\", "
              "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        start();
        const QString missing = msg({"missing"});
        QVERIFY2(!missing.contains("permission: ") && !missing.contains("secret: ") && !missing.contains("policy: "), qPrintable(missing));
        Shell shell;
        for (const QVariant &v : shell.permissionNeeds()) {
            const QVariantMap n = v.toMap();
            if (n.value("kind") != "network")
                QVERIFY2(n.value("ok").toBool(), qPrintable(n.value("kind").toString()));
        }
        QVERIFY(m_catcher.opened.isEmpty());
    }
};

QTEST_MAIN(TestWelcome2)
#include "tst_welcome2.moc"
