// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// What a hostile or careless widget cannot do to the shell it runs in
// (docs/plugin-api.md, "What the shell stops"):
// - Qt.quit() and Qt.exit(): nothing, the shell goes on;
// - XMLHttpRequest on a file: no file is read;
// - code from a folder outside every plugin (an import in
//   Qt.createQmlObject()): refused; an internal call: refused;
// - links that run code or programs: refused even with "launch";
// - an Error thrown while it starts: its tile shows the stopped state;
// - errors without end: stopped for the session, then tried again;
// - stopped for good at the last start (stopped-plugins.json): an error
//   tile that offers "Try again", and back after it.
// Test widgets in tests/faulty; links only recorded (USHELLNT_LAUNCH_FAKE).

#include "caller.h"
#include "host.h"
#include "shell.h"
#include "stoppedplugins.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <functional>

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
    qputenv("USHELLNT_ERROR_STORM", "20"); // a storm in a moment, not in 200 errors
    return true;
}();

namespace {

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

void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

} // namespace

class TestHostile : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    Surface *dock() const
    {
        for (Surface *s : m_host->surfaces())
            if (s->pluginId() == QLatin1String("ushellnt.dock"))
                return s;
        return nullptr;
    }
    QQuickItem *named(const QString &objectName) const
    {
        Surface *s = dock();
        return s ? findItem(s->rootObject(), [&objectName](QQuickItem *i) { return i->objectName() == objectName; })
                 : nullptr;
    }
    QQuickItem *errorTile(const QString &title) const
    {
        Surface *s = dock();
        return s ? findItem(s->rootObject(), [&title](QQuickItem *i) {
            return i->objectName() == QLatin1String("errorTile") && i->property("title").toString() == title;
        })
                 : nullptr;
    }
    bool call(const char *function, const QVariant &argument = QVariant())
    {
        QQuickItem *hostile = named(QStringLiteral("hostile"));
        if (!hostile)
            return false;
        if (!argument.isValid())
            return QMetaObject::invokeMethod(hostile, function);
        return QMetaObject::invokeMethod(hostile, function, Q_ARG(QVariant, argument));
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", m_dir.filePath("machine").toLocal8Bit());
        // Stopped for good at the "last start": its script froze the shell.
        writeFile(m_dir.filePath("state/stopped-plugins.json"),
                  "{ \"test.endless\": { \"version\": \"0.1.0\", \"reason\": \"Stopped: its script ran too long\" } }");
        StoppedPlugins::reload();
        // A plain string: moc reads the word in a raw string literal as Qt's.
        const QString layout = m_dir.filePath("layout.json");
        writeFile(layout,
                  "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"sl" "ots\": {"
                  " \"end\": [ { \"plugin\": \"test.hostile\" },"
                  "            { \"plugin\": \"test.thrower\" },"
                  "            { \"plugin\": \"test.storm\" },"
                  "            { \"plugin\": \"test.endless\" },"
                  "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/tests/faulty", TEST_SOURCE "/plugins",
                         TEST_SOURCE "/themes"};
        o.layoutPath = layout;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(dock() && named(QStringLiteral("hostile")), TestTime::ms(10000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Qt.quit() and Qt.exit() reach no one: the shell keeps running.
    void quitDoesNothing()
    {
        QVERIFY(call("quitShell"));
        QTest::qWait(TestTime::ms(300));
        QVERIFY(dock());
        QVERIFY(named(QStringLiteral("hostile")));
        QVERIFY(QCoreApplication::instance());
    }

    // XMLHttpRequest reads no file, whatever the environment says.
    void fileXhrRefused()
    {
        const QString secret = m_dir.filePath("secret.txt");
        writeFile(secret, "secret-marker-152");
        QVERIFY(call("readFile", QUrl::fromLocalFile(secret).toString()));
        QQuickItem *hostile = named(QStringLiteral("hostile"));
        QTRY_VERIFY_WITH_TIMEOUT(!hostile->property("xhrResult").toString().isEmpty(), TestTime::ms(5000));
        QVERIFY2(!hostile->property("xhrResult").toString().contains(QStringLiteral("secret-marker-152")),
                 qPrintable(hostile->property("xhrResult").toString()));
    }

    // QML from a folder outside every plugin does not load, even named in
    // an import of Qt.createQmlObject(); an internal call is refused.
    void outsideImportRefused()
    {
        const QString evil = m_dir.filePath("evil");
        writeFile(evil + QStringLiteral("/Evil.qml"), "import QtQuick\nItem { objectName: \"evil\" }\n");
        QVERIFY(call("importFrom", QUrl::fromLocalFile(evil).toString()));
        QQuickItem *hostile = named(QStringLiteral("hostile"));
        QTRY_VERIFY_WITH_TIMEOUT(!hostile->property("importResult").toString().isEmpty(), TestTime::ms(5000));
        QCOMPARE(hostile->property("importResult").toString(), QString("refused"));
        QVERIFY(!named(QStringLiteral("evil")));

        const QString exported = m_dir.filePath("exported.json");
        QVERIFY(call("callInternal", QUrl::fromLocalFile(exported)));
        QTRY_VERIFY_WITH_TIMEOUT(!hostile->property("internalResult").toString().isEmpty(), TestTime::ms(5000));
        QCOMPARE(hostile->property("internalResult").toString(), QString("not for plugins"));
        QVERIFY(!QFile::exists(exported));
    }

    // Links that run code, install, search the disk, reach another
    // computer or start a program are refused even with "launch"; a web
    // page and a plain document still open.
    void dangerousLinksRefused_data()
    {
        QTest::addColumn<QString>("link");
        QTest::addColumn<bool>("opens");
        QTest::newRow("web page") << QString("https://example.com/hostile") << true;
        QTest::newRow("document") << QUrl::fromLocalFile(m_dir.filePath("note.txt")).toString() << true;
        QTest::newRow("ms-msdt") << QString("ms-msdt:/id PCWDiagnostic /skip force") << false;
        QTest::newRow("search-ms") << QString("search-ms:query=secret&crumb=location:C%3A%5C") << false;
        QTest::newRow("ms-officecmd") << QString("ms-officecmd:{}") << false;
        QTest::newRow("javascript") << QString("javascript:alert(1)") << false;
        QTest::newRow("program") << QUrl::fromLocalFile(m_dir.filePath("run.exe")).toString() << false;
        QTest::newRow("script") << QUrl::fromLocalFile(m_dir.filePath("run.ps1")).toString() << false;
        QTest::newRow("shortcut") << QUrl::fromLocalFile(m_dir.filePath("app.lnk")).toString() << false;
        QTest::newRow("share") << QString("file://fileserver/share/readme.txt") << false;
    }
    void dangerousLinksRefused()
    {
        QFETCH(QString, link);
        QFETCH(bool, opens);
        const qsizetype before = Caller::launched().size();
        QVERIFY(call("openLink", link));
        QTest::qWait(TestTime::ms(50));
        const QStringList launched = Caller::launched();
        if (opens) {
            QCOMPARE(launched.size(), before + 1);
            QCOMPARE(QUrl(launched.last()), QUrl(link));
        } else {
            QVERIFY2(launched.size() == before, qPrintable(launched.join(QStringLiteral(" | "))));
            QVERIFY(!Caller::refusedLink(QUrl(link)).isEmpty());
        }
    }

    // An Error thrown while the widget starts: its tile is an error tile
    // in the stopped state; the widgets around it work.
    void throwWhileStartingStops()
    {
        QTRY_VERIFY_WITH_TIMEOUT(errorTile(QStringLiteral("Thrower")), TestTime::ms(5000));
        QQuickItem *tile = errorTile(QStringLiteral("Thrower"));
        QVERIFY2(tile->property("reason").toString().startsWith(QStringLiteral("Stopped")),
                 qPrintable(tile->property("reason").toString()));
        QVERIFY(tile->property("canRetry").toBool());
        QVERIFY(!named(QStringLiteral("thrower")));
        QVERIFY(named(QStringLiteral("hostile")));
        QVERIFY(named(QStringLiteral("storm")));
    }

    // Errors without end: stopped after USHELLNT_ERROR_STORM (20 here)
    // within 10 s; "Try again" loads it again.
    void errorStormStops()
    {
        QPointer<QQuickItem> storm = named(QStringLiteral("storm"));
        QVERIFY(storm);
        storm->setProperty("storm", true);
        QTRY_VERIFY_WITH_TIMEOUT(errorTile(QStringLiteral("Storm")), TestTime::ms(5000));
        QQuickItem *tile = errorTile(QStringLiteral("Storm"));
        QCOMPARE(tile->property("reason").toString(), QString("Stopped: too many errors"));
        QVERIFY(tile->property("canRetry").toBool());
        // Not for good: a storm is the session's.
        QVERIFY(!StoppedPlugins::all().contains(QStringLiteral("test.storm")));

        Shell shell;
        QVERIFY(shell.retryWidget(QStringLiteral("test.storm")));
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("storm")), TestTime::ms(5000));
        QVERIFY(!errorTile(QStringLiteral("Storm")));
        QVERIFY(!named(QStringLiteral("storm"))->property("storm").toBool()); // a fresh one: calm
    }

    // Stopped for good at the last start: an error tile that offers to try
    // again (not the widget, which would freeze the shell again); "Try
    // again" forgets the record and loads it.
    void stoppedForGoodUntilTried()
    {
        QTRY_VERIFY_WITH_TIMEOUT(errorTile(QStringLiteral("Endless")), TestTime::ms(5000));
        QQuickItem *tile = errorTile(QStringLiteral("Endless"));
        QCOMPARE(tile->property("reason").toString(), QString("Stopped: its script ran too long"));
        QVERIFY(tile->property("canRetry").toBool());
        QVERIFY(!named(QStringLiteral("endless")));

        Shell shell;
        QVERIFY(shell.retryWidget(QStringLiteral("test.endless")));
        QTRY_VERIFY_WITH_TIMEOUT(named(QStringLiteral("endless")), TestTime::ms(5000));
        QVERIFY(!errorTile(QStringLiteral("Endless")));
        QVERIFY(!StoppedPlugins::all().contains(QStringLiteral("test.endless")));
        QFile f(m_dir.filePath("state/stopped-plugins.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(f.readAll()).object().contains(QStringLiteral("test.endless")));
    }

    // A record made for another version does not count: an update brings
    // the plugin back.
    void updateClearsTheRecord()
    {
        StoppedPlugins::stop(QStringLiteral("test.example"), QStringLiteral("1.0.0"), QStringLiteral("Stopped"));
        QCOMPARE(StoppedPlugins::reason(QStringLiteral("test.example"), QStringLiteral("1.0.0")), QString("Stopped"));
        QVERIFY(StoppedPlugins::reason(QStringLiteral("test.example"), QStringLiteral("1.1.0")).isEmpty());
        QVERIFY(!StoppedPlugins::all().contains(QStringLiteral("test.example")));
        StoppedPlugins::reload();
        QVERIFY(StoppedPlugins::reason(QStringLiteral("test.example")).isEmpty());
    }

    // The bar still works after all of the above.
    void barStillWorks()
    {
        QVERIFY(dock());
        QVERIFY(named(QStringLiteral("hostile")));
        QVERIFY(named(QStringLiteral("hostile"))->window());
    }
};

QTEST_MAIN(TestHostile)
#include "tst_hostile.moc"
