// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The environment tag's bar tint: a menu bar and a dock, the "This
// machine" widget with tag rules on a made-up machine (USHELLNT_MACHINE_FAKE).
// While a rule matches, Theme.environmentColor is the tag's colour and the
// bars' glass shows it; a bar's "tint": false and the widget's "tintBars":
// false keep the glass clear.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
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

class TestEnvTag : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    void setHost(const char *name)
    {
        QFile f(m_dir.filePath("machine.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(QJsonObject{{"hostName", name}, {"remoteSession", false}}).toJson());
    }
    // A menu bar on top and a dock at the bottom, the machine widget on the dock.
    void start(const QJsonObject &menuBar, const QJsonObject &dock, const QJsonObject &widget)
    {
        const QJsonObject w{{"plugin", "ushellnt.widget.machine"}, {"settings", widget}};
        const QJsonObject layout{
            {"surfaces",
             QJsonArray{QJsonObject{{"plugin", "ushellnt.menubar"}, {"edge", "top"}, {"settings", menuBar}},
                        QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}, {"settings", dock},
                                    {QStringLiteral("sl") + "ots", QJsonObject{{"end", QJsonArray{w}}}}}}}};
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(layout).toJson());
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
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
    // The bar of `plugin` on the "left" screen.
    Surface *bar(const char *plugin)
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left" && s->pluginId() == plugin)
                return s;
        return nullptr;
    }
    // Whether a bar's glass shows the tint.
    bool tinted(const char *plugin)
    {
        Surface *s = bar(plugin);
        return s && find(s->contentItem(), [](QQuickItem *i) {
                   return i->objectName() == "environmentTint" && i->isVisible();
               });
    }
    QQuickItem *machineWidget()
    {
        Surface *s = bar("ushellnt.dock");
        return s ? find(s->contentItem(), [](QQuickItem *i) { return i->property("tintBars").isValid(); }) : nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_MACHINE_FAKE", m_dir.filePath("machine.json").toLocal8Bit());
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }
    void cleanupTestCase()
    {
        qunsetenv("USHELLNT_MACHINE_FAKE");
    }

    // A production server: both bars take PROD's red; off it, the glass is clear again.
    void barsFollowTheTag()
    {
        setHost("SRV-PROD-07");
        start({}, {}, {{"tags", "SRV-PROD-*=PROD #d70015"}});
        QTRY_COMPARE(Theme::instance()->environmentColor(), QColor("#d70015"));
        QTRY_VERIFY(tinted("ushellnt.menubar"));
        QVERIFY(tinted("ushellnt.dock"));

        // The provider reads the made-up machine every 300 ms, but in the
        // Windows VM each read also asks Windows for the real facts: allow it
        // more than QTRY's five seconds.
        setHost("DESK-12");
        QTRY_VERIFY_WITH_TIMEOUT(!Theme::instance()->environmentColor().isValid(), TestTime::ms(15000));
        QTRY_VERIFY(!tinted("ushellnt.menubar"));
        QVERIFY(!tinted("ushellnt.dock"));

        setHost("SRV-PROD-08");
        QTRY_VERIFY(tinted("ushellnt.dock"));
        // The widget gone (the shell stopped, a new layout): no tint left behind.
        // The bars' QML may go a moment after the host (deleteLater).
        delete m_host;
        m_host = nullptr;
        QTRY_VERIFY(!Theme::instance()->environmentColor().isValid());
    }

    // "tint": false on the menu bar keeps it clear; the dock still shows the tag.
    void aBarCanStayClear()
    {
        setHost("SRV-PROD-07");
        start({{"tint", false}}, {}, {{"tags", "SRV-PROD-*=PROD #d70015"}});
        QTRY_VERIFY(tinted("ushellnt.dock"));
        QVERIFY(!tinted("ushellnt.menubar"));
    }

    // "tintBars": false: the tag on the widget only.
    void tagWithoutTint()
    {
        setHost("SRV-PROD-07");
        start({}, {}, {{"tags", "SRV-PROD-*=PROD #d70015"}, {"tintBars", false}});
        QTRY_VERIFY(machineWidget());
        QTRY_VERIFY(machineWidget()->property("tag").isValid() && !machineWidget()->property("tag").isNull());
        QTest::qWait(500);
        QVERIFY(!Theme::instance()->environmentColor().isValid());
        QVERIFY(!tinted("ushellnt.dock"));
        QVERIFY(!tinted("ushellnt.menubar"));
    }

    // High contrast: the system's colours win, no tint.
    void noTintInHighContrast()
    {
        setHost("SRV-PROD-07");
        start({}, {}, {{"tags", "SRV-PROD-*=PROD #d70015"}});
        QTRY_VERIFY(tinted("ushellnt.dock"));
        Theme::SystemPrefs prefs = Theme::instance()->systemPrefs();
        const Theme::SystemPrefs before = prefs;
        prefs.highContrast = true;
        Theme::instance()->setSystemPrefs(prefs);
        QTRY_VERIFY(!tinted("ushellnt.dock"));
        Theme::instance()->setSystemPrefs(before);
        QTRY_VERIFY(tinted("ushellnt.dock"));
    }
};

QTEST_MAIN(TestEnvTag)
#include "tst_envtag.moc"
