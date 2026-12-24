// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// First start: a user with no layout of their own gets the welcome once
// (not on the next start, not with a layout given); `ushellnt msg keys`
// (the layout's scratchpad keys among them, tab-separated
// for the panel), `msg missing` (a plugin that could not be read), `msg
// welcome <page>` opening the panel at that page; trying a preset from it;
// About with the Qt LGPL-3.0 notice and the licence texts; Start (at
// sign-in only on the user's word, the fake standing in for Windows);
// what plugins asked for that only the user can give, each with its
// Settings page and never more; none in kiosk mode; where it came from as
// the Microsoft Store tells it (the fake standing in for the Store), which
// limits nothing.
// The first run leaves the desktop alone: an ordinary window, closed with
// Esc, the bars usable after it, the keyboard on the page's tab and
// Ctrl+Tab from page to page; Windows' taskbar stays until the user hides
// it from the Start page (on trial, the dry run standing in for Explorer);
// an offline Store holds nothing up; the GitHub edition shows no Store
// lines; at twice the text size in a small room it fits and scrolls.

#include "autostart.h"
#include "host.h"
#include "panels.h"
#include "shell.h"
#include "storelicence.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"
#include "trial.h"

#include <QAccessible>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <functional>


Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    // Start at sign-in: the fake, never the real Run key or startup task.
    qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
    return true;
}();

class TestWelcome : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    const QString m_id = QStringLiteral("ushellnt.panel.welcome");

    QString path(const QString &name) const { return m_dir.filePath(name); }
    static void write(const QString &file, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    void start(const QString &layoutPath = QString())
    {
        delete m_host;
        Host::Options o;
        o.pluginRoots = {path("extra"), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = layoutPath;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QQuickItem *panel() { return m_host->panels()->isOpen(m_id) ? m_host->panels()->window(m_id)->rootObject() : nullptr; }
    static QQuickItem *find(QQuickItem *in, const QString &name)
    {
        if (in->objectName() == name)
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", path("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", path("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", path("machine").toLocal8Bit());
        qputenv("USHELLNT_POLICY_FILE", path("policy.json").toLocal8Bit());
        // A plugin that cannot be read: "missing" names it.
        write(path("extra/broken.plugin/plugin.json"), "{ not json");
        // One that needs Windows' privacy switches (permissions.system).
        write(path("extra/test.ask/plugin.json"), "{\n"
            "            \"manifest\": 1, \"id\": \"test.ask\", \"name\": \"Asks\", \"version\": \"0.1.0\", \"api\": \"^0.1\",\n"
            "            \"license\": \"MPL-2.0\", \"kind\": \"widget\", \"entry\": { \"qml\": \"Ask.qml\" },\n"
            "            \"permissions\": { \"system\": [\"microphone\", \"camera\", \"notifications\"] },\n"
            "            \"widget\": { \"sizes\": [\"1x1\"] } }");
        write(path("extra/test.ask/Ask.qml"), "import QtQuick\nItem {}\n");
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // No layout of the user's: the welcome comes, once.
    void firstStartOnce()
    {
        start();
        QTRY_VERIFY_WITH_TIMEOUT(panel(), TestTime::ms(5000));
        QCOMPARE(find(panel(), "tabs")->property("currentIndex").toInt(), 0); // the look
        QVERIFY(QSettings(path("state/welcome.ini"), QSettings::IniFormat).value("shown").toBool());
        start();
        QTest::qWait(2500);
        QVERIFY(!panel());
    }

    void keysAndMissing()
    {
        // A layout with a scratchpad key.
        QJsonObject layout = QJsonDocument::fromJson(read(TEST_SOURCE "/core/host/default-layout.json")).object();
        layout.insert("scratchpads", QJsonArray{QJsonObject{{"name", "term"}, {"app", "app.t"}, {"key", "Ctrl+Alt+F11"}}});
        write(path("layout.json"), QJsonDocument(layout).toJson());
        start(path("layout.json"));
        const QString keys = msg({"keys"});
        QVERIFY2(keys.contains("Mouse\n  Right click on a bar"), qPrintable(keys));
        QVERIFY(keys.contains("Ctrl+Alt+F11") && keys.contains("term (app.t) over the work, or away"));
        QVERIFY(msg({"keys", "tsv"}).contains("Scratchpads\tCtrl+Alt+F11\t"));
        // The page reads "tsv", in the shell's language; a terminal's answer stays English.
        {
            auto back = qScopeGuard([this] { msg({"language", "system"}); });
            QCOMPARE(msg({"language", "de"}), QString("de"));
            const QString page = msg({"keys", "tsv"});
            QVERIFY2(page.contains("Alt+Leertaste\tSuche: Programme, Fenster") && page.contains("Maus\tRechtsklick auf eine Leiste\t"), qPrintable(page));
            for (const char *english : {"In a bar", "search: apps", "over the work", "a new window"})
                QVERIFY2(!page.contains(english), english);
            QVERIFY(msg({"keys"}).contains("Mouse\n  Right click on a bar"));
            // The presets' names and descriptions too.
            bool found = false;
            for (const QVariant &p : Shell().presets()) {
                const QVariantMap preset = p.toMap();
                if (preset.value("id").toString() == "wallpaper") {
                    found = true;
                    QCOMPARE(preset.value("name").toString(), QString("Aus dem Hintergrundbild"));
                    QVERIFY(preset.value("description").toString().startsWith("Liquid-Glas"));
                }
            }
            QVERIFY(found);
        }

        const QString missing = msg({"missing"});
        QVERIFY2(missing.contains("plugin broken.plugin not loaded:"), qPrintable(missing));
        QVERIFY(!missing.contains("not for "));
    }

    // At a page; the keys listed; a preset tried from it.
    void pages()
    {
        bool ok = false;
        QCOMPARE(msg({"welcome", "keys"}, &ok), QString("keys"));
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QCOMPARE(find(panel(), "tabs")->property("currentIndex").toInt(), 3);
        QVERIFY(panel()->property("keyCount").toInt() >= 4);
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            for (int page = 0; page < 5; ++page) {
                find(panel(), "tabs")->setProperty("currentIndex", page);
                QTest::qWait(400);
                m_host->panels()->window(m_id)->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + QString("/welcome-%1.png").arg(page));
            }
            find(panel(), "tabs")->setProperty("currentIndex", 3);
        }
        QVERIFY(panel()->property("missingText").toString().contains("broken.plugin"));

        msg({"welcome", "nope"}, &ok);
        QVERIFY(!ok);

        QCOMPARE(msg({"welcome"}), QString("look"));
        QTRY_VERIFY(panel() && find(panel(), "tabs")->property("currentIndex").toInt() == 0);
        QQuickItem *tryDock = nullptr;
        QTRY_VERIFY((tryDock = find(panel(), "try:dock")));
        QMetaObject::invokeMethod(tryDock, "clicked");
        Shell shell;
        QVERIFY(shell.trialActive());
        QVERIFY(find(panel(), "message")->property("text").toString().startsWith("On trial"));
        shell.revertTrial();
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // About: the version, the Qt it runs on under the LGPL-3.0 with that
    // version's source, the licence texts (from the source tree here).
    void about()
    {
        Shell shell;
        QCOMPARE(shell.qtVersion(), QString::fromLatin1(qVersion()));
        const QString minor = shell.qtVersion().section('.', 0, 1);
        QCOMPARE(shell.qtSourceUrl(), QString("https://download.qt.io/archive/qt/%1/%2/").arg(minor, shell.qtVersion()));

        bool ok = false;
        QCOMPARE(msg({"welcome", "about"}, &ok), QString("about"));
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QCOMPARE(find(panel(), "tabs")->property("currentIndex").toInt(), 4);
        const QString notice = find(panel(), "qtNotice")->property("text").toString();
        QVERIFY2(notice.contains("This program uses Qt " + shell.qtVersion() + " under the LGPL-3.0"), qPrintable(notice));
        QVERIFY(notice.contains(shell.qtSourceUrl()));
        QVERIFY(find(panel(), "version")->property("text").toString().contains(shell.version()));

        // The texts: LICENSE first, shown at once; another one on a click.
        QStringList names;
        for (const QVariant &entry : shell.licences())
            names.append(entry.toMap().value("name").toString());
        QVERIFY2(names.size() >= 2 && names.at(0) == "LICENSE" && names.at(1) == "LICENSING.md", qPrintable(names.join(',')));
        // The bundled fonts' licences too (assets/fonts here, bin/fonts installed).
        QVERIFY2(names.contains("Inter-LICENSE") && names.contains("SymbolsNerdFont-LICENSE"), qPrintable(names.join(',')));
        QTRY_VERIFY(find(panel(), "licenceText")->property("text").toString().contains("Mozilla Public License"));
        QQuickItem *licensing = find(panel(), "licence:LICENSING.md");
        QVERIFY(licensing);
        QMetaObject::invokeMethod(licensing, "clicked");
        QTRY_VERIFY(find(panel(), "licenceText")->property("text").toString().contains("LGPL"));

        // Nothing but those texts can be read through it.
        QVERIFY(shell.licenceText(path("policy.json")).isEmpty());
        QVERIFY(shell.licenceText(TEST_SOURCE "/README.md").isEmpty());

        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // Every licence can be chosen without scrolling to its button, in every
    // language (the buttons were cut off at half the page), and the text
    // below keeps some lines.
    void licencesAreInSight()
    {
        auto back = qScopeGuard([this] { msg({"language", "system"}); });
        for (const char *language : {"en", "pl", "de", "da", "ru"}) {
            bool ok = false;
            msg({"language", language}, &ok);
            QVERIFY2(ok, language);
            msg({"welcome", "about"}, &ok);
            QVERIFY(ok);
            QTRY_VERIFY(panel());
            QQuickItem *top = find(panel(), "aboutTopScroll");
            QQuickItem *view = find(panel(), "licenceScroll");
            QQuickItem *notice = find(panel(), "qtNotice");
            QVERIFY(top && view && notice);
            QTRY_COMPARE(find(panel(), "close")->property("text").toString() == "Close", qstrcmp(language, "en") == 0);
            // The page has its final size before anything is measured: at
            // first the text is as tall as the whole licence.
            QTRY_VERIFY2(view->height() < m_host->panels()->window(m_id)->height(),
                         qPrintable(QString("%1: the page never fits its window (%2)").arg(language).arg(view->height())));
            const QVariantList licences = Shell().licences();
            QVERIFY(!licences.isEmpty());
            for (const QVariant &entry : licences) {
                const QString name = entry.toMap().value("name").toString();
                QQuickItem *button = find(panel(), "licence:" + name);
                QVERIFY2(button, qPrintable(name));
                auto bottom = [&] { return button->mapToItem(top, QPointF(0, button->height())).y(); };
                // Laid out (below the notice) before it is measured.
                QTRY_VERIFY2(button->height() > 0 && bottom() - button->height() > notice->mapToItem(top, QPointF(0, notice->height())).y(),
                             qPrintable(name + " is not laid out"));
                QTRY_VERIFY2(bottom() <= top->height() + 0.5,
                             qPrintable(QString("%1: %2 ends at %3 of %4").arg(language, name).arg(bottom()).arg(top->height())));
            }
            QVERIFY2(view->height() >= 60, qPrintable(QString("%1: %2 left for the text").arg(language).arg(view->height())));
            QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
            QTRY_VERIFY(!panel());
        }
    }

    // Start: off until the user says so; the button asks, a second one
    // takes it back; what the user turned off in Windows' settings can only
    // be turned on there (the page opens - in the fake, it is only noted).
    void startAtSignIn()
    {
        qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
        bool ok = false;
        QCOMPARE(msg({"welcome", "start"}, &ok), QString("start"));
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QCOMPARE(find(panel(), "tabs")->property("currentIndex").toInt(), 1);
        Autostart *a = Autostart::instance();
        QCOMPARE(a->way(), QString("fake"));
        QTRY_COMPARE(a->state(), QString("disabled"));
        QTRY_VERIFY(find(panel(), "autostartState")->property("text").toString().contains("does not start on its own"));
        QQuickItem *on = find(panel(), "autostartOn");
        QVERIFY(on && on->isVisible());
        QVERIFY(!find(panel(), "autostartOff")->isVisible());

        QMetaObject::invokeMethod(on, "clicked");
        QTRY_COMPARE(a->state(), QString("enabled"));
        QTRY_VERIFY(find(panel(), "autostartState")->property("text").toString().contains("starts when you sign in"));
        QVERIFY(!on->isVisible());
        QQuickItem *off = find(panel(), "autostartOff");
        QVERIFY(off->isVisible());
        QCOMPARE(msg({"autostart"}), QString("enabled (fake)"));

        QMetaObject::invokeMethod(off, "clicked");
        QTRY_COMPARE(a->state(), QString("disabled"));
        QCOMPARE(qEnvironmentVariable("USHELLNT_AUTOSTART_FAKE"), QString("disabled"));

        // The user turned it off in Settings: no button turns it on, the
        // Startup page opens instead.
        qputenv("USHELLNT_AUTOSTART_FAKE", "disabled-by-user");
        a->refresh();
        QTRY_COMPARE(a->state(), QString("disabled-by-user"));
        a->request();
        QTRY_VERIFY(!a->busy());
        QCOMPARE(a->state(), QString("disabled-by-user"));
        QTRY_VERIFY(!on->isVisible() && !off->isVisible());
        QQuickItem *settings = find(panel(), "startupSettings");
        QVERIFY(settings && settings->isVisible());
        QMetaObject::invokeMethod(settings, "clicked");
        QCOMPARE(Shell::lastSettingsPage(), QString("ms-settings:startupapps"));

        // The policy's word stands.
        qputenv("USHELLNT_AUTOSTART_FAKE", "disabled-by-policy");
        a->refresh();
        QTRY_COMPARE(a->state(), QString("disabled-by-policy"));
        QVERIFY(find(panel(), "autostartState")->property("text").toString().contains("organisation"));
        QVERIFY(!find(panel(), "startupSettings")->isVisible());

        msg({"autostart", "nope"}, &ok);
        QVERIFY(!ok);
        qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
        a->refresh();
        QTRY_COMPARE(a->state(), QString("disabled"));
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // Where it came from, as the Microsoft Store tells it (the fake stands
    // in for StoreContext): a build of its own shows nothing at all; a
    // trial its days left, Rate and Buy (a purchase makes it the full
    // licence); a licence the Store calls inactive is said plainly and
    // limits nothing; a sideloaded package has nothing to rate or buy.
    // restricted() is false whatever the Store says.
    void storeLicence()
    {
        if (Shell().edition() == "github")
            QSKIP("the GitHub edition shows no Store lines (editionLines)");
        StoreLicence *s = StoreLicence::instance();
        auto set = [s](const QByteArray &fake) {
            if (fake.isEmpty())
                qunsetenv("USHELLNT_STORE_FAKE");
            else
                qputenv("USHELLNT_STORE_FAKE", fake);
            s->refresh();
        };
        bool ok = false;
        QCOMPARE(msg({"welcome", "about"}, &ok), QString("about"));
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QQuickItem *row = find(panel(), "storeRow");
        QVERIFY(row);
        QQuickItem *state = find(panel(), "storeState");
        QQuickItem *rate = find(panel(), "storeRate");
        QQuickItem *buy = find(panel(), "storeBuy");
        QVERIFY(state && rate && buy);

        // Not from the Store (tests are never packaged): nothing shown.
        set(QByteArray());
        QTRY_COMPARE(s->state(), QString("none"));
        QVERIFY(!row->isVisible());
        QCOMPARE(msg({"store"}), QString("not from the Microsoft Store (a build of its own)"));
        QVERIFY(!StoreLicence::restricted());
        set("none");
        QTRY_COMPARE(s->state(), QString("none"));
        QCOMPARE(s->way(), QString("fake"));
        QVERIFY(!row->isVisible());

        // A trial: the days left, updates waiting, Rate and Buy.
        set("{\"trial\": true, \"trialDays\": 12, \"storeId\": \"9NTEST000001\", \"updates\": 1}");
        QTRY_COMPARE(s->state(), QString("trial"));
        QCOMPARE(s->trialDays(), 12);
        QTRY_VERIFY(row->isVisible());
        QString text = state->property("text").toString();
        QVERIFY2(text.contains("From the Microsoft Store") && text.contains("12 day"), qPrintable(text));
        QVERIFY2(text.contains("Updates waiting"), qPrintable(text));
        QVERIFY(rate->isVisible());
        QVERIFY(buy->isVisible());
        QVERIFY(!StoreLicence::restricted());
        const QString line = msg({"store"});
        QVERIFY2(line.contains("trial (12 days left)") && line.contains("9NTEST000001") && line.contains("1 update"), qPrintable(line));
        QMetaObject::invokeMethod(rate, "clicked");
        QCOMPARE(StoreLicence::lastRequest(), QString("rate"));
        QMetaObject::invokeMethod(buy, "clicked");
        QCOMPARE(StoreLicence::lastRequest(), QString("buy 9NTEST000001"));
        QTRY_COMPARE(s->state(), QString("full"));
        QTRY_VERIFY(!buy->isVisible());
        QVERIFY(rate->isVisible());
        QTRY_VERIFY(state->property("text").toString().startsWith("From the Microsoft Store."));

        // A trial with no end: no number of days.
        set("{\"trial\": true, \"storeId\": \"9NTEST000001\"}");
        QTRY_COMPARE(s->state(), QString("trial"));
        QCOMPARE(s->trialDays(), -1);
        QTRY_VERIFY(state->property("text").toString().contains("a trial"));

        // Not active: said plainly, nothing limited, nothing to buy.
        set("{\"active\": false, \"storeId\": \"9NTEST000001\"}");
        QTRY_COMPARE(s->state(), QString("inactive"));
        QTRY_VERIFY(state->property("text").toString().contains("Licence not active"));
        QVERIFY(state->property("text").toString().contains("works as before"));
        QVERIFY(!buy->isVisible());
        QVERIFY(rate->isVisible());
        QVERIFY(!StoreLicence::restricted());
        QVERIFY(msg({"store"}).contains("nothing is limited"));

        // Sideloaded (Developer Mode): no Store licence, no buttons.
        set("{\"sideloaded\": true}");
        QTRY_COMPARE(s->state(), QString("sideloaded"));
        QTRY_VERIFY(state->property("text").toString().contains("outside the Microsoft Store"));
        QVERIFY(!rate->isVisible());
        QVERIFY(!buy->isVisible());

        msg({"store", "nope"}, &ok);
        QVERIFY(!ok);
        QCOMPARE(msg({"store", "refresh"}, &ok).left(5), QString("asked"));
        QVERIFY(ok);

        set(QByteArray());
        QTRY_COMPARE(s->state(), QString("none"));
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // What a plugin asked for that only the user can give: in `msg
    // missing` and as rows with their Settings page; what is allowed is not
    // listed; the notifications listener needs the Store package (no page
    // to send the user to); an address the net gate refused is named.
    void permissionsInMissing()
    {
        qputenv("USHELLNT_PERMISSIONS_FAKE", "microphone=off-desktop-apps,camera=allowed,notifications=store-only");
        Shell shell;
        bool found = false;
        for (const QVariant &v : shell.permissionNeeds()) {
            const QVariantMap n = v.toMap();
            if (n.value("kind") == "camera") {
                found = true;
                QVERIFY(n.value("ok").toBool());
                QCOMPARE(n.value("plugins").toStringList(), QStringList{"test.ask"});
            }
        }
        QVERIFY(found);

        const QString missing = msg({"missing"});
        QVERIFY2(missing.contains("permission: the microphone for test.ask is off for desktop apps (Settings: ms-settings:privacy-microphone)"),
                 qPrintable(missing));
        // test.ask and the official ushellnt.notifications ask for it.
        QString notes;
        for (const QString &line : missing.split('\n'))
            if (line.startsWith("permission: reading Windows' notifications for "))
                notes = line;
        QVERIFY2(notes.contains("test.ask") && notes.endsWith("is only in the Store version"), qPrintable(missing));
        QVERIFY(!notes.contains("(Settings"));
        QVERIFY(!missing.contains("the camera"));

        bool ok = false;
        QCOMPARE(msg({"welcome", "missing"}, &ok), QString("missing"));
        QTRY_VERIFY(panel());
        QCOMPARE(find(panel(), "tabs")->property("currentIndex").toInt(), 2);
        QQuickItem *mic = nullptr;
        QTRY_VERIFY((mic = find(panel(), "need:microphone")));
        QVERIFY(find(mic, "needText")->property("text").toString().contains("off for desktop apps"));
        QVERIFY(!find(panel(), "need:camera"));
        // The rows are not repeated in the text below them.
        QVERIFY(!panel()->property("missingText").toString().contains("permission: "));
        QVERIFY(panel()->property("missingText").toString().contains("broken.plugin"));

        QQuickItem *open = find(mic, "openSettings");
        QVERIFY(open && open->isVisible());
        QMetaObject::invokeMethod(open, "clicked");
        QCOMPARE(Shell::lastSettingsPage(), QString("ms-settings:privacy-microphone"));
        QQuickItem *notesRow = find(panel(), "need:notifications");
        QVERIFY(notesRow);
        QVERIFY(!find(notesRow, "openSettings")->isVisible());

        // Only the shell's own Settings pages open.
        QVERIFY(!shell.openSettingsPage("ms-settings:network-proxy"));
        QVERIFY(!shell.openSettingsPage("https://example.com/"));
        QCOMPARE(Shell::lastSettingsPage(), QString("ms-settings:privacy-microphone"));

        // An address no plugin names: refused by the net gate, then named.
        QNetworkReply *reply = qmlEngine(panel())->networkAccessManager()->get(QNetworkRequest(QUrl("https://nowhere.example.org/x")));
        QTRY_VERIFY(reply->isFinished());
        QVERIFY(reply->error() != QNetworkReply::NoError);
        reply->deleteLater();
        QVERIFY(msg({"missing"}).contains("network: nowhere.example.org was refused"));
        QMetaObject::invokeMethod(panel(), "refresh");
        QQuickItem *net = nullptr;
        QTRY_VERIFY((net = find(panel(), "need:network:nowhere.example.org")));
        QVERIFY(!find(net, "openSettings")->isVisible());

        // Everything allowed: nothing to ask for.
        qputenv("USHELLNT_PERMISSIONS_FAKE", "notifications=allowed");
        const QString after = msg({"missing"});
        QVERIFY2(!after.contains("permission: "), qPrintable(after));
        qunsetenv("USHELLNT_PERMISSIONS_FAKE");
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // The first run leaves the desktop as it is: the welcome is an
    // ordinary window (not over the whole screen), the bars are there with
    // it and after it, Windows' taskbar is not replaced by default; the
    // keyboard starts on the page's tab, Ctrl+Tab / Ctrl+Shift+Tab /
    // Ctrl+PageUp go from page to page (round), Esc closes it.
    void closingLeavesTheShellAndKeys()
    {
        QVERIFY(!Shell().replacesTaskbar());
        bool ok = false;
        QCOMPARE(msg({"welcome"}, &ok), QString("look"));
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QQuickView *w = m_host->panels()->window(m_id);
        QVERIFY(w);
        QVERIFY(!m_host->surfaces().isEmpty());
        for (Surface *s : m_host->surfaces())
            QVERIFY(s->isVisible());
        QVERIFY(w->screen());
        QVERIFY2(w->width() < w->screen()->geometry().width() || w->height() < w->screen()->geometry().height(),
                 "the welcome covers the whole screen");
        QVERIFY(w->windowState() != Qt::WindowFullScreen);

        w->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(w));
        QQuickItem *tabs = find(panel(), "tabs");
        QVERIFY(tabs);
        QTRY_VERIFY(w->activeFocusItem());
        QCOMPARE(w->activeFocusItem()->property("text").toString(), QString("Look"));

        QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
        QTRY_COMPARE(tabs->property("currentIndex").toInt(), 1);
        QCOMPARE(w->activeFocusItem()->property("text").toString(), QString("Start"));
        QTest::keyClick(w, Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(tabs->property("currentIndex").toInt(), 0);
        QTest::keyClick(w, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(tabs->property("currentIndex").toInt(), 4); // round to About
        QTest::keyClick(w, Qt::Key_PageDown, Qt::ControlModifier);
        QTRY_COMPARE(tabs->property("currentIndex").toInt(), 0);

        // A preset's "Try it" says which look it tries.
        QQuickItem *tryIt = nullptr;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *in) {
            if (!tryIt && in->objectName().startsWith("try:"))
                tryIt = in;
            for (QQuickItem *c : in->childItems())
                walk(c);
        };
        walk(panel());
        QVERIFY(tryIt);
        // Accessible.name is an attached property: read through QAccessible
        // (no interface where accessibility is not there at all).
        if (QAccessibleInterface *a = QAccessible::queryAccessibleInterface(tryIt))
            QVERIFY2(a->text(QAccessible::Name).startsWith("Try ") && a->text(QAccessible::Name) != "Try it",
                     qPrintable(a->text(QAccessible::Name)));

        QTest::keyClick(w, Qt::Key_Escape);
        QTRY_VERIFY(!panel());
        // The shell goes on: bars there, the layout editable, the taskbar as it was.
        QVERIFY(!m_host->surfaces().isEmpty());
        for (Surface *s : m_host->surfaces())
            QVERIFY(s->isVisible());
        QVERIFY(!Shell().replacesTaskbar());
    }

    // Next to Windows' taskbar or instead of it, on the Start page: next to
    // it until the user says otherwise; hiding it is on trial (Back puts it
    // back), showing it again is at once with no trial. Hermetic: the
    // taskbar's dry run stands in for Explorer.
    void taskbarChoice()
    {
        if (Shell().platform() != "windows")
            QSKIP("Windows' taskbar: Windows only");
        bool ok = false;
        QCOMPARE(msg({"welcome", "start"}, &ok), QString("start"));
        QTRY_VERIFY(panel());
        QQuickItem *state = find(panel(), "taskbarState");
        QQuickItem *hide = find(panel(), "replaceTaskbar");
        QQuickItem *show = find(panel(), "keepTaskbar");
        QVERIFY(state && hide && show);
        QVERIFY(state->property("text").toString().contains("next to it"));
        QVERIFY(hide->isVisible());
        QVERIFY(!show->isVisible());

        // Hidden on trial; Back gives it back.
        QMetaObject::invokeMethod(hide, "clicked");
        QTRY_VERIFY(Shell().replacesTaskbar());
        QVERIFY(Trial::instance() && Trial::instance()->active());
        QTRY_VERIFY(state->property("text").toString().contains("take its place"));
        QVERIFY(find(panel(), "message")->property("text").toString().contains("On trial"));
        Trial::instance()->revert();
        QTRY_VERIFY(!Shell().replacesTaskbar());
        QTRY_VERIFY(hide->isVisible());
        // The trial is over: its line goes with it.
        QTRY_COMPARE(find(panel(), "message")->property("text").toString(), QString());

        // Kept; then shown again at once, no trial.
        QMetaObject::invokeMethod(hide, "clicked");
        QTRY_VERIFY(Shell().replacesTaskbar());
        QTRY_VERIFY(find(panel(), "message")->property("text").toString().contains("On trial"));
        Trial::instance()->keep();
        QVERIFY(!Trial::instance()->active());
        QTRY_VERIFY(show->isVisible());
        QTRY_COMPARE(find(panel(), "message")->property("text").toString(), QString());
        QMetaObject::invokeMethod(show, "clicked");
        QTRY_VERIFY(!Shell().replacesTaskbar());
        QVERIFY(!Trial::instance()->active());
        QCOMPARE(Shell().setReplacesTaskbar(false), QString()); // already so
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // Offline (no network, no Store account) the Store may not answer: the
    // shell does not wait for it - after the timeout the licence is
    // "unavailable", commands answer meanwhile, and the answer that comes
    // later is taken.
    void storeOffline()
    {
        StoreLicence *s = StoreLicence::instance();
        qputenv("USHELLNT_STORE_TIMEOUT_MS", "300");
        qputenv("USHELLNT_STORE_FAKE", "{\"trial\": true, \"storeId\": \"9NTEST000001\", \"answerMs\": 4000}");
        auto back = qScopeGuard([s] {
            qunsetenv("USHELLNT_STORE_TIMEOUT_MS");
            qunsetenv("USHELLNT_STORE_FAKE");
            s->refresh();
        });
        s->refresh();
        QVERIFY(s->busy());
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), QString("unavailable"), TestTime::ms(3000));
        QVERIFY(!s->busy());
        QVERIFY2(msg({"store"}).contains("could not be asked"), qPrintable(msg({"store"})));
        // Nothing waited: the shell answers.
        bool ok = false;
        QVERIFY(!msg({"keys"}, &ok).isEmpty());
        QVERIFY(ok);
        // The late answer still counts.
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), QString("trial"), TestTime::ms(10000));
        QTRY_VERIFY(!s->busy());
    }

    // The GitHub edition says it is that and shows no Store lines (no
    // Rate, no Buy) even if a Store licence were there; the Store's
    // edition shows them and not the GitHub line.
    void editionLines()
    {
        StoreLicence *s = StoreLicence::instance();
        qputenv("USHELLNT_STORE_FAKE", "{\"trial\": true, \"trialDays\": 3, \"storeId\": \"9NTEST000001\"}");
        auto back = qScopeGuard([s] {
            qunsetenv("USHELLNT_STORE_FAKE");
            s->refresh();
        });
        s->refresh();
        QTRY_COMPARE(s->state(), QString("trial"));
        bool ok = false;
        QCOMPARE(msg({"welcome", "about"}, &ok), QString("about"));
        QTRY_VERIFY(panel());
        QQuickItem *row = find(panel(), "storeRow");
        QQuickItem *edition = find(panel(), "editionLine");
        QVERIFY(row && edition);
        if (Shell().edition() == "github") {
            QVERIFY(edition->isVisible());
            QVERIFY(!row->isVisible());
            QVERIFY(!find(panel(), "storeBuy")->isVisible());
        } else {
            QCOMPARE(Shell().edition(), QString("store"));
            QVERIFY(!edition->isVisible());
            QTRY_VERIFY(row->isVisible());
            QVERIFY(find(panel(), "storeBuy")->isVisible());
        }
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    // At twice the text size in a small room: the welcome stays in the
    // room, the Start page scrolls, and the capped parts of What is missing
    // and About end inside the window.
    void fitsAtTwiceTheTextSize()
    {
        const QRect room(0, 0, 1093, 574);
        Panels::setFreeAreaOverride(room);
        Theme::SystemPrefs prefs = Theme::instance()->systemPrefs();
        const Theme::SystemPrefs before = prefs;
        auto back = qScopeGuard([before] {
            Panels::setFreeAreaOverride(QRect());
            Theme::instance()->setSystemPrefs(before);
        });
        prefs.textScale = 2.0;
        Theme::instance()->setSystemPrefs(prefs);
        QTRY_COMPARE(Theme::instance()->textScale(), 2.0);

        bool ok = false;
        msg({"welcome", "start"}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY(panel());
        QQuickView *w = m_host->panels()->window(m_id);
        QTRY_VERIFY2(room.contains(w->geometry()), "the welcome is not inside the room");
        QQuickItem *start = find(panel(), "startScroll");
        QVERIFY(start);
        auto *flick = start->property("contentItem").value<QQuickItem *>();
        QVERIFY(flick);
        QTRY_VERIFY2(flick->property("contentHeight").toReal() > flick->height() + 1,
                     "at twice the text size in a small room the Start page does not scroll");

        for (const char *page : {"missing", "about"}) {
            msg({"welcome", page}, &ok);
            QVERIFY(ok);
            QTRY_VERIFY(panel());
            w = m_host->panels()->window(m_id);
            const char *part = QByteArray(page) == "missing" ? "needsScroll" : "aboutTopScroll";
            QQuickItem *area = find(panel(), part);
            QVERIFY2(area, part);
            if (!area->isVisible())
                continue; // nothing asked for: no rows
            const QPointF bottom = area->mapToItem(w->contentItem(), QPointF(0, area->height()));
            QVERIFY2(bottom.y() <= w->height() + 1, qPrintable(QString("%1 runs past the window").arg(part)));
        }
        QMetaObject::invokeMethod(find(panel(), "close"), "clicked");
        QTRY_VERIFY(!panel());
    }

    void notInKiosk()
    {
        bool ok = false;
        msg({"kiosk", "on", "1234", "app.k"}, &ok);
        QVERIFY(ok);
        msg({"welcome"}, &ok);
        QVERIFY(!ok);
        msg({"kiosk", "off", "1234"});
    }

private:
    static QByteArray read(const QString &file)
    {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
};

QTEST_MAIN(TestWelcome)
#include "tst_welcome.moc"
