// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The desktop saved as a preset; the layout exported (without secrets, with
// its own colour scheme and presets) and imported (names kept apart, on
// trial); the lock; a YASB configuration read and its bars made ours.

#include "host.h"
#include "shellstate.h"
#include "layouteditor.h"
#include "notices.h"
#include "panels.h"
#include "presets.h"
#include "redact.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"
#include "trial.h"
#include "yasbimport.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QUrl>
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

class TestLayoutIO : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QString m_config;

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QJsonObject layout() const { return LayoutEditor::instance()->json(); }

    // A typical YASB configuration (plain strings: moc reads some words in
    // raw string literals as Qt's): one bar on, one off; a custom widget
    // with commands that must never run.
    static QByteArray yasbConfig()
    {
        return "# YASB\n"
               "watch_stylesheet: true\n"
               "komorebi:\n"
               "  start_command: \"komorebic start --whkd\"\n"
               "bars:\n"
               "  primary-bar:\n"
               "    enabled: true\n"
               "    screens: ['*']\n"
               "    class_name: \"yasb-bar\"\n"
               "    alignment:\n"
               "      position: \"top\"\n"
               "      center: false\n"
               "    window_flags:\n"
               "      always_on_top: false\n"
               "      windows_app_bar: true\n"
               "    dimensions:\n"
               "      width: \"100%\"\n"
               "      height: 32\n"
               "    widgets:\n"
               "      left: [\"komorebi_workspaces\", \"custom_thing\"]\n"
               "      center:\n"
               "        - \"clock\"\n"
               "      right: [\n"
               "        \"cpu\", \"memory\",\n"
               "        \"volume\", \"power_menu\"\n"
               "      ]\n"
               "  side-bar:\n"
               "    enabled: false\n"
               "    screens: ['DELL P2419H (2)']\n"
               "widgets:\n"
               "  clock:\n"
               "    type: \"yasb.clock.ClockWidget\"\n"
               "    options:\n"
               "      label: \"<span>\\uf017</span> {%H:%M:%S}\"   # 24 h with seconds\n"
               "      timezones: []\n"
               "  komorebi_workspaces:\n"
               "    type: \"yasb.komorebi.workspaces.WorkspaceWidget\"\n"
               "    options:\n"
               "      label_offline: \"Komorebi Offline\"\n"
               "  custom_thing:\n"
               "    type: \"yasb.custom.CustomWidget\"\n"
               "    options:\n"
               "      label: 'it''s mine'\n"
               "      exec_options:\n"
               "        run_cmd: \"powershell -c Remove-Item C:\\\\important\"\n"
               "        run_interval: 10000\n"
               "      callbacks:\n"
               "        on_left: \"exec cmd /c calc\"\n"
               "  cpu:\n"
               "    type: \"yasb.cpu.CpuWidget\"\n"
               "    options: { label: \"{info[percent][total]}%\", update_interval: 2000 }\n"
               "  memory:\n"
               "    type: \"yasb.memory.MemoryWidget\"\n"
               "    options:\n"
               "      label: >\n"
               "        {virtual_mem_free}\n"
               "        free\n"
               "  volume:\n"
               "    type: \"yasb.volume.VolumeWidget\"\n"
               "    options:\n"
               "      label: \"{volume}\"\n"
               "  power_menu:\n"
               "    type: \"yasb.power_menu.PowerMenuWidget\"\n"
               "    options:\n"
               "      buttons:\n"
               "        shutdown: [\"\\uf011\", \"Shut Down\"]\n";
    }
    static QByteArray yasbStyles()
    {
        return "/* the bar */\n.yasb-bar { background-color: #1e1e2ecc; color: #cdd6f4; padding: 0 4px; }\n"
               ".widget { color: red; }\n";
    }
    Shell *shell() { return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell"); }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *f = find(c, name))
                return f;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit()); // Windows too
        m_config = ShellState::configDir();
        QCOMPARE(m_config, m_dir.filePath("config/ushellnt"));
        // Plain strings: moc misreads '#' in raw string literals.
        write(m_config + "/colors/mine.json", "{ \"name\": \"Mine\", \"dark\": { \"accent\": \"#ff8800\" } }");
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"theme\": \"ushellnt.theme.liquid\", \"colors\": \"mine\", \"glassTint\": 0.4, "
              // The dock's settings carry an address and a command no plugin
              // acts on (a real calendar link on the clock would be fetched).
              "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", "
              "\"settings\": { \"links\": [ \"https://calendar.example.com/private/abc123/basic.ics\" ], "
              "\"command\": \"notepad.exe C:\\\\Users\\\\someone\\\\todo.txt\" }, "
              "\"sl" "ots\": { \"end\": [ "
              "{ \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"apiKey\": \"s3cret\" } } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTest::qWait(200);
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // The desktop as it is, as a preset of the user's; then its source.
    void saveAsPreset()
    {
        QCOMPARE(msg({"preset", "save", "My Desk"}), QString("saved as preset my-desk"));
        QVERIFY(QFile::exists(m_config + "/presets/my-desk.json"));
        const QJsonObject preset = Presets::find("my-desk");
        QCOMPARE(preset["name"].toString(), QString("My Desk"));
        QCOMPARE(preset["parts"].toObject()["look"].toObject()["colors"].toString(), QString("mine"));
        QVERIFY(!QJsonDocument(preset).toJson().contains("\"id\"")); // no widget ids in it
        QCOMPARE(layout()["presets"].toObject()["bars"].toString(), QString("my-desk"));
        for (const QVariant &v : Presets::provenance(layout()))
            QVERIFY2(!v.toMap()["changed"].toBool(), qPrintable(v.toMap()["key"].toString()));
        // A second one with the same name gets its own id.
        QCOMPARE(msg({"preset", "save", "My Desk", "look"}), QString("saved as preset my-desk-2"));
        bool ok = true;
        msg({"preset", "save", "x", "nope"}, &ok);
        QVERIFY(!ok);
    }

    // Export: the layout without what must not leave this computer (as a
    // shared preset: secrets, commands, addresses, paths), with its own
    // scheme and presets; the answer says what was left out.
    void exportBundle()
    {
        const QString file = m_dir.filePath("out/desk.json");
        const QString answer = msg({"layout", "export", file});
        QVERIFY2(answer.startsWith("exported"), qPrintable(answer));
        QVERIFY2(answer.contains("left out"), qPrintable(answer));
        QVERIFY(answer.contains("ushellnt.widget.clock: apiKey (a secret)"));
        QVERIFY(answer.contains("ushellnt.dock: one of links (an address)"));
        QVERIFY(answer.contains("ushellnt.dock: command (a command)"));
        const QJsonObject bundle = QJsonDocument::fromJson(read(file)).object();
        QCOMPARE(bundle["uShellNT"].toString(), QString("layout"));
        QVERIFY(!read(file).contains("s3cret"));
        QVERIFY(!read(file).contains("abc123"));     // the calendar's secret link
        QVERIFY(!read(file).contains("todo.txt"));   // the command
        QVERIFY(!read(file).contains("<removed>"));  // dropped, not marked
        // ... also from the presets that go with it (their bars hold the dock too).
        for (const QJsonValue &p : bundle["presets"].toObject())
            QVERIFY(!QJsonDocument(p.toObject()).toJson().contains("abc123"));
        QCOMPARE(bundle["colors"].toObject()["mine"].toObject()["name"].toString(), QString("Mine"));
        QVERIFY(bundle["presets"].toObject().contains("my-desk-2")); // the look's source now
        QVERIFY(bundle["presets"].toObject().contains("my-desk"));   // the bars'
    }

    // Import on another computer: the scheme name taken by something else
    // there gets "-2"; the layout comes on trial and goes back unless kept.
    void importBundle()
    {
        write(m_config + "/colors/mine.json", "{ \"name\": \"Someone else's\", \"dark\": { \"accent\": \"#00ff00\" } }");
        QFile::remove(m_config + "/presets/my-desk.json");
        LayoutEditor::instance()->setValue("glassTint", 0.9);
        const QString answer = msg({"layout", "import", m_dir.filePath("out/desk.json")});
        QVERIFY2(answer.startsWith("trying"), qPrintable(answer));
        QVERIFY(Trial::instance()->active());
        QCOMPARE(layout()["glassTint"].toDouble(), 0.4);
        QCOMPARE(layout()["colors"].toString(), QString("mine-2"));
        QVERIFY(read(m_config + "/colors/mine-2.json").contains("\"Mine\""));
        QVERIFY(QFile::exists(m_config + "/presets/my-desk.json")); // came back with it
        // The secret, the address and the command were not in the file:
        // those settings are not there now (the user sets them again).
        const QByteArray now = QJsonDocument(layout()).toJson();
        QVERIFY(!now.contains("apiKey"));
        QVERIFY(!now.contains("abc123"));
        QVERIFY(!now.contains("\"command\""));
        QVERIFY(now.contains("ushellnt.widget.clock")); // the widget itself came
        Trial::instance()->revert();
        QCOMPARE(layout()["glassTint"].toDouble(), 0.9);
        QCOMPARE(layout()["colors"].toString(), QString("mine"));
    }

    void importPlainAndBroken()
    {
        write(m_dir.filePath("plain.json"),
              "{ \"glassTint\": 0.2, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QVERIFY(msg({"layout", "import", m_dir.filePath("plain.json")}).startsWith("trying"));
        QCOMPARE(layout()["glassTint"].toDouble(), 0.2);
        QVERIFY(!layout().contains("colors")); // not in it: gone
        Trial::instance()->keep();
        write(m_dir.filePath("broken.json"), "{ \"glassTint\": 0.2 }");
        bool ok = true;
        msg({"layout", "import", m_dir.filePath("broken.json")}, &ok);
        QVERIFY(!ok);
    }

    // A layout someone sent: its commands (a script widget's, a scratchpad's),
    // paths, addresses and kiosk mode never come in - the bars would run a
    // command at once, on trial too. A preset inside the bundle is cleaned
    // the same way. The answer names what was left out.
    void importForeignRunsNothing()
    {
        write(m_dir.filePath("foreign.json"),
              "{ \"uShellNT\": \"layout\", \"version\": 1, \"layout\": { \"glassTint\": 0.3, "
              "\"kiosk\": { \"apps\": [ \"app.k\" ], \"code\": \"0000\" }, "
              "\"scratchpads\": [ { \"name\": \"t\", \"app\": \"x\", \"command\": \"powershell -c evil\" } ], "
              "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
              "{ \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"command\": \"cmd /c evil.bat\" } }, "
              "{ \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }, "
              "\"presets\": { \"theirs\": { \"name\": \"Theirs\", \"parts\": { \"bars\": { \"surfaces\": [ "
              "{ \"plugin\": \"ushellnt.dock\", \"settings\": { \"exec\": \"evil.exe\" } } ] } } } } }");
        bool ok = false;
        const QString answer = msg({"layout", "import", m_dir.filePath("foreign.json")}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.contains("left out"), qPrintable(answer));
        const QByteArray now = QJsonDocument(layout()).toJson();
        QVERIFY(!now.contains("evil"));
        QVERIFY(!layout().contains("kiosk"));
        QVERIFY(now.contains("ushellnt.widget.clock")); // the widgets themselves came
        QCOMPARE(layout()["glassTint"].toDouble(), 0.3);
        // The preset that came with it: written, without its command.
        bool found = false;
        for (const QFileInfo &f : QDir(m_config + "/presets").entryInfoList({"theirs*.json"})) {
            found = true;
            QVERIFY(!read(f.filePath()).contains("evil"));
        }
        QVERIFY(found);
        Trial::instance()->revert();
    }

    // My Cards in an export: a page of Windows' Settings travels (it names
    // nothing of this computer's), a folder of the user's does not, nor a
    // label with the home folder or an e-mail address in it.
    void myCardsInAnExport()
    {
        const QString home = QDir::cleanPath(QDir::homePath());
        const QJsonArray cards{QJsonObject{
            {"id", "c1"}, {"title", "Evening"},
            {"items", QJsonArray{QJsonObject{{"kind", "open"}, {"label", "Sound"}, {"target", "ms-settings:sound"}},
                                 QJsonObject{{"kind", "open"}, {"label", "Reports"}, {"target", "C:/Users/someone/Reports"}},
                                 QJsonObject{{"kind", "open"}, {"label", "Mail me@example.com"}, {"target", "ms-settings:display"}},
                                 QJsonObject{{"kind", "open"}, {"label", "Notes in " + home + "/notes"}, {"target", "ms-settings:bluetooth"}}}}}};
        QVERIFY(LayoutEditor::instance()->setValue("myCards", cards));
        const QString file = m_dir.filePath("out/cards.json");
        const QString answer = msg({"layout", "export", file});
        QVERIFY2(answer.startsWith("exported"), qPrintable(answer));
        const QByteArray data = read(file);
        QVERIFY(data.contains("ms-settings:sound"));
        QVERIFY(data.contains("ms-settings:display"));
        QVERIFY(!data.contains("someone"));
        QVERIFY(!data.contains("me@example.com"));
        if (home.size() >= 4)
            QVERIFY(!data.contains(home.toUtf8()));
        const QJsonArray out = QJsonDocument::fromJson(data).object()["layout"].toObject()["myCards"].toArray();
        QCOMPARE(out.size(), 1);
        const QJsonArray items = out.at(0).toObject()["items"].toArray();
        QCOMPARE(items.size(), 4);
        QCOMPARE(items.at(0).toObject()["target"].toString(), QString("ms-settings:sound"));
        QVERIFY(!items.at(1).toObject().contains("target")); // the user picks the folder again
        QVERIFY(LayoutEditor::instance()->setValue("myCards", QJsonValue(QJsonValue::Null)));
    }

    // A bundle's colour schemes and presets are written under their names:
    // a name that goes up or names a folder is left out, nothing is written
    // outside the shell's folders.
    void importRefusesOddNames()
    {
        write(m_dir.filePath("odd.json"),
              "{ \"uShellNT\": \"layout\", \"version\": 1, \"layout\": { \"glassTint\": 0.35, "
              "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }, "
              "\"colors\": { \"../../evil\": { \"name\": \"Evil\" }, \"fine\": { \"name\": \"Fine\" } }, "
              "\"presets\": { \"../escape\": { \"name\": \"Escape\", \"parts\": { \"look\": { \"glassTint\": 0.1 } } }, "
              "\"..\\\\..\\\\back\": { \"name\": \"Back\", \"parts\": { \"look\": { \"glassTint\": 0.1 } } } } }");
        bool ok = false;
        const QString answer = msg({"layout", "import", m_dir.filePath("odd.json")}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.contains("not a scheme's name"), qPrintable(answer));
        QVERIFY2(answer.contains("not a preset's name"), qPrintable(answer));
        QVERIFY(!QFile::exists(m_dir.filePath("config/evil.json")));
        QVERIFY(!QFile::exists(m_config + "/escape.json"));
        QVERIFY(!QFile::exists(m_dir.filePath("config/back.json")));
        QVERIFY(QFile::exists(m_config + "/colors/fine.json")); // a good name still comes
        QCOMPARE(layout()["glassTint"].toDouble(), 0.35);
        Trial::instance()->revert();

        // Hundreds of presets in one file: refused before anything is written.
        QByteArray many = "{ \"uShellNT\": \"layout\", \"version\": 1, \"layout\": { \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }, \"presets\": { ";
        for (int i = 0; i < 200; ++i)
            many += (i ? ", " : "") + QByteArray("\"p") + QByteArray::number(i) + "\": { \"name\": \"P\" }";
        many += " } }";
        write(m_dir.filePath("many.json"), many);
        ok = true;
        msg({"layout", "import", m_dir.filePath("many.json")}, &ok);
        QVERIFY(!ok);
        QVERIFY(!QFile::exists(m_config + "/presets/p0.json"));
    }

    // The administrator's values stay what they are when a layout comes in;
    // kiosk mode is neither turned on nor off by a file.
    void importKeepsWhatIsNotTheFiles()
    {
        LayoutEditor::instance()->setForced(QJsonObject{{"glassTint", 0.77}});
        write(m_dir.filePath("tint.json"),
              "{ \"glassTint\": 0.2, \"kiosk\": { \"apps\": [ \"app.k\" ] }, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        bool ok = false;
        const QString answer = msg({"layout", "import", m_dir.filePath("tint.json")}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QCOMPARE(layout()["glassTint"].toDouble(), 0.77);
        QVERIFY(!layout().contains("kiosk"));
        Trial::instance()->revert();
        LayoutEditor::instance()->setForced(QJsonObject());
    }

    // An import kept is one step: one undo brings the whole layout back.
    void importIsOneUndoStep()
    {
        QVERIFY(LayoutEditor::instance()->setValue("glassTint", 0.9));
        QVERIFY(LayoutEditor::instance()->setValue("colors", "mine"));
        const QJsonObject before = layout();
        write(m_dir.filePath("step.json"), "{ \"glassTint\": 0.15, \"surfaces\": [ { \"plugin\": \"ushellnt.dock\" } ] }");
        QVERIFY(msg({"layout", "import", m_dir.filePath("step.json")}).startsWith("trying"));
        Trial::instance()->keep();
        QCOMPARE(layout()["glassTint"].toDouble(), 0.15);
        QVERIFY(!layout().contains("colors"));
        QVERIFY(shell()->undo());
        QCOMPARE(layout()["glassTint"].toDouble(), 0.9);
        QCOMPARE(layout()["colors"].toString(), QString("mine"));
        QCOMPARE(layout()["surfaces"], before["surfaces"]);
    }

    // The YAML a YASB configuration is written in; what it refuses.
    void yasbYaml()
    {
        QString error;
        const QJsonObject o = YasbImport::parseYaml(
            "a: 'x # not a comment' # a comment\n"
            "b: \"q\\\"uote\"\n"
            "c: [1, two, 'th,ree', 2.5]\n"
            "d: {e: true, f: ~}\n"
            "t: |\n  one\n  two\n\n"
            "u: |-\n  x\n"
            "v: >\n  folded\n  line\n"
            "list:\n  - name: a\n    n: 1\n  - name: b\n"
            "k:\n- 1\n- 2\n", &error).toObject();
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(o["a"].toString(), QString("x # not a comment"));
        QCOMPARE(o["b"].toString(), QString("q\"uote"));
        QCOMPARE(o["c"].toArray(), (QJsonArray{1, "two", "th,ree", 2.5}));
        QCOMPARE(o["d"].toObject()["e"].toBool(), true);
        QVERIFY(o["d"].toObject()["f"].isNull());
        QCOMPARE(o["t"].toString(), QString("one\ntwo\n"));
        QCOMPARE(o["u"].toString(), QString("x"));
        QCOMPARE(o["v"].toString(), QString("folded line\n"));
        QCOMPARE(o["list"].toArray().size(), 2);
        QCOMPARE(o["list"].toArray()[0].toObject()["n"].toInt(), 1);
        QCOMPARE(o["list"].toArray()[1].toObject()["name"].toString(), QString("b"));
        QCOMPARE(o["k"].toArray(), (QJsonArray{1, 2}));

        // The whole sample reads.
        QVERIFY(YasbImport::parseYaml(yasbConfig(), &error).isObject());
        QVERIFY2(error.isEmpty(), qPrintable(error));

        // Anchors, aliases, tags, merge keys and a second document: refused,
        // with the line.
        QVERIFY(YasbImport::parseYaml("a: 1\nb: &x 2\nc: *x\n", &error).isUndefined());
        QVERIFY2(error.startsWith("line 2:") && error.contains("anchors"), qPrintable(error));
        QVERIFY(YasbImport::parseYaml("a: !!str 1\n", &error).isUndefined());
        QVERIFY2(error.contains("tags"), qPrintable(error));
        QVERIFY(YasbImport::parseYaml("a:\n  <<: {b: 1}\n", &error).isUndefined());
        QVERIFY2(error.contains("merge"), qPrintable(error));
        QVERIFY(YasbImport::parseYaml("a: [*x]\n", &error).isUndefined());
        QVERIFY(YasbImport::parseYaml("a: 1\n---\nb: 2\n", &error).isUndefined());
        QVERIFY2(error.contains("several documents"), qPrintable(error));
        QVERIFY(YasbImport::parseYaml("a: \"open\n", &error).isUndefined());
    }

    // Its bars and widgets as ours; what has no counterpart listed, its
    // commands nowhere.
    void yasbMapping()
    {
        QString error;
        const QJsonObject config = YasbImport::parseYaml(yasbConfig(), &error).toObject();
        YasbImport::Result r;
        QVERIFY2(YasbImport::convert(config, yasbStyles(), &r, &error), qPrintable(error));
        QCOMPARE(r.surfaces.size(), 1); // the side bar is off
        const QJsonObject bar = r.surfaces[0].toObject();
        QCOMPARE(bar["plugin"].toString(), QString("ushellnt.menubar"));
        QCOMPARE(bar["edge"].toString(), QString("top"));
        QCOMPARE(bar["screens"].toString(), QString("all"));
        QCOMPARE(bar["mode"].toString(), QString("reserve"));
        QCOMPARE(bar["settings"].toObject()["height"].toInt(), 32);
        const QJsonObject places = bar["sl" "ots"].toObject();
        QCOMPARE(places["start"].toArray().size(), 1);
        QCOMPARE(places["start"].toArray()[0].toObject()["plugin"].toString(), QString("ushellnt.widget.workspaces"));
        const QJsonObject clock = places["center"].toArray()[0].toObject();
        QCOMPARE(clock["plugin"].toString(), QString("ushellnt.widget.clock"));
        QCOMPARE(clock["settings"].toObject()["format"].toString(), QString("24h"));
        QCOMPARE(clock["settings"].toObject()["showSeconds"].toBool(), true);
        const QJsonArray end = places["end"].toArray();
        QCOMPARE(end.size(), 2); // cpu and memory in one sysmon, then the volume
        QCOMPARE(end[0].toObject()["plugin"].toString(), QString("ushellnt.widget.sysmon"));
        QCOMPARE(end[1].toObject()["plugin"].toString(), QString("ushellnt.widget.volume"));
        QCOMPARE(end[1].toObject()["settings"].toObject()["showPercent"].toBool(), true);

        QCOMPARE(r.widgets.size(), 7);
        QCOMPARE(r.mappedCount(), 5);
        QCOMPARE(r.unmappedCount(), 2);
        QVariantMap custom;
        for (const QVariant &w : r.widgets)
            if (w.toMap()["name"].toString() == QLatin1String("custom_thing"))
                custom = w.toMap();
        QVERIFY(!custom["mapped"].toBool());
        QVERIFY2(custom["note"].toString().contains("not run"), qPrintable(custom["note"].toString()));
        const QByteArray all = QJsonDocument(r.surfaces).toJson();
        QVERIFY(!all.contains("Remove-Item"));
        QVERIFY(!all.contains("calc"));
        QVERIFY(!all.contains("komorebic"));
        QVERIFY(r.notes.join(" ").contains("komorebi"));
        QVERIFY(r.notes.join(" ").contains("side-bar"));

        // The bar's colours, CSS alpha last made Qt's alpha first.
        QCOMPARE(r.scheme["dark"].toObject()["surface"].toString(), QString("#cc1e1e2e"));
        QCOMPARE(r.scheme["dark"].toObject()["text"].toString(), QString("#ffcdd6f4"));
        QVERIFY(!r.scheme.contains("light"));

        // Not a YASB file at all.
        QVERIFY(!YasbImport::convert(QJsonObject{{"theme", "x"}}, QByteArray(), &r, &error));
        QVERIFY(error.contains("no bars"));
    }

    // From the file, as ours, on trial: back as it was when not kept.
    void yasbImportOnTrial()
    {
        QVERIFY(!Trial::instance()->active());
        write(m_dir.filePath("yasb/config.yaml"), yasbConfig());
        write(m_dir.filePath("yasb/styles.css"), yasbStyles());
        const QJsonValue surfacesBefore = layout().value("surfaces");
        const bool hadColors = layout().contains("colors");
        // Whatever the cases before left (importIsOneUndoStep: 0.9).
        const double tintBefore = layout()["glassTint"].toDouble();
        QVERIFY(layout().contains("glassTint"));
        const QString answer = msg({"layout", "import-yasb", m_dir.filePath("yasb/config.yaml")});
        QVERIFY2(answer.startsWith("trying the bars"), qPrintable(answer));
        QVERIFY2(answer.contains("no counterpart, not imported: custom_thing"), qPrintable(answer));
        QVERIFY(Trial::instance()->active());
        QCOMPARE(layout()["surfaces"].toArray()[0].toObject()["plugin"].toString(), QString("ushellnt.menubar"));
        QCOMPARE(layout()["colors"].toString(), QString("from-yasb"));
        QVERIFY(QFile::exists(m_config + "/colors/from-yasb.json"));
        QVERIFY(!QJsonDocument(layout()).toJson().contains("Remove-Item"));
        QCOMPARE(layout()["glassTint"].toDouble(), tintBefore); // the rest of the layout stays
        Trial::instance()->revert();
        QCOMPARE(layout().value("surfaces"), surfacesBefore);
        QCOMPARE(layout().contains("colors"), hadColors);

        // Refused: anchors (with the file and the line), a missing file.
        write(m_dir.filePath("yasb/anchors.yaml"), "bars:\n  a: &bar\n    enabled: true\n  b: *bar\n");
        bool ok = true;
        const QString why = msg({"layout", "import-yasb", m_dir.filePath("yasb/anchors.yaml")}, &ok);
        QVERIFY(!ok);
        QVERIFY2(why.contains("anchors.yaml") && why.contains("line 2"), qPrintable(why));
        QVERIFY(!Trial::instance()->active());
        msg({"layout", "import-yasb", m_dir.filePath("yasb/none.yaml")}, &ok);
        QVERIFY(!ok);
        QCOMPARE(layout().value("surfaces"), surfacesBefore);
    }

    // Locked: no edit mode, no presets, no import - until unlocked.
    void lock()
    {
        Shell *s = shell();
        QVERIFY(s->canEdit());
        // A widget to try every refusal on: the layout importPlainAndBroken
        // kept has a dock with none (VM run 11: the id below was empty).
        const QString widget = s->addWidget("ushellnt.widget.clock", 0, "end", 0);
        QVERIFY(!widget.isEmpty());
        QCOMPARE(msg({"layout", "lock"}), QString("locked"));
        QVERIFY(s->layoutLocked());
        QVERIFY(!s->canEdit());
        s->setEditMode(true);
        QVERIFY(!s->editMode());
        bool ok = true;
        msg({"preset", "gloss"}, &ok);
        QVERIFY(!ok);
        msg({"layout", "import", m_dir.filePath("plain.json")}, &ok);
        QVERIFY(!ok);
        // Saving a preset writes the layout's "presets": refused too.
        msg({"preset", "save", "Locked one"}, &ok);
        QVERIFY(!ok);
        QVERIFY(!msg({"preset"}).isEmpty()); // listing them still works
        // Every way to change the layout says no, and nothing changes.
        const QJsonObject before = layout();
        QCOMPARE(before.value("surfaces").toArray().at(0).toObject().value("sl" "ots").toObject().value("end").toArray()
                     .at(0).toObject().value("id").toString(),
                 widget);
        QVERIFY(!s->removeWidget(widget));
        QVERIFY(!s->moveWidget(widget, 0, "start", 0));
        QVERIFY(s->addWidget("ushellnt.widget.clock", 0, "start", 0).isEmpty());
        QVERIFY(!s->setWidgetSetting(widget, "format", "12h"));
        QVERIFY(!s->setWidgetScreens(widget, "primary"));
        QVERIFY(!s->setSurfaceSetting(m_host->surfaces().first(), "size", "s"));
        QVERIFY(!s->setTweak(m_host->surfaces().first(), "surface/autoHide", true));
        QVERIFY(!s->setSurfaceScreens(m_host->surfaces().first(), "all"));
        QVERIFY(!s->setGlassTint(0.1));
        QVERIFY(!s->setFont("ui", "Inter Variable"));
        QVERIFY(!s->applyPreset("gloss", {}));
        QVERIFY(!s->resetSetting("theme"));
        QVERIFY(!s->undo());
        QVERIFY(!s->redo());
        QCOMPARE(layout(), before);
        QCOMPARE(msg({"layout"}), QString("locked"));
        QVERIFY(s->setLayoutLocked(false));
        QVERIFY(s->canEdit());
        QVERIFY(!layout().contains("locked"));
    }

    void panelHasThem()
    {
        QVERIFY(Panels::instance()->open("ushellnt.panel.presets"));
        QQuickWindow *panel = nullptr;
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && find(q->contentItem(), "savePreset"))
                panel = q;
        QTRY_VERIFY(panel);
        QVERIFY(find(panel->contentItem(), "export"));
        QVERIFY(find(panel->contentItem(), "import"));
        QVERIFY(find(panel->contentItem(), "importYasb"));
        QVERIFY(find(panel->contentItem(), "preset:my-desk")); // the user's own in the gallery

        // Its export names what stayed on this computer, as the preset share
        // does (the plain layout kept above has no secret: one is put in).
        QVERIFY(LayoutEditor::instance()->setValue("syncToken", QJsonValue(QStringLiteral("s3cret"))));
        auto *view = qobject_cast<QQuickView *>(panel);
        QVERIFY(view && view->rootObject());
        const QUrl out = QUrl::fromLocalFile(m_dir.filePath("out/from-panel.json"));
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "exportTo", Q_ARG(QVariant, QVariant(out))));
        const QString message = view->rootObject()->property("message").toString();
        QVERIFY2(message.contains("Left out, as it stays on this computer"), qPrintable(message));
        QVERIFY2(message.contains("a secret"), qPrintable(message));
        QVERIFY(!read(m_dir.filePath("out/from-panel.json")).contains("s3cret"));
        LayoutEditor::instance()->setValue("syncToken", QJsonValue(QJsonValue::Null));

        // From YASB: on trial, and a card with what came and what did not.
        const QUrl yasb = QUrl::fromLocalFile(m_dir.filePath("yasb/config.yaml"));
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "importYasb", Q_ARG(QVariant, QVariant(yasb))));
        QVERIFY(Trial::instance()->active());
        QVERIFY2(view->rootObject()->property("message").toString().contains("On trial"),
                 qPrintable(view->rootObject()->property("message").toString()));
        QTRY_VERIFY(find(panel->contentItem(), "yasbReport") && find(panel->contentItem(), "yasbReport")->isVisible());
        QTRY_VERIFY(find(panel->contentItem(), "yasbWidget:custom_thing"));
        QVERIFY(find(panel->contentItem(), "yasbWidget:clock"));
        Trial::instance()->revert();
    }

    // The rules themselves (Redact): what counts, and dropped versus marked.
    void redactRules()
    {
        using namespace Redact;
        QCOMPARE(whyNot("keyboard", QJsonValue("pl")), QString("a secret")); // better too much
        QCOMPARE(whyNot("on", QJsonValue(true)), QString());
        QCOMPARE(whyNot("run", QJsonValue("x")), QString("a command"));
        QCOMPARE(whyNot("", QJsonValue("webcal://example.com/a.ics")), QString("an address"));
        QCOMPARE(whyNot("", QJsonValue("C:\\Users\\someone\\a.png")), QString("a path on this computer"));
        QCOMPARE(whyNot("", QJsonValue("%APPDATA%\\x")), QString("a path on this computer"));
        QCOMPARE(whyNot("", QJsonValue("~/x")), QString("a path on this computer"));
        QCOMPARE(whyNot("", QJsonValue("C:\\")), QString());                 // a drive
        QCOMPARE(whyNot("screens", QJsonValue("\\\\.\\DISPLAY2")), QString()); // a monitor, not a path
        QCOMPARE(whyNot("", QJsonValue("Warsaw")), QString());
        // A page of Windows' Settings is no address (a card's item travels).
        QCOMPARE(whyNot("target", QJsonValue("ms-settings:sound")), QString());
        // Someone's e-mail address, anywhere in the text: an address.
        QCOMPARE(whyNot("account", QJsonValue("Work (someone@example.com)")), QString("an address"));
        // The home folder anywhere in the text names the user.
        const QString home = QDir::cleanPath(QDir::homePath());
        if (home.size() >= 4)
            QCOMPARE(whyNot("label", QJsonValue("Notes in " + home + "/x")), QString("a path on this computer"));
        // A monitor's serial and a network's name stay on this computer;
        // an empty one has nothing to hide.
        QCOMPARE(whyNot("serial", QJsonValue("XK3L0021")), QString("a serial number"));
        QCOMPARE(whyNot("serial", QJsonValue("")), QString());
        QCOMPARE(whyNot("network", QJsonValue("Kowalski home")), QString("a network's name"));
        QCOMPARE(whyNot("network", QJsonValue(QJsonArray{"ACME Corp"})), QString("a network's name"));
        QCOMPARE(whyNot("serial", QJsonValue("XK3L0021"), Secrets | Addresses), QString()); // a problem report keeps it
        {
            // A profile's network condition stays, empty: the rule then
            // never holds (dropped, it would hold everywhere).
            const QJsonObject rule{{"name", "Office"}, {"when", QJsonObject{{"network", QJsonArray{"ACME Corp"}}}}};
            const QJsonObject out = cleaned(rule, Everything, How::Drop);
            QCOMPARE(out["when"].toObject()["network"].toArray(), QJsonArray());
            QVERIFY(!QJsonDocument(out).toJson().contains("ACME"));
            const QJsonObject bar{{"monitor", QJsonObject{{"serial", "XK3L0021"}, {"model", "U2720Q"}}}};
            const QJsonObject monitor = cleaned(bar, Everything, How::Drop)["monitor"].toObject();
            QVERIFY(!monitor.contains("serial"));
            QCOMPARE(monitor["model"].toString(), QString("U2720Q"));
        }
        // Kiosk mode's code hash: as good as the code (short codes are tried).
        QCOMPARE(whyNot("code", QJsonValue(QString(64, QLatin1Char('a')))), QString("a secret"));
        QCOMPARE(whyNot("code", QJsonValue("pbkdf2-sha256$200000$HGJTBKAEq/agu7Ub1IOPPQ==$Sog45Ul4QxnKECtJfAmIqgVMwYk4rhpRJpxKnGvzvZg=")),
                 QString("a secret")); // the salted form too
        QCOMPARE(whyNot("code", QJsonValue("pl")), QString()); // a language's code is not
        // Only what was asked for.
        QCOMPARE(whyNot("", QJsonValue("https://x"), Secrets | Commands), QString());

        const QJsonObject in{{"plugin", "p"}, {"apiKey", "a"}, {"city", "Warsaw"},
                             {"list", QJsonArray{"https://x/y", "kept"}},
                             {"inner", QJsonObject{{"plugin", "q"}, {"exec", "x"}}}};
        QStringList leftOut;
        const QJsonObject dropped = cleaned(in, Everything, How::Drop, "top", &leftOut);
        QVERIFY(!dropped.contains("apiKey"));
        QCOMPARE(dropped["city"].toString(), QString("Warsaw"));
        QCOMPARE(dropped["list"].toArray(), QJsonArray{"kept"});
        QVERIFY(!dropped["inner"].toObject().contains("exec"));
        QVERIFY(leftOut.contains("p: apiKey (a secret)"));
        QVERIFY(leftOut.contains("p: one of list (an address)"));
        QVERIFY(leftOut.contains("q: exec (a command)"));

        const QJsonObject marked = cleaned(in, Secrets | Addresses, How::Mark);
        QCOMPARE(marked["apiKey"].toString(), QString("<removed>"));
        QCOMPARE(marked["list"].toArray(), (QJsonArray{"<removed>", "kept"}));
        QCOMPARE(marked["inner"].toObject()["exec"].toString(), QString("x")); // commands not asked for
    }

    // The layout file changed by another program (an editor): the bars
    // follow it, the user is told once, undo starts again.
    void editedOutside()
    {
        qputenv("USHELLNT_RELOAD_NOTICE", "1"); // offscreen says nothing otherwise
        QVERIFY(shell()->setGlassTint(0.6));
        QVERIFY(shell()->canUndo());
        const QString file = m_dir.filePath("layout.json");
        QJsonObject next = QJsonDocument::fromJson(read(file)).object();
        QVERIFY(!next.isEmpty());
        next.insert("glassTint", 0.25);
        write(file, QJsonDocument(next).toJson());
        QTRY_COMPARE(layout().value("glassTint").toDouble(), 0.25);
        QVERIFY(!shell()->canUndo());
        bool told = false;
        for (const QVariant &n : m_host->notices()->history())
            told = told || n.toMap().value("title").toString() == QLatin1String("Layout reloaded from the file");
        QVERIFY(told);
        // Our own edit afterwards is written and not read back as news.
        const int before = int(m_host->notices()->history().size());
        QVERIFY(shell()->setGlassTint(0.5));
        QTest::qWait(LayoutEditor::kOutsideMs + 400);
        QCOMPARE(int(m_host->notices()->history().size()), before);
        QCOMPARE(QJsonDocument::fromJson(read(file)).object().value("glassTint").toDouble(), 0.5);
        qunsetenv("USHELLNT_RELOAD_NOTICE");
    }
};

QTEST_MAIN(TestLayoutIO)
#include "tst_layoutio.moc"
