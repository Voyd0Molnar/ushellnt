// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The notifications provider's decisions that need no Windows
// (plugins/ushellnt.notifications/notificationlist.h), with Windows made up
// by a stand-in Source: a toast whose app name throws is still read; one
// entry per id; our own package's toasts left out; while access is denied
// Windows' list is never asked for; the look slows down while nothing
// changes and comes back at once after a change. And the shell outside the
// Store package: the centre says the package is needed and asks nothing.
// Dismissing (notifications/1.1's remove): Windows asked with its own id,
// only while allowed, a refusal caught; the centre asks for Windows' ones
// only, still in Windows' list, and lets them go whatever the answer; the
// provider still serves 1.0 next to 1.1. Never the user's real
// notifications, and Windows' own list is never touched (a stand-in).

#include "notificationlist.h"
#include "notices.h"
#include "testtime.h"

#include "rep_notifications_1_0_replica.h"
#include "rep_notifications_1_1_replica.h"

#include <ushellnt/provider.h>

#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPluginLoader>
#include <QQmlEngine>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QTemporaryDir>
#include <QTest>

#include <stdexcept>

using namespace NotificationList;

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    return true;
}();

namespace {

// One made-up toast; any getter can be told to throw.
struct FakeItem
{
    quint32 n = 1;
    qint64 ms = 1000;
    QString aumid = QStringLiteral("Contoso.Mail_8wekyb3d8bbwe!App");
    QString name = QStringLiteral("Mail");
    QStringList text = {QStringLiteral("Title"), QStringLiteral("First line"), QStringLiteral("Second line")};
    bool throwId = false;
    bool throwAppId = false;
    bool throwName = false;
    bool throwLines = false;

    quint32 id() const
    {
        if (throwId)
            throw std::runtime_error("gone");
        return n;
    }
    qint64 timeMs() const { return ms; }
    QString appId() const
    {
        if (throwAppId)
            throw std::runtime_error("no app id");
        return aumid;
    }
    QString appName() const
    {
        if (throwName)
            throw std::runtime_error("no display info"); // as some desktop apps' AppInfo does
        return name;
    }
    QStringList lines() const
    {
        if (throwLines)
            throw 42; // not even an exception class
        return text;
    }
};

QVariantMap entry(const QString &id, qint64 time, const QString &appId = QStringLiteral("Contoso.Mail!App"))
{
    return QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("time"), time}, {QStringLiteral("appId"), appId}};
}

// Windows made up: what it answers, and how often the list was asked for.
struct FakeSource : Source
{
    QString answer = QStringLiteral("allowed");
    QVariantList now;
    bool throwAccess = false;
    bool throwList = false;
    bool throwRemove = false;
    int lists = 0;
    QList<quint32> removed; // what Windows was asked to take away

    void remove(quint32 id) override
    {
        if (throwRemove)
            throw std::runtime_error("remove refused");
        removed.append(id);
    }
    QString error() override { return QStringLiteral("0x80070490"); }

    QString access() override
    {
        if (throwAccess)
            throw std::runtime_error("access refused");
        return answer;
    }
    QVariantList list() override
    {
        ++lists;
        if (throwList)
            throw std::runtime_error("list refused");
        return now;
    }
};

// One of Windows' as notifications/1 gives it, for the centre.
QVariantMap toast(const QString &id, qint64 time, const QString &title)
{
    QVariantMap m = entry(id, time);
    m.insert(QStringLiteral("appName"), QStringLiteral("Mail"));
    m.insert(QStringLiteral("title"), title);
    m.insert(QStringLiteral("body"), QStringLiteral("Text"));
    return m;
}

QStringList centreIds(const Notices &notices, const QString &source)
{
    QStringList ids;
    for (const QVariant &v : notices.centre())
        if (v.toMap().value(QStringLiteral("source")).toString() == source)
            ids << v.toMap().value(QStringLiteral("id")).toString();
    return ids;
}

// A centre of its own: state and config in `dir`, no provider (no
// stand-in named, and this test program has no package identity).
void hermetic(const QTemporaryDir &dir)
{
    qputenv("USHELLNT_STATE_DIR", dir.filePath("state").toLocal8Bit());
    qputenv("USHELLNT_CONFIG_DIR", dir.filePath("config").toLocal8Bit());
    qunsetenv("USHELLNT_NOTIFICATIONS_FAKE");
}

void writeFake(const QString &path, const QJsonObject &o)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(o).toJson());
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class TestNotificationList : public QObject
{
    Q_OBJECT

private slots:
    void readsAToast()
    {
        const QVariantMap m = readItem(FakeItem{}, [](const QString &appId) {
            return appId.startsWith(QStringLiteral("Contoso")) ? QStringLiteral("file:///logo.png") : QString();
        });
        QCOMPARE(m.value("id").toString(), QStringLiteral("w1-1000"));
        QCOMPARE(m.value("time").toLongLong(), 1000);
        QCOMPARE(m.value("appId").toString(), QStringLiteral("Contoso.Mail_8wekyb3d8bbwe!App"));
        QCOMPARE(m.value("appName").toString(), QStringLiteral("Mail"));
        QCOMPARE(m.value("iconUrl").toString(), QStringLiteral("file:///logo.png"));
        QCOMPARE(m.value("title").toString(), QStringLiteral("Title"));
        QCOMPARE(m.value("body").toString(), QStringLiteral("First line\nSecond line"));
    }

    // An app whose name Windows will not give keeps its notification.
    void throwingAppNameKeepsTheToast()
    {
        FakeItem item;
        item.throwName = true;
        QVariantMap m;
        try {
            m = readItem(item, [](const QString &) -> QString { throw std::runtime_error("no logo"); });
        } catch (...) {
            QFAIL("readItem let an exception out");
        }
        QVERIFY(!m.isEmpty());
        QCOMPARE(m.value("appId").toString(), item.aumid);
        QCOMPARE(m.value("appName").toString(), item.aumid); // the id stands in for the name
        QCOMPARE(m.value("iconUrl").toString(), QString());
        QCOMPARE(m.value("title").toString(), QStringLiteral("Title"));

        // No id and no name either: "unknown", text still there.
        item.throwAppId = true;
        m = readItem(item);
        QCOMPARE(m.value("appId").toString(), QStringLiteral("unknown"));
        QCOMPARE(m.value("title").toString(), QStringLiteral("Title"));

        // Only a name: marked "name:", never something the shell could start.
        item.throwName = false;
        m = readItem(item);
        QCOMPARE(m.value("appId").toString(), QStringLiteral("name:Mail"));

        // Text refused (by something that is not even an exception class): an empty toast, not a crash.
        item.throwLines = true;
        m = readItem(item);
        QVERIFY(!m.isEmpty());
        QCOMPARE(m.value("title").toString(), QString());
        QCOMPARE(m.value("body").toString(), QString());

        // The id refused: gone while being read, nothing to name it by.
        item.throwId = true;
        QVERIFY(readItem(item).isEmpty());
    }

    void longTextIsCut()
    {
        FakeItem item;
        item.name = QString(500, QLatin1Char('n'));
        item.text = {QString(1000, QLatin1Char('t'))};
        for (int i = 0; i < 20; ++i)
            item.text << QStringLiteral("line");
        const QVariantMap m = readItem(item);
        QCOMPARE(m.value("appName").toString().size(), kMaxName);
        QCOMPARE(m.value("title").toString().size(), kMaxTitle);
        // At most kMaxLines lines in all: the title and kMaxLines - 1 in the body.
        QCOMPARE(m.value("body").toString().split(QLatin1Char('\n')).size(), kMaxLines - 1);
    }

    void duplicatesCollapseById()
    {
        const QVariantList in{entry("w1-10", 10), entry("w2-20", 20), entry("w1-10", 10), entry(QString(), 30)};
        const QVariantList out = tidy(in);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out.at(0).toMap().value("id").toString(), QStringLiteral("w1-10"));
        QCOMPARE(out.at(1).toMap().value("id").toString(), QStringLiteral("w2-20"));
    }

    // Toasts our own package sends would only echo back into our centre.
    void ownToastsLeftOut()
    {
        const QString family = QStringLiteral("uShellNT.Shell_abc123");
        const QVariantList in{entry("w1-10", 10, family + QStringLiteral("!App")),
                              entry("w2-20", 20, QStringLiteral("ushellnt.shell_ABC123!Guard")),
                              entry("w3-30", 30, QStringLiteral("Contoso.Mail!App")),
                              entry("w4-40", 40, QStringLiteral("uShellNT.Shell_abc123.Other!App"))};
        const QVariantList out = tidy(in, family);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out.at(0).toMap().value("id").toString(), QStringLiteral("w3-30"));
        QCOMPARE(out.at(1).toMap().value("id").toString(), QStringLiteral("w4-40"));
        // Not packaged: nothing is ours to leave out.
        QCOMPARE(tidy(in).size(), 4);
    }

    void orderedOldestFirstAndCapped()
    {
        QVariantList in;
        for (int i = kMaxItems + 10; i > 0; --i)
            in << entry(QStringLiteral("w%1").arg(i), i);
        const QVariantList out = ordered(in);
        QCOMPARE(out.size(), kMaxItems);
        QCOMPARE(out.first().toMap().value("time").toLongLong(), 11); // the oldest ten went
        QCOMPARE(out.last().toMap().value("time").toLongLong(), kMaxItems + 10);
    }

    // Denied: the state, and Windows' list never asked for.
    void deniedAsksNoList()
    {
        FakeSource source;
        source.answer = QStringLiteral("denied");
        source.now = {entry("w1-10", 10)};
        Poller poller(source);
        for (int i = 0; i < 5; ++i) {
            const Poller::Result r = poller.poll();
            QCOMPARE(r.access, QStringLiteral("denied"));
            QVERIFY(r.items.isEmpty());
            QCOMPARE(r.nextMs, Poller::kAccessMs);
        }
        QCOMPARE(source.lists, 0);
        QCOMPARE(poller.lists(), 0);

        // Not asked yet: the same.
        source.answer = QStringLiteral("not-asked");
        QCOMPARE(poller.poll().access, QStringLiteral("not-asked"));
        QCOMPARE(source.lists, 0);

        // Allowed (the user said yes in Settings): read at once, then the list is there.
        source.answer = QStringLiteral("allowed");
        const Poller::Result r = poller.poll();
        QCOMPARE(source.lists, 1);
        QCOMPARE(r.items.size(), 1);
        QVERIFY(r.changed);

        // Taken away again: the list goes, a change.
        source.answer = QStringLiteral("denied");
        const Poller::Result gone = poller.poll();
        QVERIFY(gone.changed);
        QVERIFY(gone.items.isEmpty());
        QCOMPARE(source.lists, 1);
    }

    // Slower while nothing changes, sooner after a change.
    void pollingBacksOff()
    {
        FakeSource source;
        source.now = {entry("w1-10", 10)};
        Poller poller(source);
        QCOMPARE(poller.poll().nextMs, Poller::kFirstMs); // first read: a change
        QCOMPARE(poller.poll().nextMs, Poller::kMaxMs);
        QCOMPARE(poller.poll().nextMs, Poller::kMaxMs); // never beyond

        source.now << entry("w2-20", 20);
        const Poller::Result r = poller.poll();
        QVERIFY(r.changed);
        QCOMPARE(r.nextMs, Poller::kFirstMs);
        QCOMPARE(poller.poll().nextMs, Poller::kMaxMs);
        // The clock's badge waits for this look: never the minute it once was.
        QVERIFY(Poller::kMaxMs <= 10000);
    }

    // Asking Windows for its change event takes Windows' notification
    // service down (packages up to 0.1.0.5: every start of the shell, and
    // after a few of them no program's notifications). No test can hear
    // that without a package, so the source is kept from asking again.
    void neverAsksForTheChangeEvent()
    {
        QFile f(QStringLiteral(NOTIFICATIONS_SOURCE));
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
        const QByteArray source = f.readAll();
        QVERIFY(source.contains("GetNotificationsAsync")); // the right file
        QVERIFY(!source.contains("NotificationChanged"));
    }

    // Windows refusing a call: the last list stays (no flash of an empty centre), no exception out.
    void refusedCallsKeepTheLastList()
    {
        FakeSource source;
        source.now = {entry("w1-10", 10)};
        Poller poller(source);
        QCOMPARE(poller.poll().items.size(), 1);
        source.throwList = true;
        Poller::Result r = poller.poll();
        QVERIFY(r.failed);
        QVERIFY(!r.error.isEmpty()); // something for the log, never the toasts' text
        QVERIFY(!r.changed);
        QCOMPARE(r.items.size(), 1);
        source.throwList = false;
        source.throwAccess = true;
        r = poller.poll();
        QVERIFY(r.failed);
        QCOMPARE(r.access, QStringLiteral("allowed")); // what was known
        QCOMPARE(r.items.size(), 1);
    }

    // Duplicates and our own toasts are tidied before they count as a change.
    void pollerTidies()
    {
        FakeSource source;
        const QString family = QStringLiteral("uShellNT.Shell_abc123");
        source.now = {entry("w1-10", 10), entry("w1-10", 10), entry("w2-20", 20, family + QStringLiteral("!App"))};
        Poller poller(source, family);
        const Poller::Result r = poller.poll();
        QCOMPARE(r.items.size(), 1);
        QCOMPARE(r.items.first().toMap().value("id").toString(), QStringLiteral("w1-10"));
    }

    // The shell outside the Store package (this test program has no package
    // identity): the centre says what is needed, and asking does nothing.
    void unpackagedNeedsThePackage()
    {
        QTemporaryDir dir;
        qputenv("USHELLNT_STATE_DIR", dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", dir.filePath("config").toLocal8Bit());
        qunsetenv("USHELLNT_NOTIFICATIONS_FAKE");
        QQmlEngine engine;
        Notices notices(&engine);
#ifdef Q_OS_WIN
        QCOMPARE(notices.access(), QStringLiteral("store-only"));
#else
        QCOMPARE(notices.access(), QStringLiteral("unsupported"));
#endif
        const QString before = notices.access();
        notices.requestAccess(); // no provider, no question to Windows
        QCOMPARE(notices.access(), before);
        QVERIFY(notices.centre().isEmpty() || notices.centre().first().toMap().value("source").toString() != QLatin1String("windows"));
    }

    // Windows' own id comes only out of an id readItem made.
    void windowsIdOnlyFromOurs()
    {
        quint32 n = 0;
        QVERIFY(windowsId("w42-1000", &n));
        QCOMPARE(n, quint32(42));
        QVERIFY(windowsId("w0-0", &n));
        QCOMPARE(n, quint32(0));
        const QStringList refused = {"", "w", "w-", "w-5", "w5-", "f1", "s3", "w+1-2", "w1-+2", "w1-2x",
                                     "w 1-2", "W1-2", "w1-2-3", "w99999999999-1"};
        for (const QString &id : refused) {
            n = 7;
            QVERIFY2(!windowsId(id, &n), qPrintable(id));
            QCOMPARE(n, quint32(7)); // left alone
        }
    }

    // Dismissed in the centre: Windows asked with its own id.
    void removeAsksWindowsWithItsId()
    {
        FakeSource source;
        source.now = {entry("w42-1000", 1000)};
        Poller poller(source);
        poller.poll();
        QString error;
        QVERIFY(poller.remove("w42-1000", &error));
        QCOMPARE(source.removed, QList<quint32>({42}));
        QVERIFY(error.isEmpty());
        QCOMPARE(poller.removes(), 1);
        // Not an id of ours: Windows is not asked.
        QVERIFY(!poller.remove("f42"));
        QVERIFY(!poller.remove("s1"));
        QCOMPARE(source.removed.size(), 1);
    }

    // Only while allowed now - asked again, not the last poll's answer.
    void removeOnlyWhileAllowed()
    {
        FakeSource source;
        Poller poller(source);
        poller.poll(); // "allowed" then
        source.answer = "denied"; // taken away in Settings since
        QVERIFY(!poller.remove("w1-10"));
        source.answer = "not-asked";
        QVERIFY(!poller.remove("w1-10"));
        source.throwAccess = true;
        QVERIFY(!poller.remove("w1-10"));
        QVERIFY(source.removed.isEmpty());
        QCOMPARE(poller.removes(), 0);
    }

    // Windows refuses (an id it no longer has): caught, the code for the
    // log, and the next look still works.
    void removeRefusedIsCaught()
    {
        FakeSource source;
        source.now = {entry("w1-10", 10)};
        source.throwRemove = true;
        Poller poller(source);
        poller.poll();
        QString error;
        QVERIFY(!poller.remove("w1-10", &error));
        QCOMPARE(error, QStringLiteral("0x80070490"));
        const Poller::Result r = poller.poll();
        QVERIFY(!r.failed);
        QCOMPARE(r.items.size(), 1); // still in Windows' list
    }

    // Dismissing one of Windows' in the centre asks for it to go from
    // Windows' list, with its id; the shell's own never.
    void dismissRemovesFromWindows()
    {
        QTemporaryDir dir;
        hermetic(dir);
        QQmlEngine engine;
        Notices notices(&engine);
        QStringList asked;
        notices.setWindowsRemover([&asked](const QString &id) {
            asked << id;
            return true;
        });
        notices.take({toast("w1-10", 10, "First"), toast("w2-20", 20, "Second")});
        notices.postFor(QString(), QString(), QUrl(), "Backup", "Done", "done", true, true); // kept, not shown, no sound
        const QString own = centreIds(notices, "shell").value(0);
        QVERIFY(!own.isEmpty());

        QVERIFY(notices.forget("w2-20"));
        QCOMPARE(asked, QStringList({"w2-20"}));
        QCOMPARE(centreIds(notices, "windows"), QStringList({"w1-10"}));

        QVERIFY(notices.forget(own));
        QCOMPARE(asked, QStringList({"w2-20"})); // the shell's own: not Windows'
        QVERIFY(!notices.forget("w2-20"));       // gone already: nothing asked again
        QCOMPARE(asked.size(), 1);

        // Windows still lists it: it does not come back (taken keeps its id).
        notices.take({toast("w1-10", 10, "First"), toast("w2-20", 20, "Second")});
        QCOMPARE(centreIds(notices, "windows"), QStringList({"w1-10"}));
    }

    // "Clear all": Windows asked for Windows' ones still in its list, never
    // for the shell's own or for kept ones Windows no longer has.
    void clearAllRemovesOnlyWindowsOnes()
    {
        QTemporaryDir dir;
        hermetic(dir);
        QQmlEngine engine;
        Notices notices(&engine);
        QStringList asked;
        notices.setWindowsRemover([&asked](const QString &id) {
            asked << id;
            return true;
        });
        notices.take({toast("w1-10", 10, "Old"), toast("w2-20", 20, "New")});
        notices.take({toast("w2-20", 20, "New"), toast("w3-30", 30, "Newer")}); // Windows dropped w1
        notices.postFor(QString(), QString(), QUrl(), "Backup", "Done", "done", true, true); // kept, not shown, no sound
        QCOMPARE(centreIds(notices, "windows").size(), 3);
        QCOMPARE(centreIds(notices, "shell").size(), 1);

        notices.clear();
        asked.sort();
        QCOMPARE(asked, QStringList({"w2-20", "w3-30"}));
        QVERIFY(notices.centre().isEmpty());
    }

    // Windows refuses, or the provider has only 1.0 (no remover): the
    // centre lets it go all the same, and nothing is shown about it.
    void failedRemovalStillDismisses()
    {
        QTemporaryDir dir;
        hermetic(dir);
        QQmlEngine engine;
        Notices notices(&engine);
        int asked = 0;
        notices.setWindowsRemover([&asked](const QString &) {
            ++asked;
            return false; // refused
        });
        notices.take({toast("w1-10", 10, "One"), toast("w2-20", 20, "Two"), toast("w3-30", 30, "Three")});
        const QVariantList before = notices.history();
        QVERIFY(notices.forget("w1-10"));
        QCOMPARE(asked, 1);
        QVERIFY(!centreIds(notices, "windows").contains("w1-10"));
        QCOMPARE(notices.history(), before); // no error notice of the shell's
        QVERIFY(!notices.isShowing());

        notices.setWindowsRemover({}); // as with a provider of 1.0
        QVERIFY(notices.forget("w2-20"));
        notices.clear();
        QCOMPARE(asked, 1);
        QVERIFY(notices.centre().isEmpty());
    }

    // The provider serves 1.0 (an older shell) next to 1.1: 1.0 still reads
    // the list; 1.1's remove() takes one out of (made-up) Windows' list,
    // and one Windows refuses stays.
    void servedVersions()
    {
        QTemporaryDir dir;
        const QString fake = dir.filePath("windows.json");
        const QJsonArray two = {
            QJsonObject{{"id", "1"}, {"appId", "app.mail"}, {"appName", "Mail"}, {"title", "One"}, {"time", 1000}},
            QJsonObject{{"id", "2"}, {"appId", "app.mail"}, {"appName", "Mail"}, {"title", "Two"}, {"time", 2000}},
        };
        writeFake(fake, QJsonObject{{"access", "allowed"}, {"notifications", two}});
        qputenv("USHELLNT_NOTIFICATIONS_FAKE", fake.toLocal8Bit());

        QPluginLoader loader(QStringLiteral(NOTIFICATIONS_PLUGIN));
        QObject *instance = loader.instance();
        QVERIFY2(instance, qPrintable(loader.errorString()));
        auto *plugin = qobject_cast<UShellNT::ProviderPlugin *>(instance);
        QVERIFY(plugin);

        const QUrl url(QStringLiteral("local:ushellnt-tst-notificationlist-%1").arg(QCoreApplication::applicationPid()));
        QRemoteObjectHost host(url);
        QVERIFY(plugin->start(&host, {}));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(url));
        QScopedPointer<NotificationsV1_0Replica> v10(node.acquire<NotificationsV1_0Replica>());
        QScopedPointer<NotificationsV1_1Replica> v11(node.acquire<NotificationsV1_1Replica>());
        QVERIFY(v10->waitForSource(TestTime::ms(5000)));
        QVERIFY(v11->waitForSource(TestTime::ms(5000)));
        QTRY_COMPARE(v10->access(), QStringLiteral("allowed"));
        QTRY_COMPARE(v10->notifications().size(), 2);
        QCOMPARE(v11->notifications(), v10->notifications());

        v11->remove("f1");
        QTRY_VERIFY(readAll(fake + ".log").contains("remove f1"));
        QTRY_COMPARE(v10->notifications().size(), 1);
        QCOMPARE(v10->notifications().first().toMap().value("id").toString(), QStringLiteral("f2"));

        // Windows refuses: logged, the notification stays in its list.
        QJsonObject refusing{{"access", "allowed"}, {"notifications", QJsonArray{two.at(1)}}, {"removeFails", true}};
        writeFake(fake, refusing);
        v11->remove("f2");
        QTRY_VERIFY(readAll(fake + ".log").contains("remove f2 refused"));
        QTest::qWait(300);
        QCOMPARE(v10->notifications().size(), 1);

        // Not allowed any more: Windows is not asked at all.
        writeFake(fake, QJsonObject{{"access", "denied"}, {"notifications", QJsonArray{two.at(1)}}});
        QTRY_COMPARE(v10->access(), QStringLiteral("denied"));
        const QByteArray logBefore = readAll(fake + ".log");
        v11->remove("f2");
        QTest::qWait(300);
        QCOMPARE(readAll(fake + ".log"), logBefore);

        qunsetenv("USHELLNT_NOTIFICATIONS_FAKE");
    }
};

QTEST_MAIN(TestNotificationList)
#include "tst_notificationlist.moc"
