// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Windows' notifications in the notification centre (Notices,
// notifications/1 from ushellnt.notifications), Windows made up
// (USHELLNT_NOTIFICATIONS_FAKE) - never the user's real notifications:
// asked for first, then taken in newest first; the history's cap; search
// over the shell's own notices and Windows'; a rule hiding an app (and one
// keeping it silent); forget and clear; the Control Center's card; kept
// over a restart. Trying to break it: a flood of notices is kept but not
// all shown, markup is shown as text, a remote or share picture is never
// loaded, and runaway text (also in a doctored history file) is cut.
// Kept light: a burst of Windows' list written once, the apps map only
// what is still referred to, and a clock moved back not sinking a new one.
// The card's QML singleton (NotificationCenter) over the same Notices, and
// the card's rule menu, Delete on a row and Clear.

#include "host.h"
#include "notices.h"
#include "notificationcenter.h"
#include "panels.h"
#include "serviceregistry.h"
#include "testtime.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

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

class TestNotifications : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QJsonArray m_now; // what made-up Windows lists now
    QString m_access = QStringLiteral("not-asked");
    qint64 m_base = QDateTime::currentMSecsSinceEpoch() - 3600 * 1000;
    int m_next = 1;
    const QString kPanel = QStringLiteral("ushellnt.panel.control");

    QString fakeFile() const { return m_dir.filePath("windows.json"); }
    QString historyFile() const { return m_dir.filePath("state/notifications/history.json"); }
    QString rulesFile() const { return m_dir.filePath("config/notifications.json"); }

    void writeFake()
    {
        QFile f(fakeFile());
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(QJsonObject{{"access", m_access}, {"notifications", m_now}}).toJson());
    }
    // On a failure: what the centre, the stand-in's file and log and the
    // services said (VM run 26: two arrivals never came, nothing said why).
    QString windowsState() const
    {
        QStringList out;
        out << "centre's Windows ones: " + windowsIds().join(' ');
        out << "centre's first: " + notices()->centre().value(0).toMap().value("appId").toString();
        out << "access: " + notices()->access();
        QFile fake(fakeFile());
        out << "fake file: " + (fake.open(QIODevice::ReadOnly) ? QString::number(fake.size()) + " bytes" : QString("unreadable"));
        QFile log(fakeFile() + ".log");
        if (log.open(QIODevice::ReadOnly))
            out << "stand-in's log: " + QString::fromUtf8(log.readAll()).trimmed().split('\n').mid(-5).join(" | ");
        out << m_host->services()->status();
        return out.join('\n');
    }
    // One more in Windows' list; its id as the centre has it ("f<n>").
    QString arrive(const QString &appId, const QString &appName, const QString &title, const QString &body = QString())
    {
        const int n = m_next++;
        m_now.append(QJsonObject{{"id", QString::number(n)},
                                 {"appId", appId},
                                 {"appName", appName},
                                 {"title", title},
                                 {"body", body},
                                 {"time", m_base + n * 1000}});
        writeFake();
        return QStringLiteral("f%1").arg(n);
    }
    Notices *notices() const { return m_host ? m_host->notices() : nullptr; }
    // The centre's Windows ones, newest first.
    QStringList windowsIds() const
    {
        QStringList ids;
        for (const QVariant &v : notices()->centre())
            if (v.toMap().value("source").toString() == "windows")
                ids << v.toMap().value("id").toString();
        return ids;
    }
    // Whether the provider's own list, as it last sent it, still has one of
    // these.
    bool inWindows(const QStringList &ids) const
    {
        QObject *proxy = m_host->services()->get(nullptr, QStringLiteral("notifications"), 1);
        QObject *replica = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
        if (!replica)
            return true;
        for (const QVariant &v : replica->property("notifications").toList())
            if (ids.contains(v.toMap().value("id").toString()))
                return true;
        return false;
    }
    // After a forget() or clear() of ones in Windows' list, before the next
    // arrive(): the stand-in takes them out of its file on its own time, and
    // reads the file and writes it back to do so. An arrive() in between was
    // written over and never came (VM runs 26, r210452 and r215341: the file
    // was the one from before the five of appsMapPruned; clockMovedBack
    // failed after it, six coming at once). It sends the list without them
    // only once its file is written.
    void waitTakenOut(const QStringList &ids)
    {
        QTRY_VERIFY2_WITH_TIMEOUT(!inWindows(ids), qPrintable(ids.join(' ') + " still there\n" + windowsState()),
                                  TestTime::ms(5000));
    }
    static QStringList ids(const QVariantList &list)
    {
        QStringList out;
        for (const QVariant &v : list)
            out << v.toMap().value("id").toString();
        return out;
    }
    static QJsonObject readJson(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    // `clock`: a clock on the bar too, as in the shell's own layout.
    void start(bool clock = false)
    {
        delete m_host;
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                + QByteArray(clock ? "{ \"plugin\": \"ushellnt.widget.clock\" }, " : "")
                + "{ \"plugin\": \"ushellnt.widget.control\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(notices());
        notices()->setTimeout(200);
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(), qPrintable(m_host->services()->status().join('\n')),
                                  TestTime::ms(60000));
        QVERIFY(m_host->services()->inUse("notifications", 1));
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    QQuickItem *panel()
    {
        QQuickView *w = m_host->panels()->window(kPanel);
        return w ? w->rootObject() : nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_NOTIFICATIONS_FAKE", fakeFile().toLocal8Bit());
        qputenv("USHELLNT_NOTIFICATIONS_CAP", "5");
        arrive("app.mail", "Mail", "Before you said yes");
        start();
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // Nothing is read before the user says yes; "Allow" asks (Windows'
    // question, made up: yes), then what is in the list comes in.
    void askedFirst()
    {
        QTRY_COMPARE(notices()->access(), QString("not-asked"));
        QTest::qWait(300);
        QVERIFY(windowsIds().isEmpty());
        QVERIFY(!QFile::exists(historyFile())); // nothing to keep yet

        notices()->requestAccess();
        QTRY_VERIFY(QFile(fakeFile() + ".log").exists());
        QFile log(fakeFile() + ".log");
        QVERIFY(log.open(QIODevice::ReadOnly));
        QVERIFY(log.readAll().contains("request access"));
        m_access = "allowed"; // the provider wrote it into the file
        QTRY_COMPARE(notices()->access(), QString("allowed"));
        QTRY_COMPARE(windowsIds(), QStringList({"f1"}));
        const QVariantMap first = notices()->centre().value(0).toMap();
        QCOMPARE(first.value("appName").toString(), QString("Mail"));
        QCOMPARE(first.value("title").toString(), QString("Before you said yes"));
        QCOMPARE(first.value("when").toDateTime().toMSecsSinceEpoch(), m_base + 1000);
        QCOMPARE(notices()->unseen(), 1);
        // Written within Notices::kSaveDelayMs, not at once.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(historyFile()), Notices::kSaveDelayMs + 3000);
    }

    // At most USHELLNT_NOTIFICATIONS_CAP (5) are kept, newest first; still
    // in Windows' list, a known one never comes in twice.
    void historyCap()
    {
        QStringList arrived;
        for (int i = 0; i < 7; ++i)
            arrived.prepend(arrive("app.chat", "Chat", QStringLiteral("Message %1").arg(i)));
        QTRY_COMPARE(windowsIds(), arrived.mid(0, 5));
        QTRY_COMPARE_WITH_TIMEOUT(readJson(historyFile()).value("items").toArray().size(), 5, Notices::kSaveDelayMs + 3000);
        QTest::qWait(300); // the same list read again: nothing new
        QCOMPARE(windowsIds(), arrived.mid(0, 5));
    }

    // Every word in the app's name, title or text, case ignored; the
    // shell's own notices too.
    void search()
    {
        const QString invoice = arrive("app.mail", "Mail", "Invoice ready", "Your invoice for December");
        QTRY_VERIFY(windowsIds().contains(invoice));
        notices()->post("Backup done", "All files copied", "done");

        QCOMPARE(ids(notices()->search("invoice")), QStringList({invoice}));
        QCOMPARE(ids(notices()->search("MAIL december")), QStringList({invoice}));
        QVERIFY(notices()->search("chat invoice").isEmpty());
        const QVariantList backup = notices()->search("backup copied");
        QCOMPARE(backup.size(), 1);
        QCOMPARE(backup.first().toMap().value("source").toString(), QString("shell"));
        QCOMPARE(notices()->search("  ").size(), notices()->centre().size());
    }

    // "hide": out of the centre, kept out, in the user's settings;
    // "silent": kept, never counted as unseen.
    void ruleHidesApp()
    {
        QVERIFY(windowsIds().size() > 0);
        QVERIFY(notices()->setRule("app.chat", "hide"));
        for (const QVariant &v : notices()->centre())
            QVERIFY(v.toMap().value("appId").toString() != "app.chat");
        QCOMPARE(readJson(rulesFile()).value("rules").toObject().value("app.chat").toString(), QString("hide"));
        bool listed = false;
        for (const QVariant &v : notices()->apps())
            if (v.toMap().value("appId") == "app.chat")
                listed = v.toMap().value("rule").toString() == "hide";
        QVERIFY(listed); // still there to change the rule back

        const QString hidden = arrive("app.chat", "Chat", "Not to be kept");
        const QString shown = arrive("app.mail", "Mail", "To be kept");
        QTRY_VERIFY(windowsIds().contains(shown));
        QVERIFY(!windowsIds().contains(hidden));

        notices()->seen();
        QCOMPARE(notices()->unseen(), 0);
        QVERIFY(notices()->setRule("app.mail", "silent"));
        const QString quiet = arrive("app.mail", "Mail", "Quietly kept");
        QTRY_VERIFY(windowsIds().contains(quiet));
        for (const QVariant &v : notices()->centre())
            if (v.toMap().value("id") == quiet)
                QVERIFY(v.toMap().value("silent").toBool());
        QCOMPARE(notices()->unseen(), 0);

        QVERIFY(!notices()->setRule("app.mail", "loud"));
        QVERIFY(notices()->setRule("app.mail", "show"));
        QVERIFY(!readJson(rulesFile()).value("rules").toObject().contains("app.mail"));
    }

    // The Control Center's card: the history, the search, forget.
    void cardShowsHistory()
    {
        bool ok = false;
        QCOMPARE(m_host->command({"control", "open"}, &ok), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(panel(), "notificationsCard")));
        const QString first = windowsIds().value(0);
        QTRY_VERIFY(find(card, "notification:" + first));
        QTRY_COMPARE(notices()->unseen(), 0); // the centre was looked at

        QQuickItem *field = find(card, "notificationsSearch");
        QVERIFY(field && field->isVisible());
        field->setProperty("text", "invoice");
        QTRY_VERIFY(!find(card, "notification:" + first));
        QTRY_COMPARE(card->property("found").toList().size(), 1);
        field->setProperty("text", "no such words at all");
        QTRY_VERIFY(find(card, "notificationsNoMatch")->isVisible());
        field->setProperty("text", "");

        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(card, "notification:" + first)));
        QMetaObject::invokeMethod(find(row, "forget"), "clicked");
        QTRY_VERIFY(!windowsIds().contains(first));
        waitTakenOut({first});
        QTest::qWait(300); // the lists read since: does not come back
        QVERIFY(!windowsIds().contains(first));

        QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));
    }

    // The history, what was taken and the rules stay over a restart.
    void keptOverRestart()
    {
        const QStringList before = windowsIds();
        QVERIFY(!before.isEmpty());
        start();
        QTRY_COMPARE(notices()->access(), QString("allowed"));
        QTest::qWait(300);
        QCOMPARE(windowsIds(), before);
        bool hidden = false;
        for (const QVariant &v : notices()->apps())
            if (v.toMap().value("appId") == "app.chat")
                hidden = v.toMap().value("rule").toString() == "hide";
        QVERIFY(hidden);

        const QStringList cleared = windowsIds();
        notices()->clear();
        QVERIFY(notices()->centre().isEmpty());
        QCOMPARE(readJson(historyFile()).value("items").toArray().size(), 0);
        waitTakenOut(cleared);
    }

    // Only a picture on this machine.
    void localPicturesOnly()
    {
        QCOMPARE(Notices::localPicture(QUrl("qrc:/qt/qml/UShellNT/icons/app.png")), QUrl("qrc:/qt/qml/UShellNT/icons/app.png"));
        QCOMPARE(Notices::localPicture(QUrl("image://icontheme/mail")), QUrl("image://icontheme/mail"));
        const QUrl local = QUrl::fromLocalFile(m_dir.filePath("logo.png"));
        QCOMPARE(Notices::localPicture(local), local);
        QVERIFY(Notices::localPicture(QUrl("http://127.0.0.1:9/logo.png")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl("https://example.com/logo.png")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl("data:image/png;base64,iVBORw0KGgo=")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl("file://server/share/logo.png")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl("file:////server/share/logo.png")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl("ftp://example.com/logo.png")).isEmpty());
        QVERIFY(Notices::localPicture(QUrl()).isEmpty());

        const QString longText(5000, QChar('x'));
        const QString cut = Notices::capped(longText, 10);
        QCOMPARE(cut.size(), 10);
        QVERIFY(cut.endsWith(QChar(0x2026)));
        QCOMPARE(Notices::capped("short", 10), QString("short"));
    }

    // 50 notices in a moment: every one kept (the history's cap), only
    // the first few shown, one sound's worth; after a quiet moment the
    // next one shows again.
    void floodIsBounded()
    {
        notices()->setTimeout(60000);
        QTest::qWait(Notices::kBurstMs + 200); // nothing of earlier tests counts
        int posted = 0;
        auto counter = connect(notices(), &Notices::posted, this, [&posted] { ++posted; });
        for (int i = 0; i < 50; ++i)
            notices()->post(QStringLiteral("Flood %1").arg(i), "again", "info");
        disconnect(counter);
        QCOMPARE(posted, 50);
        const QVariantList history = notices()->history();
        QCOMPARE(history.size(), Notices::kHistory);
        QCOMPARE(history.first().toMap().value("title").toString(), QString("Flood 49"));
        QVERIFY(notices()->isShowing());
        QQuickItem *card = notices()->window()->rootObject();
        QVERIFY(card);
        // The card showing is one of the first kBurstCount, not the last.
        const QString shown = card->property("title").toString();
        QVERIFY2(shown.startsWith("Flood "), qPrintable(shown));
        QVERIFY2(shown.mid(6).toInt() < Notices::kBurstCount, qPrintable(shown));

        // Still flooding while it keeps coming.
        notices()->post("Still flooding", QString(), "info");
        QCOMPARE(card->property("title").toString(), shown);

        QTest::qWait(Notices::kBurstMs + 200);
        notices()->post("After the flood", QString(), "done");
        QCOMPARE(card->property("title").toString(), QString("After the flood"));

        // Another app is not held back by this one.
        QTest::qWait(Notices::kBurstMs + 200);
        for (int i = 0; i < 20; ++i)
            notices()->post(QStringLiteral("Shell %1").arg(i), QString(), "info");
        notices()->postFor("app.other", "Other", QUrl(), "From another app", QString(), "info", false, true);
        QCOMPARE(card->property("title").toString(), QString("From another app"));
        notices()->setTimeout(200);
        QTest::qWait(Notices::kBurstMs + 200);
    }

    // Markup in a notification is text: no bold, no links, no <img>
    // fetching anything; a remote or share picture is never loaded; text
    // too long is cut.
    void markupAndPicturesStayInert()
    {
        notices()->setTimeout(60000);
        const QString title = "<b>Bold</b> &amp; <i>more</i>";
        const QString body = "<img src=\"http://127.0.0.1:9/track.png\"> <a href=\"https://example.com\">click</a>";
        notices()->postFor("app.html", "<font color=red>App</font>", QUrl("http://127.0.0.1:9/logo.png"), title, body, "info", false,
                           true);
        QQuickItem *card = notices()->window()->rootObject();
        QVERIFY(card);
        QCOMPARE(card->property("title").toString(), title);
        for (const char *name : {"noticeTitle", "noticeBody", "noticeApp"}) {
            QQuickItem *text = find(card, QString::fromLatin1(name));
            QVERIFY2(text, name);
            QCOMPARE(text->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QCOMPARE(find(card, "noticeBody")->property("text").toString(), body);
        QVERIFY(card->property("iconUrl").toUrl().isEmpty());
        QQuickItem *picture = find(card, "noticePicture");
        QVERIFY(picture);
        QVERIFY(picture->property("source").toUrl().isEmpty());
        const QVariantMap kept = notices()->centre().value(0).toMap();
        QCOMPARE(kept.value("title").toString(), title);
        QVERIFY(kept.value("iconUrl").toString().isEmpty());

        notices()->postFor("app.share", "Share", QUrl("file://server/share/logo.png"), "From a share", QString(), "info", false,
                           true);
        QVERIFY(card->property("iconUrl").toUrl().isEmpty());

        notices()->post(QString(5000, QChar('t')), QString(20000, QChar('b')), "info");
        const QVariantMap longOne = notices()->history().value(0).toMap();
        QCOMPARE(longOne.value("title").toString().size(), Notices::kTitleMax);
        QCOMPARE(longOne.value("body").toString().size(), Notices::kBodyMax);
        QCOMPARE(card->property("body").toString().size(), Notices::kBodyMax);
        notices()->setTimeout(200);
    }

    // Windows' list with a remote picture and runaway text, and a history
    // file doctored the same way: cut and without the picture.
    void windowsTextCapped()
    {
        notices()->clear();
        const int n = m_next++;
        m_now.append(QJsonObject{{"id", QString::number(n)},
                                 {"appId", "app.big"},
                                 {"appName", QString(1000, QChar('n'))},
                                 {"iconUrl", "http://127.0.0.1:9/logo.png"},
                                 {"title", QString(3000, QChar('t'))},
                                 {"body", QString(30000, QChar('b'))},
                                 {"time", m_base + n * 1000}});
        writeFake();
        const QString id = QStringLiteral("f%1").arg(n);
        QTRY_VERIFY(windowsIds().contains(id));
        const QVariantMap big = notices()->centre().value(0).toMap();
        QCOMPARE(big.value("id").toString(), id);
        QVERIFY(big.value("title").toString().size() <= Notices::kTitleMax);
        QVERIFY(big.value("body").toString().size() <= Notices::kBodyMax);
        QVERIFY(big.value("appName").toString().size() <= Notices::kNameMax);
        QVERIFY(big.value("iconUrl").toString().isEmpty());

        // The file, doctored while the shell is away.
        delete m_host;
        m_host = nullptr;
        QJsonObject history = readJson(historyFile());
        QJsonArray items = history.value("items").toArray();
        items.prepend(QJsonObject{{"id", "doctored"},
                                  {"appId", "app.doctored"},
                                  {"appName", "Doctored"},
                                  {"iconUrl", "file://server/share/logo.png"},
                                  {"title", QString(4000, QChar('d'))},
                                  {"body", QString(40000, QChar('d'))},
                                  {"time", double(QDateTime::currentMSecsSinceEpoch())}});
        history.insert("items", items);
        QFile f(historyFile());
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(history).toJson());
        f.close();
        start();
        bool found = false;
        for (const QVariant &v : notices()->centre()) {
            const QVariantMap item = v.toMap();
            if (item.value("id").toString() != "doctored")
                continue;
            found = true;
            QCOMPARE(item.value("title").toString().size(), Notices::kTitleMax);
            QCOMPARE(item.value("body").toString().size(), Notices::kBodyMax);
            QVERIFY(item.value("iconUrl").toString().isEmpty());
        }
        QVERIFY(found);
    }

    // Ten arriving in a moment (the stand-in reads its file every 100 ms):
    // the history file is written once for them, not ten times.
    void burstWrittenOnce()
    {
        notices()->flush();
        QTest::qWait(Notices::kSaveDelayMs + 300); // nothing held back from before
        const int before = notices()->historyWrites();
        QString last;
        for (int i = 0; i < 10; ++i)
            last = arrive(QStringLiteral("app.burst"), "Burst", QStringLiteral("Burst %1").arg(i));
        QTRY_VERIFY(windowsIds().contains(last));
        QCOMPARE(notices()->historyWrites(), before); // held back
        QTRY_COMPARE_WITH_TIMEOUT(notices()->historyWrites(), before + 1, Notices::kSaveDelayMs + 3000);
        QTest::qWait(Notices::kSaveDelayMs + 300);
        QCOMPARE(notices()->historyWrites(), before + 1);
        QCOMPARE(readJson(historyFile()).value("items").toArray().first().toObject().value("title").toString(), QString("Burst 9"));

        // Taken away by the user: on the disk at once.
        const QString first = windowsIds().value(0);
        QVERIFY(notices()->forget(first));
        QCOMPARE(notices()->historyWrites(), before + 2);
        for (const QJsonValue &v : readJson(historyFile()).value("items").toArray())
            QVERIFY(v.toObject().value("id").toString() != first);
        waitTakenOut({first});
    }

    // Apps that nothing refers to any more go from the map (and the file);
    // an app with a rule stays, to be changed back; never more than the cap.
    void appsMapPruned()
    {
        // The cap is 5: five more apps push every earlier one out.
        for (int i = 0; i < 5; ++i)
            arrive(QStringLiteral("app.short%1").arg(i), QStringLiteral("Short %1").arg(i), "Hello");
        QTRY_VERIFY2(windowsIds().size() == 5 && notices()->centre().value(0).toMap().value("appId") == "app.short4",
                     qPrintable(windowsState()));
        QStringList listed;
        for (const QVariant &v : notices()->apps())
            listed << v.toMap().value("appId").toString();
        QVERIFY2(listed.contains("app.chat"), qPrintable(listed.join(' '))); // its "hide" rule
        QVERIFY2(!listed.contains("app.burst"), qPrintable(listed.join(' ')));
        QVERIFY2(!listed.contains("app.big"), qPrintable(listed.join(' ')));
        for (int i = 0; i < 5; ++i)
            QVERIFY(listed.contains(QStringLiteral("app.short%1").arg(i)));
        notices()->flush();
        const QJsonObject apps = readJson(historyFile()).value("apps").toObject();
        QVERIFY(apps.contains("app.short4"));
        QVERIFY(!apps.contains("app.burst"));

        // The helper's order past the cap: rules first, then the newest.
        const QVariantMap all{{"a", QVariantMap{}}, {"b", QVariantMap{}}, {"c", QVariantMap{}}, {"d", QVariantMap{}}};
        const QList<QVariantMap> windows{QVariantMap{{"appId", "c"}}, QVariantMap{{"appId", "b"}}, QVariantMap{{"appId", "a"}}};
        const QVariantMap rules{{"d", "hide"}};
        const QVariantMap kept = Notices::prunedApps(all, windows, rules, 3);
        QCOMPARE(kept.keys(), QStringList({"b", "c", "d"}));
        QCOMPARE(Notices::prunedApps(all, {}, {}).size(), 0);
    }

    // The clock moved back: one arriving now with an earlier time than the
    // ones before still comes first, before the shell's own too.
    void clockMovedBack()
    {
        notices()->post("Before the clock moved", QString(), "info");
        const int n = m_next++;
        m_now.append(QJsonObject{{"id", QString::number(n)},
                                 {"appId", "app.mail"},
                                 {"appName", "Mail"},
                                 {"title", "After the clock moved back"},
                                 {"time", m_base - 10LL * 24 * 3600 * 1000}});
        writeFake();
        const QString id = QStringLiteral("f%1").arg(n);
        QTRY_VERIFY2(windowsIds().contains(id), qPrintable(windowsState()));
        const QVariantList centre = notices()->centre();
        QCOMPARE(centre.value(0).toMap().value("id").toString(), id);
        QCOMPARE(centre.value(1).toMap().value("title").toString(), QString("Before the clock moved"));
        QCOMPARE(centre.value(0).toMap().value("when").toDateTime().toMSecsSinceEpoch(), m_base - 10LL * 24 * 3600 * 1000);
        QCOMPARE(windowsIds().value(0), id);

        // And over a restart: the file's order, not the times on it.
        start();
        QTRY_COMPARE(notices()->access(), QString("allowed"));
        QTest::qWait(300);
        QCOMPARE(windowsIds().value(0), id);
    }

    // The card's name for Narrator is set once per card: one change when
    // another replaces it, none for the same card again.
    void cardSpokenOnce()
    {
        notices()->setTimeout(60000);
        QTest::qWait(Notices::kBurstMs + 200);
        notices()->postFor("app.speak", "Speaker", QUrl(), "First", QString(), "info", false, true);
        QQuickItem *card = notices()->window()->rootObject();
        QVERIFY(card);
        QCOMPARE(card->property("spoken").toString(), QString("Speaker: First"));
        QSignalSpy spoken(card, SIGNAL(spokenChanged()));
        QVERIFY(spoken.isValid());
        notices()->postFor("app.other", "Other", QUrl(), "Second", QString(), "info", false, true);
        QCOMPARE(card->property("spoken").toString(), QString("Other: Second"));
        QCOMPARE(spoken.count(), 1);
        notices()->postFor("app.other", "Other", QUrl(), "Second", "again", "info", false, true);
        QCOMPARE(spoken.count(), 1); // the same card again: not read out again
        notices()->post("The shell's own", QString(), "info");
        QCOMPARE(card->property("spoken").toString(), QString("The shell's own"));
        QCOMPARE(spoken.count(), 2);
        notices()->setTimeout(200);
    }

    // NotificationCenter, the card's QML singleton, is Notices as QML sees
    // it: the same history and search, the unseen count and seen(), a rule
    // (only the three words), forget, clear; no app to open for the
    // shell's own or a name-only sender.
    void centreSingletonFollowsNotices()
    {
        NotificationCenter centre;
        QSignalSpy changed(&centre, &NotificationCenter::changed);
        QVERIFY(changed.isValid());
        QCOMPARE(centre.access(), QString("allowed"));
        const QString id = arrive("app.notes", "Notes", "Shopping list", "Milk and bread");
        QTRY_VERIFY(windowsIds().contains(id));
        QVERIFY(changed.count() > 0);
        QCOMPARE(ids(centre.history()), ids(notices()->centre()));
        QCOMPARE(ids(centre.search("milk BREAD")), QStringList({id}));
        QTRY_VERIFY(centre.unseen() > 0);
        centre.seen();
        QCOMPARE(centre.unseen(), 0);
        QCOMPARE(notices()->unseen(), 0);

        auto ruleOf = [&](const QString &appId) {
            for (const QVariant &v : centre.apps())
                if (v.toMap().value("appId").toString() == appId)
                    return v.toMap().value("rule").toString();
            return QString("(not listed)");
        };
        QVERIFY(centre.setRule("app.notes", "silent"));
        QCOMPARE(ruleOf("app.notes"), QString("silent"));
        QVERIFY(!centre.setRule("app.notes", "loud"));
        QCOMPARE(ruleOf("app.notes"), QString("silent"));
        QVERIFY(centre.setRule("app.notes", "show"));

        QVERIFY(!centre.openApp("ushellnt"));
        QVERIFY(!centre.openApp("name:Notes"));
        QVERIFY(!centre.openApp(QString()));

        const QStringList gone = windowsIds();
        QVERIFY(centre.forget(id));
        QVERIFY(!windowsIds().contains(id));
        QVERIFY(!centre.forget(id)); // gone already
        centre.clear();
        QVERIFY(centre.history().isEmpty());
        QVERIFY(notices()->centre().isEmpty());
        waitTakenOut(gone);
    }

    // A clock on the bar reads NotificationCenter (its badge) while the bars
    // load, before the host makes the notices: the centre follows them all
    // the same. It did not - in the shell's own layout the card kept what it
    // had read when it was first opened (MSIX 0.1.0.3, live, 2026-12-22).
    void arrivesWithAClockOnTheBar()
    {
        start(true);
        bool ok = false;
        QCOMPARE(m_host->command({"control", "open"}, &ok), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(panel(), "notificationsCard")));
        const QString id = arrive("app.live", "Live", "Came while the centre was open");
        QTRY_VERIFY2_WITH_TIMEOUT(windowsIds().contains(id), qPrintable(windowsState()), TestTime::ms(5000));
        QTRY_VERIFY(find(card, "notification:" + id));

        // Closed and opened again: the panel is kept, its list is not old.
        QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));
        const QString later = arrive("app.live", "Live", "Came while it was closed");
        QTRY_VERIFY2_WITH_TIMEOUT(windowsIds().contains(later), qPrintable(windowsState()), TestTime::ms(5000));
        QCOMPARE(m_host->command({"control", "open"}, &ok), QString("open"));
        QTRY_VERIFY((card = find(panel(), "notificationsCard")));
        QTRY_VERIFY(find(card, "notification:" + later));
        QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));
        start(); // the plain bar again for what follows
    }

    // Opening the Control Center has Windows' list read at once (the
    // provider's own look can be seconds away), each time; one that comes
    // while it is open is seen, so the clock keeps no badge for it.
    void openingReadsAtOnce()
    {
        auto asked = [this] {
            QFile log(fakeFile() + ".log");
            return log.open(QIODevice::ReadOnly) ? int(log.readAll().count("request access")) : 0;
        };
        QCOMPARE(notices()->access(), QString("allowed"));
        bool ok = false;
        for (int i = 0; i < 2; ++i) {
            const int before = asked();
            QCOMPARE(m_host->command({"control", "open"}, &ok), QString("open"));
            QTRY_VERIFY(panel() && find(panel(), "notificationsCard"));
            QTRY_VERIFY(asked() > before);
            if (i == 0)
                QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));
        }
        const QString id = arrive("app.live", "Live", "Came before your eyes");
        QTRY_VERIFY2_WITH_TIMEOUT(windowsIds().contains(id), qPrintable(windowsState()), TestTime::ms(5000));
        QTRY_COMPARE(notices()->unseen(), 0);
        QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));

        // Closed: the next one is news again.
        const QString later = arrive("app.live", "Live", "Came while it was closed");
        QTRY_VERIFY2_WITH_TIMEOUT(windowsIds().contains(later), qPrintable(windowsState()), TestTime::ms(5000));
        QCOMPARE(notices()->unseen(), 1);
        notices()->seen();
    }

    // The card's rule menu on a Windows notification: "Keep silently" keeps
    // the app's notifications quiet, "Hide this app's" takes them out of
    // the list; Delete on a row forgets it; Clear empties the centre and
    // the card says there is nothing.
    void cardRuleMenuAndClear()
    {
        bool ok = false;
        QCOMPARE(m_host->command({"control", "open"}, &ok), QString("open"));
        QTRY_VERIFY(panel());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = find(panel(), "notificationsCard")));
        auto ruleOf = [&](const QString &appId) {
            for (const QVariant &v : notices()->apps())
                if (v.toMap().value("appId").toString() == appId)
                    return v.toMap().value("rule").toString();
            return QString("(not listed)");
        };
        // The rows are made again when the list changes: found anew each time.
        auto menuItem = [&](const QString &rowId, const QString &name) -> QObject * {
            QQuickItem *row = find(card, "notification:" + rowId);
            QQuickItem *button = row ? find(row, "appRule") : nullptr;
            return button && button->isVisible() ? TestItems::findChild<QObject *>(button, name) : nullptr;
        };

        const QString news = arrive("app.news", "News", "Headline");
        QTRY_VERIFY(menuItem(news, "ruleSilent"));
        QMetaObject::invokeMethod(menuItem(news, "ruleSilent"), "triggered");
        QTRY_COMPARE(ruleOf("app.news"), QString("silent"));
        QTRY_VERIFY(find(card, "notification:" + news)); // kept, quietly

        QTRY_VERIFY(menuItem(news, "ruleHide"));
        QMetaObject::invokeMethod(menuItem(news, "ruleHide"), "triggered");
        QTRY_COMPARE(ruleOf("app.news"), QString("hide"));
        QTRY_VERIFY(!find(card, "notification:" + news));
        QVERIFY(notices()->setRule("app.news", "show"));

        const QString weather = arrive("app.weather", "Weather", "Rain at noon");
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(card, "notification:" + weather)));
        QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QCoreApplication::sendEvent(row, &del);
        QTRY_VERIFY(!windowsIds().contains(weather));
        QTRY_VERIFY(!find(card, "notification:" + weather));

        notices()->post("Something to clear", QString(), "info");
        QQuickItem *clear = nullptr;
        QTRY_VERIFY((clear = find(card, "clearNotifications")) && clear->isVisible());
        QMetaObject::invokeMethod(clear, "clicked");
        QTRY_VERIFY(notices()->centre().isEmpty());
        QQuickItem *note = find(card, "notificationsNote");
        QVERIFY(note);
        QTRY_COMPARE(note->property("text").toString(), QString("No notifications."));
        // Nothing in the history and nothing to ask: the Control Center leaves the card out.
        QTRY_VERIFY(card->property("empty").toBool());
        QVERIFY(!card->isVisible());

        QCOMPARE(m_host->command({"control", "close"}, &ok), QString("closed"));
    }
};

QTEST_MAIN(TestNotifications)
#include "tst_notifications.moc"
