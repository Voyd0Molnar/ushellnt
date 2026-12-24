// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// "Get apps", the rest of the ROADMAP item: what is installed found by
// winget id and, for apps installed some other way, by name and publisher
// in the Start menu's list; an update known from a newer version (1.10 is
// newer than 1.9) when winget's own column says nothing; the category
// filter; the installed app's own icon; and nothing fetched from the
// network (no favicons from publishers' sites). winget.js is read by a
// plain QJSEngine; the panel runs against a made-up winget and the mock's
// Start menu (Calculator, Notepad). Nothing is installed, nothing goes
// online.

#include "host.h"
#include "netgate.h"
#include "panels.h"
#include "testtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJSValue>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestGetApps2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QJSEngine m_js;

    // winget.js's functions, loaded once into a plain engine (".pragma
    // library" is QML's, not JavaScript's).
    QJSValue fn(const QString &name)
    {
        return m_js.globalObject().property(name);
    }
    QJSValue call(const QString &name, const QJSValueList &args)
    {
        QJSValue r = fn(name).call(args);
        if (r.isError())
            qWarning().noquote() << name << r.toString();
        return r;
    }
    QJSValue json(const QString &text)
    {
        return m_js.evaluate("(" + text + ")");
    }

    void start()
    {
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = TEST_SOURCE "/tests/panels-layout.json";
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QQuickItem *panel(const QString &id)
    {
        QQuickView *w = m_host->panels()->window(id);
        return w ? w->rootObject() : nullptr;
    }
    // An item by name through the item tree: the category chips are a
    // Repeater's delegates (tests/testitems.h, VM run 19).
    static QQuickItem *item(QQuickItem *root, const QString &name) { return TestItems::item(root, name); }
    QVariant eval(const QString &id, const QString &js)
    {
        QQuickItem *root = panel(id);
        if (!root)
            return {};
        QQmlEngine *engine = qmlEngine(root);
        QJSValue f = engine->evaluate("(function(root) { return " + js + " })");
        return f.call({engine->newQObject(root)}).toVariant();
    }

private slots:
    void initTestCase()
    {
        QFile f(TEST_SOURCE "/plugins/ushellnt.panel.getapps/winget.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(f.readAll());
        text.replace(".pragma library", "");
        const QJSValue r = m_js.evaluate(text, f.fileName());
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
        QVERIFY(fn("compareVersions").isCallable());
    }

    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
    }

    // Numbers as numbers, a missing part as 0, a release newer than its
    // beta, winget's "<" mark dropped; unknown versions are never newer.
    void versionsCompare()
    {
        QCOMPARE(call("compareVersions", {"1.10", "1.9"}).toInt(), 1);
        QCOMPARE(call("compareVersions", {"1.9", "1.10"}).toInt(), -1);
        QCOMPARE(call("compareVersions", {"2.0", "2"}).toInt(), 0);
        QCOMPARE(call("compareVersions", {"1.0", "1.0-beta"}).toInt(), 1);
        QCOMPARE(call("compareVersions", {"< 3.0", "2.9"}).toInt(), 1);
        QCOMPARE(call("compareVersions", {"23.01", "23.01"}).toInt(), 0);
        QVERIFY(call("isNewer", {"121.0", "120.0"}).toBool());
        QVERIFY(!call("isNewer", {"120.0", "121.0"}).toBool());
        QVERIFY(!call("isNewer", {"Unknown", "1.0"}).toBool());
        QVERIFY(!call("isNewer", {"", "1.0"}).toBool());
    }

    // `winget list` read by id (lower case), the Available column kept.
    void installedById()
    {
        const QString list = "Name             Id               Version   Available  Source\r\n"
                             "-----------------------------------------------------------------\r\n"
                             "Mozilla Firefox  Mozilla.Firefox  120.0     121.0      winget\r\n"
                             "7-Zip            7zip.7zip        23.01                winget\r\n";
        const QJSValue map = call("installed", {list});
        QCOMPARE(map.property("mozilla.firefox").property("version").toString(), QString("120.0"));
        QCOMPARE(map.property("mozilla.firefox").property("available").toString(), QString("121.0"));
        QCOMPARE(map.property("7zip.7zip").property("available").toString(), QString());
        QVERIFY(map.property("videolan.vlc").isUndefined());
    }

    // An app installed outside winget, found by name in the Start menu's
    // list: the same name, the publisher's word before it, a version or
    // "(x64)" ignored; with two candidates the one naming the publisher.
    void installedByNameAndPublisher()
    {
        const QJSValue start = json("[{ appId: 'id.ff', name: 'Mozilla Firefox (x64 en-US)', iconUrl: 'file:///ff.png' },"
                                    " { appId: 'id.calc', name: 'Calculator', iconUrl: '' },"
                                    " { appId: 'id.player', name: 'Player', iconUrl: '' },"
                                    " { appId: 'id.acmeplayer', name: 'Acme Player 2.1', iconUrl: '' }]");
        QCOMPARE(call("matchStart", {start, json("{ name: 'Firefox', id: 'Mozilla.Firefox' }"), "Mozilla"})
                     .property("appId").toString(), QString("id.ff"));
        QCOMPARE(call("matchStart", {start, json("{ name: 'Calculator', id: 'Acme.Calc' }"), ""})
                     .property("appId").toString(), QString("id.calc"));
        QCOMPARE(call("matchStart", {start, json("{ name: 'Player', id: 'Acme.Player' }"), "Acme Inc."})
                     .property("appId").toString(), QString("id.acmeplayer"));
        QVERIFY(call("matchStart", {start, json("{ name: 'Calc', id: 'X.Calc' }"), ""}).isNull());
        QVERIFY(call("matchStart", {json("[]"), json("{ name: 'Calculator' }"), ""}).isNull());
        QCOMPARE(call("normName", {"Mozilla Firefox (x64 en-US) 121.0.1"}).toString(), QString("mozilla firefox"));
    }

    // Categories from manifest tags, else words of the name; the start
    // page's packages are known; nothing matches: "".
    void categories()
    {
        QCOMPARE(call("categoryOf", {json("{ name: 'Some Thing', id: 'A.Thing' }"), json("['media-player', 'video']")})
                     .toString(), QString("media"));
        QCOMPARE(call("categoryOf", {json("{ name: 'Fast Browser', id: 'A.Fast' }"), json("[]")}).toString(),
                 QString("browsers"));
        QCOMPARE(call("categoryOf", {json("{ name: 'x', id: 'VideoLAN.VLC' }"), json("[]")}).toString(), QString("media"));
        QCOMPARE(call("categoryOf", {json("{ name: 'Qwzx', id: 'Q.Qwzx' }"), json("[]")}).toString(), QString());
        QVERIFY(call("popularIn", {"security"}).property("length").toInt() >= 2);
    }

    // The panel: a made-up winget whose list has no Available column, the
    // mock's Start menu. Firefox shows an update because the search found
    // 121.0 over the installed 120.0; 7-Zip is installed; "Calculator"
    // (not in winget's list) is installed by its Start menu entry, opened
    // by its id and drawn with its own icon slot; the category filter;
    // and not one request reached the network gate.
    void panelMarksIconsNoNetwork()
    {
        QTemporaryDir fake;
        auto put = [&](const QString &name, const QByteArray &text) {
            QFile f(fake.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        put("list.txt", "Name             Id               Version   Source\r\n"
                        "------------------------------------------------------\r\n"
                        "Mozilla Firefox  Mozilla.Firefox  120.0     winget\r\n"
                        "7-Zip            7zip.7zip        23.01     winget\r\n");
        put("search.txt", "Name             Id               Version   Source\r\n"
                          "------------------------------------------------------\r\n"
                          "Mozilla Firefox  Mozilla.Firefox  121.0     winget\r\n"
                          "7-Zip            7zip.7zip        23.01     winget\r\n"
                          "Calculator       Acme.Calc        2.0       winget\r\n"
                          "VLC              VideoLAN.VLC     3.0.21    winget\r\n");
#ifdef Q_OS_WIN
        const QString winget = fake.filePath("winget.cmd");
        put("winget.cmd", "@echo off\r\nset d=%~dp0\r\n"
                          "if \"%1\"==\"list\" type \"%d%list.txt\"\r\n"
                          "if \"%1\"==\"search\" type \"%d%search.txt\"\r\n"
                          "exit /b 0\r\n");
#else
        const QString winget = fake.filePath("winget");
        put("winget", "#!/bin/sh\nd=$(dirname \"$0\")\ncase \"$1\" in\n"
                      "list) cat \"$d/list.txt\" ;;\nsearch) cat \"$d/search.txt\" ;;\nesac\n");
        QFile::setPermissions(winget, QFile::permissions(winget) | QFileDevice::ExeOwner | QFileDevice::ExeUser);
#endif
        const QStringList refusedBefore = NetGate::refused();

        start();
        const QString id = "ushellnt.panel.getapps";
        QVERIFY(m_host->panels()->open(id));
        QTRY_VERIFY(panel(id));
        QVERIFY(panel(id)->setProperty("onWindows", true));
        QVERIFY(panel(id)->setProperty("winget", winget));
        // The Start menu's apps arrive from the mock.
        QTRY_VERIFY_WITH_TIMEOUT(eval(id, "root.startApps.some(a => a.name === 'Calculator')").toBool(),
                                 TestTime::ms(20000));

        QQuickItem *field = TestItems::findChild<QQuickItem *>(panel(id), "searchField");
        QVERIFY(field);
        field->setProperty("text", "anything");
        eval(id, "root.search()");
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.results.length").toInt(), 4, TestTime::ms(20000));
        QTRY_COMPARE_WITH_TIMEOUT(eval(id, "root.installedState").toString(), QString("read"), TestTime::ms(20000));

        // Firefox: no Available column, but 121.0 > 120.0.
        QCOMPARE(eval(id, "root.markOf(root.results[0])").toString(), QString("update"));
        QCOMPARE(eval(id, "root.installedOf(root.results[0]).available").toString(), QString("121.0"));
        QCOMPARE(eval(id, "root.markText(root.results[0])").toString(), QString("Update available: 121.0"));
        // 7-Zip: the same version - installed.
        QCOMPARE(eval(id, "root.markOf(root.results[1])").toString(), QString("installed"));
        // Calculator: not winget's, found in the Start menu by name.
        QCOMPARE(eval(id, "root.markOf(root.results[2])").toString(), QString("installed"));
        QCOMPARE(eval(id, "root.installedOf(root.results[2]).via").toString(), QString("start"));
        QCOMPARE(eval(id, "root.installedOf(root.results[2]).appId").toString(), QString("app.calc"));
        // VLC: not installed.
        QCOMPARE(eval(id, "root.markOf(root.results[3])").toString(), QString());

        // Narrator hears the mark with the name (the list's delegate joins
        // the two: "Calculator, Installed").
        QCOMPARE(eval(id, "root.results[2].name + ', ' + root.markText(root.results[2])").toString(),
                 QString("Calculator, Installed"));

        // Picking Calculator: the button opens it, no winget show needed.
        eval(id, "root.picked = root.results[2]");
        QCOMPARE(eval(id, "root.pickedMark").toString(), QString("installed"));
        QQuickItem *button = TestItems::findChild<QQuickItem *>(panel(id), "installButton");
        QVERIFY(button);
        QCOMPARE(button->property("text").toString(), QString("Open"));
        QVERIFY(button->property("enabled").toBool());

        // The category filter, client-side.
        eval(id, "root.category = 'media'");
        QCOMPARE(eval(id, "root.shownResults.map(a => a.id).join(',')").toString(), QString("VideoLAN.VLC"));
        eval(id, "root.category = ''");
        QCOMPARE(eval(id, "root.shownResults.length").toInt(), 4);
        QQuickItem *chip = item(panel(id), "category:media");
        QVERIFY(chip);
        // One category is always chosen: a second click on it leaves it so
        // (it went pale while its apps stayed in the list).
        QQuickItem *every = item(panel(id), "category:");
        QVERIFY(every && every->property("checked").toBool());
        QMetaObject::invokeMethod(chip, "click");
        QCOMPARE(eval(id, "root.category").toString(), QString("media"));
        QTRY_VERIFY(chip->property("checked").toBool() && !every->property("checked").toBool());
        QMetaObject::invokeMethod(chip, "click");
        QVERIFY(chip->property("checked").toBool());
        QMetaObject::invokeMethod(every, "click");
        QCOMPARE(eval(id, "root.category").toString(), QString());
        QTRY_VERIFY(every->property("checked").toBool() && !chip->property("checked").toBool());

        // No icon was fetched from anywhere: the gate turned nothing away,
        // because nothing asked; and the panel has no network code at all.
        QCOMPARE(NetGate::refused(), refusedBefore);
        QFile qml(TEST_SOURCE "/plugins/ushellnt.panel.getapps/GetApps.qml");
        QVERIFY(qml.open(QIODevice::ReadOnly));
        const QByteArray source = qml.readAll();
        QVERIFY(!source.contains("XMLHttpRequest"));
        QVERIFY(!source.contains("favicon.ico"));

        m_host->panels()->close(id);
    }
};

QTEST_MAIN(TestGetApps2)
#include "tst_getapps2.moc"
