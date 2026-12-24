// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Plugins held to their manifests (core/host/caller.h): made-up widgets on
// a dock, one asking for "launch", "processes", "secrets" and "windows",
// one for "windows" alone, one asking for nothing. The core knows which one calls from the code on
// the stack, not from anything they pass: the quiet one cannot open a link,
// start a program or a job, nor touch the other's secret - not even by
// calling the other's functions. Links are only recorded
// (USHELLNT_LAUNCH_FAKE): nothing is opened.

#include "caller.h"
#include "testtime.h"
#include "host.h"
#include "pluginindex.h"
#include "secretstore.h"
#include "secrets.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"

#include <QAbstractItemModel>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QSignalSpy>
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
    qputenv("USHELLNT_LAUNCH_FAKE", "1"); // never open anything, even outside ctest
    return true;
}();

class TestPermissions : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    const QString kAsks = QStringLiteral("org.example.asks");
    const QString kQuiet = QStringLiteral("org.example.quiet");
    const QString kManages = QStringLiteral("org.example.manages");
    const QString kOfficial = QStringLiteral("ushellnt.test.trusted");

    void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    // One probe widget: functions a test calls, each a privileged call made
    // from the plugin's own file.
    void probe(const QString &id, const QByteArray &permissions, const QByteArray &settings)
    {
        const QString dir = m_dir.filePath("plugins/" + id);
        write(dir + "/plugin.json",
              "{ \"manifest\": 1, \"id\": \"" + id.toUtf8() + "\", \"name\": \"Probe\", \"version\": \"1.0.0\", "
              "\"api\": \"^0.1\", \"license\": \"MIT\", \"kind\": \"widget\", \"entry\": { \"qml\": \"Probe.qml\" }, "
              "\"widget\": { \"sizes\": [\"1x1\"] }, \"permissions\": " + permissions + settings + " }");
        write(dir + "/Probe.qml",
              "import QtQuick\n"
              "import UShellNT\n"
              "Item {\n"
              "    id: root\n"
              "    objectName: \"probe:" + id.toUtf8() + "\"\n"
              "    implicitWidth: 16; implicitHeight: 16\n"
              "    property string refusal: \"\"\n"
              "    property QtObject fake: null\n"
              "    function command(args) { return Shell.command(args).ok }\n"
              "    function lock(on) { return Shell.setLayoutLocked(on) }\n"
              "    function launchApp(appId) { Services.get(\"windows\", 1).launch(appId); return true }\n"
              "    function windowCount() { const w = Services.get(\"windows\", 1); return w.windows ? w.windows.rowCount() : -1 }\n"
              "    function closeWindow(id) { Services.get(\"windows\", 1).close(id); return true }\n"
              "    function minimizeWindow(id) { Services.get(\"windows\", 1).minimize(id); return true }\n"
              "    function endWindow(id) { Services.get(\"windows\", 1).terminate(id); return true }\n"
              "    function activateWindow(id) { Services.get(\"windows\", 1).activate(id); return true }\n"
              "    function replicaHidden() {\n"
              "        const w = Services.get(\"windows\", 1)\n"
              "        return w.replica === undefined && w.gate === undefined && w.forwarder === undefined\n"
              "    }\n"
              "    function makeFake(url) {\n"
              "        fake = Qt.createQmlObject(\"import QtQml; import UShellNT; QtObject { \"\n"
              "            + \"function go() { return Shell.setLayoutLocked(true) } \"\n"
              "            + \"function link() { Qt.openUrlExternally('https://example.com/fake'); return true } }\", root, url)\n"
              "        return fake !== null\n"
              "    }\n"
              "    function files() { return Services.get(\"files\", 1) !== null }\n"
              "    function loadOutside(url) { const c = Qt.createComponent(url); return c.status === Component.Ready }\n"
              "    Command { id: cmd; onRefused: reason => refusal = reason }\n"
              "    function open(url) { Qt.openUrlExternally(url); return true }\n"
              "    function run() { return cmd.runScript(\"exit 0\") }\n"
              "    function job() { return Shell.startJob(\"probe\", { script: \"exit 0\" }) }\n"
              "    function may(p) { return Shell.may(p) }\n"
              "    function setSecret(id, key, value) { return Secrets.set(id, key, value) }\n"
              "    function forgetSecret(id, key) { return Secrets.forget(id, key) }\n"
              "    function fieldCount(id) { return Secrets.fields(id).length }\n"
              "    function through(other, url) { return other.open(url) }\n"
              // One of the core's own types, declared in the plugin's file:
              // driven from outside, only the core's frames are on the stack.
              "    property string formFor: \"\"\n"
              "    SecretsForm { objectName: \"form:" + id.toUtf8() + "\"; plugin: root.formFor; visible: false }\n"
              "}\n");
    }
    void start()
    {
        probe(kAsks, "{ \"launch\": true, \"processes\": true, \"secrets\": true, \"windows\": true }",
              ", \"settings\": { \"token\": { \"type\": \"secret\", \"title\": \"Token\" } }");
        probe(kQuiet, "{}", "");
        // Other apps' windows, but no programs: closes a window, ends no process.
        probe(kManages, "{ \"windows\": true }", "");
        // An id in ushellnt.* outside the user's plugin folder: one that comes
        // with the shell, for what is kept for the shell's own.
        probe(kOfficial, "{}", "");
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
              "[ { \"plugin\": \"org.example.asks\" }, { \"plugin\": \"org.example.quiet\" }, "
              "{ \"plugin\": \"org.example.manages\" }, { \"plugin\": \"ushellnt.test.trusted\" } ] } } ] }");
        Host::Options o;
        // The mock provider stands in for the system (the dock's volume): never the real one.
        o.pluginRoots = {m_dir.filePath("plugins"), TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY_WITH_TIMEOUT(item(kAsks) && item(kQuiet) && item(kManages) && item(kOfficial), TestTime::ms(20000));
    }
    Shell *shell()
    {
        Surface *s = m_host->surfaces().value(0);
        return s ? s->engine()->singletonInstance<Shell *>("UShellNT", "Shell") : nullptr;
    }
    // The apps the mock's windows/1 has a window of (a launch() of an id
    // that is not "mock:..." opens one).
    QStringList windowApps()
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(s->engine(), QStringLiteral("windows"), 1) : nullptr;
        QObject *replica = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
        auto *model = replica ? replica->property("windows").value<QAbstractItemModel *>() : nullptr;
        QStringList apps;
        if (!model)
            return apps;
        const int role = model->roleNames().key("appId", -1);
        for (int i = 0; i < model->rowCount(); ++i)
            apps.append(model->data(model->index(i, 0), role).toString());
        return apps;
    }
    // One role ("windowId", "state" ...) of every window the mock's
    // windows/1 has, in its order.
    QVariantList windowColumn(const QByteArray &roleName)
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(s->engine(), QStringLiteral("windows"), 1) : nullptr;
        QObject *replica = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
        auto *model = replica ? replica->property("windows").value<QAbstractItemModel *>() : nullptr;
        QVariantList column;
        if (!model)
            return column;
        const int role = model->roleNames().key(roleName, -1);
        for (int i = 0; i < model->rowCount(); ++i)
            column.append(model->data(model->index(i, 0), role));
        return column;
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    QQuickItem *item(const QString &id)
    {
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *found = find(s->contentItem(), "probe:" + id))
                return found;
        return nullptr;
    }
    // Calls a function of a probe's QML: its own code makes the call.
    QVariant call(const QString &id, const char *function, const QVariantList &args = {})
    {
        QQuickItem *probeItem = item(id);
        if (!probeItem)
            return {};
        QVariant result;
        bool ok = false;
        switch (args.size()) {
        case 0:
            ok = QMetaObject::invokeMethod(probeItem, function, Q_RETURN_ARG(QVariant, result));
            break;
        case 1:
            ok = QMetaObject::invokeMethod(probeItem, function, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, args.at(0)));
            break;
        case 2:
            ok = QMetaObject::invokeMethod(probeItem, function, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, args.at(0)),
                                           Q_ARG(QVariant, args.at(1)));
            break;
        default:
            ok = QMetaObject::invokeMethod(probeItem, function, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, args.at(0)),
                                           Q_ARG(QVariant, args.at(1)), Q_ARG(QVariant, args.at(2)));
        }
        return ok ? result : QVariant(QStringLiteral("not called"));
    }
    static QVariantList refused(const QString &id)
    {
        PluginIndex index;
        for (const QVariant &v : index.plugins()) {
            const QVariantMap p = v.toMap();
            if (p.value("id").toString() == id)
                return p.value("refused").toList();
        }
        return {};
    }
    static int refusedCount(const QString &id, const QString &kind)
    {
        for (const QVariant &v : refused(id))
            if (v.toMap().value("kind").toString() == kind)
                return v.toMap().value("count").toInt();
        return 0;
    }

private slots:
    void initTestCase()
    {
        // The secrets in a file of this test's own: never the user's
        // Credential Manager, whoever runs it.
        qputenv("USHELLNT_SECRETS_FAKE", m_dir.filePath("secrets.json").toLocal8Bit());
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // Without "launch" a link opens nothing; with it, it does (recorded).
    void launchNeedsItsPermission()
    {
        start();
        const qsizetype before = Caller::launched().size();
        QVERIFY(call(kQuiet, "open", {"https://example.com/quiet"}).toBool());
        QCOMPARE(Caller::launched().size(), before); // refused
        QVERIFY(call(kAsks, "open", {"https://example.com/asks"}).toBool());
        QCOMPARE(Caller::launched().size(), before + 1);
        QCOMPARE(Caller::launched().last(), QString("https://example.com/asks"));
        // Windows' privacy pages need nothing (the welcome's "What is missing").
        QVERIFY(call(kQuiet, "open", {"ms-settings:privacy-location"}).toBool());
        QCOMPARE(Caller::launched().last(), QString("ms-settings:privacy-location"));
        // Any other scheme the same: a mail link starts the mail app.
        const qsizetype settingsToo = Caller::launched().size();
        QVERIFY(call(kQuiet, "open", {"mailto:someone@example.com"}).toBool());
        QCOMPARE(Caller::launched().size(), settingsToo); // refused
        // Asked first.
        QCOMPARE(call(kQuiet, "may", {"launch"}).toBool(), false);
        QCOMPARE(call(kAsks, "may", {"launch"}).toBool(), true);
        QCOMPARE(call(kAsks, "may", {"files"}).toBool(), false);
        // The plugin index says what was refused.
        QVERIFY(refusedCount(kQuiet, "launch") >= 2);
        QCOMPARE(refusedCount(kAsks, "launch"), 0);
        // The dock holds both probes (through the core's WidgetSlot): it is
        // not their maker, and its lack of "launch" is not theirs.
        QCOMPARE(refusedCount("ushellnt.dock", "launch"), 0);
    }

    // Calling another plugin's function borrows none of its rights: both
    // are on the stack, and the quiet one has no "launch".
    void noBorrowedRights()
    {
        start();
        const qsizetype before = Caller::launched().size();
        QVariant ok;
        QVERIFY(QMetaObject::invokeMethod(item(kQuiet), "through", Q_RETURN_ARG(QVariant, ok),
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(item(kAsks))),
                                          Q_ARG(QVariant, QVariant("https://example.com/borrowed"))));
        QCOMPARE(Caller::launched().size(), before);
        // From C++ (the core itself) nothing is asked.
        QVERIFY(QDesktopServices::openUrl(QUrl("https://example.com/core")));
        QCOMPARE(Caller::launched().last(), QString("https://example.com/core"));
    }

    // Programs and jobs need "processes".
    void processesNeedItsPermission()
    {
        start();
        QCOMPARE(call(kQuiet, "run").toInt(), 0);
        QTRY_VERIFY(item(kQuiet)->property("refusal").toString().contains("processes"));
        QCOMPARE(call(kQuiet, "job").toInt(), 0);
        QVERIFY(refusedCount(kQuiet, "processes") >= 2);
        QVERIFY(call(kAsks, "run").toInt() > 0);
        QVERIFY(item(kAsks)->property("refusal").toString().isEmpty());
        QVERIFY(call(kAsks, "job").toInt() > 0);
        QCOMPARE(call(kAsks, "may", {"processes"}).toBool(), true);
    }

    // A plugin keeps, sees and takes out only its own secrets; the core may
    // for any (the settings page's form acts for the user).
    void secretsAreItsOwn()
    {
        start();
        QVERIFY(!call(kQuiet, "setSecret", {kAsks, "token", "from-the-quiet-one-1234"}).toBool());
        QVERIFY(Secrets::read(kAsks, "token").isEmpty());
        QCOMPARE(call(kQuiet, "fieldCount", {kAsks}).toInt(), 0);
        QVERIFY(refusedCount(kQuiet, "secrets") >= 1);

        QVERIFY(call(kAsks, "setSecret", {kAsks, "token", "its-own-token-5678"}).toBool());
        QCOMPARE(Secrets::read(kAsks, "token"), QString("its-own-token-5678"));
        QCOMPARE(call(kAsks, "fieldCount", {kAsks}).toInt(), 1);
        QVERIFY(!call(kQuiet, "forgetSecret", {kAsks, "token"}).toBool());
        QCOMPARE(Secrets::read(kAsks, "token"), QString("its-own-token-5678"));

        SecretStore store; // the core, from C++
        QVERIFY(store.forget(kAsks, "token"));
        QVERIFY(Secrets::read(kAsks, "token").isEmpty());
    }

    // A core type a plugin declares acts for that plugin: a SecretsForm in
    // the quiet probe's file, aimed at another plugin's secrets and called
    // with only the form's own code on the stack (as a binding or a timer
    // would run it), still may not touch them - who made the object counts,
    // not only the frames. In the asking probe's file, for its own: fine.
    void coreTypesActForWhoMadeThem()
    {
        start();
        QQuickItem *quietForm = find(item(kQuiet), "form:" + kQuiet);
        QQuickItem *asksForm = find(item(kAsks), "form:" + kAsks);
        QVERIFY(quietForm && asksForm);
        item(kQuiet)->setProperty("formFor", kAsks);
        QVariant ok;
        QVERIFY(QMetaObject::invokeMethod(quietForm, "save", Q_RETURN_ARG(QVariant, ok), Q_ARG(QVariant, QVariant("token")),
                                          Q_ARG(QVariant, QVariant("planted-by-the-quiet-one"))));
        QVERIFY(!ok.toBool());
        QVERIFY(Secrets::read(kAsks, "token").isEmpty());

        item(kAsks)->setProperty("formFor", kAsks);
        QVERIFY(QMetaObject::invokeMethod(asksForm, "save", Q_RETURN_ARG(QVariant, ok), Q_ARG(QVariant, QVariant("token")),
                                          Q_ARG(QVariant, QVariant("its-own-9012"))));
        QVERIFY(ok.toBool());
        QCOMPARE(Secrets::read(kAsks, "token"), QString("its-own-9012"));
        SecretStore().forget(kAsks, "token");
    }

    // Who the stack says: a probe's file is its plugin's; nothing from C++.
    void whoIsCalling()
    {
        start();
        QVERIFY(Caller::current().core()); // this test's C++
        QVERIFY(Caller::declares(kAsks, "launch"));
        QVERIFY(!Caller::declares(kQuiet, "launch"));
        QVERIFY(!Caller::declares("no.such.plugin", "launch"));
        QVERIFY(Caller::official(kOfficial));
        QVERIFY(Caller::official("ushellnt.dock"));
        QVERIFY(!Caller::official(kAsks));
        QVERIFY(Caller::trusted()); // C++
    }

    // Shell.command(): any plugin may run what only reads; the rest is the
    // shell's own - refused even with every permission, fine for a plugin
    // that comes with the shell.
    void commandsForEveryoneAndTheShell()
    {
        start();
        QVERIFY(call(kQuiet, "command", {QStringList{"schemes"}}).toBool());
        QVERIFY(call(kQuiet, "command", {QStringList{"keys", "tsv"}}).toBool());
        QVERIFY(call(kQuiet, "command", {QStringList{"mode"}}).toBool());
        QVERIFY(!call(kQuiet, "command", {QStringList{"layout", "lock"}}).toBool());
        QVERIFY(!call(kAsks, "command", {QStringList{"quit"}}).toBool());
        QVERIFY(!call(kAsks, "command", {QStringList{"mode", "cinema"}}).toBool());
        QVERIFY(!shell()->layoutLocked());
        QVERIFY(refusedCount(kQuiet, "shell") >= 1);
        QVERIFY(refusedCount(kAsks, "shell") >= 2);

        QVERIFY(call(kOfficial, "command", {QStringList{"layout", "lock"}}).toBool());
        QTRY_VERIFY(shell()->layoutLocked());
        QVERIFY(call(kOfficial, "command", {QStringList{"layout", "unlock"}}).toBool());
        QTRY_VERIFY(!shell()->layoutLocked());
        QCOMPARE(refusedCount(kOfficial, "shell"), 0);
    }

    // What docs/plugin-api.md calls internal (here: locking the layout) is
    // the core's and the official plugins' only.
    void internalIsTheShells()
    {
        start();
        QCOMPARE(call(kQuiet, "lock", {true}).toBool(), false);
        QCOMPARE(call(kAsks, "lock", {true}).toBool(), false);
        QVERIFY(!shell()->layoutLocked());
        QVERIFY(refusedCount(kQuiet, "internal") >= 1);
        QVERIFY(refusedCount(kAsks, "internal") >= 1);

        QCOMPARE(call(kOfficial, "lock", {true}).toBool(), true);
        QVERIFY(shell()->layoutLocked());
        QVERIFY(shell()->setLayoutLocked(false)); // C++: the core
        QVERIFY(!shell()->layoutLocked());
        QCOMPARE(refusedCount(kOfficial, "internal"), 0);
    }

    // Starting an app through the windows service needs "launch" like a
    // link does; the proxy hands out no replica to call past the check.
    void windowsLaunchNeedsLaunch()
    {
        start();
        // The replica whole first (VM run 19: three rows, none with its id
        // yet, and the launch never came back): a call made on a replica
        // that is not valid yet is dropped by Qt Remote Objects.
        QTRY_VERIFY_WITH_TIMEOUT(windowColumn("windowId").size() >= 3 && !windowColumn("windowId").contains(QVariant()),
                                 TestTime::ms(20000));
        QVERIFY(call(kQuiet, "replicaHidden").toBool());
        QVERIFY(call(kQuiet, "launchApp", {"org.example.app.quiet"}).toBool());
        QVERIFY(refusedCount(kQuiet, "launch") >= 1);
        QVERIFY(call(kAsks, "launchApp", {"org.example.app.asks"}).toBool());
        // Out to the provider's process and back, the new row's data fetched
        // lazily: as long as the other waits on the provider. On a failure,
        // what was there and who was refused (VM run 13 said neither).
        auto why = [this] {
            QStringList refusals;
            for (const QString &id : {kAsks, QString("ushellnt.dock")})
                refusals << id + ": " + QString::number(refusedCount(id, "launch"));
            // Each row whole: a row the replica has not fetched yet shows
            // as empty ids, a launch that never reached the mock as no
            // "new" row at all (run 15 cut the list short).
            QStringList rows;
            const QVariantList ids = windowColumn("windowId"), titles = windowColumn("title");
            for (int i = 0; i < ids.size(); ++i)
                rows << QString("%1 \"%2\" %3").arg(ids.at(i).toString(), titles.value(i).toString(),
                                                     windowApps().value(i));
            QStringList windows;
            for (const QString &line : m_host->services()->status())
                if (line.contains("windows/") || line.contains("test.mock"))
                    windows << line;
            return QString("%1 window rows: [%2]; launch refused - %3; %4")
                .arg(ids.size())
                .arg(rows.join(" | "), refusals.join(", "), windows.join("; "))
                .toUtf8();
        };
        QTRY_VERIFY2_WITH_TIMEOUT(windowApps().contains("org.example.app.asks"), why().constData(), TestTime::ms(20000));
        QVERIFY(!windowApps().contains("org.example.app.quiet"));
        QCOMPARE(refusedCount(kAsks, "launch"), 0);
    }

    // The names of the user's files (files/1): not even a handle without
    // "files" for the home folder - its answers are heard by all who hold it.
    void filesNeedTheHomeFolder()
    {
        start();
        QCOMPARE(call(kQuiet, "files").toBool(), false);
        QCOMPARE(refusedCount(kQuiet, "files"), 1);
        QCOMPARE(call(kAsks, "files").toBool(), false); // launch, processes ... are something else
        QCOMPARE(refusedCount(kAsks, "files"), 1);
    }

    // Any plugin reads the windows and brings one to the front; acting on
    // another app's window needs "windows", and ending its process needs
    // "processes" as well. The official apps widget asks for "windows"
    // (tst_apps and tst_thumbbuttons close, minimise and press buttons
    // through it).
    void windowsManageNeedsWindows()
    {
        start();
        // The replica's rows come over lazily: wait for their ids.
        QTRY_VERIFY(windowColumn("windowId").size() >= 3 && !windowColumn("windowId").contains(QVariant()));
        const QVariantList ids = windowColumn("windowId");

        // Reading and activating: anyone.
        QCOMPARE(call(kQuiet, "windowCount").toInt(), ids.size());
        QVERIFY(call(kQuiet, "activateWindow", {ids.at(0)}).toBool());
        QCOMPARE(refusedCount(kQuiet, "windows"), 0);

        // Without "windows": nothing happens to the window.
        QVERIFY(call(kQuiet, "closeWindow", {ids.at(0)}).toBool());
        QVERIFY(call(kQuiet, "minimizeWindow", {ids.at(0)}).toBool());
        QVERIFY(call(kQuiet, "endWindow", {ids.at(0)}).toBool());
        QVERIFY(refusedCount(kQuiet, "windows") >= 3);
        QCOMPARE(call(kQuiet, "may", {"windows"}).toBool(), false);

        // "windows" without "processes": ends no process, closes a window.
        QCOMPARE(call(kManages, "may", {"windows"}).toBool(), true);
        QVERIFY(call(kManages, "endWindow", {ids.at(1)}).toBool());
        QVERIFY(refusedCount(kManages, "processes") >= 1);
        QVERIFY(call(kManages, "closeWindow", {ids.at(2)}).toBool());
        // Calls reach the provider in order: once this one is through, any
        // refused one before it would have been too.
        QTRY_VERIFY(!windowColumn("windowId").contains(ids.at(2)));
        QVERIFY(windowColumn("windowId").contains(ids.at(0)));
        QVERIFY(windowColumn("windowId").contains(ids.at(1)));
        const qsizetype first = windowColumn("windowId").indexOf(ids.at(0));
        QCOMPARE(windowColumn("state").at(first).toInt(), 0); // activated, not minimised
        QCOMPARE(refusedCount(kManages, "windows"), 0);

        // Both: the process ends (the mock closes its window).
        QVERIFY(call(kAsks, "endWindow", {ids.at(1)}).toBool());
        QTRY_VERIFY(!windowColumn("windowId").contains(ids.at(1)));
        QVERIFY(windowColumn("windowId").contains(ids.at(0)));
        QCOMPARE(refusedCount(kAsks, "windows"), 0);
        QCOMPARE(refusedCount(kAsks, "processes"), 0);

        // The official apps widget asks for it in its manifest.
        QVERIFY(Caller::declares(QStringLiteral("ushellnt.widget.apps"), QStringLiteral("windows")));
    }

    // Code given a made-up address (Qt.createQmlObject) is no one's: not the
    // core's (qrc:), not a file's outside every plugin, not a service
    // proxy's - run later on its own, it may do nothing. Whether the engine
    // even builds it is its business: either way nothing happens.
    void madeUpAddressesAreNoOnes()
    {
        start();
        const QStringList addresses = {
            "qrc:/qt/qml/UShellNT/made-up.qml",
            QUrl::fromLocalFile(m_dir.filePath("nowhere/made-up.qml")).toString(),
            "file:///ushellnt/services/windows_1.qml",
            "data:text/plain,made-up",
        };
        for (const QString &address : addresses) {
            const bool made = call(kAsks, "makeFake", {address}).toBool();
            QObject *fake = item(kAsks)->property("fake").value<QObject *>();
            if (!made || !fake)
                continue; // refused before it was built
            // From C++, with nothing else on the stack: only the made-up code.
            const qsizetype before = Caller::launched().size();
            QVariant locked, linked;
            QVERIFY(QMetaObject::invokeMethod(fake, "go", Q_RETURN_ARG(QVariant, locked)));
            QVERIFY2(!locked.toBool(), qPrintable(address));
            QVERIFY(!shell()->layoutLocked());
            QVERIFY(QMetaObject::invokeMethod(fake, "link", Q_RETURN_ARG(QVariant, linked)));
            QVERIFY2(Caller::launched().size() == before, qPrintable(address));
        }
    }

    // Where code is from is compared in one spelling of its path: the
    // address the engine gives a file and a plugin's folder agree whatever
    // the separators, a trailing "/", or (on Windows) the case and a
    // "\\?\" prefix - and a folder whose name starts like another's is
    // not inside it.
    void pathsComparedInOnePlace()
    {
        QCOMPARE(Caller::localPath("file:///home/x/plugins/org.example.asks/Main.qml"),
                 QString("/home/x/plugins/org.example.asks/Main.qml"));
        QCOMPARE(Caller::localPath("file:///C:/Users/x/plugins/org.example.asks/Main.qml"),
                 QString("C:/Users/x/plugins/org.example.asks/Main.qml"));
        QCOMPARE(Caller::localPath("C:/Users/x/a.qml"), QString("C:/Users/x/a.qml"));
        QVERIFY(Caller::localPath("qrc:/qt/qml/UShellNT/qml/WidgetSlot.qml").isEmpty());
        QVERIFY(Caller::localPath(":/qt/qml/UShellNT/qml/WidgetSlot.qml").isEmpty());
        QVERIFY(Caller::localPath("https://example.com/Evil.qml").isEmpty());
        QVERIFY(Caller::localPath("data:text/plain,x").isEmpty());
        QVERIFY(Caller::localPath("inline").isEmpty());
        QVERIFY(Caller::localPath("eval code").isEmpty());
        QVERIFY(Caller::localPath(QString()).isEmpty());

        const QString folder = Caller::pathKey("/home/x/plugins/org.example.asks/");
        QCOMPARE(folder, Caller::pathKey("/home/x/plugins/org.example.asks"));
        QVERIFY(Caller::inFolder(Caller::pathKey("/home/x/plugins/org.example.asks/Main.qml"), folder));
        QVERIFY(Caller::inFolder(Caller::pathKey("/home/x/plugins/./org.example.asks/sub/../Main.qml"), folder));
        QVERIFY(Caller::inFolder(Caller::pathKey("/home/x/plugins/org.example.asks/deep/A.qml"), folder));
        // A sibling with a longer name, and the folder itself, are not in it.
        QVERIFY(!Caller::inFolder(Caller::pathKey("/home/x/plugins/org.example.asksmore/Main.qml"), folder));
        QVERIFY(!Caller::inFolder(folder, folder));
        QVERIFY(!Caller::inFolder(Caller::pathKey("/home/x/plugins/org.example.ask"), folder));
        QVERIFY(!Caller::inFolder(Caller::pathKey("/home/x/plugins/org.example.asks/Main.qml"), QString()));
        // The root holds everything under it.
        QVERIFY(Caller::inFolder(Caller::pathKey("/a.qml"), Caller::pathKey("/")));
#ifdef Q_OS_WIN
        const QString win = Caller::pathKey("C:\\Users\\X\\Plugins\\org.example.asks\\");
        QCOMPARE(win, QString("c:/users/x/plugins/org.example.asks"));
        QCOMPARE(Caller::pathKey("\\\\?\\C:\\Users\\X\\Plugins\\org.example.asks"), win);
        QCOMPARE(Caller::pathKey("c:/users/X/Plugins/org.example.asks"), win);
        const QString engine = Caller::pathKey(Caller::localPath("file:///c:/users/X/Plugins/org.example.asks/Main.qml"));
        QVERIFY(Caller::inFolder(engine, win));
        QVERIFY(Caller::inFolder(Caller::pathKey(Caller::localPath("file:///C:/Users/x/plugins/org.example.asks/Main.qml")), win));
        QVERIFY(!Caller::inFolder(Caller::pathKey("C:\\Users\\x\\plugins\\org.example.asksmore\\Main.qml"), win));
        QCOMPARE(Caller::localPath("C:\\Users\\x\\a.qml"), QString("C:\\Users\\x\\a.qml"));
        // A drive's root keeps its "/" and holds what is on the drive.
        QCOMPARE(Caller::pathKey("D:\\"), QString("d:/"));
        QVERIFY(Caller::inFolder(Caller::pathKey("D:\\a.qml"), Caller::pathKey("D:\\")));
        // A share.
        QVERIFY(Caller::inFolder(Caller::pathKey("\\\\server\\share\\plugins\\p\\Main.qml"),
                                 Caller::pathKey("//server/share/plugins/p")));
#endif
    }

    // The URL gate: code loads from the core, Qt's modules and the plugins'
    // folders - not from elsewhere on the disk, nor from the network.
    void codeLoadsOnlyFromPlugins()
    {
        start();
        QVERIFY(Caller::loadAllowed(QUrl("qrc:/qt/qml/UShellNT/qml/WidgetSlot.qml")));
        QVERIFY(Caller::loadAllowed(QUrl::fromLocalFile(m_dir.filePath("plugins/org.example.quiet/Probe.qml"))));
        QVERIFY(!Caller::loadAllowed(QUrl::fromLocalFile(m_dir.filePath("elsewhere/Evil.qml"))));
        QVERIFY(!Caller::loadAllowed(QUrl("https://example.com/Evil.qml")));
        write(m_dir.filePath("elsewhere/Evil.qml"), "import QtQml\nQtObject {}\n");
        QCOMPARE(call(kAsks, "loadOutside", {QUrl::fromLocalFile(m_dir.filePath("elsewhere/Evil.qml")).toString()}).toBool(),
                 false);
        // Its own folder loads.
        write(m_dir.filePath("plugins/org.example.asks/Part.qml"), "import QtQml\nQtObject {}\n");
        QCOMPARE(call(kAsks, "loadOutside", {QUrl::fromLocalFile(m_dir.filePath("plugins/org.example.asks/Part.qml")).toString()})
                     .toBool(),
                 true);
    }
};

QTEST_MAIN(TestPermissions)
#include "tst_permissions.moc"
