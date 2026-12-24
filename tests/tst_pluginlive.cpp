// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Plugins switched without a restart (the plugin index's switch,
// PluginIndex::setTurnedOff, and its undo): a widget turned off leaves
// every bar at once - its tiles empty, its layout entry stays, no bar is
// built again - and its Control Center card closes; the provider of its
// service stops once no plugin that is on needs it (not restarted after
// its back-off), and keeps running while another one does; turned on, the
// widget is back in its places and its provider starts again; a plugin the
// administrator's policy keeps off cannot be turned on; undo restores.
// Made-up widgets and a made-up provider of media/1 on the mock's library
// (tests/plugins/test.mock), the mock itself for the dock's services; a
// policy file of its own (USHELLNT_POLICY_FILE) - nothing of the machine's.

#include "host.h"
#include "layouteditor.h"
#include "panels.h"
#include "pluginindex.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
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

namespace {

const char *const kProvider = "org.example.livemedia";
const char *const kCard = "card:org.example.livea/a";

void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(bytes);
}

QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
{
    if (!root)
        return nullptr;
    if (match(root))
        return root;
    const QList<QQuickItem *> children = root->childItems();
    for (QQuickItem *c : children)
        if (QQuickItem *found = findItem(c, match))
            return found;
    return nullptr;
}

QQuickItem *named(QQuickItem *root, const QString &name)
{
    return findItem(root, [&name](QQuickItem *i) { return i->objectName() == name; });
}

// A made-up widget asking for media/1: `ready` once its provider answers.
QByteArray widgetQml(const QByteArray &name)
{
    return "import QtQuick\nimport UShellNT\n\nItem {\n    objectName: \"" + name + "\"\n"
           "    implicitWidth: 24\n    implicitHeight: 24\n"
           "    readonly property var media: Services.get(\"media\", 1)\n"
           "    readonly property bool ready: media ? media.available : false\n"
           "    Item { objectName: \"" + name + "Popup\" }\n}\n";
}

QByteArray widgetManifest(const QByteArray &id, const QByteArray &extra)
{
    return "{ \"manifest\": 1, \"id\": \"" + id + "\", \"name\": { \"en\": \"" + id + "\" }, "
           "\"description\": \"Made up.\", \"version\": \"1.0.0\", \"api\": \"^0.1\", \"license\": \"MIT\", "
           "\"authors\": [\"someone\"], \"kind\": \"widget\", \"entry\": { \"qml\": \"W.qml\" }, "
           "\"requires\": { \"media\": \"^1\" }, \"widget\": { \"sizes\": [\"1x1\"] }" + extra + " }";
}

} // namespace

class TestPluginLive : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    QString path(const QString &name) const { return m_dir.filePath(name); }

    void widget(const QByteArray &id, const QByteArray &name, const QByteArray &extra = {})
    {
        const QString folder = path("plugins/" + QString::fromLatin1(id));
        writeFile(folder + "/plugin.json", widgetManifest(id, extra));
        writeFile(folder + "/W.qml", widgetQml(name));
    }

    // Every widget item of that objectName, on every bar.
    QList<QQuickItem *> shown(const QString &name) const
    {
        QList<QQuickItem *> found;
        for (Surface *s : m_host->surfaces()) {
            if (QQuickItem *item = named(s->rootObject(), name))
                found << item;
        }
        return found;
    }
    // On how many bars tile `instanceId` is on screen (visible, with room).
    int tilesShown(const QString &instanceId) const
    {
        int n = 0;
        for (Surface *s : m_host->surfaces()) {
            QQuickItem *tile = named(s->rootObject(), "tile:" + instanceId);
            if (tile && tile->isVisible() && tile->width() > 0)
                ++n;
        }
        return n;
    }
    // On how many bars tile `instanceId` exists at all (empty or not).
    int tilesThere(const QString &instanceId) const
    {
        int n = 0;
        for (Surface *s : m_host->surfaces())
            n += named(s->rootObject(), "tile:" + instanceId) ? 1 : 0;
        return n;
    }
    bool allReady(const QString &name) const
    {
        const QList<QQuickItem *> items = shown(name);
        if (items.size() != m_host->surfaces().size())
            return false;
        for (QQuickItem *i : items)
            if (!i->property("ready").toBool())
                return false;
        return true;
    }
    QVariantMap find(const QString &id) const
    {
        PluginIndex index;
        for (const QVariant &v : index.plugins())
            if (v.toMap().value("id").toString() == id)
                return v.toMap();
        return {};
    }
    QJsonArray turnedOff() const
    {
        return LayoutEditor::instance()->json().value("disabledPlugins").toArray();
    }
    bool inLayout(const QString &instanceId) const
    {
        return QJsonDocument(LayoutEditor::instance()->json()).toJson().contains("\"" + instanceId.toUtf8() + "\"");
    }
    QQuickItem *controlCenter() const
    {
        QQuickView *w = m_host->panels()->window("ushellnt.panel.control");
        return w ? w->rootObject() : nullptr;
    }
    QList<QPointer<Surface>> bars() const
    {
        QList<QPointer<Surface>> list;
        for (Surface *s : m_host->surfaces())
            list << QPointer<Surface>(s);
        return list;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_CONFIG_DIR", path("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", path("state").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", path("machine").toLocal8Bit());
        // The administrator keeps one of the widgets off.
        writeFile(path("policy.json"), "{ \"disablePlugins\": [\"org.example.livepolicy\"] }");
        qputenv("USHELLNT_POLICY_FILE", path("policy.json").toLocal8Bit());

        // A provider of media/1 only, above the mock (which gives the dock
        // its windows): the mock's own library, a manifest of its own.
        writeFile(path("plugins/org.example.livemedia/plugin.json"),
                  "{ \"manifest\": 1, \"id\": \"org.example.livemedia\", \"name\": \"Made-up media\", "
                  "\"version\": \"1.0.0\", \"api\": \"^0.1\", \"license\": \"MIT\", \"kind\": \"provider\", "
                  "\"entry\": { \"library\": \"ushellnt_test_mock\" }, "
                  "\"provides\": [ { \"service\": \"media\", \"version\": \"1.0\", \"priority\": 2000 } ] }");
        widget("org.example.livea", "livea",
               ", \"cards\": [ { \"id\": \"a\", \"qml\": \"Card.qml\", \"name\": { \"en\": \"Live A\" }, \"order\": 1 } ]");
        writeFile(path("plugins/org.example.livea/Card.qml"),
                  "import QtQuick\n\nItem {\n    objectName: \"liveaCard\"\n    implicitWidth: 200\n    implicitHeight: 40\n}\n");
        widget("org.example.liveb", "liveb");
        widget("org.example.livepolicy", "livepolicy");

        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        writeFile(path("layout.json"),
                  "{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                  "{ \"plugin\": \"ushellnt.widget.clock\", \"id\": \"c1\" }, "
                  "{ \"plugin\": \"org.example.livea\", \"id\": \"a1\" }, "
                  "{ \"plugin\": \"org.example.liveb\", \"id\": \"b1\" }, "
                  "{ \"plugin\": \"org.example.livepolicy\", \"id\": \"p1\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {path("plugins"), TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->surfaces().isEmpty(), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(allReady("livea") && allReady("liveb"), TestTime::ms(20000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        // Who asked for media/1: the two widgets, by name - not "the core".
        const QStringList asked = m_host->services()->askedBy("media", 1);
        QVERIFY2(asked.contains("org.example.livea") && asked.contains("org.example.liveb"), qPrintable(asked.join(", ")));
        QVERIFY2(!asked.contains("core"), qPrintable(asked.join(", ")));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // One of the two widgets off: gone from every bar at once, its layout
    // entry kept, no bar built again - and the provider, which the other
    // one still needs, keeps running.
    void providerStillNeededKeepsRunning()
    {
        const QList<QPointer<Surface>> before = bars();
        const int running = m_host->services()->running();
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.livea", true), QString());
        QTRY_VERIFY_WITH_TIMEOUT(shown("livea").isEmpty(), TestTime::ms(5000));
        QVERIFY(shown("liveaPopup").isEmpty()); // what the widget opened goes with it
        QCOMPARE(tilesShown("a1"), 0);
        QCOMPARE(tilesThere("a1"), int(m_host->surfaces().size())); // an empty tile, in its place
        QVERIFY(inLayout("a1"));
        QCOMPARE(turnedOff(), QJsonArray({"org.example.livea"}));
        QVERIFY(bars() == before); // the same bars: nothing was built again
        QCOMPARE(tilesShown("b1"), int(m_host->surfaces().size()));
        QVERIFY(!m_host->services()->providerParked(kProvider));
        QCOMPARE(m_host->services()->running(), running);
        QVERIFY(allReady("liveb"));
        QCOMPARE(find("org.example.livea").value("restart").toBool(), false);
    }

    // The other one off too: nobody that is on needs media/1 any more - its
    // provider stops, and is not started again after its back-off.
    void unusedProviderStops()
    {
        const int running = m_host->services()->running();
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.liveb", true), QString());
        QTRY_VERIFY_WITH_TIMEOUT(shown("liveb").isEmpty(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->providerParked(kProvider), TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(m_host->services()->running(), running - 1, TestTime::ms(5000));
        QVERIFY(m_host->services()->allAvailable()); // a stopped provider is not waited for
        // Longer than the first back-off (1 s) and a held start's gap: still stopped.
        QTest::qWait(TestTime::ms(2500));
        QVERIFY(m_host->services()->providerParked(kProvider));
        QCOMPARE(m_host->services()->running(), running - 1);
        QVERIFY(!m_host->services()->providerDisabled(kProvider)); // not counted as crashes
        // The mock (the dock's windows) runs on: the core and the dock need it.
        QVERIFY(!m_host->services()->providerParked("test.mock"));
    }

    // On again: back in its places on every bar, the same bars, and its
    // provider started again on demand.
    void reenableBringsTilesBack()
    {
        const QList<QPointer<Surface>> before = bars();
        const int running = m_host->services()->running();
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.livea", false), QString());
        QTRY_COMPARE_WITH_TIMEOUT(int(shown("livea").size()), int(m_host->surfaces().size()), TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(tilesShown("a1"), int(m_host->surfaces().size()), TestTime::ms(5000));
        QVERIFY(bars() == before);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->services()->providerParked(kProvider), TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(m_host->services()->running(), running + 1, TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(allReady("livea"), TestTime::ms(20000));
        QCOMPARE(tilesShown("b1"), 0); // the other one stays off
        QCOMPARE(turnedOff(), QJsonArray({"org.example.liveb"}));
        QCOMPARE(find("org.example.livea").value("restart").toBool(), false);
    }

    // What the administrator keeps off has no switch, and stays off: no
    // tile shown, no widget made.
    void policyStaysOff()
    {
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.livepolicy", false), QString("policy"));
        const QVariantMap p = find("org.example.livepolicy");
        QCOMPARE(p.value("loaded").toBool(), false);
        QCOMPARE(p.value("off").toBool(), true);
        QCOMPARE(p.value("canSwitch").toBool(), false);
        QCOMPARE(p.value("fixed").toString(), QString("policy"));
        QVERIFY(shown("livepolicy").isEmpty());
        QCOMPARE(tilesShown("p1"), 0);
        QVERIFY(inLayout("p1"));
        QVERIFY(!turnedOff().contains("org.example.livepolicy"));
    }

    // One switch is one undo step, and its undo goes the same way: the
    // widget back on every bar without a restart.
    void undoRestores()
    {
        const QList<QPointer<Surface>> before = bars();
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.livea", true), QString());
        QTRY_VERIFY_WITH_TIMEOUT(shown("livea").isEmpty(), TestTime::ms(5000));
        QCOMPARE(turnedOff(), QJsonArray({"org.example.livea", "org.example.liveb"}));
        QVERIFY(LayoutEditor::instance()->undo());
        QTRY_COMPARE_WITH_TIMEOUT(int(shown("livea").size()), int(m_host->surfaces().size()), TestTime::ms(5000));
        QCOMPARE(turnedOff(), QJsonArray({"org.example.liveb"}));
        QCOMPARE(find("org.example.livea").value("loaded").toBool(), true);
        QVERIFY(bars() == before);
        QTRY_VERIFY_WITH_TIMEOUT(allReady("livea"), TestTime::ms(20000));
        // And redo turns it off again.
        QVERIFY(LayoutEditor::instance()->redo());
        QTRY_VERIFY_WITH_TIMEOUT(shown("livea").isEmpty(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->providerParked(kProvider), TestTime::ms(5000));
    }

    // Its Control Center card, open when it is turned off: closes. Last:
    // the Control Center's own Now Playing card asks for media/1 too, and
    // a plugin that is on needs the provider from then on (the tests above
    // see it stop).
    void openCardCloses()
    {
        PluginIndex index;
        QCOMPARE(index.setTurnedOff("org.example.livea", false), QString()); // off since the redo above
        QTRY_COMPARE_WITH_TIMEOUT(int(shown("livea").size()), int(m_host->surfaces().size()), TestTime::ms(5000));
        bool ok = false;
        m_host->command({"control", "open"}, &ok);
        QTRY_VERIFY_WITH_TIMEOUT(controlCenter(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(named(controlCenter(), kCard), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(named(controlCenter(), "liveaCard"), TestTime::ms(5000));
        QCOMPARE(index.setTurnedOff("org.example.livea", true), QString());
        QTRY_VERIFY_WITH_TIMEOUT(!named(controlCenter(), "liveaCard"), TestTime::ms(5000));
        QVERIFY(!named(controlCenter(), kCard));
        QTRY_VERIFY_WITH_TIMEOUT(shown("livea").isEmpty(), TestTime::ms(5000));
        // On again: the card is back in the open Control Center.
        QCOMPARE(index.setTurnedOff("org.example.livea", false), QString());
        QTRY_VERIFY_WITH_TIMEOUT(named(controlCenter(), "liveaCard"), TestTime::ms(5000));
        m_host->command({"control", "close"}, &ok);
    }
};

QTEST_MAIN(TestPluginLive)
#include "tst_pluginlive.moc"
