// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The keyboard widget on keyboard/1 with a made-up keyboard
// (USHELLNT_KEYBOARD_FAKE): nothing to say - no room; Caps Lock on; Num
// Lock off (asked for); two layouts - the short name, the menu switches;
// a domain password running out - quiet before warnDays, then a warning,
// red from 3 days; its click asks to change it; keyboard/1.1 from a made-up
// domain controller (USHELLNT_KEYBOARD_DIRECTORY_FAKE) - the date it gave,
// and, once it cannot be reached, the same date said "as of" when it last
// answered.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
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

class TestKeyboard : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QJsonObject m_state{{"capsLock", false}, {"numLock", true}, {"passwordDays", -1}, {"domain", "corp.example"},
                        {"layouts", QJsonArray{QJsonObject{{"id", "415"}, {"name", "Polish (Poland)"}, {"short", "PL"}}}},
                        {"layout", "415"}};

    QString fake() const { return m_dir.filePath("keyboard.json"); }
    QString directory() const { return m_dir.filePath("directory.json"); }
    void setDirectory(const QJsonObject &o)
    {
        QFile f(directory());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(o).toJson());
    }
    // FILETIME (100 ns since 1601), as decimal text, as the directory has it.
    static QString fileTime(const QDateTime &t) { return QString::number((t.toMSecsSinceEpoch() + 11644473600000LL) * 10000); }
    void set(const QString &key, const QJsonValue &value)
    {
        m_state.insert(key, value);
        QFile f(fake());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(m_state).toJson());
    }
    QStringList log()
    {
        QFile f(fake() + ".log");
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
    }
    static QQuickItem *findItem(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (test(in))
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = findItem(c, test))
                return found;
        return nullptr;
    }
    QQuickItem *widget()
    {
        return findItem(m_host->surfaces().value(0)->contentItem(), [](QQuickItem *i) { return i->property("passwordDays").isValid(); });
    }
    QQuickItem *pill(const QString &name)
    {
        return findItem(widget(), [&](QQuickItem *i) { return i->objectName() == name; });
    }
    bool shows(const QString &name) { return pill(name) && pill(name)->isVisible(); }
    QString text(const QString &name) { return pill(name)->property("text").toString(); }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_KEYBOARD_FAKE", fake().toLocal8Bit());
        // Not there until the last case writes it: the made-up keyboard's days before.
        qputenv("USHELLNT_KEYBOARD_DIRECTORY_FAKE", directory().toLocal8Bit());
        set("capsLock", false);
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.keyboard\", \"settings\": { \"showNumLock\": true, \"warnDays\": 10 } } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        // A cold start in the Windows VM can take long; if it never comes, say which.
        for (QDeadlineTimer cold(60000); !m_host->services()->allAvailable() && !cold.hasExpired();)
            QTest::qWait(50);
        QVERIFY2(m_host->services()->allAvailable(), qPrintable(m_host->services()->status().join('\n')));
        QTRY_VERIFY(widget());
        QTRY_VERIFY(widget()->property("ready").toBool());
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void quietTakesNoRoom()
    {
        QTest::qWait(300);
        QVERIFY(!widget()->isVisible());
        QCOMPARE(widget()->implicitWidth(), 0.0);
    }

    void lockKeys()
    {
        set("capsLock", true);
        QTRY_VERIFY(shows("caps"));
        QVERIFY(widget()->isVisible());
        QCOMPARE(text("caps"), QString("Caps"));
        set("numLock", false);
        QTRY_VERIFY(shows("numOff"));
        set("capsLock", false);
        set("numLock", true);
        QTRY_VERIFY(!widget()->isVisible());
    }

    void layouts()
    {
        set("layouts", QJsonArray{QJsonObject{{"id", "415"}, {"name", "Polish (Poland)"}, {"short", "PL"}},
                                  QJsonObject{{"id", "409"}, {"name", "English (United States)"}, {"short", "EN"}}});
        QTRY_VERIFY(shows("layout"));
        QCOMPARE(text("layout"), QString("PL"));
        // The menu's second item switches.
        QObject *menu = TestItems::findChild<QObject *>(widget(), "layoutMenu");
        QVERIFY(menu);
        QTRY_COMPARE(menu->property("count").toInt(), 2);
        QQuickItem *second = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, second), Q_ARG(int, 1));
        QVERIFY(second);
        QCOMPARE(second->objectName(), QString("layout:409"));
        QMetaObject::invokeMethod(second, "triggered");
        QTRY_COMPARE(log().value(0), QString("layout 409"));
        // The provider wrote it into the made-up keyboard; it reads it back.
        QFile f(fake());
        QVERIFY(f.open(QIODevice::ReadOnly));
        m_state = QJsonDocument::fromJson(f.readAll()).object();
        QTRY_COMPARE(text("layout"), QString("EN"));
    }

    void password()
    {
        // Back to one layout: wait until the provider has said so (it reads
        // the made-up keyboard every 100 ms; a slow machine - the Windows VM -
        // takes longer than a fixed pause), then the days far off stay quiet.
        set("layouts", QJsonArray{QJsonObject{{"id", "415"}, {"name", "Polish (Poland)"}, {"short", "PL"}}});
        QTRY_VERIFY(!shows("layout"));
        set("passwordDays", 30);
        QTRY_COMPARE(widget()->property("passwordDays").toInt(), 30);
        QTest::qWait(300);
        QVERIFY(!widget()->isVisible());
        set("passwordDays", 5);
        QTRY_VERIFY(shows("password"));
        QCOMPARE(text("password"), QString("Password: 5 days"));
        QVERIFY(!pill("password")->property("strong").toBool());
        set("passwordDays", 2);
        QTRY_VERIFY(pill("password")->property("strong").toBool());
        QMetaObject::invokeMethod(pill("password"), "clicked");
        QTRY_VERIFY(log().contains("change password"));
        set("passwordDays", -1);
        QTRY_VERIFY(!widget()->isVisible());
    }

    void passwordKeptWhileAway()
    {
        // The domain controller answers: five days (and an hour, so the
        // provider's own clock a moment later still counts five).
        const QDateTime expires = QDateTime::currentDateTimeUtc().addDays(5).addSecs(3600);
        setDirectory(QJsonObject{{"reached", true}, {"domain", "corp.example"}, {"computed", fileTime(expires)}});
        QTRY_VERIFY(shows("password"));
        QCOMPARE(text("password"), QString("Password: 5 days"));
        QTRY_VERIFY(widget()->property("ready").toBool());
        QVERIFY(!pill("password")->property("description").toString().contains("as of"));
        QVERIFY(!widget()->property("passwordKept").toBool());
        // Then it cannot be reached: the same days, said as of when it last answered.
        QTest::qWait(50); // a file time the provider tells apart from the last one
        setDirectory(QJsonObject{{"reached", false}, {"domain", "corp.example"}});
        QTRY_VERIFY(widget()->property("passwordKept").toBool());
        QCOMPARE(text("password"), QString("Password: 5 days"));
        QVERIFY2(pill("password")->property("description").toString().contains("as of"),
                 qPrintable(pill("password")->property("description").toString()));
        // What was kept is dates, in the state folder.
        QFile kept(m_dir.filePath("state/keyboard/password.json"));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(kept.readAll()).object();
        QCOMPARE(o.value("source").toString(), QString("computed"));
        QCOMPARE(o.value("domain").toString(), QString("corp.example"));
        // Gone again: the made-up keyboard's days (none).
        QVERIFY(QFile::remove(directory()));
        QTRY_VERIFY(!widget()->isVisible());
    }
};

QTEST_MAIN(TestKeyboard)
#include "tst_keyboard.moc"
