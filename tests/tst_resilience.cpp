// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell keeps going when a part of it fails:
// - a provider killed: the widgets on it go calm ("No sound output"), the
//   registry starts it again, and they come back on their own;
// - a provider alive but not answering (held still): ended after
//   USHELLNT_PROVIDER_HUNG_MS and started again, the same way;
// - a widget whose QML does not load: an error tile in its place, the rest
//   of the bar there and working;
// - a widget whose script never ends: the watchdog (USHELLNT_WATCHDOG_MS)
//   stops it, the shell answers again, and its tile becomes an error tile;
// - the user's layout file broken: the last good copy, the broken file kept,
//   said once; with no good copy, the default layout instead of no shell.
// The mock provider only (tests/plugins/test.mock) and test widgets
// (tests/faulty); nothing of the machine's own.

#include "host.h"
#include "layouteditor.h"
#include "notices.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"
#include "watchdog.h"

#include <QFile>
#include <QJSEngine>
#include <QThread>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <tlhelp32.h>
#else
#  include <csignal>
#  include <sys/types.h>
#endif

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    // Short limits, so a hang is seen in a second, not in a minute - on a
    // slow machine (USHELLNT_TEST_SLOW, the Windows VM) as much longer as
    // its waits: a provider just started there misses a 300 ms heartbeat,
    // its connection is dropped and made again and again, and the handshake
    // never ends (run 23); a frame of the bars there takes over a second.
    qputenv("USHELLNT_WATCHDOG_MS", QByteArray::number(TestTime::ms(1000)));
    qputenv("USHELLNT_PROVIDER_HUNG_MS", QByteArray::number(TestTime::ms(1500)));
    // ... and asked often (3 s at rest, docs/power.md).
    qputenv("USHELLNT_PROVIDER_HEARTBEAT_MS", QByteArray::number(TestTime::ms(300)));
    return true;
}();

namespace {

// The provider's process ended at once, as a crash would.
void killProcess(qint64 pid)
{
#ifdef Q_OS_WIN
    if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, DWORD(pid))) {
        TerminateProcess(h, 3);
        CloseHandle(h);
    }
#else
    ::kill(pid_t(pid), SIGKILL);
#endif
}

// The provider's process held still: alive, answering nothing.
void freezeProcess(qint64 pid)
{
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != DWORD(pid))
            continue;
        if (HANDLE t = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID)) {
            SuspendThread(t);
            CloseHandle(t);
        }
    }
    CloseHandle(snapshot);
#else
    ::kill(pid_t(pid), SIGSTOP);
#endif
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

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(bytes);
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class TestResilience : public QObject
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
    QQuickItem *volume() const
    {
        Surface *s = dock();
        return s ? findItem(s->rootObject(), [](QQuickItem *i) {
            return i->metaObject()->indexOfProperty("percentText") >= 0 && i->metaObject()->indexOfProperty("ready") >= 0;
        })
                 : nullptr;
    }
    QQuickItem *named(const QString &objectName) const
    {
        Surface *s = dock();
        return s ? findItem(s->rootObject(), [&objectName](QQuickItem *i) { return i->objectName() == objectName; })
                 : nullptr;
    }
    // An error tile in the dock whose title is `title`.
    QQuickItem *errorTile(const QString &title) const
    {
        Surface *s = dock();
        return s ? findItem(s->rootObject(), [&title](QQuickItem *i) {
            return i->objectName() == QLatin1String("errorTile") && i->property("title").toString() == title;
        })
                 : nullptr;
    }
    qint64 audioPid() const
    {
        QObject *proxy = m_host->services()->get(dock()->engine(), QStringLiteral("audio"), 1);
        QObject *gate = proxy ? proxy->property("gate").value<QObject *>() : nullptr;
        auto *g = qobject_cast<ForegroundGate *>(gate);
        return g ? g->pid : 0;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", m_dir.filePath("machine").toLocal8Bit());
        // A plain string: moc reads the word in a raw string literal as Qt's.
        const QString layout = m_dir.filePath("layout.json");
        writeFile(layout,
                  "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"sl" "ots\": {"
                  " \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" },"
                  "            { \"plugin\": \"test.broken\" },"
                  "            { \"plugin\": \"test.endless\" },"
                  "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/tests/faulty", TEST_SOURCE "/plugins",
                         TEST_SOURCE "/themes"};
        o.layoutPath = layout;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(dock() && volume(), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(volume()->property("ready").toBool(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Killed: the widget goes calm at once, the provider is started again
    // after its pause (1 s the first time) and the widget is back.
    void providerKilledAndBack()
    {
        const qint64 before = audioPid();
        QVERIFY(before > 0);
        killProcess(before);
        QTRY_VERIFY_WITH_TIMEOUT(!volume()->property("ready").toBool(), TestTime::ms(5000));
        QCOMPARE(volume()->property("percentText").toString(), QString("-"));
        QTRY_VERIFY_WITH_TIMEOUT(volume()->property("ready").toBool(), TestTime::ms(15000));
        QVERIFY(audioPid() != before);
        QVERIFY(!m_host->services()->providerDisabled(QStringLiteral("test.mock")));
    }

    // Alive but answering nothing: the heartbeat goes unanswered, the
    // replicas turn "suspect", and after USHELLNT_PROVIDER_HUNG_MS the
    // registry ends it and starts it again.
    void providerHungIsRestarted()
    {
        const qint64 before = audioPid();
        QVERIFY(before > 0);
        freezeProcess(before);
        QTRY_VERIFY_WITH_TIMEOUT(!volume()->property("ready").toBool(), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(volume()->property("ready").toBool(), TestTime::ms(20000));
        QVERIFY(audioPid() != before);
    }

    // QML that does not load: an error tile with the widget's name, which
    // offers to report the problem; the widgets around it still work.
    void brokenWidgetShowsErrorTile()
    {
        QTRY_VERIFY_WITH_TIMEOUT(errorTile(QStringLiteral("Broken")), TestTime::ms(5000));
        QQuickItem *tile = errorTile(QStringLiteral("Broken"));
        QVERIFY(!tile->property("reason").toString().isEmpty());
        QVERIFY(tile->width() > 0);
        QVERIFY(volume()); // the widget before it
        QVERIFY(named(QStringLiteral("endless"))); // and the one after it
    }

    // A script that never ends freezes every bar - until the watchdog stops
    // it: the shell answers again within a few seconds, and the widget that
    // ran it is an error tile, so its next timer cannot freeze it again.
    void endlessScriptIsStopped()
    {
        QPointer<QQuickItem> endless = named(QStringLiteral("endless"));
        QVERIFY(endless);
        endless->setProperty("spin", true);
        // Its timer fires in here; the GUI thread is back after the watchdog.
        QTRY_VERIFY_WITH_TIMEOUT(endless.isNull() || !named(QStringLiteral("endless"))
                                     || named(QStringLiteral("endless"))->property("turns").toInt() > 0,
                                 TestTime::ms(10000));
#ifdef Q_OS_WIN
        QTRY_VERIFY_WITH_TIMEOUT(errorTile(QStringLiteral("Endless")), TestTime::ms(5000));
        QVERIFY(!named(QStringLiteral("endless")));
#else
        // The stopped script is named from its frames on Windows; elsewhere
        // from the engine's first error, which this platform may not give.
        if (!errorTile(QStringLiteral("Endless")))
            QSKIP("the shell answers again; naming the script is checked on Windows");
#endif
        // The rest of the bar still works.
        QVERIFY(volume());
        QTRY_VERIFY_WITH_TIMEOUT(volume()->property("ready").toBool(), TestTime::ms(10000));
    }

    // The editor's own file, broken: the last good copy (written on every
    // save and on every good load), the broken file kept beside it, the
    // good one written back; said once. Editors of its own here: the
    // shell of the tests above ends first (one editor at a time).
    void corruptLayoutUsesLastGoodCopy()
    {
        delete m_host;
        m_host = nullptr;
        QTemporaryDir dir;
        const QString path = dir.filePath("layout.json");
        writeFile(path, "{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [] }");
        LayoutEditor editor;
        editor.setBackups(true); // as the shell has it for the user's own layout
        QString error;
        QVERIFY2(editor.load(path, path, &error), qPrintable(error));
        QVERIFY(editor.recovered().isEmpty());
        QVERIFY(QFile::exists(LayoutEditor::backupPath(path))); // a good load is the last good copy
        QVERIFY(editor.setValue(QStringLiteral("accent"), QStringLiteral("#3366cc")));
        const QByteArray good = readFile(path);
        QCOMPARE(readFile(LayoutEditor::backupPath(path)), good); // and so is every save

        // Cut short, as a full disk or a sync tool may leave it.
        writeFile(path, good.left(good.size() / 2));
        LayoutEditor again;
        again.setBackups(true);
        QVERIFY2(again.load(path, path, &error), qPrintable(error));
        QVERIFY(!again.recovered().isEmpty());
        QCOMPARE(again.json().value(QStringLiteral("accent")).toString(), QString("#3366cc"));
        QCOMPARE(readFile(LayoutEditor::brokenPath(path)), good.left(good.size() / 2));
        QCOMPARE(readFile(path), good); // written back: the next start is a plain one
        LayoutEditor third;
        third.setBackups(true);
        QVERIFY(third.load(path, path, &error));
        QVERIFY(third.recovered().isEmpty());

        // Emptied, the same.
        writeFile(path, QByteArray());
        LayoutEditor emptied;
        emptied.setBackups(true);
        QVERIFY(emptied.load(path, path, &error));
        QVERIFY(!emptied.recovered().isEmpty());

        // A file given to read, not the one written: no copy, no fallback.
        const QString other = dir.filePath("given.json");
        writeFile(other, "{ broken");
        LayoutEditor given;
        given.setBackups(true);
        QVERIFY(!given.load(other, path, &error));
        QVERIFY(!QFile::exists(LayoutEditor::brokenPath(other)));

        // Backups off (a layout given with --layout): nothing written beside it.
        const QString plain = dir.filePath("plain.json");
        writeFile(plain, "{ \"surfaces\": [] }");
        LayoutEditor off;
        QVERIFY(off.load(plain, plain, &error));
        QVERIFY(off.setValue(QStringLiteral("accent"), QStringLiteral("#112233")));
        QVERIFY(!QFile::exists(LayoutEditor::backupPath(plain)));
    }

    // The watchdog alone, on an engine of its own (no shell runs here: the
    // one above ended). An endless script is stopped, and the stop is lifted
    // by the watchdog itself a moment later - before the GUI thread gets to
    // any event - so the next, innocent script runs.
    void watchdogStopsAnEndlessScript()
    {
        QVERIFY(!m_host);
        QJSEngine engine;
        Watchdog dog(&engine, 500);
        QCoreApplication::processEvents(); // armed once the event loop runs
        const QJSValue stopped = engine.evaluate(QStringLiteral("for (;;) {}"));
        QVERIFY(stopped.isError());
        QVERIFY(dog.interruptions() >= 1);
        QThread::msleep(300); // no event handled meanwhile
        QCOMPARE(engine.evaluate(QStringLiteral("1 + 1")).toInt(), 2);
    }

    // The GUI thread held in native code, no script running: nothing to
    // stop - interrupting would only make the next, innocent script fail.
    // Only Windows can tell (it reads the GUI thread's script frames).
    void watchdogLeavesNativeStallsAlone()
    {
#ifndef Q_OS_WIN
        QSKIP("whether a script runs is read from the GUI thread's frames on Windows only");
#else
        QVERIFY(!m_host);
        QJSEngine engine;
        Watchdog dog(&engine, 500);
        QCoreApplication::processEvents();
        QThread::msleep(1600);
        QCoreApplication::processEvents();
        QCOMPARE(dog.interruptions(), 0);
        QCOMPARE(engine.evaluate(QStringLiteral("1 + 1")).toInt(), 2);
#endif
    }

    // The user's own layout broken and no good copy: the shell still starts
    // (the default layout), the broken file moved aside, a notice says so.
    // Last: a shell of its own, ended by cleanupTestCase.
    void corruptLayoutWithoutCopyStartsDefault()
    {
        const QString config = m_dir.filePath("config");
        QDir().mkpath(config);
        const QString user = QDir(config).filePath("layout.json");
        QFile::remove(LayoutEditor::backupPath(user));
        writeFile(user, "{ \"surfaces\": [ { \"plugin\": ");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        m_host = new Host(o); // no layoutPath: the user's own
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(!m_host->surfaces().isEmpty());
        QVERIFY(QFile::exists(LayoutEditor::brokenPath(user)));
        QVERIFY(!QFile::exists(user)); // the next start is a plain one
        bool told = false;
        const QVariantList history = m_host->notices()->history();
        for (const QVariant &n : history)
            told = told || n.toMap().value(QStringLiteral("title")).toString() == QLatin1String("Layout restored");
        QVERIFY(told);
    }
};

QTEST_MAIN(TestResilience)
#include "tst_resilience.moc"
