// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The administrator's policy (Policy), from a file that stands in for the
// registry (USHELLNT_POLICY_FILE: never the real one; {"machine": …,
// "user": …} for the two hives). The computer's part beats the user's; a
// fixed value refuses `ushellnt msg` and shows as fixed to the UI; the
// plugin allow-list keeps other plugins out of the registry and out of the
// plugin folder; a layout given read only falls back to its last good
// copy while it cannot be read; a policy changed while the shell runs is
// applied without a restart.

#include "host.h"
#include "layouteditor.h"
#include "plugininstall.h"
#include "policy.h"
#include "shell.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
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
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    return true;
}();

class TestPolicy : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString path(const QString &name) const { return m_dir.filePath(name); }
    QString userPlugins() const { return path("user-plugins"); }
    static void write(const QString &file, const QJsonObject &o)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(o).toJson());
    }
    static QJsonObject read(const QString &file)
    {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    void policy(const QJsonObject &o) { write(path("policy.json"), o); }
    // A dock with a clock and this accent.
    static QJsonObject layout(const QString &accent)
    {
        QJsonObject slotsJson{{"end", QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.clock"}}}}};
        return {{"accent", accent},
                {"surfaces", QJsonArray{QJsonObject{{"plugin", "ushellnt.dock"}, {"sl" "ots", slotsJson}}}}};
    }
    // A widget plugin `ushellnt check` passes.
    static void pluginAt(const QString &dir, const QString &id)
    {
        QDir().mkpath(dir);
        QFile f(dir + "/plugin.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{"manifest", 1},
                                          {"id", id},
                                          {"name", QJsonObject{{"en", id + " name"}}},
                                          {"description", "Made up."},
                                          {"version", "1.2.3"},
                                          {"api", "^0.1"},
                                          {"license", "MIT"},
                                          {"authors", QJsonArray{"someone"}},
                                          {"kind", "widget"},
                                          {"entry", QJsonObject{{"qml", "W.qml"}}},
                                          {"widget", QJsonObject{{"sizes", QJsonArray{"1x1"}}}}})
                    .toJson());
        QFile qml(dir + "/W.qml");
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write("import QtQuick\nItem {}\n");
    }
    void start()
    {
        delete m_host;
        Host::Options o;
        o.pluginRoots = {path("plugins"), userPlugins(), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.userPluginRoot = userPlugins();
        m_host = new Host(o); // no layout given: the policy's, the user's or the built-in one
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QJsonObject json() { return LayoutEditor::instance()->json(); }
    static QStringList sorted(QStringList list)
    {
        list.sort();
        return list;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", path("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", path("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", path("machine").toLocal8Bit());
        qputenv("USHELLNT_POLICY_FILE", path("policy.json").toLocal8Bit());
        policy({});
        QDir().mkpath(path("plugins"));
        QDir().mkpath(userPlugins());
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // The computer's part (HKLM) wins value by value, the settings key by
    // key; both lists of plugins turned off apply; what only the user's
    // part (HKCU) sets stays.
    void machineBeatsUser()
    {
        const Policy::Rules machine = Policy::fromJson({{"lockLayout", true},
                                                        {"settings", QJsonObject{{"accent", "#ff0000"}}},
                                                        {"disablePlugins", QJsonArray{"a.one"}},
                                                        {"updateWhenLocked", false}},
                                                       "machine");
        const Policy::Rules user = Policy::fromJson({{"lockLayout", false},
                                                     {"settings", QJsonObject{{"accent", "#00ff00"}, {"theme", "ushellnt.theme.gloss"}}},
                                                     {"disablePlugins", QJsonArray{"b.two"}},
                                                     {"updateWhenLocked", true},
                                                     {"disableWelcome", true}},
                                                    "user");
        const Policy::Rules r = Policy::merge(machine, user);
        QVERIFY(r.lockLayout);
        QCOMPARE(r.settings.value("accent").toString(), QString("#ff0000"));
        QCOMPARE(r.settings.value("theme").toString(), QString("ushellnt.theme.gloss"));
        QCOMPARE(sorted(r.disabledPlugins), (QStringList{"a.one", "b.two"}));
        QCOMPARE(r.updateWhenLocked, 0);
        QVERIFY(r.welcomeOff);
        QCOMPARE(r.source, QString("machine; user"));
        QVERIFY(r.forced().value("locked").toBool());
        QCOMPARE(r.forced().value("updateWhenLocked").toBool(true), false);

        // An empty value is no value: it does not win.
        QVERIFY(!Policy::fromJson({{"defaultLayout", ""}, {"disablePlugins", QJsonArray()}}, "empty").any());
        // A computer "Disabled" beats a user "Enabled".
        policy({{"machine", QJsonObject{{"lockLayout", false}}},
                {"user", QJsonObject{{"lockLayout", true}, {"disableWelcome", true}}}});
        const Policy::Rules fromFile = Policy::read();
        QVERIFY(!fromFile.lockLayout);
        QVERIFY(fromFile.welcomeOff);
        QVERIFY2(fromFile.source.contains("(machine)") && fromFile.source.contains("(user)"), qPrintable(fromFile.source));
        // A list as one string (a REG_SZ where a REG_MULTI_SZ was meant).
        QCOMPARE(Policy::fromJson({{"allowPlugins", "a.one; b.two,c.three"}}, "x").allowedPlugins,
                 (QStringList{"a.one", "b.two", "c.three"}));
    }

    // A value the policy sets: `ushellnt msg` refuses with the note, the
    // UI sees it as fixed, the editor leaves it.
    void fixedValuesRefuse()
    {
        policy({{"settings", QJsonObject{{"glassColour", "accent"}, {"language", "en"}, {"replaceTaskbar", false}}}});
        start();
        bool ok = true;
        QCOMPARE(msg({"language", "pl"}, &ok), QString("policy: language is set by the administrator's policy"));
        QVERIFY(!ok);
        msg({"language"}, &ok); // reading is not changing
        QVERIFY(ok);
        QCOMPARE(json().value("glassColour").toString(), QString("accent"));
        QVERIFY(!LayoutEditor::instance()->setValues({{"glassColour", "wallpaper"}}));
        QCOMPARE(json().value("glassColour").toString(), QString("accent"));

        Shell shell;
        QVERIFY(shell.fixedByPolicy("replaceTaskbar"));
        QVERIFY(!shell.fixedByPolicy("accent"));
        const QVariantMap seen = shell.policy();
        QVERIFY(seen.value("any").toBool());
        QVERIFY(seen.value("fixed").toStringList().contains("glassColour"));
        QVERIFY(!seen.value("pluginInstallOff").toBool());
        QVERIFY(!seen.value("layoutGiven").toBool());
        QVERIFY(msg({"policy"}).contains("settings set: glassColour, language, replaceTaskbar"));
    }

    // AllowPlugins: a plugin not on the list neither loads nor goes into
    // the plugin folder; uShellNT's own are not touched. Then
    // DisablePluginInstall: nothing goes in at all.
    void allowList()
    {
        pluginAt(path("plugins/org.example.allowed"), "org.example.allowed");
        pluginAt(path("plugins/org.example.other"), "org.example.other");
        pluginAt(path("offered/org.example.new"), "org.example.new");
        const Policy::Rules rules = Policy::fromJson({{"allowPlugins", QJsonArray{"org.example.allowed"}}}, "x");
        QCOMPARE(rules.notAllowed({"ushellnt.widget.clock", "org.example.allowed", "org.example.other"}),
                 QStringList{"org.example.other"});
        QVERIFY(rules.installRefusal("org.example.allowed").isEmpty());

        policy({{"allowPlugins", QJsonArray{"org.example.allowed"}}});
        start();
        QVERIFY(m_host->registry().find("org.example.allowed"));
        QVERIFY(!m_host->registry().find("org.example.other"));
        QVERIFY(m_host->registry().find("ushellnt.widget.clock"));
        const PluginInstall::Offer refused = PluginInstall::inspect(path("offered/org.example.new"), userPlugins());
        QVERIFY(!refused.ok());
        QVERIFY2(refused.problems.join("\n").contains("org.example.new is not on the administrator's list of allowed plugins"),
                 qPrintable(refused.problems.join("\n")));
        QVERIFY(!QFile::exists(userPlugins() + "/org.example.new"));

        policy({{"disablePluginInstall", true}});
        QVERIFY(msg({"policy", "refresh"}).startsWith("the administrator's policy changed"));
        QVERIFY(m_host->registry().find("org.example.other")); // the list went: it loads again
        const PluginInstall::Offer none = PluginInstall::inspect(path("offered/org.example.new"), userPlugins());
        QVERIFY(!none.ok());
        QVERIFY2(none.problems.join("\n").contains("adding plugins is turned off by the administrator's policy"),
                 qPrintable(none.problems.join("\n")));
        QVERIFY(Shell().policy().value("pluginInstallOff").toBool());
    }

    // ForceLayout: the given file, read only; while it cannot be read (a
    // share offline, a broken file), the last good copy; with no copy, the
    // user's own layout.
    void forcedLayoutOffline()
    {
        write(path("share/layout.json"), layout("#444444"));
        policy({{"forceLayout", path("share/layout.json")}});
        start();
        QCOMPARE(json().value("accent").toString(), QString("#444444"));
        QVERIFY(LayoutEditor::instance()->savePath().isEmpty()); // nothing saved
        QVERIFY(json().value("locked").toBool());
        QVERIFY(Shell().policy().value("layoutGiven").toBool());

        QVERIFY(QFile::remove(path("share/layout.json"))); // the share offline
        start();
        QCOMPARE(json().value("accent").toString(), QString("#444444"));
        QVERIFY(LayoutEditor::instance()->savePath().isEmpty());

        const Policy::Rules rules = Policy::fromJson({{"forceLayout", path("share/layout.json")}}, "x");
        QString note;
        QCOMPARE(Policy::forcedLayout(rules, path("state"), &note), path("state/forced-layout.json"));
        QVERIFY2(note.contains("the last good copy is used"), qPrintable(note));
        note.clear();
        QVERIFY(Policy::forcedLayout(rules, path("no-copy"), &note).isEmpty());
        QVERIFY2(note.contains("there is no earlier copy"), qPrintable(note));

        // Broken on the share: the copy stays as it was.
        QFile broken(path("share/layout.json"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("{ not json");
        broken.close();
        note.clear();
        const QString copy = Policy::forcedLayout(rules, path("state"), &note);
        QCOMPARE(read(copy).value("accent").toString(), QString("#444444"));
        QVERIFY2(note.contains("not a JSON object"), qPrintable(note));

        // No copy and no file: the user's own layout, which they may change.
        QVERIFY(QFile::remove(path("share/layout.json")));
        QVERIFY(QFile::remove(path("state/forced-layout.json")));
        start();
        QVERIFY(!LayoutEditor::instance()->savePath().isEmpty());
        QCOMPARE(LayoutEditor::instance()->savePath(), path("config/layout.json"));
        policy({});
    }

    // A policy changed while the shell runs: applied without a restart -
    // by `msg policy refresh`, and by the watcher on its own.
    void runtimeChange()
    {
        policy({});
        start();
        QVERIFY(!json().value("locked").toBool());
        QCOMPARE(msg({"policy", "refresh"}), QString("no change"));

        policy({{"lockLayout", true}, {"settings", QJsonObject{{"accent", "#123456"}}}});
        const QString said = msg({"policy", "refresh"});
        QVERIFY2(said.startsWith("the administrator's policy changed"), qPrintable(said));
        QVERIFY(json().value("locked").toBool());
        QCOMPARE(json().value("accent").toString(), QString("#123456"));
        QVERIFY(!Shell().canEdit());
        QCOMPARE(Policy::current().settings.value("accent").toString(), QString("#123456"));
        bool ok = true;
        QCOMPARE(msg({"layout", "unlock"}, &ok), QString("the layout is locked by the administrator's policy"));
        QVERIFY(!ok);

        // Taken away: the user's own values are back.
        policy({});
        QVERIFY(msg({"policy", "refresh"}).startsWith("the administrator's policy changed"));
        QVERIFY(!json().value("locked").toBool());
        QVERIFY(json().value("accent").toString() != QString("#123456"));

        // The watcher: the file changed, the shell follows by itself.
        policy({{"settings", QJsonObject{{"accent", "#654321"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(json().value("accent").toString(), QString("#654321"), TestTime::ms(10000));
        policy({});
    }

    // The watcher settles: several changes in a moment are one.
    void watcherSettles()
    {
        Policy::Watcher watcher;
        QSignalSpy spy(&watcher, &Policy::Watcher::changed);
        watcher.poke();
        watcher.poke();
        watcher.poke();
        QVERIFY(spy.wait(TestTime::ms(3000)));
        QTest::qWait(TestTime::ms(700));
        QCOMPARE(spy.count(), 1);
    }
};

QTEST_MAIN(TestPolicy)
#include "tst_policy.moc"
