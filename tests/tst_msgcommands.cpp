// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// `ushellnt msg` commands no other test asks (Host::command, as the
// control channel calls it): the version; the installed themes, panels,
// plugins and colour schemes, listed sorted and each one pickable; a
// theme switched and back; cleanup only listing what would stay after the
// shell; the taskbar given back; kiosk mode's answers while it is off; and
// every command's usage line for an argument it does not know. One host
// for all of it, offscreen, the mock provider behind it.

#include "host.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "testtime.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QRegularExpression>
#include <QSet>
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

class TestMsgCommands : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    // The answer of a command that must fail; empty when it did not.
    QString refusal(const QStringList &args)
    {
        bool ok = true;
        const QString out = msg(args, &ok);
        return ok ? QString() : out;
    }
    // The first column of a tab-separated list.
    static QStringList ids(const QString &list)
    {
        QStringList out;
        for (const QString &line : list.split('\n', Qt::SkipEmptyParts))
            out << line.section('\t', 0, 0);
        return out;
    }
    static bool sortedCaseless(QStringList list)
    {
        const QStringList before = list;
        list.sort(Qt::CaseInsensitive);
        return list == before;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // The version: the build's, major.minor.patch.
    void version()
    {
        bool ok = false;
        const QString v = msg({"version"}, &ok);
        QVERIFY(ok);
        QCOMPARE(v, QString(USHELLNT_VERSION));
        QVERIFY2(QRegularExpression("^\\d+\\.\\d+\\.\\d+$").match(v).hasMatch(), qPrintable(v));
    }

    // Every theme folder is listed, "<id>\t<name>", sorted; panels are the
    // panels only; neither lists a widget.
    void themesAndPanels()
    {
        bool ok = false;
        const QString themes = msg({"themes"}, &ok);
        QVERIFY(ok);
        const QStringList themeIds = ids(themes);
        for (const QString &folder : QDir(TEST_SOURCE "/themes").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (QFile::exists(TEST_SOURCE "/themes/" + folder + "/plugin.json"))
                QVERIFY2(themeIds.contains(folder), qPrintable(folder + " not in\n" + themes));
        QVERIFY(sortedCaseless(themes.split('\n')));
        for (const QString &line : themes.split('\n'))
            QVERIFY2(line.count('\t') == 1 && !line.section('\t', 1).isEmpty(), qPrintable(line));

        const QString panels = msg({"panels"}, &ok);
        QVERIFY(ok);
        const QStringList panelIds = ids(panels);
        QVERIFY(panelIds.contains("ushellnt.panel.control"));
        QVERIFY(panelIds.contains("ushellnt.panel.welcome"));
        for (const QString &id : panelIds) {
            QVERIFY2(!id.startsWith("ushellnt.widget."), qPrintable(id));
            QVERIFY2(!themeIds.contains(id), qPrintable(id));
        }
        QVERIFY(sortedCaseless(panels.split('\n')));
    }

    // `plugins`: "<id>\t<version>\t<kind>\t<source>" for each, sorted;
    // the mock provider and the clock among them; anything after it but
    // "rescan" is a mistake.
    void pluginsListed()
    {
        bool ok = false;
        const QString list = msg({"plugins"}, &ok);
        QVERIFY(ok);
        QHash<QString, QStringList> byId;
        for (const QString &line : list.split('\n')) {
            const QStringList fields = line.split('\t');
            QVERIFY2(fields.size() == 4, qPrintable(line));
            QVERIFY2(!fields.at(3).isEmpty(), qPrintable(line));
            byId.insert(fields.at(0), fields);
        }
        QVERIFY(byId.contains("test.mock"));
        QCOMPARE(byId.value("test.mock").at(1), QString("0.1.0"));
        QCOMPARE(byId.value("test.mock").at(2), QString("provider"));
        QVERIFY(byId.contains("ushellnt.widget.clock"));
        QCOMPARE(byId.value("ushellnt.widget.clock").at(2), QString("widget"));
        QCOMPARE(byId.value("ushellnt.panel.control").at(2), QString("panel"));
        // ushellnt.* ids are the shell's own; anything else is "other" here
        // (no user folder in this test).
        QCOMPARE(byId.value("ushellnt.widget.clock").at(3), QString("official"));
        QCOMPARE(byId.value("test.mock").at(3), QString("other"));
        QVERIFY(sortedCaseless(list.split('\n')));
        QCOMPARE(refusal({"plugins", "everything"}), QString("usage: plugins [rescan]"));
    }

    // `schemes`: the built-in colour schemes by file name, sorted, once
    // each; each name works with `colors`, and `colors theme` goes back.
    void schemesSortedAndPickable()
    {
        bool ok = false;
        const QStringList names = msg({"schemes"}, &ok).split('\n');
        QVERIFY(ok);
        QVERIFY2(names.contains("nord"), qPrintable(names.join(' ')));
        QVERIFY2(names.contains("tokyo-night"), qPrintable(names.join(' ')));
        QVERIFY2(names.contains("gruvbox-dark"), qPrintable(names.join(' ')));
        QVERIFY(sortedCaseless(names));
        QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());

        QCOMPARE(msg({"colors", "nord"}, &ok), QString("Nord"));
        QVERIFY(ok);
        QCOMPARE(Theme::instance()->colorScheme(), QString("Nord"));
        QCOMPARE(msg({"colors"}), QString("Nord"));
        const QString tokyo = msg({"colors", "tokyo-night"}, &ok);
        QVERIFY(ok);
        QVERIFY(!tokyo.isEmpty() && tokyo != "theme" && tokyo != "Nord");
        QCOMPARE(Theme::instance()->colorScheme(), tokyo);
        QVERIFY(refusal({"colors", "no-such-scheme"}).startsWith("no colour scheme called"));
        QCOMPARE(Theme::instance()->colorScheme(), tokyo); // unchanged by a mistake
        QCOMPARE(msg({"colors", "theme"}), QString("theme"));
        QCOMPARE(msg({"colors"}), QString("theme"));
    }

    // `theme`: the one in use; another installed one by its id (the
    // session's, not written to the layout), and back; a widget's id is
    // no theme.
    void themeSwitchAndBack()
    {
        bool ok = false;
        const QString first = msg({"theme"}, &ok);
        QVERIFY(ok);
        QCOMPARE(first, Theme::instance()->id());
        QString other;
        for (const QString &id : ids(msg({"themes"})))
            if (id != first)
                other = id;
        QVERIFY(!other.isEmpty());

        QCOMPARE(msg({"theme", other}, &ok), other);
        QVERIFY(ok);
        QCOMPARE(Theme::instance()->id(), other);
        QCOMPARE(msg({"theme"}), other);
        QFile layout(m_dir.filePath("layout.json"));
        QVERIFY(layout.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(layout.readAll()).object().contains("theme")); // the session's only
        layout.close();

        QVERIFY(refusal({"theme", "ushellnt.widget.clock"}).startsWith("no theme called"));
        QCOMPARE(Theme::instance()->id(), other);
        QCOMPARE(msg({"theme", first}), first);
        QCOMPARE(Theme::instance()->id(), first);
    }

    // `cleanup` alone only lists: nothing is undone, the list ends with the
    // shell's own folders; a word other than "now" is a mistake.
    void cleanupOnlyLists()
    {
        bool ok = false;
        const QStringList lines = msg({"cleanup"}, &ok).split('\n');
        QVERIFY(ok);
        QVERIFY2(lines.first() == "nothing outside the shell's own folders"
                     || lines.first().startsWith("these stay after the shell"),
                 qPrintable(lines.join('\n')));
        QVERIFY2(lines.last().startsWith("the shell's own folders: "), qPrintable(lines.last()));
        QVERIFY2(lines.last().contains(QDir::toNativeSeparators(ShellState::dir())), qPrintable(lines.last()));
        QVERIFY2(lines.last().contains(QDir::toNativeSeparators(ShellState::configDir())), qPrintable(lines.last()));
        for (const QString &line : lines) {
            QVERIFY2(!line.startsWith("undone") && !line.startsWith("NOT undone"), qPrintable(line));
            if (line != lines.first() && line != lines.last())
                QVERIFY2(line.startsWith("- "), qPrintable(line));
        }
        QCOMPARE(refusal({"cleanup", "everything"}), QString("cleanup [now]"));
    }

    // Kiosk mode while it is off: `kiosk` and `kiosk limits` say off and
    // what it would limit, reset has nothing to reset, a wrong word gets
    // the usage line.
    void kioskAnswersWhileOff()
    {
        bool ok = false;
        const QString status = msg({"kiosk"}, &ok);
        QVERIFY(ok);
        QCOMPARE(status.section('\n', 0, 0), QString("off"));
        QCOMPARE(msg({"kiosk", "limits"}), status);
        QCOMPARE(refusal({"kiosk", "reset"}), QString("kiosk mode is not on"));
        QVERIFY(refusal({"kiosk", "maybe"}).startsWith("kiosk [on <code> <appId>..."));
        // Nothing was refused for being in kiosk mode.
        QCOMPARE(msg({"ping"}, &ok), QString("pong"));
        QVERIFY(ok);
    }

    // Each command's usage line for an argument it does not take, or why
    // it cannot do it now; nothing changes.
    void usageLines()
    {
        QCOMPARE(refusal({"focus"}), QString("usage: focus apps|tray"));
        QCOMPARE(refusal({"focus", "clock"}), QString("usage: focus apps|tray"));
        // No apps or tray widget on any bar: nothing to take the keyboard.
        QCOMPARE(refusal({"focus", "apps"}), QString("no apps widget on a bar"));
        QCOMPARE(refusal({"focus", "tray"}), QString("no tray widget on a bar"));
        QCOMPARE(refusal({"autostart", "sometimes"}), QString("autostart [on|off]"));
        QCOMPARE(refusal({"taskbar", "hide"}), QString("taskbar [give-back]"));
        QCOMPARE(refusal({"store", "buy"}), QString("store [refresh]"));
        QCOMPARE(refusal({"notify"}), QString("notify <title> [<text>]"));
        QVERIFY(refusal({"sound"}).startsWith("sound <name>"));
        QVERIFY(refusal({"panel", "ushellnt.widget.clock"}).startsWith("no panel called"));
        QVERIFY(refusal({"mode", "party"}).startsWith("unknown mode \"party\""));
        QCOMPARE(msg({"mode"}), QString("off"));
        QVERIFY(refusal({"shortcut", "noSuchShortcut"}).startsWith("no shortcut called"));
        QVERIFY(refusal({"fly"}).startsWith("unknown command \"fly\""));
        QVERIFY(refusal({"fly"}).contains("Commands: ping, version"));
    }

    // `autostart` alone says what it knows (it asks nothing); `layout`
    // alone says whether the layout is locked.
    void statusAnswers()
    {
        bool ok = false;
        const QString autostart = msg({"autostart"}, &ok);
        QVERIFY(ok);
        QVERIFY(!autostart.isEmpty());
        QCOMPARE(msg({"layout"}, &ok), QString("unlocked"));
        QVERIFY(ok);
        const QString taskbar = msg({"taskbar"}, &ok);
        QVERIFY(ok);
        QVERIFY2(taskbar == "shown" || taskbar.startsWith("replaced"), qPrintable(taskbar)); // a bar is on screen
    }

    // `taskbar give-back`: Windows' taskbar until the shell restarts, and
    // `taskbar` says so from then on. Last: it stays so for this host.
    void taskbarGivenBack()
    {
        bool ok = false;
        const QString answer = msg({"taskbar", "give-back"}, &ok);
        QVERIFY(ok);
        QVERIFY2(answer.startsWith("Windows' taskbar is back"), qPrintable(answer));
        QCOMPARE(msg({"taskbar"}), QString("given back (until µShellNT restarts)"));
        QCOMPARE(msg({"taskbar", "give-back"}, &ok).left(24), QString("Windows' taskbar is back"));
        QVERIFY(ok);
    }
};

QTEST_MAIN(TestMsgCommands)
#include "tst_msgcommands.moc"
