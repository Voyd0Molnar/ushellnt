// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The official plugins' QML compiled ahead (core/host/qmlprewarm.h): what
// is planned (official panels, then widgets; never a third party's, never
// what the bars already show), that a file is only compiled, and that a
// plugin compiled ahead is still told apart from another by the core
// (core/host/caller.h): the official panel that asks for "launch" may,
// the third party's panel that asks for nothing may not.

#include "testtime.h"
#include "host.h"
#include "panels.h"
#include "pluginregistry.h"
#include "qmlprewarm.h"
#include "serviceregistry.h"
#include "surface.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_LAUNCH_FAKE", "1"); // never open anything, even outside ctest
    return true;
}();

class TestPrewarm : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;
    const QString kWarm = QStringLiteral("ushellnt.test.warmpanel");
    const QString kWidget = QStringLiteral("ushellnt.test.warmwidget");
    const QString kBroken = QStringLiteral("ushellnt.test.brokenpanel");
    const QString kOnBar = QStringLiteral("ushellnt.test.onbar");
    const QString kCold = QStringLiteral("org.example.coldpanel");

    void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    void plugin(const QString &id, const QByteArray &kind, const QByteArray &permissions, const QByteArray &qml)
    {
        const QString dir = m_dir.filePath("plugins/" + id);
        const QByteArray extra = kind == "panel" ? QByteArray(", \"panel\": { \"width\": 320, \"height\": 200 }")
                                                 : QByteArray(", \"widget\": { \"sizes\": [\"1x1\"] }");
        write(dir + "/plugin.json",
              "{ \"manifest\": 1, \"id\": \"" + id.toUtf8() + "\", \"name\": \"Probe\", \"version\": \"1.0.0\", "
              "\"api\": \"^0.1\", \"license\": \"MIT\", \"kind\": \"" + kind + "\", \"entry\": { \"qml\": \"Main.qml\" }, "
              "\"permissions\": " + permissions + extra + " }");
        write(dir + "/Main.qml", qml);
    }
    // A panel that uses a type of its own folder (compiled with it) and asks
    // the core what it may do.
    static QByteArray panelQml(const QString &id)
    {
        return "import QtQuick\n"
               "import UShellNT\n"
               "Item {\n"
               "    objectName: \"probe:" + id.toUtf8() + "\"\n"
               "    width: 100; height: 100\n"
               "    function may(p) { return Shell.may(p) }\n"
               "    Part { anchors.fill: parent }\n"
               "}\n";
    }
    void writePlugins()
    {
        plugin(kWarm, "panel", "{ \"launch\": true }", panelQml(kWarm));
        write(m_dir.filePath("plugins/" + kWarm + "/Part.qml"), "import QtQuick\nRectangle { color: \"transparent\" }\n");
        plugin(kCold, "panel", "{}", panelQml(kCold));
        write(m_dir.filePath("plugins/" + kCold + "/Part.qml"), "import QtQuick\nRectangle { color: \"transparent\" }\n");
        plugin(kWidget, "widget", "{}", "import QtQuick\nItem { implicitWidth: 16; implicitHeight: 16 }\n");
        plugin(kOnBar, "widget", "{}", "import QtQuick\nItem { objectName: \"onbar\"; implicitWidth: 16; implicitHeight: 16 }\n");
        // Will not compile: listed as such, nothing else happens.
        plugin(kBroken, "panel", "{}", "import QtQuick\nItem { this is not QML\n");
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
              "[ { \"plugin\": \"ushellnt.test.onbar\" } ] } } ] }");
    }
    QUrl urlOf(const QString &id) const
    {
        return QUrl::fromLocalFile(m_dir.filePath("plugins/" + id + "/Main.qml"));
    }
    QObject *panelRoot(const QString &id)
    {
        QQuickView *w = m_host->panels()->window(id);
        return w ? w->rootObject() : nullptr;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        writePlugins();
    }

    // Official panels first, then widgets; not a third party's, not what
    // the layout shows, not a plugin turned off.
    void planOfficialOnly()
    {
        PluginRegistry registry;
        registry.discover({m_dir.filePath("plugins")});
        QList<QUrl> urls = QmlPrewarm::plan(registry, {kOnBar}, currentPlatform());
        QVERIFY2(urls.contains(urlOf(kWarm)), qPrintable(QDebug::toString(urls)));
        QVERIFY(urls.contains(urlOf(kWidget)));
        QVERIFY(urls.contains(urlOf(kBroken)));
        QVERIFY(!urls.contains(urlOf(kCold)));  // a third party's: compiled when used
        QVERIFY(!urls.contains(urlOf(kOnBar))); // on the bar already
        QVERIFY(urls.indexOf(urlOf(kWarm)) < urls.indexOf(urlOf(kWidget)));
        QVERIFY(urls.indexOf(urlOf(kBroken)) < urls.indexOf(urlOf(kWidget)));

        registry.disable({kWarm}, QStringLiteral("test"));
        urls = QmlPrewarm::plan(registry, {}, currentPlatform());
        QVERIFY(!urls.contains(urlOf(kWarm)));
        QVERIFY(urls.contains(urlOf(kOnBar))); // not in use this time
    }

    // The environment decides over the build.
    void wantedByEnvironment()
    {
        const QByteArray before = qgetenv("USHELLNT_QML_PREWARM");
        qputenv("USHELLNT_QML_PREWARM", "0");
        QVERIFY(!QmlPrewarm::wantedByDefault());
        qputenv("USHELLNT_QML_PREWARM", "1");
        QVERIFY(QmlPrewarm::wantedByDefault());
        if (before.isNull())
            qunsetenv("USHELLNT_QML_PREWARM");
        else
            qputenv("USHELLNT_QML_PREWARM", before);
    }

    void startHost()
    {
        Host::Options o;
        o.pluginRoots = {m_dir.filePath("plugins"), TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        o.prewarmQml = true;
        o.prewarmDelayMs = 0;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        // Planned once the bars drew, with what the layout shows left out.
        QTRY_VERIFY_WITH_TIMEOUT(m_host->prewarm(), TestTime::ms(20000));
        const QList<QUrl> urls = m_host->prewarm()->urls();
        QVERIFY(urls.contains(urlOf(kWarm)));
        QVERIFY(!urls.contains(urlOf(kOnBar)));
        QVERIFY(!urls.contains(urlOf(kCold)));
        // The real official plugins are in the plan too: compiling every one
        // of them is not this test's business.
        m_host->prewarm()->stop();
        QVERIFY(m_host->prewarm()->isDone());
    }

    // Compiled, not made: no window, no object; a file that does not
    // compile is listed and nothing else happens.
    void compiledNotMade()
    {
        QVERIFY(m_host);
        QQmlEngine *engine = m_host->surfaces().value(0) ? m_host->surfaces().value(0)->engine() : nullptr;
        QVERIFY(engine);
        QmlPrewarm warm(engine, {urlOf(kWarm), urlOf(kBroken)});
        QSignalSpy done(&warm, &QmlPrewarm::done);
        warm.start(0, 0);
        QTRY_VERIFY_WITH_TIMEOUT(warm.isDone(), TestTime::ms(20000));
        QCOMPARE(done.size(), 1);
        QCOMPARE(warm.compiled(), QList<QUrl>{urlOf(kWarm)});
        QCOMPARE(warm.failed(), QList<QUrl>{urlOf(kBroken)});
        QVERIFY(!m_host->panels()->isOpen(kWarm));
        QVERIFY(!panelRoot(kWarm));
    }

    // Compiled ahead, then opened: still that plugin to the core.
    void stillToldApart()
    {
        QVERIFY(m_host);
        QVERIFY(m_host->panels()->open(kWarm));
        QTRY_VERIFY_WITH_TIMEOUT(panelRoot(kWarm), TestTime::ms(10000));
        QVariant may;
        QVERIFY(QMetaObject::invokeMethod(panelRoot(kWarm), "may", Q_RETURN_ARG(QVariant, may),
                                          Q_ARG(QVariant, QStringLiteral("launch"))));
        QVERIFY2(may.toBool(), "the official panel compiled ahead may launch, as its manifest asks");

        // The third party's, from disk as ever: asks for nothing, gets nothing.
        QVERIFY(m_host->panels()->open(kCold));
        QTRY_VERIFY_WITH_TIMEOUT(panelRoot(kCold), TestTime::ms(10000));
        QVERIFY(QMetaObject::invokeMethod(panelRoot(kCold), "may", Q_RETURN_ARG(QVariant, may),
                                          Q_ARG(QVariant, QStringLiteral("launch"))));
        QVERIFY(!may.toBool());
        m_host->panels()->closeAll();
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }
};

QTEST_MAIN(TestPrewarm)
#include "tst_prewarm.moc"
