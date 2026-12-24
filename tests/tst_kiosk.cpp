// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Kiosk mode on a running shell with the mock's windows/1.2 (dry run: no
// keyboard hook or taskbar of this machine touched): turned on
// with a code (only its hash in the layout), the layout locked - no edit
// mode, no unlocking, no panels, no scratchpads; the allowed app started,
// and again when it is closed; a reset (now, and at a set minute); a wrong
// code refused, the right one leaves; the code prompt; the code's salted
// hash and the older one still taken; too many wrong codes lock it out.

#include "caller.h"
#include "edition.h"
#include "host.h"
#include "kiosk.h"
#include "layouteditor.h"
#include "panels.h"
#include "serviceregistry.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QAbstractItemModel>
#include <QDeadlineTimer>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJSValue>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTime>
#include <QUrl>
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
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", (QDir::tempPath() + "/ushellnt-tst-kiosk-state").toUtf8());
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    qputenv("USHELLNT_KIOSK_TICK_MS", "100");
    return true;
}();

class TestKiosk : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString run(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QObject *windows()
    {
        Surface *s = m_host->surfaces().value(0);
        QObject *proxy = s ? m_host->services()->get(qmlEngine(s->contentItem()), "windows", 1) : nullptr;
        return proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    }
    // "1:a 2:b" - the windows and their apps.
    QString shown()
    {
        QStringList out;
        auto *model = windows()->property("windows").value<QAbstractItemModel *>();
        const int idRole = model->roleNames().key("windowId");
        const int appRole = model->roleNames().key("appId");
        for (int i = 0; i < model->rowCount(); ++i)
            out << QStringLiteral("%1:%2").arg(model->data(model->index(i, 0), idRole).toULongLong())
                       .arg(model->data(model->index(i, 0), appRole).toString());
        return out.join(' ');
    }
    QJsonObject layout() { return LayoutEditor::instance()->json(); }
    static QQuickItem *findItem(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (test(in))
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = findItem(c, test))
                return found;
        return nullptr;
    }
    // The apps widget's buttons on the first bar: "app.a:2 app.b:1" (windows).
    QString buttons()
    {
        QQuickItem *apps = findItem(m_host->surfaces().value(0)->contentItem(),
                                    [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); });
        if (!apps)
            return "(no apps widget)";
        QStringList out;
        for (const QVariant &v : apps->property("buttons").value<QJSValue>().toVariant().toList()) {
            const QVariantMap b = v.toMap();
            out << QStringLiteral("%1:%2").arg(b["appId"].toString()).arg(b["windows"].toList().size());
        }
        return out.join(' ');
    }
    // An item of the open kiosk panel by its objectName.
    QQuickItem *panelItem(const QString &name)
    {
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && q->isVisible())
                if (QQuickItem *found = findItem(q->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; }))
                    return found;
        return nullptr;
    }
    // `call` on a service as a widget makes it: through its proxy.
    void onService(const QString &name, const QString &call)
    {
        QQmlEngine *engine = qmlEngine(m_host->surfaces().value(0)->contentItem());
        QObject *proxy = m_host->services()->get(engine, name, 1);
        QVERIFY(proxy);
        QTRY_VERIFY(proxy->property("available").toBool());
        QQmlExpression e(engine->rootContext(), proxy, call);
        e.evaluate();
        QVERIFY2(!e.hasError(), qPrintable(e.error().toString()));
    }
    // A tray icon's tooltip: the mock writes there what was done to it.
    QString tip(const QString &iconId)
    {
        QObject *proxy = m_host->services()->get(qmlEngine(m_host->surfaces().value(0)->contentItem()), "tray", 1);
        for (const QVariant &v : proxy ? proxy->property("icons").toList() : QVariantList())
            if (v.toMap().value("iconId").toString() == iconId)
                return v.toMap().value("tooltip").toString();
        return QString();
    }
    QQuickItem *onBar(const QString &objectName)
    {
        return findItem(m_host->surfaces().value(0)->contentItem(),
                        [&](QQuickItem *i) { return i->objectName() == objectName; });
    }
    QQuickItem *startButton()
    {
        return findItem(m_host->surfaces().value(0)->contentItem(),
                        [](QQuickItem *i) { return i->property("tip").toString() == "Start"; });
    }

private slots:
    void initTestCase()
    {
        const QJsonObject layout = QJsonDocument::fromJson("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"center\": [\n"
            "            { \"plugin\": \"ushellnt.widget.apps\" }, { \"plugin\": \"ushellnt.widget.control\" },\n"
            "            { \"plugin\": \"ushellnt.widget.stacks\" } ] } } ],\n"
            "            \"scratchpads\": [ { \"name\": \"term\", \"app\": \"app.t\" } ] }").object();
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(layout).toJson());
        f.close();
        // Codes hashed with few iterations: the tests check many of them.
        qputenv("USHELLNT_KIOSK_ITERATIONS", "1000");
        qputenv("USHELLNT_LAUNCH_FAKE", "1"); // links are only recorded, even outside ctest
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        // A cold start in the Windows VM can take long; if it never comes, say which.
        for (QDeadlineTimer cold(60000); !m_host->services()->allAvailable() && !cold.hasExpired();)
            QTest::qWait(50);
        QVERIFY2(m_host->services()->allAvailable(), qPrintable(m_host->services()->status().join('\n')));
        QTRY_VERIFY(windows());
        QTRY_COMPARE(shown(), QString("1:app.a 2:app.a 3:app.b"));
        QVERIFY(Kiosk::instance());
        QVERIFY(!Kiosk::instance()->active());
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void needsAppsAndACode()
    {
        bool ok = true;
        QVERIFY(run({"kiosk", "on", "12"}, &ok).contains("at least one app and a code of 4"));
        QVERIFY(!ok);
        QVERIFY(run({"kiosk", "off", "1234"}, &ok).contains("not on"));
        QVERIFY(!ok);
        QVERIFY(run({"kiosk"}).startsWith("off"));
    }

    // The set-up panel: the mock's apps to tick, the code twice, what it
    // cannot do; "Turn on" turns it on and the panel goes.
    void setUpPanel()
    {
        Shell shell;
        QVERIFY(shell.openPanel("ushellnt.panel.kiosk"));
        QQuickItem *panel = nullptr;
        QTRY_VERIFY((panel = panelItem("turnOn")));
        QQuickItem *appA = nullptr;
        QTRY_VERIFY((appA = panelItem("allow:app.a")));
        // An app that is only installed - neither pinned nor running: its
        // row comes empty and is filled in a moment later (2026-12-22, VM:
        // Calculator was not in the list the first time the panel opened).
        QTRY_VERIFY(panelItem("allow:app.calc"));
        QCOMPARE(panelItem("allow:app.calc")->property("text").toString(), QString("Calculator"));
        QVERIFY(panelItem("limits")->property("text").toString().contains("not a security boundary"));
#ifdef Q_OS_WIN
        // The desktop behind the apps is not the shell's to close: said
        // unless IT closed it (both policies on the machine the test runs on).
        const auto closed = [](const QString &name) {
            const QString key = QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer");
            return QSettings("HKEY_CURRENT_USER" + key, QSettings::NativeFormat).value(name).toInt() == 1
                   || QSettings("HKEY_LOCAL_MACHINE" + key, QSettings::NativeFormat).value(name).toInt() == 1;
        };
        QCOMPARE(panelItem("limits")->property("text").toString().contains("NoDesktop"),
                 !closed("NoDesktop") || !closed("NoViewContextMenu"));
#endif
        // Windows' own restrictions are IT's (Group Policy / Intune) in the
        // Store's build - no switch there: its package could not set them.
        // The GitHub edition offers it ("kiosk-policies", policiesGitHubOnly).
        QQuickItem *policies = panelItem("policies");
        if (Edition::kGitHub)
            QVERIFY(policies && policies->isVisible());
        else
            QVERIFY(!policies || !policies->isVisible());
        QVERIFY(!panel->property("enabled").toBool());

        QTRY_VERIFY((appA = panelItem("allow:app.a"))); // the list was made anew as the rows came
        QMetaObject::invokeMethod(appA, "toggle");
        QMetaObject::invokeMethod(appA, "toggled");
        QCOMPARE(panelItem("chosenText")->property("text").toString(), QString("APP.A"));
        panelItem("code")->setProperty("text", "1234");
        panelItem("again")->setProperty("text", "12345");
        QVERIFY(panel->property("enabled").toBool());
        QMetaObject::invokeMethod(panel, "clicked");
        QCOMPARE(panelItem("message")->property("text").toString(), QString("The two codes are not the same."));
        QVERIFY(!Kiosk::instance()->active());

        panelItem("resetAt")->setProperty("text", "25:00");
        panelItem("again")->setProperty("text", "1234");
        QMetaObject::invokeMethod(panel, "clicked");
        QVERIFY(panelItem("message")->property("text").toString().contains("not a time of day"));
        QVERIFY(!Kiosk::instance()->active());

        panelItem("resetAt")->setProperty("text", "03:00");
        QMetaObject::invokeMethod(panel, "clicked");
        QVERIFY(Kiosk::instance()->active());
        QCOMPARE(Kiosk::instance()->apps(), QStringList{"app.a"});
        QCOMPARE(layout().value("kiosk").toObject().value("resetAt").toString(), QString("03:00"));
        QVERIFY(!layout().value("kiosk").toObject().contains("policies"));
        QTRY_VERIFY(!panelItem("turnOn")); // closed with kiosk mode on
        QCOMPARE(run({"kiosk", "off", "1234"}), QString("kiosk mode off"));
    }

    // On a low screen the page scrolls; the button that turns kiosk mode on
    // and what it said stay in sight (2026-12-22, VM at 1280 x 800: nothing
    // on the panel said there was a button further down).
    void buttonInSightOnALowScreen()
    {
        Panels::setFreeAreaOverride(QRect(0, 0, 1000, 480));
        auto back = qScopeGuard([] { Panels::setFreeAreaOverride(QRect()); });
        Shell shell;
        QVERIFY(shell.openPanel("ushellnt.panel.kiosk"));
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = panelItem("turnOn")));
        m_host->panels()->refitAll(false); // one left open by a failed test too
        QTRY_VERIFY(button->window()->height() <= 480);
        QTest::qWait(50); // laid out
        QQuickItem *scroll = panelItem("pageScroll");
        QVERIFY(scroll);
        auto *flick = scroll->property("contentItem").value<QQuickItem *>();
        QTRY_VERIFY(flick->property("contentHeight").toReal() > flick->height()); // it does scroll
        for (QQuickItem *item : {button, panelItem("message")}) {
            const QRectF at = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QVERIFY2(QRectF(0, 0, button->window()->width(), button->window()->height()).contains(at),
                     qPrintable(QString("%1 at %2 of %3").arg(item->objectName()).arg(at.y()).arg(button->window()->height())));
        }
        // The page ends above it.
        QVERIFY(scroll->y() + scroll->height() <= button->mapToScene(QPointF()).y());
        shell.closePanel("ushellnt.panel.kiosk");
        QTRY_VERIFY(!panelItem("turnOn"));
    }

    // Windows' tick counts are 32 bits and start again after 49.7 days: the
    // idle time stays right across that and for good after it.
    void idleAcrossTheTicksStartingAgain()
    {
        QCOMPARE(Kiosk::idleMs(5000, 2000), 3000u);
        QCOMPARE(Kiosk::idleMs(1000, 0xFFFFFFFFu - 999u), 2000u);
        const quint64 after60Days = (60ull * 24 * 3600 * 1000) & 0xFFFFFFFFull;
        QCOMPARE(Kiosk::idleMs(quint32(after60Days), quint32(after60Days - 700)), 700u);
    }

    // On: the code only as a hash, the layout locked, nothing to edit.
    void onLocksEverything()
    {
        bool ok = false;
        const QString out = run({"kiosk", "on", "1234", "app.k"}, &ok);
        QVERIFY2(ok, qPrintable(out));
        QVERIFY(out.startsWith("kiosk mode on: app.k"));
        QVERIFY(out.contains("not a security boundary"));
        QVERIFY(Kiosk::instance()->active());
        QCOMPARE(Kiosk::instance()->apps(), QStringList{"app.k"});
        const QJsonObject k = layout().value("kiosk").toObject();
        const QString stored = k.value("code").toString();
        QVERIFY2(stored.startsWith("pbkdf2-sha256$1000$"), qPrintable(stored));
        QVERIFY(Kiosk::matches("1234", stored));
        QVERIFY(!Kiosk::matches("1235", stored));
        QVERIFY(!QString::fromUtf8(QJsonDocument(layout()).toJson()).contains("\"1234\""));
        QVERIFY(layout().value("locked").toBool());

        Shell shell;
        QVERIFY(shell.kiosk());
        QCOMPARE(shell.kioskApps(), QStringList{"app.k"});
        QVERIFY(!shell.canEdit());
        shell.setEditMode(true);
        QVERIFY(!shell.editMode());
        QVERIFY(!shell.openPanel("ushellnt.panel.presets"));
        run({"layout", "unlock"}, &ok);
        QVERIFY(!ok);
        QVERIFY(layout().value("locked").toBool());
        QVERIFY(run({"scratchpad"}).contains("no scratchpads"));
        QVERIFY(run({"kiosk", "on", "1234", "app.k"}, &ok).contains("on already"));
    }

    // The allowed app is started; closed, it is started again.
    void startsAndRestartsItsApp()
    {
        QTRY_VERIFY(shown().contains(":app.k"));
        const quint64 id = shown().section(' ', -1).section(':', 0, 0).toULongLong();
        QVERIFY(id > 3);
        QMetaObject::invokeMethod(windows(), "close", Q_ARG(quint64, id));
        QTRY_VERIFY(!shown().contains(QString::number(id) + ":app.k"));
        QTRY_VERIFY_WITH_TIMEOUT(shown().contains(":app.k"), TestTime::ms(5000));
        QCOMPARE(shown().count(":app.k"), 1);
    }

    // The apps widget shows the kiosk's app only (not pinned, yet there),
    // no Start; a click brings it up.
    void appsWidget()
    {
        QTRY_COMPARE(buttons(), QString("app.k:1"));
        if (QQuickItem *start = startButton())
            QVERIFY(!start->isVisible());
        // The kiosk's apps changed: the widget follows.
        QJsonObject k = layout().value("kiosk").toObject();
        k.insert("apps", QJsonArray{"app.k", "app.a"});
        LayoutEditor::instance()->setValues(QJsonObject{{"kiosk", k}});
        QTRY_COMPARE(buttons(), QString("app.k:1 app.a:2"));
        k.insert("apps", QJsonArray{"app.k"});
        LayoutEditor::instance()->setValues(QJsonObject{{"kiosk", k}});
        QTRY_COMPARE(buttons(), QString("app.k:1"));
    }

    // No "Run as administrator" in kiosk mode: the apps widget does not
    // offer it, and the windows service refuses the call whoever makes it.
    void noAdministratorInKiosk()
    {
        QVERIFY(Kiosk::instance()->active());
        QQuickItem *apps = findItem(m_host->surfaces().value(0)->contentItem(),
                                    [](QQuickItem *i) { return i->property("taskbarStyle").isValid(); });
        QVERIFY(apps);
        QVariant may;
        QVERIFY(QMetaObject::invokeMethod(apps, "canRunAsAdmin", Q_RETURN_ARG(QVariant, may), Q_ARG(QVariant, QVariant(QString("app.k")))));
        QVERIFY(!may.toBool());
        QVERIFY(!ForegroundGate().permit("notKiosk"));
        // Nor files dropped on an app (windows/1.7): any file would be a way
        // out of the kiosk's apps. The widget takes none, asks nothing.
        QVERIFY(QMetaObject::invokeMethod(apps, "canOpenFiles", Q_RETURN_ARG(QVariant, may), Q_ARG(QVariant, QVariant(QString("app.k")))));
        QVERIFY(!may.toBool());
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(apps, "openFilesWith", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QString("app.k"))),
                                          Q_ARG(QVariant, QVariant(QVariantList{QUrl::fromLocalFile(QDir::tempPath())}))));
        QCOMPARE(result.toString(), QString("kiosk"));
    }

    // Nothing on a bar leads out of the kiosk's apps (2026-12-22, VM: the
    // dock's Downloads and Recycle Bin opened File Explorer, a tray icon its
    // program's window): links open nothing, the services' calls that start
    // or change something else are refused, and what would only do that is
    // not there.
    void noWayOutThroughTheBar()
    {
        QVERIFY(Kiosk::instance()->active());
        const qsizetype before = Caller::launched().size();
        for (const char *url : {"shell:Downloads", "shell:RecycleBinFolder", "ms-settings:sound", "ms-settings:privacy-location",
                                "https://example.com/kiosk", "mailto:someone@example.com"})
            QDesktopServices::openUrl(QUrl(QString::fromLatin1(url)));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::tempPath()));
        QCOMPARE(Caller::launched().size(), before);

        QVERIFY(ForegroundGate().permitLaunch("app.k"));
        QVERIFY(!ForegroundGate().permitLaunch("app.b"));
        onService("windows", "launch('app.z')");
        onService("tray", "wheel('mock.chat#1', 120)"); // opens nothing: still taken
        QTRY_COMPARE(tip("mock.chat#1"), QString("wheel 120,0"));
        onService("tray", "activate('mock.chat#1', 0, 0)");
        onService("tray", "contextMenu('mock.chat#1', 0, 0)");
        onService("tray", "wheel('mock.cloud#1', 240)"); // after them: what they did would be there
        QTRY_COMPARE(tip("mock.cloud#1"), QString("wheel 240,0"));
        QCOMPARE(tip("mock.chat#1"), QString("wheel 120,0"));
        QVERIFY(!shown().contains(":app.z"));

        for (const char *name : {"controlButton", "stack:downloads", "stack:recycleBin"})
            if (QQuickItem *i = onBar(QString::fromLatin1(name))) // the stacks are Windows' only
                QVERIFY2(!i->isVisible(), name);
    }

    // In kiosk mode `ushellnt msg` reads and leaves kiosk mode with the code,
    // nothing else: no quitting the shell, no panels, no presets, no turning
    // off start at sign-in from a command line someone at the kiosk reached.
    void msgOnlyReadsInKiosk()
    {
        QVERIFY(Kiosk::instance()->active());
        bool ok = true;
        for (const QStringList &args : {QStringList{"quit"}, QStringList{"panel", "ushellnt.panel.tasks", "open"},
                                        QStringList{"preset", "ushellnt.preset.classic"}, QStringList{"autostart", "off"},
                                        QStringList{"plugins", "rescan"}, QStringList{"layout", "export", m_dir.filePath("k.json")},
                                        QStringList{"edit", "on"}, QStringList{"palette", "open"}, QStringList{"reload"}}) {
            ok = true;
            const QString why = run(args, &ok);
            QVERIFY2(!ok, qPrintable(args.join(' ')));
            QVERIFY2(why.contains("kiosk mode is on"), qPrintable(why));
        }
        QVERIFY(Kiosk::instance()->active()); // still on: "quit" did not run
        QCOMPARE(run({"ping"}, &ok), QString("pong"));
        QVERIFY(ok);
        run({"kiosk", "limits"}, &ok);
        QVERIFY(ok);
        run({"plugins"}, &ok); // the list only
        QVERIFY(ok);
        QVERIFY(!QFile::exists(m_dir.filePath("k.json")));
    }

    // No way out in kiosk mode: Shell's quit and restart are refused, and
    // msg's too (a dry run, in case a refusal ever slipped).
    void noWayOutInKiosk()
    {
        QVERIFY(Kiosk::instance()->active());
        qputenv("USHELLNT_QUIT_DRYRUN", "1");
        auto unset = qScopeGuard([] { qunsetenv("USHELLNT_QUIT_DRYRUN"); });
        const QString before = Host::lastLeave();
        Shell shell;
        QVERIFY(!shell.quitShell().isEmpty());
        QVERIFY(!shell.restartShell().isEmpty());
        bool ok = true;
        QVERIFY(run({"restart"}, &ok).contains("kiosk mode is on"));
        QVERIFY(!ok);
        QCOMPARE(Host::lastLeave(), before);
    }

    // A reset: every window closed, the allowed app started again.
    void resetNow()
    {
        QCOMPARE(run({"kiosk", "reset"}), QString("reset"));
        // The windows close one after another: waited for all of them.
        QTRY_VERIFY_WITH_TIMEOUT(!shown().contains("app.a") && !shown().contains("app.b") && shown().count(":app.k") == 1,
                                 TestTime::ms(5000));
    }

    // At a set minute (this one).
    void resetAtAnHour()
    {
        if (QTime::currentTime().second() > 55)
            QTest::qWait(6000); // not across a minute's end
        const QString before = shown();
        QJsonObject k = layout().value("kiosk").toObject();
        k.insert("resetAt", QTime::currentTime().toString("HH:mm"));
        LayoutEditor::instance()->setValues(QJsonObject{{"kiosk", k}});
        // A new window for the app: the old one was closed.
        QTRY_VERIFY_WITH_TIMEOUT(shown() != before && shown().count(":app.k") == 1, TestTime::ms(5000));
    }

    // A wrong code is refused; the right one leaves and unlocks.
    void codeLeaves()
    {
        bool ok = true;
        QCOMPARE(run({"kiosk", "off", "0000"}, &ok), QString("wrong code"));
        QVERIFY(!ok);
        QVERIFY(Kiosk::instance()->active());
        QCOMPARE(run({"kiosk", "off", "1234"}, &ok), QString("kiosk mode off"));
        QVERIFY(ok);
        QVERIFY(!Kiosk::instance()->active());
        QVERIFY(!layout().contains("kiosk"));
        QVERIFY(!layout().contains("locked"));
        Shell shell;
        QVERIFY(!shell.kiosk());
        QVERIFY(shell.canEdit());
        QVERIFY(run({"scratchpad"}).contains("term: app.t"));
        // Every running app back in the widget.
        QTRY_VERIFY(!buttons().startsWith("app.k"));
        // And everything a bar opens: links, the tray, any app.
        QQuickItem *control = onBar("controlButton");
        QVERIFY(control);
        QTRY_VERIFY(control->isVisible());
        const qsizetype before = Caller::launched().size();
        QDesktopServices::openUrl(QUrl("https://example.com/after"));
        QCOMPARE(Caller::launched().size(), before + 1);
        onService("tray", "activate('mock.chat#1', 0, 0)");
        QTRY_COMPARE(tip("mock.chat#1"), QString("activate 0,0"));
        QVERIFY(ForegroundGate().permitLaunch("app.b"));
    }

    // The prompt on screen (Ctrl+Alt+Shift+K): the code typed, Leave.
    void prompt()
    {
        bool ok = false;
        run({"kiosk", "on", "abcd", "app.k"}, &ok);
        QVERIFY(ok);
        Kiosk::instance()->askForCode();
        QQuickWindow *w = nullptr;
        for (QWindow *win : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(win); q && q->isVisible() && TestItems::findChild<QObject *>(q->contentItem(), "kioskExit"))
                w = q;
        QVERIFY(w);
        auto *code = TestItems::findChild<QObject *>(w->contentItem(), "code");
        auto *leave = TestItems::findChild<QObject *>(w->contentItem(), "leave");
        auto *why = TestItems::findChild<QObject *>(w->contentItem(), "why");
        QVERIFY(code && leave && why);

        code->setProperty("text", "nope");
        QMetaObject::invokeMethod(leave, "clicked");
        QCOMPARE(why->property("text").toString(), QString("wrong code"));
        QVERIFY(Kiosk::instance()->active());

        code->setProperty("text", "abcd");
        QMetaObject::invokeMethod(leave, "clicked");
        QVERIFY(!Kiosk::instance()->active());
        QTRY_VERIFY(!w->isVisible());
    }

    // The per-user policies (DisableTaskMgr, NoRun, NoControlPanel): set by
    // kiosk mode itself only in the GitHub edition, each value as it was
    // put back when it ends - also after a crash, at the next start. A JSON
    // file stands for the registry (never the real one in a test).
    void policiesGitHubOnly()
    {
        const QString values = m_dir.filePath("policies.json");
        auto read = [&] {
            QFile f(values);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        };
        auto write = [&](const QByteArray &json) {
            QFile f(values);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(json);
        };
        const QString record = QDir(qEnvironmentVariable("USHELLNT_STATE_DIR")).filePath("kiosk-policies.json");
        QFile::remove(record);
        write("{ \"System/DisableTaskMgr\": 0, \"Explorer/NoDrives\": 4 }");
        qputenv("USHELLNT_KIOSK_POLICIES_DRYRUN", values.toLocal8Bit());
        const QJsonObject before = read();
        bool ok = false;

        if (!Edition::kGitHub) {
            QVERIFY(!Edition::allows(QLatin1StringView("kiosk-policies")));
            QVERIFY(run({"kiosk", "on", "1234", "--policies", "app.k"}, &ok).contains("GitHub edition"));
            QVERIFY(!ok);
            QVERIFY(!Kiosk::instance()->active());
            // A "policies" a GitHub edition left in the layout does nothing here.
            QVERIFY(Kiosk::turnOn({"app.k"}, "1234", QJsonObject{{"policies", true}}, nullptr));
            QVERIFY(Kiosk::instance()->active());
            QVERIFY(!layout().value("kiosk").toObject().contains("policies"));
            QVERIFY(!Kiosk::policiesSet());
            QCOMPARE(read(), before);
            QCOMPARE(run({"kiosk", "off", "1234"}), QString("kiosk mode off"));
            qunsetenv("USHELLNT_KIOSK_POLICIES_DRYRUN");
            return;
        }

        QVERIFY(Edition::allows(QLatin1StringView("kiosk-policies")));
        const QString out = run({"kiosk", "on", "1234", "--policies", "app.k"}, &ok);
        QVERIFY2(ok, qPrintable(out));
        QVERIFY(out.startsWith("kiosk mode on: app.k")); // --policies is not an app
        QVERIFY(layout().value("kiosk").toObject().value("policies").toBool());
        QVERIFY(Kiosk::policiesSet());
        QCOMPARE(read().value("System/DisableTaskMgr").toInt(), 1);
        QCOMPARE(read().value("Explorer/NoRun").toInt(), 1);
        QCOMPARE(read().value("Explorer/NoControlPanel").toInt(), 1);
        QCOMPARE(read().value("Explorer/NoDrives").toInt(), 4); // not ours: untouched
#ifdef Q_OS_WIN
        QVERIFY(Kiosk::instance()->limits().join('\n').contains("by kiosk mode"));
#endif
        // Off: each value back as it was - 0 stays 0, the two that were not
        // there are gone again.
        QCOMPARE(run({"kiosk", "off", "1234"}), QString("kiosk mode off"));
        QVERIFY(!Kiosk::policiesSet());
        QCOMPARE(read(), before);

        // A crash with kiosk mode on: the record and the values left behind;
        // the next start, kiosk mode off, puts them back.
        QVERIFY(run({"kiosk", "on", "1234", "--policies", "app.k"}, &ok).startsWith("kiosk mode on"));
        const QByteArray left = QJsonDocument(read()).toJson();
        QCOMPARE(run({"kiosk", "off", "1234"}), QString("kiosk mode off"));
        write(left);
        {
            QFile f(record);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("{ \"System/DisableTaskMgr\": 0, \"Explorer/NoRun\": null, \"Explorer/NoControlPanel\": null }");
        }
        QVERIFY(Kiosk::policiesSet());
        Kiosk::instance()->setConfig(QJsonObject()); // what the start does with kiosk mode off
        QVERIFY(!Kiosk::policiesSet());
        QCOMPARE(read(), before);
        qunsetenv("USHELLNT_KIOSK_POLICIES_DRYRUN");
    }

    // The code's hash: salted PBKDF2, a new salt each time, compared in
    // full; the older bare SHA-256 still taken; broken ones never match.
    void codeHashes()
    {
        const QString a = Kiosk::hash("1234"), b = Kiosk::hash("1234");
        QVERIFY(a != b); // a new salt each time
        QVERIFY(Kiosk::matches("1234", a) && Kiosk::matches("1234", b));
        QVERIFY(!Kiosk::matches("12345", a));
        QVERIFY(!Kiosk::matches(QString(), a));
        QVERIFY(!Kiosk::isLegacyHash(a));
        const QStringList parts = a.split('$');
        QCOMPARE(parts.size(), 4);
        QCOMPARE(QByteArray::fromBase64(parts.at(2).toLatin1()).size(), 16); // the salt
        QCOMPARE(QByteArray::fromBase64(parts.at(3).toLatin1()).size(), 32); // the key

        // The older form, from layouts and policies written before.
        const QString old = Kiosk::legacyHash("1234");
        QCOMPARE(old, QString("c5d9b65133742a1cf3d56c8073339797d9db2dd0a820977a33afdef80dbd0471"));
        QVERIFY(Kiosk::isLegacyHash(old));
        QVERIFY(Kiosk::matches("1234", old));
        QVERIFY(Kiosk::matches("1234", old.toUpper()));
        QVERIFY(!Kiosk::matches("4321", old));

        // Broken or hostile ones: never a match, never a long run.
        for (const QString &bad : {QString("pbkdf2-sha256$0$AAAAAAAAAAAAAAAAAAAAAA==$AAAAAAAAAAAAAAAAAAAAAA=="),
                                   QString("pbkdf2-sha256$999999999$AAAAAAAAAAAAAAAAAAAAAA==$AAAAAAAAAAAAAAAAAAAAAA=="),
                                   QString("pbkdf2-sha256$1000$not base64!$AAAA"), QString("pbkdf2-sha256$1000$AAAA"),
                                   QString("md5$1234"), QString("1234")})
            QVERIFY2(!Kiosk::matches("1234", bad), qPrintable(bad));

        // The example in tools/deploy and docs/deployment.md (code 1234).
        QVERIFY(Kiosk::matches("1234", "pbkdf2-sha256$200000$HGJTBKAEq/agu7Ub1IOPPQ==$Sog45Ul4QxnKECtJfAmIqgVMwYk4rhpRJpxKnGvzvZg="));

        // Without the tests' setting: the product's count.
        qunsetenv("USHELLNT_KIOSK_ITERATIONS");
        const QString full = Kiosk::hash("1234");
        qputenv("USHELLNT_KIOSK_ITERATIONS", "1000");
        QVERIFY(full.startsWith(QString("pbkdf2-sha256$%1$").arg(Kiosk::kIterations)));
        QVERIFY(Kiosk::matches("1234", full));
    }

    // A layout with the older hash: still leaves with its code, says the
    // hash is weak; turned on again, the code is kept salted.
    void olderHashMigrates()
    {
        QVERIFY(!Kiosk::instance()->active());
        LayoutEditor::instance()->setValues(QJsonObject{
            {"kiosk", QJsonObject{{"apps", QJsonArray{"app.k"}}, {"code", Kiosk::legacyHash("4321")}}},
            {"locked", true}});
        QTRY_VERIFY(Kiosk::instance()->active());
        QVERIFY(Kiosk::instance()->limits().join('\n').contains("older, weaker form"));
        bool ok = false;
        QCOMPARE(run({"kiosk", "off", "4321"}, &ok), QString("kiosk mode off"));
        QVERIFY(ok);
        QTRY_VERIFY(!Kiosk::instance()->active());
        QVERIFY(run({"kiosk", "on", "4321", "app.k"}, &ok).startsWith("kiosk mode on"));
        QVERIFY(ok);
        const QString stored = layout().value("kiosk").toObject().value("code").toString();
        QVERIFY2(stored.startsWith("pbkdf2-sha256$"), qPrintable(stored));
        QVERIFY(!Kiosk::instance()->limits().join('\n').contains("older, weaker form"));
        QCOMPARE(run({"kiosk", "off", "4321"}, &ok), QString("kiosk mode off"));
    }

    // Five wrong codes: even the right one waits (30 s the first time,
    // twice as long each time after), from msg and the prompt alike.
    void lockOut()
    {
        bool ok = false;
        run({"kiosk", "on", "abcd", "app.k"}, &ok);
        QVERIFY(ok);
        for (int i = 0; i < 5; ++i)
            run({"kiosk", "off", "x" + QString::number(i)});
        QCOMPARE(run({"kiosk", "off", "abcd"}, &ok), QString("too many wrong codes - wait 30 s"));
        QVERIFY(!ok);
        QVERIFY(Kiosk::instance()->active());
        const int wait = Kiosk::instance()->lockedOutMs();
        QVERIFY2(wait > 20000 && wait <= 30000, qPrintable(QString::number(wait)));
        // The prompt says the same and leaves nothing.
        Shell shell;
        QVERIFY(shell.leaveKiosk("abcd").startsWith("too many wrong codes - wait "));
        QVERIFY(Kiosk::instance()->active());
    }
};

QTEST_MAIN(TestKiosk)
#include "tst_kiosk.moc"
