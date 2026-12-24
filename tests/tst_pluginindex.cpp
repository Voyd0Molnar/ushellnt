// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The plugin index: PluginIndex lists the installed plugins with their
// state and permissions, and the panel says them in plain words. Made-up
// plugins in a folder of their own stand next to the real ones. Plugins are
// added from a folder or an archive into a made-up user plugin folder,
// removed and put back; turned off and on while the shell runs; one in the
// user's folder may not stand in for an official one; `msg reload` finds
// one copied in by hand.

#include "host.h"
#include "layoutio.h"
#include "panels.h"
#include "pluginindex.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlEngineExtensionPlugin>
#include <QStandardPaths>
#include <QUrl>
#include <QQuickItem>
#include <QQuickView>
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

class TestPluginIndex : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void plugin(const QString &folder, const QByteArray &json)
    {
        pluginAt(m_dir.filePath("plugins/" + folder), json);
    }
    void pluginAt(const QString &dir, const QByteArray &json)
    {
        QDir().mkpath(dir);
        QFile f(dir + "/plugin.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
        QFile qml(dir + "/W.qml");
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write("import QtQuick\nItem {}\n");
    }
    static QByteArray widget(const QByteArray &id, const QByteArray &extra)
    {
        return "{ \"manifest\": 1, \"id\": \"" + id + "\", \"name\": { \"en\": \"" + id +
               " name\" }, \"description\": \"Made up.\", \"version\": \"1.2.3\", \"api\": \"^0.1\", "
               "\"license\": \"MIT\", \"authors\": [\"someone\"], \"kind\": \"widget\", \"entry\": { \"qml\": \"W.qml\" }" +
               extra + " }";
    }
    // One `ushellnt check` passes (a widget says its sizes): it may be added.
    static QByteArray installable(const QByteArray &id, const QByteArray &extra)
    {
        return widget(id, ", \"widget\": { \"sizes\": [\"1x1\"] }" + extra);
    }
    QString userDir() const { return m_dir.filePath("user-plugins"); }
    Host::Options options(const QString &layout) const
    {
        Host::Options o;
        o.pluginRoots = {m_dir.filePath("plugins"), userDir(), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.userPluginRoot = userDir();
        o.layoutPath = layout;
        return o;
    }
    // The plugins the first bar's slot shows ("!": as an error tile). A
    // turned-off plugin's entry stays in the list as an empty tile: not shown.
    QStringList shownIn(const QString &slot)
    {
        QStringList ids;
        const QList<Surface *> surfaces = m_host->surfaces();
        if (!surfaces.isEmpty())
            for (const QVariant &w : surfaces.first()->widgets(slot)) {
                const QString plugin = w.toMap().value("plugin").toString();
                if (!m_host->registry().find(plugin) && m_host->registry().turnedOff(plugin))
                    continue;
                ids << plugin + (w.toMap().contains("error") ? "!" : "");
            }
        return ids;
    }
    QQuickItem *openPanel()
    {
        if (!m_host->panels()->open("ushellnt.panel.plugins"))
            return nullptr;
        QQuickView *w = nullptr;
        for (int i = 0; i < 200 && !(w && w->rootObject()); ++i) {
            QTest::qWait(25);
            w = m_host->panels()->window("ushellnt.panel.plugins");
        }
        return w ? w->rootObject() : nullptr;
    }
    QVariantMap find(const QString &id)
    {
        PluginIndex index;
        for (const QVariant &v : index.plugins())
            if (v.toMap().value("id").toString() == id)
                return v.toMap();
        return {};
    }
    static QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = findItem(c, match))
                return found;
        return nullptr;
    }
    static QQuickItem *named(QQuickItem *root, const QString &name)
    {
        return findItem(root, [&](QQuickItem *i) { return i->objectName() == name; });
    }

private slots:
    void initTestCase()
    {
        const QByteArray other = currentPlatform() == "windows" ? "linux" : "windows";
        plugin("org.example.weatherish",
               widget("org.example.weatherish",
                      ", \"permissions\": { \"network\": [\"api.example.com\", \"*.tiles.example.org\"], \"secrets\": true, "
                      "\"files\": [\"documents\"], \"launch\": true, \"processes\": true }"));
        plugin("org.example.quiet", widget("org.example.quiet", ""));
        plugin("org.example.elsewhere", widget("org.example.elsewhere", ", \"platforms\": [\"" + other + "\"]"));
        plugin("org.example.broken", "{ not json");

        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.clock\" }, { \"plugin\": \"org.example.quiet\" } ] } } ] }");
        f.close();
        QDir().mkpath(userDir());
        m_host = new Host(options(f.fileName()));
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
        PluginIndex index;
        QVERIFY(index.plugins().isEmpty()); // no host, no list
    }

    // Each plugin with what it is, whether it runs and what it may do.
    void listsPluginsWithPermissions()
    {
        const QVariantMap w = find("org.example.weatherish");
        QVERIFY(!w.isEmpty());
        QCOMPARE(w.value("name").toString(), "org.example.weatherish name");
        QCOMPARE(w.value("kind").toString(), "widget");
        QCOMPARE(w.value("version").toString(), "1.2.3");
        QCOMPARE(w.value("loaded").toBool(), true);
        QCOMPARE(w.value("reason").toString(), "");
        QCOMPARE(w.value("official").toBool(), false);
        QStringList perms;
        for (const QVariant &p : w.value("permissions").toList())
            perms << p.toMap().value("kind").toString() + "=" + p.toMap().value("detail").toString();
        QCOMPARE(perms, QStringList({"network=api.example.com", "network=*.tiles.example.org", "secrets=", "launch=",
                                     "processes=", "files=documents"}));

        QVERIFY(find("org.example.quiet").value("permissions").toList().isEmpty());

        const QVariantMap away = find("org.example.elsewhere");
        QCOMPARE(away.value("loaded").toBool(), false);
        QCOMPARE(away.value("reason").toString(), "not for " + currentPlatform());
        QCOMPARE(away.value("name").toString(), "org.example.elsewhere name"); // read again for the list
        QVERIFY(!away.value("platforms").toStringList().isEmpty());

        const QVariantMap broken = find("org.example.broken");
        QCOMPARE(broken.value("loaded").toBool(), false);
        QVERIFY(broken.value("reason").toString().contains("JSON"));

        // The shell's own: official, and a provider says what it provides.
        const QVariantMap sysstats = find("ushellnt.sysstats");
        QCOMPARE(sysstats.value("official").toBool(), true);
        QVERIFY(sysstats.value("provides").toStringList().contains("sysstats/1.0"));
        QVERIFY(find("ushellnt.widget.disks").value("requires").toStringList().contains("sysstats ^1"));

        // Loaded ones first.
        PluginIndex index;
        bool seenNotLoaded = false;
        for (const QVariant &v : index.plugins()) {
            if (!v.toMap().value("loaded").toBool())
                seenNotLoaded = true;
            else
                QVERIFY2(!seenNotLoaded, qPrintable(v.toMap().value("id").toString()));
        }
    }

    // The panel: in the panels list (so in the palette and `msg panel`),
    // and the permissions in plain words.
    void panelSaysItPlainly()
    {
        bool ok = false;
        QVERIFY(m_host->command({"panels"}, &ok).contains("ushellnt.panel.plugins\t"));
        QVERIFY(m_host->panels()->open("ushellnt.panel.plugins"));
        QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.plugins") &&
                    m_host->panels()->window("ushellnt.panel.plugins")->rootObject());
        QQuickItem *panel = m_host->panels()->window("ushellnt.panel.plugins")->rootObject();
        QVERIFY(named(panel, "summary")->property("text").toString().contains("not running"));

        QQuickItem *filter = named(panel, "filter");
        filter->setProperty("text", "weatherish");
        QTRY_VERIFY(named(panel, "plugin:org.example.weatherish"));
        QQuickItem *card = named(panel, "plugin:org.example.weatherish");
        auto text = [&](const QString &name) {
            QQuickItem *i = named(card, name);
            return i ? i->property("text").toString() : QString("(no %1)").arg(name);
        };
        QCOMPARE(text("perm:network:api.example.com"), QString("•  Connects to api.example.com"));
        QCOMPARE(text("perm:network:*.tiles.example.org"), QString("•  Connects to tiles.example.org and its subdomains"));
        QCOMPARE(text("perm:secrets"), QString("•  Keeps and uses its own keys and passwords"));
        QCOMPARE(text("perm:files:documents"), QString("•  Reads files in your Documents folder"));
        QCOMPARE(text("perm:launch"), QString("•  Opens apps, files and web pages"));
        QCOMPARE(text("perm:processes"), QString("•  Runs programs on this computer and reads what they print"));
        QVERIFY(!named(card, "noPermissions")->isVisible());
        QCOMPARE(text("status"), QString("Running"));
        QVERIFY(text("facts").contains("from a development folder"));

        // A filter by permission words finds it too.
        filter->setProperty("text", "Documents folder");
        QTRY_VERIFY(named(panel, "plugin:org.example.weatherish"));
        QVERIFY(!named(panel, "plugin:org.example.quiet"));

        filter->setProperty("text", "org.example.quiet");
        QTRY_VERIFY(named(panel, "plugin:org.example.quiet"));
        QVERIFY(named(named(panel, "plugin:org.example.quiet"), "noPermissions")->isVisible());

        // Only those not running, with why.
        filter->setProperty("text", "elsewhere");
        named(panel, "problemsOnly")->setProperty("checked", true);
        QMetaObject::invokeMethod(named(panel, "problemsOnly"), "toggled");
        QTRY_VERIFY(named(panel, "plugin:org.example.elsewhere"));
        QQuickItem *away = named(panel, "plugin:org.example.elsewhere");
        QCOMPARE(named(away, "status")->property("text").toString(), QString("Not running"));
        QVERIFY(named(away, "reason")->property("text").toString().startsWith("Not made for this system"));
        filter->setProperty("text", "org.example.quiet"); // running: hidden now
        QTRY_VERIFY(!named(panel, "plugin:org.example.quiet"));
        QVERIFY(named(panel, "empty")->isVisible());

        m_host->panels()->close("ushellnt.panel.plugins");
    }

    // Off and on: the layout's list, one undo step each, from the next
    // start; the bars, the theme in use and this list stay on.
    void turnOffAndOn()
    {
        PluginIndex index;
        auto onDisk = [this] {
            QFile f(m_dir.filePath("layout.json"));
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object().value("disabledPlugins").toArray()
                                               : QJsonArray();
        };
        QCOMPARE(index.setTurnedOff("org.example.quiet", true), QString());
        QTRY_COMPARE(onDisk(), QJsonArray({"org.example.quiet"}));
        // A widget: off at once, and gone from the dock (no error tile).
        QTRY_COMPARE(find("org.example.quiet").value("loaded").toBool(), false);
        QVariantMap quiet = find("org.example.quiet");
        QCOMPARE(quiet.value("off").toBool(), true);
        QCOMPARE(quiet.value("reason").toString(), QString("turned off by you"));
        QCOMPARE(quiet.value("restart").toBool(), false);
        QCOMPARE(quiet.value("live").toBool(), true);
        QCOMPARE(quiet.value("canSwitch").toBool(), true);
        QTRY_COMPARE(shownIn("end"), QStringList({"ushellnt.widget.clock"}));

        QCOMPARE(index.setTurnedOff("ushellnt.dock", true), QString("surface"));
        QCOMPARE(index.setTurnedOff("ushellnt.theme.liquid", true), QString("theme"));
        QCOMPARE(index.setTurnedOff("ushellnt.panel.plugins", true), QString("self"));
        QCOMPARE(index.setTurnedOff("org.example.nowhere", true), QString("unknown"));
        QCOMPARE(find("ushellnt.dock").value("fixed").toString(), QString("surface"));
        QCOMPARE(find("ushellnt.dock").value("canSwitch").toBool(), false);
        QCOMPARE(onDisk().size(), 1);

        // Locked: nothing changes.
        QVERIFY(LayoutIO::setLocked(true));
        QCOMPARE(index.setTurnedOff("org.example.quiet", false), QString("locked"));
        QCOMPARE(find("org.example.quiet").value("canSwitch").toBool(), false);
        QVERIFY(LayoutIO::setLocked(false));

        // The panel's switch: on again, and said so.
        QVERIFY(m_host->panels()->open("ushellnt.panel.plugins"));
        QTRY_VERIFY(m_host->panels()->window("ushellnt.panel.plugins") &&
                    m_host->panels()->window("ushellnt.panel.plugins")->rootObject());
        QQuickItem *panel = m_host->panels()->window("ushellnt.panel.plugins")->rootObject();
        named(panel, "problemsOnly")->setProperty("checked", false);
        QMetaObject::invokeMethod(named(panel, "problemsOnly"), "toggled");
        named(panel, "filter")->setProperty("text", "org.example.quiet");
        QTRY_VERIFY(named(panel, "plugin:org.example.quiet"));
        QQuickItem *card = named(panel, "plugin:org.example.quiet");
        QCOMPARE(named(card, "status")->property("text").toString(), QString("Not running"));
        QVERIFY(!named(card, "restart")->isVisible()); // a widget waits for no restart
        QQuickItem *toggle = named(card, "switch");
        QCOMPARE(toggle->property("checked").toBool(), false);
        toggle->setProperty("checked", true);
        QMetaObject::invokeMethod(toggle, "toggled");
        QTRY_COMPARE(onDisk(), QJsonArray());
        QCOMPARE(named(panel, "message")->property("text").toString(), QString("Turned on."));
        // Back in the dock, where it was.
        QTRY_COMPARE(shownIn("end"), QStringList({"ushellnt.widget.clock", "org.example.quiet"}));
        QTRY_COMPARE(find("org.example.quiet").value("loaded").toBool(), true);

        // The dock's switch cannot move, and says why.
        named(panel, "filter")->setProperty("text", "ushellnt.dock");
        QTRY_VERIFY(named(panel, "plugin:ushellnt.dock"));
        QQuickItem *dock = named(panel, "plugin:ushellnt.dock");
        QCOMPARE(named(dock, "switch")->property("enabled").toBool(), false);
        QCOMPARE(named(dock, "fixed")->property("text").toString(), QString("Cannot be turned off: your layout shows this bar."));
        m_host->panels()->close("ushellnt.panel.plugins");
    }

    // A service (a provider) turned off and on: at once too, nothing waits
    // for a restart (tst_pluginlive: its program stops and starts).
    void providerSwitchesLive()
    {
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("ushellnt.sysstats", true), QString());
        QTRY_COMPARE(find("ushellnt.sysstats").value("loaded").toBool(), false);
        QVariantMap p = find("ushellnt.sysstats");
        QCOMPARE(p.value("live").toBool(), true);
        QCOMPARE(p.value("restart").toBool(), false);
        QCOMPARE(index.setTurnedOff("ushellnt.sysstats", false), QString());
        QTRY_COMPARE(find("ushellnt.sysstats").value("loaded").toBool(), true);
        QCOMPARE(find("ushellnt.sysstats").value("restart").toBool(), false);
    }

    // A folder the user picked: what it is and asks, then - once they say
    // yes in the panel - copied into their plugin folder and shown at once.
    void installFromFolder()
    {
        const QString picked = m_dir.filePath("picked/org.example.added");
        pluginAt(picked, installable("org.example.added", ", \"permissions\": { \"network\": [\"api.example.net\"] }"));
        QVERIFY(!find("org.example.added").value("loaded").toBool());

        QQuickItem *panel = openPanel();
        QVERIFY(panel);
        QVERIFY(named(panel, "addFolder")->isVisible()); // PluginIndex.canInstall
        QMetaObject::invokeMethod(panel, "offerFrom", Q_ARG(QVariant, QUrl::fromLocalFile(picked)));
        QTRY_VERIFY(named(panel, "offer")->isVisible());
        QVERIFY(named(panel, "offerTitle")->property("text").toString().startsWith("Add org.example.added name?"));
        QQuickItem *perm = named(panel, "offerPerm:network:api.example.net");
        QVERIFY(perm);
        QCOMPARE(perm->property("text").toString(), QString("•  Connects to api.example.net"));
        QVERIFY(named(panel, "offerAdd")->isVisible());
        QVERIFY(!QFile::exists(userDir() + "/org.example.added/plugin.json")); // nothing copied before the yes

        QMetaObject::invokeMethod(named(panel, "offerAdd"), "clicked");
        QTRY_VERIFY(!named(panel, "offer")->isVisible());
        QVERIFY(QFile::exists(userDir() + "/org.example.added/plugin.json"));
        QVERIFY(QFile::exists(picked + "/plugin.json")); // a copy: the picked folder stays
        QTRY_COMPARE(find("org.example.added").value("loaded").toBool(), true);
        const QVariantMap added = find("org.example.added");
        QCOMPARE(added.value("source").toString(), QString("user"));
        QCOMPARE(added.value("official").toBool(), false);
        QCOMPARE(added.value("removable").toBool(), true);
        QCOMPARE(named(panel, "message")->property("text").toString(), QString("org.example.added name is added."));
        // Its widget may go on a bar now, without a restart.
        bool ok = false;
        QVERIFY(m_host->command({"plugins"}, &ok).contains("org.example.added\t"));
        PluginIndex index;

        // The same plugin again: it would replace the one there.
        QVariantMap again = index.inspect(picked);
        QCOMPARE(again.value("ok").toBool(), true);
        QCOMPARE(again.value("replaces").toBool(), true);
        index.dismiss();
        QCOMPARE(index.install(), QString("nothing"));
        m_host->panels()->close("ushellnt.panel.plugins");
    }

    // An archive (.tar.gz here; Windows' own tar reads .zip too) with a
    // folder around the plugin.
    void installFromArchive()
    {
        const QString tar =
#ifdef Q_OS_WIN
            QFile::exists(qEnvironmentVariable("SystemRoot") + "/System32/tar.exe") ? qEnvironmentVariable("SystemRoot") + "/System32/tar.exe" :
#endif
            QStandardPaths::findExecutable("tar");
        if (tar.isEmpty())
            QSKIP("no tar here");
        pluginAt(m_dir.filePath("packing/org.example.packed"), installable("org.example.packed", ""));
        const QString archive = m_dir.filePath("packed.tar.gz");
        QCOMPARE(QProcess::execute(tar, {"-czf", QDir::toNativeSeparators(archive), "-C", QDir::toNativeSeparators(m_dir.filePath("packing")),
                                         "org.example.packed"}),
                 0);
        PluginIndex index;
        const QVariantMap offer = index.inspect(archive);
        QVERIFY2(offer.value("ok").toBool(), qPrintable(offer.value("problems").toStringList().join("; ")));
        QCOMPARE(offer.value("id").toString(), QString("org.example.packed"));
        QVERIFY(offer.value("permissions").toList().isEmpty());
        QCOMPARE(index.install(), QString());
        QTRY_COMPARE(find("org.example.packed").value("loaded").toBool(), true);
        QVERIFY(QFile::exists(userDir() + "/org.example.packed/W.qml"));
    }

    // What is not a plugin, or not one that may be added, is refused with
    // why, and nothing is copied.
    void refusesInvalid()
    {
        PluginIndex index;
        // A broken manifest.
        pluginAt(m_dir.filePath("bad/org.example.bad"), "{ not json");
        QVariantMap offer = index.inspect(m_dir.filePath("bad/org.example.bad"));
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(!offer.value("problems").toStringList().isEmpty());
        QCOMPARE(index.install(), QString("nothing"));
        QVERIFY(!QFileInfo::exists(userDir() + "/org.example.bad"));
        // A manifest the schema refuses (an unknown key).
        pluginAt(m_dir.filePath("bad2/org.example.odd"), widget("org.example.odd", ", \"colour\": \"red\""));
        offer = index.inspect(m_dir.filePath("bad2/org.example.odd"));
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(offer.value("problems").toStringList().join(" ").contains("unknown key"));
        // A folder with two plugins: which one?
        pluginAt(m_dir.filePath("two/org.example.one"), installable("org.example.one", ""));
        pluginAt(m_dir.filePath("two/org.example.other"), installable("org.example.other", ""));
        offer = index.inspect(m_dir.filePath("two"));
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(offer.value("problems").toStringList().join(" ").contains("2 plugins"));
        // Nothing from the network.
        offer = index.inspect("https://example.com/plugin.zip");
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(offer.value("problems").toStringList().join(" ").contains("nothing is downloaded"));
        // Nothing there.
        QCOMPARE(index.inspect(m_dir.filePath("nowhere")).value("ok").toBool(), false);
        // Locked: nothing is added.
        QVERIFY(LayoutIO::setLocked(true));
        offer = index.inspect(m_dir.filePath("two/org.example.one"));
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(!index.canInstall());
        QVERIFY(LayoutIO::setLocked(false));
        QVERIFY(index.canInstall());
    }

    // An id in ushellnt.* may not come from the user's folder: neither
    // added nor, copied there by hand, loaded in place of the official one.
    void reservedIdCannotStandIn()
    {
        PluginIndex index;
        const QString fake = m_dir.filePath("fake/ushellnt.widget.clock");
        pluginAt(fake, widget("ushellnt.widget.clock", ""));
        const QVariantMap offer = index.inspect(fake);
        QCOMPARE(offer.value("ok").toBool(), false);
        QVERIFY(offer.value("problems").toStringList().join(" ").contains("ushellnt.*"));

        // By hand into the user's folder, then looked for again.
        pluginAt(userDir() + "/sneaky-clock", widget("ushellnt.widget.clock", ""));
        bool ok = false;
        m_host->command({"plugins", "rescan"}, &ok);
        QVERIFY(ok);
        QVariantMap official, sneaky;
        for (const QVariant &v : index.plugins()) {
            const QVariantMap e = v.toMap();
            if (e.value("id").toString() != "ushellnt.widget.clock")
                continue;
            if (e.value("folder").toString().endsWith("sneaky-clock"))
                sneaky = e;
            else
                official = e;
        }
        QCOMPARE(official.value("loaded").toBool(), true);
        QCOMPARE(official.value("official").toBool(), true);
        QVERIFY(official.value("folder").toString().startsWith(TEST_SOURCE));
        QVERIFY(!sneaky.isEmpty());
        QCOMPARE(sneaky.value("loaded").toBool(), false);
        QCOMPARE(sneaky.value("official").toBool(), false);
        QCOMPARE(sneaky.value("source").toString(), QString("user"));
        QVERIFY(sneaky.value("reason").toString().startsWith("ushellnt.* ids"));
        // The dock's clock is the official one.
        for (Surface *s : m_host->surfaces())
            for (const QVariant &w : s->widgets("end"))
                if (w.toMap().value("plugin").toString() == "ushellnt.widget.clock")
                    QVERIFY(w.toMap().value("url").toUrl().toLocalFile().startsWith(TEST_SOURCE));
        QVERIFY(QDir(userDir() + "/sneaky-clock").removeRecursively());
        m_host->command({"plugins", "rescan"}, &ok);
    }

    // The user's own plugin is removed (kept aside) and put back; the
    // shell's own and a development folder's are not removed.
    void removeAndPutBack()
    {
        PluginIndex index;
        QCOMPARE(find("org.example.added").value("loaded").toBool(), true);
        QCOMPARE(index.remove("ushellnt.widget.clock"), QString("official"));
        QCOMPARE(index.remove("org.example.quiet"), QString("other"));
        QCOMPARE(index.remove("org.example.nowhere"), QString("unknown"));

        QQuickItem *panel = openPanel();
        QVERIFY(panel);
        named(panel, "filter")->setProperty("text", "org.example.added");
        QTRY_VERIFY(named(panel, "plugin:org.example.added"));
        QQuickItem *remove = named(named(panel, "plugin:org.example.added"), "remove");
        QVERIFY(remove && remove->isVisible());
        QMetaObject::invokeMethod(remove, "clicked");
        QTRY_VERIFY(find("org.example.added").isEmpty());
        QVERIFY(!QFileInfo::exists(userDir() + "/org.example.added"));
        QVERIFY(QFile::exists(userDir() + "/.removed/org.example.added/plugin.json"));
        QVERIFY(index.removedIds().contains("org.example.added"));
        QVERIFY(named(panel, "putBack")->isVisible());

        QMetaObject::invokeMethod(named(panel, "putBack"), "clicked");
        QTRY_COMPARE(find("org.example.added").value("loaded").toBool(), true);
        QVERIFY(QFile::exists(userDir() + "/org.example.added/plugin.json"));
        QVERIFY(!index.removedIds().contains("org.example.added"));
        m_host->panels()->close("ushellnt.panel.plugins");
    }

    // A plugin copied in by hand shows after `msg reload` (and `msg
    // plugins rescan`), without a restart.
    void reloadFindsNewOnes()
    {
        pluginAt(userDir() + "/org.example.dropped", widget("org.example.dropped", ""));
        QVERIFY(find("org.example.dropped").isEmpty());
        bool ok = false;
        const QString answer = m_host->command({"reload"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.contains("new: org.example.dropped"), qPrintable(answer));
        QCOMPARE(find("org.example.dropped").value("loaded").toBool(), true);
        QCOMPARE(find("org.example.dropped").value("source").toString(), QString("user"));
        const QString list = m_host->command({"plugins"}, &ok);
        QVERIFY(list.contains("org.example.dropped\t1.2.3\twidget\tuser"));
        QVERIFY(list.contains("ushellnt.widget.clock\t"));
        // Nothing new: said so.
        QVERIFY(m_host->command({"plugins", "rescan"}, &ok).startsWith(QString::number(m_host->registry().plugins().size()) + " plugin(s)"));
    }

    // At the next start the listed plugin is not loaded, with its reason; a
    // bar the layout uses is loaded even when listed by hand.
    void nextStartLeavesThemOut()
    {
        delete m_host;
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"disabledPlugins\": [\"org.example.quiet\", \"ushellnt.dock\"], "
                "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        m_host = new Host(options(f.fileName()));
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        const QVariantMap quiet = find("org.example.quiet");
        QCOMPARE(quiet.value("loaded").toBool(), false);
        QCOMPARE(quiet.value("reason").toString(), QString("turned off by you"));
        QCOMPARE(quiet.value("off").toBool(), true);
        QCOMPARE(quiet.value("restart").toBool(), false);
        QCOMPARE(quiet.value("canSwitch").toBool(), true);
        const QVariantMap dock = find("ushellnt.dock");
        QCOMPARE(dock.value("loaded").toBool(), true);
        QCOMPARE(dock.value("canSwitch").toBool(), true); // listed by hand: may be taken off the list
        QVERIFY(!m_host->surfaces().isEmpty());
    }
};

QTEST_MAIN(TestPluginIndex)
#include "tst_pluginindex.moc"
