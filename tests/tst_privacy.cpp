// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Privacy indicators: the real privacy provider in its own process, fed a
// made-up list (USHELLNT_PRIVACY_FAKE) instead of the system's, and the
// widget in a dock.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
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

class TestPrivacy : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString fake() const { return m_dir.filePath("in-use.json"); }
    void setInUse(const QJsonArray &rows)
    {
        QFile f(fake());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(rows).toJson());
    }
    static QJsonObject row(const char *kind, const char *name, qint64 since = 0)
    {
        return {{"kind", kind}, {"appId", QString("C:\\\\Apps\\\\%1.exe").arg(name)}, {"appName", name}, {"since", since}};
    }
    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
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
    QQuickItem *named(const QString &name)
    {
        return find(left()->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; });
    }
    QQuickItem *widget()
    {
        return find(left()->contentItem(), [](QQuickItem *i) { return i->property("kinds").isValid(); });
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_PRIVACY_FAKE", fake().toLocal8Bit());
        setInUse({});
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.privacy\" }, { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Nothing in use: no room taken.
    void nothingTakesNoRoom()
    {
        setInUse({});
        QTRY_VERIFY(widget());
        QTRY_VERIFY(!widget()->isVisible());
        QCOMPARE(widget()->implicitWidth(), 0.0);
    }
    // The microphone, then the camera too: a pill each, names in the tooltip.
    void pillsFollowTheProvider()
    {
        setInUse({row("microphone", "Teams")});
        QTRY_VERIFY(named("privacy:microphone"));
        QTRY_VERIFY(widget()->isVisible());
        QVERIFY(widget()->implicitWidth() > 0);
        QVERIFY(!named("privacy:camera"));
        QCOMPARE(widget()->property("tip").toString(), QString("Microphone: Teams"));

        setInUse({row("microphone", "Teams"), row("microphone", "Discord"), row("camera", "Teams")});
        QTRY_VERIFY(named("privacy:camera"));
        // In order: microphone, camera, location; apps by name.
        QTRY_COMPARE(widget()->property("tip").toString(), QString("Microphone: Discord, Teams\nCamera: Teams"));
        QTRY_VERIFY(named("privacy:microphone")->x() < named("privacy:camera")->x()); // once the row has placed it

        setInUse({row("location", "Maps")});
        QTRY_VERIFY(named("privacy:location"));
        QTRY_VERIFY(!named("privacy:microphone"));
    }
    // A click lists who uses what; the settings button reaches the provider.
    void popupListsAppsAndOpensSettings()
    {
        const qint64 since = QDateTime(QDate::currentDate(), QTime(9, 41)).toMSecsSinceEpoch();
        setInUse({row("microphone", "Teams", since), row("camera", "Teams", since)});
        QTRY_VERIFY(named("privacy:camera"));
        QQuickItem *w = widget();
        QTest::mouseClick(left(), Qt::LeftButton, {}, w->mapToScene(QPointF(w->width() / 2, w->height() / 2)).toPoint());
        QObject *popup = TestItems::findChild<QObject *>(w, "privacyPopup");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto content = popup->property("contentItem").value<QQuickItem *>();
        QTRY_VERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "app:microphone:Teams"; }));
        QVERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "app:camera:Teams"; }));
        QQuickItem *settings = find(content, [](QQuickItem *i) { return i->objectName() == "settings:camera"; });
        QVERIFY(settings);
        QMetaObject::invokeMethod(settings, "clicked");
        auto opened = [this] {
            QFile f(fake() + ".opened");
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QTRY_VERIFY(opened().contains("camera"));
        QTRY_VERIFY(!popup->property("visible").toBool());
    }
};

QTEST_MAIN(TestPrivacy)
#include "tst_privacy.moc"
