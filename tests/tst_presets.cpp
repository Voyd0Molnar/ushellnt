// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Presets made of parts and safe apply on a running shell: a part of a
// preset on trial, kept or back; where each setting comes from; the look
// changing live; the gallery panel.

#include "host.h"
#include "layouteditor.h"
#include "panels.h"
#include "presets.h"
#include "presetshare.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"
#include "trial.h"

#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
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

class TestPresets : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QJsonObject layout() const { return LayoutEditor::instance()->json(); }
    QString dockStyle() const
    {
        return layout()["surfaces"].toArray().at(0).toObject()["settings"].toObject()["style"].toString();
    }
    QVariantMap source(const QString &key)
    {
        for (const QVariant &v : Presets::provenance(layout()))
            if (v.toMap()["key"].toString() == key)
                return v.toMap();
        return {};
    }
    Shell *shell() const
    {
        return m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
    }
    QString presetsDir() const { return m_dir.filePath("config/ushellnt/presets"); }
    void writeJson(const QString &path, const QByteArray &json)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(json);
    }
    // A preset file to share: the bars around the clock, a script and the
    // weather, a look; and what must not leave this computer in it.
    static QJsonObject shareable(const QJsonValue &widgets, const QJsonObject &look)
    {
        return {{"uShellNT", "preset"}, {"version", 1}, {"name", "Odd one"},
                {"preset", QJsonObject{{"name", "Odd one"},
                                       {"parts", QJsonObject{{"bars", QJsonObject{{"surfaces", QJsonArray{QJsonObject{
                                                                {"plugin", "ushellnt.dock"},
                                                                {"sl" "ots", QJsonObject{{"end", widgets}}}}}}}},
                                                             {"look", look}}}}}};
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *f = find(c, name))
                return f;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit()); // no user presets
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit()); // Windows too
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": "
                "{ \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTest::qWait(200);
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    void builtIns()
    {
        QStringList ids;
        for (const QVariant &v : Presets::list())
            ids << v.toMap()["id"].toString();
        for (const char *id : {"dock", "taskbar", "menubar-dock", "islands", "gloss", "nord-night", "wallpaper",
                               "deckle", "jig", "tallow", "nacre"})
            QVERIFY2(ids.contains(id), id);
        // Every built-in look names an installed theme plugin.
        for (const QVariant &v : Presets::list()) {
            const QString theme = Presets::find(v.toMap()["id"].toString())["parts"].toObject()["look"].toObject()["theme"].toString();
            if (!theme.isEmpty())
                QVERIFY2(m_host->registry().find(theme) && m_host->registry().find(theme)->kind == "theme", qPrintable(theme));
        }
        // Every built-in bar layout names only installed surface and widget plugins.
        for (const QVariant &v : Presets::list()) {
            const QJsonObject bars = Presets::find(v.toMap()["id"].toString())["parts"].toObject()["bars"].toObject();
            for (const QJsonValue &s : bars["surfaces"].toArray()) {
                QVERIFY(m_host->registry().find(s.toObject()["plugin"].toString()));
                const QJsonObject slotsJson = s.toObject()["sl" "ots"].toObject();
                for (const QJsonValue &list : slotsJson)
                    for (const QJsonValue &w : list.toArray())
                        QVERIFY2(m_host->registry().find(w.toObject()["plugin"].toString()), qPrintable(w.toObject()["plugin"].toString()));
            }
        }
        const QJsonObject values = Presets::valuesFor("gloss", {}, layout());
        QCOMPARE(values["theme"].toString(), QString("ushellnt.theme.gloss"));
        QVERIFY(values["colors"].isNull()); // left out: back to the default
        QVERIFY(!values.contains("surfaces")); // a look-only preset
        QCOMPARE(values["presets"].toObject()["look"].toString(), QString("gloss"));
        QVERIFY(Presets::valuesFor("gloss", {"bars"}, layout()).isEmpty()); // it has no bars
    }

    // The bars of one preset on trial, then back.
    void barsOnTrialAndBack()
    {
        QCOMPARE(dockStyle(), QString());
        const QString answer = msg({"preset", "taskbar", "bars"});
        QVERIFY2(answer.startsWith("trying"), qPrintable(answer));
        QVERIFY(Trial::instance()->active());
        QCOMPARE(Trial::instance()->secondsLeft(), 15);
        QCOMPARE(dockStyle(), QString("bar"));
        QTRY_COMPARE(m_host->surfaces().size(), 2);
        QCOMPARE(source("surfaces")["preset"].toString(), QString("taskbar"));
        QVERIFY(!source("surfaces")["changed"].toBool());

        QCOMPARE(msg({"preset", "back"}), QString("back"));
        QVERIFY(!Trial::instance()->active());
        QCOMPARE(dockStyle(), QString());
        QVERIFY(!layout().contains("presets"));
        bool ok = true;
        msg({"preset", "back"}, &ok);
        QVERIFY(!ok); // nothing on trial
    }

    // A look kept: the theme changes at once and stays; a change by the
    // user shows as such and can be put back.
    void lookKeptAndProvenance()
    {
        msg({"preset", "gloss"});
        QTRY_COMPARE(Theme::instance()->id(), QString("ushellnt.theme.gloss")); // the edit is applied right after
        QCOMPARE(msg({"preset", "keep"}), QString("keep"));
        QVERIFY(!Trial::instance()->active());
        QCOMPARE(Theme::instance()->id(), QString("ushellnt.theme.gloss"));
        QCOMPARE(source("theme")["presetName"].toString(), QString("Gloss"));
        QVERIFY(!source("theme")["changed"].toBool());

        LayoutEditor::instance()->setValue("glassTint", 0.9); // the user's own change
        QVERIFY(source("glassTint")["changed"].toBool());
        QVERIFY(Presets::reset("glassTint"));
        QVERIFY(!source("glassTint")["changed"].toBool());
        QCOMPARE(layout()["glassTint"].toDouble(), 0.5);
    }

    // Without an answer it goes back by itself; a new trial keeps the old one.
    void timeRunsOut()
    {
        int backs = 0;
        Trial::instance()->start("test", [&] { ++backs; }, 2);
        QTRY_VERIFY_WITH_TIMEOUT(!Trial::instance()->active(), TestTime::ms(4000));
        QCOMPARE(backs, 1);

        Trial::instance()->start("first", [&] { ++backs; }, 30);
        Trial::instance()->start("second", [&] { ++backs; }, 30);
        Trial::instance()->revert();
        QCOMPARE(backs, 2); // only the second went back

        // The same key again is the same trial: the first Back stays.
        int first = 0, second = 0;
        Trial::instance()->start("moved", [&] { ++first; }, 30, "bar:0");
        Trial::instance()->start("moved again", [&] { ++second; }, 30, "bar:0");
        QCOMPARE(Trial::instance()->description(), QString("moved again"));
        QCOMPARE(Trial::instance()->secondsLeft(), 30);
        Trial::instance()->revert();
        QCOMPARE(first, 1);
        QCOMPARE(second, 0);
    }

    // A whole look on trial, the time runs out: it goes back - but what the
    // user changed meanwhile (here the tint the look had set) stays.
    void timeRunsOutTheUsersChangeStays()
    {
        const QJsonValue theme = layout()["theme"];
        const QJsonValue colors = layout()["colors"];
        const QJsonValue tint = layout()["glassTint"];
        QVERIFY(Presets::apply("nord-night", {"look"}, true));
        QVERIFY(Trial::instance()->active());
        QVERIFY(layout()["theme"] != theme || layout()["colors"] != colors);
        LayoutEditor::instance()->setValue("glassTint", 0.8); // the user's own, meanwhile
        QTRY_VERIFY_WITH_TIMEOUT(!Trial::instance()->active(), TestTime::ms(17000));
        QVERIFY(layout()["theme"] == theme);
        QVERIFY(layout()["colors"] == colors);
        QCOMPARE(layout()["glassTint"].toDouble(), 0.8); // not taken back
        LayoutEditor::instance()->setValue("glassTint", tint);
    }

    // The bar asking shows on the screen under the pointer and answers the
    // keyboard: Esc goes back, Enter keeps.
    void keysAndThePointersScreen()
    {
        QScreen *right = QGuiApplication::screens().last();
        QCursor::setPos(right->geometry().center());
        const QJsonValue theme = layout()["theme"];

        QVERIFY(Presets::apply("nord-night", {"look"}, true));
        QQuickView *bar = Trial::instance()->window();
        QVERIFY(bar);
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(bar->screen(), right);
        QVERIFY(Trial::instance()->takesKeys());
        QVERIFY(!(bar->flags() & Qt::WindowDoesNotAcceptFocus));
        QTRY_VERIFY(bar->isActive());
        QTest::keyClick(bar, Qt::Key_Escape);
        QVERIFY(!Trial::instance()->active());
        QVERIFY(layout()["theme"] == theme);
        QTRY_VERIFY(!bar->isVisible());

        QVERIFY(Presets::apply("nord-night", {"look"}, true));
        QTRY_VERIFY(bar->isActive());
        QTest::keyClick(bar, Qt::Key_Return);
        QVERIFY(!Trial::instance()->active());
        QVERIFY(layout()["theme"] != theme); // kept
        QVERIFY(Presets::apply("gloss", {"look"}, false)); // as it was for the tests after
    }

    // Over a full-screen app (a game, a presentation) the bar still shows,
    // but never takes the keyboard from it.
    void fullscreenAppKeepsItsKeys()
    {
        QScreen *left = QGuiApplication::screens().first();
        QCursor::setPos(left->geometry().center());
        Surface *there = nullptr;
        for (Surface *s : m_host->surfaces())
            if (s->screen() == left)
                there = s;
        QVERIFY(there);
        QObject *appBar = nullptr;
        for (QObject *c : there->children())
            if (qstrcmp(c->metaObject()->className(), "AppBar") == 0)
                appBar = c;
        QVERIFY(appBar);
        QVERIFY(QMetaObject::invokeMethod(appBar, "fullscreenChanged", Qt::DirectConnection, Q_ARG(bool, true)));
        QVERIFY(there->fullscreenApp());

        int backs = 0;
        Trial::instance()->start("over a game", [&] { ++backs; }, 30);
        QQuickView *bar = Trial::instance()->window();
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(bar->screen(), left);
        QVERIFY(!Trial::instance()->takesKeys());
        QVERIFY(bar->flags() & Qt::WindowDoesNotAcceptFocus);
        Trial::instance()->revert();
        QCOMPARE(backs, 1);

        QVERIFY(QMetaObject::invokeMethod(appBar, "fullscreenChanged", Qt::DirectConnection, Q_ARG(bool, false)));
        QVERIFY(!there->fullscreenApp());
    }

    // What a thumbnail draws: the preset's bars, or the current ones for a
    // look-only preset; its look's colours (theme, then scheme).
    void previews()
    {
        Shell *shell = m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        const QVariantMap dock = shell->presetPreview("dock");
        const QVariantList dockBars = dock["bars"].toList();
        QCOMPARE(dockBars.size(), 1);
        QCOMPARE(dockBars[0].toMap()["shape"].toString(), QString("dock"));
        QCOMPARE(dockBars[0].toMap()["center"].toInt(), 1);
        QCOMPARE(dockBars[0].toMap()["end"].toInt(), 6);

        const QVariantList two = shell->presetPreview("menubar-dock")["bars"].toList();
        QCOMPARE(two.size(), 2);
        QCOMPARE(two[0].toMap()["shape"].toString(), QString("menubar"));
        QCOMPARE(two[0].toMap()["edge"].toString(), QString("top"));
        QCOMPARE(shell->presetPreview("islands")["bars"].toList()[0].toMap()["shape"].toString(), QString("islands"));

        // A look-only preset shows the bars on screen now.
        QCOMPARE(shell->presetPreview("gloss")["bars"].toList().size(), layout()["surfaces"].toArray().size());
        // Nord's accent over Liquid's.
        bool dark = Theme::instance()->dark();
        QFile nord(":/qt/qml/UShellNT/Theme/colors/nord.json");
        QVERIFY(nord.open(QIODevice::ReadOnly));
        const QVariantMap scheme = Theme::schemeColors(QJsonDocument::fromJson(nord.readAll()).object(), &dark);
        QCOMPARE(shell->presetPreview("nord-night")["accent"].toString(), scheme["accent"].toString());
        QVERIFY(shell->presetPreview("no-such")["bars"].toList().size() >= 1); // nothing: the current bars
    }

    void unknownOnes()
    {
        bool ok = true;
        msg({"preset", "no-such"}, &ok);
        QVERIFY(!ok);
        msg({"preset", "gloss", "bars"}, &ok);
        QVERIFY(!ok);
        QVERIFY(msg({"preset"}).contains("taskbar (bars): Taskbar"));
    }

    // The gallery lists every preset; "Use all" there starts a trial.
    void galleryPanel()
    {
        QVERIFY(Panels::instance()->open("ushellnt.panel.presets"));
        QQuickWindow *panel = nullptr;
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && find(q->contentItem(), "preset:islands"))
                panel = q;
        QTRY_VERIFY(panel);
        QQuickItem *use = find(panel->contentItem(), "use:islands");
        QVERIFY(use);
        QMetaObject::invokeMethod(use, "clicked");
        QTRY_COMPARE(dockStyle(), QString("islands"));
        QVERIFY(Trial::instance()->active());
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) { // pictures to look at
            QTest::qWait(300);
            const QString dir = qEnvironmentVariable("USHELLNT_TEST_SHOTS");
            panel->grabWindow().save(dir + "/presets-panel.png");
            for (QWindow *w : QGuiApplication::topLevelWindows())
                if (auto *q = qobject_cast<QQuickWindow *>(w); q && q->isVisible() && find(q->contentItem(), "trialBar"))
                    q->grabWindow().save(dir + "/trial-bar.png");
        }
        Trial::instance()->revert();
        QCOMPARE(dockStyle(), QString());
        QTRY_VERIFY(find(panel->contentItem(), "source:theme")); // the look from Gloss is listed
    }

    // A preset shared as one file and taken in again: its picture goes
    // along, what stays on this computer does not (a command, a calendar's
    // secret address, a key, a path), and the import is a preset of the
    // user's - not applied.
    void shareRoundTrip()
    {
        writeJson(presetsDir() + "/mine.json", "{\n"
            "            \"name\": \"Mine\",\n"
            "            \"description\": \"Mine to share.\",\n"
            "            \"parts\": {\n"
            "                \"bars\": { \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\",\n"
            "                    \"sl" "ots" "\": { \"end\": [\n"
                        "                        { \"plugin\": \"ushellnt.widget.script\", \"settings\": { \"command\": \"calc.exe\", \"interval\": 5 } },\n"
                        "                        { \"plugin\": \"ushellnt.widget.clock\", \"settings\": { \"weekNumbers\": true,\n"
                        "                          \"calendars\": \"https://calendar.google.com/calendar/ical/me/private-abc/basic.ics\" } },\n"
                        "                        { \"plugin\": \"ushellnt.widget.weather\", \"settings\": { \"apiKey\": \"s3cret\" } } ] } } ] },\n"
                        "                \"look\": { \"theme\": \"ushellnt.theme.gloss\", \"glassTint\": 0.4,\n"
                        "                          \"terminal\": \"C:\\\\Users\\\\me\\\\night.colorscheme\" }\n"
                        "            }\n"
                        "        }");
        Shell *s = shell();

        // The picture: the bars on the main screen, in the state folder.
        const QString picture = s->presetPicture();
        QVERIFY(!picture.isEmpty());
        QVERIFY(PresetShare::isOwnPicture(QUrl(picture).toLocalFile()));
        QVERIFY(!QImage(QUrl(picture).toLocalFile()).isNull());
        // A file the shell did not make is never put in.
        const QString file = m_dir.filePath("Mine.ushellpreset");
        QVERIFY(!s->exportPreset("mine", QUrl::fromLocalFile(file), QUrl::fromLocalFile(m_dir.filePath("layout.json")), "")["error"].toString().isEmpty());

        const QVariantMap out = s->exportPreset("mine", QUrl::fromLocalFile(file), QUrl(picture), "Tester");
        QVERIFY2(out["error"].toString().isEmpty(), qPrintable(out["error"].toString()));
        const QString leftOut = out["leftOut"].toStringList().join("\n");
        for (const char *what : {"ushellnt.widget.script: command", "ushellnt.widget.clock: calendars", "ushellnt.widget.weather: apiKey", "terminal"})
            QVERIFY2(leftOut.contains(what), qPrintable(leftOut));

        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        for (const char *secret : {"calc.exe", "private-abc", "s3cret", "night.colorscheme"})
            QVERIFY2(!text.contains(secret), secret);
        const QJsonObject bundle = QJsonDocument::fromJson(text).object();
        QCOMPARE(bundle["uShellNT"].toString(), QString("preset"));
        QCOMPARE(bundle["version"].toInt(), 1);
        QCOMPARE(bundle["author"].toString(), QString("Tester"));
        const QStringList needs = bundle["needs"].toVariant().toStringList();
        for (const char *plugin : {"ushellnt.dock", "ushellnt.widget.script", "ushellnt.widget.clock", "ushellnt.theme.gloss"})
            QVERIFY2(needs.contains(plugin), plugin);
        QVERIFY(QByteArray::fromBase64(bundle["picture"].toString().toLatin1()).startsWith("\x89PNG"));

        // In again: "Mine" is taken by another file, so "mine-2"; the same
        // file twice is the same preset.
        const QVariantMap in = s->importPreset(QUrl::fromLocalFile(file));
        QVERIFY2(in["error"].toString().isEmpty(), qPrintable(in["error"].toString()));
        QCOMPARE(in["id"].toString(), QString("mine-2"));
        QCOMPARE(in["name"].toString(), QString("Mine"));
        QVERIFY(in["missing"].toStringList().isEmpty());
        QCOMPARE(s->importPreset(QUrl::fromLocalFile(file))["id"].toString(), QString("mine-2"));
        QVERIFY(!QFile::exists(presetsDir() + "/mine-3.json"));

        const QJsonObject saved = Presets::find("mine-2");
        QCOMPARE(saved["author"].toString(), QString("Tester"));
        QVERIFY(saved["description"].toString().contains("By Tester."));
        const QJsonObject look = saved["parts"].toObject()["look"].toObject();
        QCOMPARE(look["glassTint"].toDouble(), 0.4);
        QVERIFY(!look.contains("terminal"));
        const QJsonObject script = saved["parts"].toObject()["bars"].toObject()["surfaces"].toArray()[0].toObject()["sl" "ots"]
                                       .toObject()["end"].toArray()[0].toObject();
        QCOMPARE(script["settings"].toObject()["interval"].toInt(), 5);
        QVERIFY(!script["settings"].toObject().contains("command"));
        QVariantMap listed;
        for (const QVariant &v : Presets::list())
            if (v.toMap()["id"].toString() == "mine-2")
                listed = v.toMap();
        QCOMPARE(listed["author"].toString(), QString("Tester"));
        QVERIFY(listed["picture"].toString().endsWith("/mine-2.png"));
        QVERIFY(!QImage(QUrl(listed["picture"].toString()).toLocalFile()).isNull());
        QVERIFY(!layout()["presets"].toObject().toVariantMap().values().contains(QVariant(QStringLiteral("mine-2")))); // not applied
    }

    // Files that are not a preset to take in are refused before anything
    // is written; plugins a good one needs and does not find are named.
    void shareRefusesBadFiles()
    {
        Shell *s = shell();
        const QStringList before = QDir(presetsDir()).entryList(QDir::Files);
        auto refused = [&](const QString &name, const QByteArray &json) {
            const QString path = m_dir.filePath(name);
            writeJson(path, json);
            const QString error = s->importPreset(QUrl::fromLocalFile(path))["error"].toString();
            if (error.isEmpty())
                qWarning() << name << "was taken in";
            return !error.isEmpty();
        };
        const QJsonObject look{{"theme", "ushellnt.theme.gloss"}};
        const QJsonArray clock{QJsonObject{{"plugin", "ushellnt.widget.clock"}}};
        auto with = [&](const QString &key, const QJsonValue &value) {
            QJsonObject o = shareable(clock, look);
            o.insert(key, value);
            return QJsonDocument(o).toJson();
        };

        QVERIFY(refused("not-json.ushellpreset", "{ this is not json"));
        QVERIFY(refused("layout.ushellpreset", "{ \"uShellNT\": \"layout\", \"version\": 1, \"layout\": {} }"));
        QVERIFY(refused("newer.ushellpreset", with("version", 2)));
        QVERIFY(refused("unknown-key.ushellpreset", with("run", "calc.exe")));
        QVERIFY(refused("no-name.ushellpreset", with("name", "")));
        QVERIFY(refused("not-png.ushellpreset", with("picture", QString::fromLatin1(QByteArray("hello").toBase64()))));
        QVERIFY(refused("odd-scheme.ushellpreset", with("colors", QJsonObject{{"../evil", QJsonObject{}}})));
        {
            QJsonObject o = shareable(clock, look);
            QJsonObject preset = o["preset"].toObject();
            QJsonObject parts = preset["parts"].toObject();
            parts.insert("scripts", QJsonObject{{"run", "calc.exe"}});
            preset.insert("parts", parts);
            o.insert("preset", preset);
            QVERIFY(refused("unknown-part.ushellpreset", QJsonDocument(o).toJson()));
        }
        QVERIFY(refused("unknown-look-key.ushellpreset",
                        QJsonDocument(shareable(clock, QJsonObject{{"theme", "x"}, {"wallpaperCommand", "calc.exe"}})).toJson()));
        QVERIFY(refused("bad-tint.ushellpreset", QJsonDocument(shareable(clock, QJsonObject{{"glassTint", 7}})).toJson()));
        QVERIFY(refused("big.ushellpreset", QByteArray(PresetShare::kMaxFile + 1, ' ')));
        QCOMPARE(QDir(presetsDir()).entryList(QDir::Files), before); // nothing written

        // A good one with a widget nobody here has: taken in, the widget named.
        const QString odd = m_dir.filePath("odd.ushellpreset");
        writeJson(odd, QJsonDocument(shareable(QJsonArray{QJsonObject{{"plugin", "acme.widget.nothing"}}}, look)).toJson());
        const QVariantMap in = s->importPreset(QUrl::fromLocalFile(odd));
        QVERIFY2(in["error"].toString().isEmpty(), qPrintable(in["error"].toString()));
        QCOMPARE(in["missing"].toStringList(), QStringList{"acme.widget.nothing"});
        QCOMPARE(in["id"].toString(), QString("odd-one"));
        QVERIFY(Presets::find("odd-one")["parts"].isObject());
        QVERIFY(PresetShare::pictureOf("odd-one").isEmpty()); // it came without one
    }

    // In the panel: Share… shows the picture first, Export writes the
    // file; Import takes it back as a preset of the user's, with its
    // picture on its card.
    void sharePanel()
    {
        QVERIFY(Panels::instance()->open("ushellnt.panel.presets"));
        QQuickWindow *panel = nullptr;
        for (QWindow *w : QGuiApplication::topLevelWindows())
            if (auto *q = qobject_cast<QQuickWindow *>(w); q && find(q->contentItem(), "presetsPanel"))
                panel = q;
        QTRY_VERIFY(panel);
        QQuickItem *content = panel->contentItem();
        QQuickItem *root = find(content, "presetsPanel");
        QTRY_VERIFY(find(content, "share:gloss"));

        QMetaObject::invokeMethod(find(content, "share:gloss"), "clicked");
        QTRY_VERIFY(find(content, "sharePane")->isVisible());
        QVERIFY(!root->property("sharePicture").toString().isEmpty());
        QVERIFY(find(content, "includePicture")->property("checked").toBool());
        QTRY_VERIFY(find(content, "sharePicture")->property("status").toInt() == 1); // Image.Ready
        if (!qEnvironmentVariableIsEmpty("USHELLNT_TEST_SHOTS")) {
            QTest::qWait(200);
            panel->grabWindow().save(qEnvironmentVariable("USHELLNT_TEST_SHOTS") + "/presets-share.png");
        }
        // Its end is in sight as it opens: "Export…" was below the fold of
        // the window's upper half, with nothing to say so.
        QQuickItem *scroll = find(content, "headerScroll");
        QQuickItem *button = find(content, "shareExport");
        QVERIFY(scroll && button);
        QTRY_VERIFY2(button->mapRectToItem(scroll, button->boundingRect()).bottom() <= scroll->height(),
                     qPrintable(QString("the button ends at %1 of %2").arg(button->mapRectToItem(scroll, button->boundingRect()).bottom())
                                    .arg(scroll->height())));
        find(content, "shareAuthor")->setProperty("text", "Panel test");
        const QString file = m_dir.filePath("Gloss.ushellpreset");
        QMetaObject::invokeMethod(root, "shareTo", Q_ARG(QVariant, QVariant(QUrl::fromLocalFile(file))));
        QVERIFY(QFile::exists(file));
        QVERIFY2(root->property("message").toString().startsWith("Shared in"), qPrintable(root->property("message").toString()));
        QVERIFY(!find(content, "sharePane")->isVisible());

        // Back in: Gloss is a built-in id, so it comes as "gloss-2".
        QMetaObject::invokeMethod(root, "importPreset", Q_ARG(QVariant, QVariant(QUrl::fromLocalFile(file))));
        QVERIFY2(root->property("message").toString().contains("“Gloss” is among your presets"), qPrintable(root->property("message").toString()));
        QCOMPARE(Presets::find("gloss-2")["author"].toString(), QString("Panel test"));
        QTRY_VERIFY(find(content, "picture:gloss-2"));
        QVERIFY(find(content, "picture:gloss-2")->isVisible());
        QVERIFY(!find(content, "thumb:gloss-2")->isVisible());
        QVERIFY(!find(content, "picture:gloss")->isVisible()); // the built-in one keeps its drawing
        Panels::instance()->close("ushellnt.panel.presets");
    }
};

QTEST_MAIN(TestPresets)
#include "tst_presets.moc"
