// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Unit tests of the core's parts that need no window.

#include "host.h"
#include "systemprefs.h"
#include "layout.h"
#include "manifest.h"
#include "pluginregistry.h"
#include "shellstate.h"
#include "accent.h"
#include "kdecolors.h"
#include "theme.h"
#include "timezones.h"
#include "sounds.h"
#include "icontheme.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QJSEngine>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

// Shell.zoneOffset for the calendar tests' plain JS engine.
class ZoneOffsets : public QObject
{
    Q_OBJECT
public:
    Q_INVOKABLE QVariant offset(const QString &tzid, const QString &wall) const
    {
        return TimeZones::offset(tzid, wall);
    }
};

class TestCore : public QObject
{
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QJsonObject good()
    {
        return {{"manifest", 1}, {"id", "test.one"}, {"kind", "widget"}, {"version", "1.0.0"}, {"api", "^0.1"},
                {"entry", QJsonObject{{"qml", "Main.qml"}}}};
    }
    static QString readError(const QJsonObject &json)
    {
        QTemporaryDir dir;
        write(dir.filePath("Main.qml"), "");
        write(dir.filePath("plugin.json"), QJsonDocument(json).toJson());
        Manifest m;
        QString error;
        return Manifest::read(dir.path(), &m, &error) ? QString() : error;
    }

private slots:
    // The shell's sounds: every name has one of Windows' events; an unknown
    // name or sounds turned off play nothing; the log gets "<name> <alias>"
    // and nothing is heard.
    void sounds()
    {
        QTemporaryDir dir;
        const QString log = dir.filePath("sounds.log");
        qputenv("USHELLNT_SOUND_LOG", log.toUtf8());
        auto restore = qScopeGuard([] { qunsetenv("USHELLNT_SOUND_LOG"); });
        for (const QString &name : Sounds::names())
            QVERIFY2(!Sounds::aliasFor(name).isEmpty(), qPrintable(name));
        QCOMPARE(Sounds::aliasFor("audio-volume-change"), QString(".Default"));
        QCOMPARE(Sounds::aliasFor("dialog-error"), QString("SystemHand"));
        QCOMPARE(Sounds::aliasFor("message-new-instant"), QString("Notification.Default"));
        QVERIFY(Sounds::aliasFor("no-such-sound").isEmpty());

        Sounds sounds;
        QCOMPARE(Sounds::instance(), &sounds);
        QVERIFY(sounds.enabled()); // on by default
        QVERIFY(sounds.play("bell"));
        QVERIFY(!sounds.play("no-such-sound"));
        sounds.setEnabled(false);
        QVERIFY(!sounds.play("complete"));
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()), QString("bell Notification.Reminder\n"));
    }

    // IconTheme, kept for compatibility: the app's own icon, nothing else.
    void iconThemeShim()
    {
        IconTheme *t = IconTheme::instance();
        const QUrl own = QUrl::fromLocalFile("/own/icon.png");
        QCOMPARE(t->forApp("C:\\Program Files\\Mozilla Firefox\\firefox.exe", own), own);
        QCOMPARE(t->forApp("Mozilla.Firefox", QUrl(), 16), QUrl());
        QVERIFY(t->lookup("firefox", 48).isEmpty());
        QVERIFY(t->name().isEmpty());
        QCOMPARE(t->revision(), 0);
        // As a plugin calls it.
        QJSEngine js;
        QJSEngine::setObjectOwnership(t, QJSEngine::CppOwnership); // the engine must not delete it
        js.globalObject().setProperty("IconTheme", js.newQObject(t));
        QCOMPARE(js.evaluate("IconTheme.revision >= 0 ? String(IconTheme.forApp('a.exe', 'file:///own/icon.png', 48)) : ''").toString(),
                 QString("file:///own/icon.png"));
        QCOMPARE(js.evaluate("String(IconTheme.lookup('firefox', 48))").toString(), QString());
    }

    void ranges_data()
    {
        QTest::addColumn<QString>("range");
        QTest::addColumn<QString>("version");
        QTest::addColumn<bool>("in");
        const struct { const char *range, *version; bool in; } rows[] = {
            {"^0.1", "0.1.0", true},   {"^0.1", "0.1.9", true},  {"^0.1", "0.2.0", false}, {"^0.1", "1.0.0", false},
            {"^0.1.5", "0.1.4", false}, {"^1", "1.9.0", true},   {"^1", "2.0.0", false},   {"^1.2", "1.1.9", false},
            {"^0", "0.7.0", true},     {"^0.0.3", "0.0.3", true}, {"^0.0.3", "0.0.4", false}, {">=0.1", "3.0.0", true},
            {">=0.2", "0.1.9", false}, {"1.2.3", "1.2.3", true}, {"1.2.3", "1.2.4", false}, {"", "1.0.0", false},
            {"nonsense", "1.0.0", false}, {"^", "1.0.0", false},
            // Every form the schema's "range" accepts (tools/check-plugin.py reads them the same way).
            {"~0.1", "0.1.9", true},   {"~0.1", "0.2.0", false}, {"~1", "1.5.0", true},    {"~1", "2.0.0", false},
            {"~1.2.3", "1.2.2", false}, {"~1.2.3", "1.2.9", true}, {">=0.1 <0.3", "0.2.5", true},
            {">=0.1 <0.3", "0.3.0", false}, {"<1", "0.9.9", true}, {"<1", "1.0.0", false}, {">0.1", "0.1.0", false},
            {">0.1", "0.1.1", true},   {"=0.1.0", "0.1.0", true}, {"<=0.1", "0.1.0", true}, {"<=0.1", "0.1.1", false},
            {"^0.1 <0.1.5", "0.1.5", false}, {"^0.1 <0.1.5", "0.1.4", true}, {"1 2 3", "1.0.0", false},
        };
        for (const auto &r : rows)
            QTest::addRow("%s has %s", r.range, r.version) << QString(r.range) << QString(r.version) << r.in;
    }
    void ranges()
    {
        QFETCH(QString, range);
        QFETCH(QString, version);
        QFETCH(bool, in);
        const QStringList v = version.split('.');
        QCOMPARE(rangeIncludes(range, v[0].toInt(), v[1].toInt(), v[2].toInt()), in);
    }

    void goodManifest() { QCOMPARE(readError(good()), QString()); }
    void badManifests_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("reason");
        QTest::newRow("format") << "manifest" << QJsonValue(2) << "format";
        QTest::newRow("id") << "id" << QJsonValue("NoDots") << "invalid id";
        QTest::newRow("id path") << "id" << QJsonValue("../x.y") << "invalid id";
        QTest::newRow("kind") << "kind" << QJsonValue("virus") << "unknown kind";
        QTest::newRow("api") << "api" << QJsonValue("^9") << "needs core API";
        QTest::newRow("no api") << "api" << QJsonValue() << "needs core API";
        QTest::newRow("no entry") << "entry" << QJsonValue() << "no entry";
        QTest::newRow("missing file") << "entry" << QJsonValue(QJsonObject{{"qml", "Nope.qml"}}) << "does not exist";
        QTest::newRow("outside") << "entry" << QJsonValue(QJsonObject{{"qml", "../Main.qml"}}) << "inside the plugin";
        QTest::newRow("outside, backslash") << "entry" << QJsonValue(QJsonObject{{"qml", "..\\Main.qml"}})
                                            << "inside the plugin";
        QTest::newRow("absolute") << "entry" << QJsonValue(QJsonObject{{"qml", QDir::rootPath() + "Main.qml"}})
                                  << "inside the plugin";
    }
    void badManifests()
    {
        QFETCH(QString, key);
        QFETCH(QJsonValue, value);
        QFETCH(QString, reason);
        QJsonObject json = good();
        json[key] = value;
        const QString error = readError(json);
        QVERIFY2(error.contains(reason), qPrintable(error));
    }
    void namesAndDefaults()
    {
        Manifest m;
        m.id = "test.one";
        m.json = {{"name", QJsonObject{{"en", "Clock"}, {"pl", "Zegar"}}},
                  {"settings", QJsonObject{{"size", QJsonObject{{"default", 5}}}}}};
        QCOMPARE(m.name("pl"), QString("Zegar"));
        QCOMPARE(m.name("de"), QString("Clock"));
        QCOMPARE(m.settingDefaults().value("size").toInt(), 5);
    }

    void registry()
    {
        QTemporaryDir root;
        auto add = [&](const QString &folder, const QString &id, const QJsonArray &platforms = {}) {
            QJsonObject json = good();
            json["id"] = id;
            if (!platforms.isEmpty())
                json["platforms"] = platforms;
            write(root.filePath(folder + "/Main.qml"), "");
            write(root.filePath(folder + "/plugin.json"), QJsonDocument(json).toJson());
        };
        add("1/a", "test.one");
        add("2/b", "test.one");               // duplicate: the earlier root wins
        add("2/c", "ushellnt.official");
        add("2/d", "test.mars", {"mars"});
        write(root.filePath("2/e/plugin.json"), "{ not json");

        PluginRegistry all;
        all.discover({root.filePath("1"), root.filePath("2"), root.filePath("missing")});
        QCOMPARE(all.plugins().size(), 2);
        QCOMPARE(all.rejected().size(), 3);
        QVERIFY(all.find("test.one")->folder.endsWith("/1/a"));
        QVERIFY(!all.find("test.mars"));

        PluginRegistry safe;
        safe.discover({root.filePath("1"), root.filePath("2")}, true);
        QVERIFY(!safe.find("test.one"));
        QVERIFY(safe.find("ushellnt.official"));
    }

    void layout()
    {
        QTemporaryDir dir;
        Layout l;
        QString error;
        QVERIFY(!Layout::read(dir.filePath("none.json"), &l, &error));
        write(dir.filePath("bad.json"), "[");
        QVERIFY(!Layout::read(dir.filePath("bad.json"), &l, &error));
        write(dir.filePath("l.json"), "{\"theme\":\"t\",\"replaceTaskbar\":true,\"surfaces\":[{},\n"
            "            {\"plugin\":\"p.dock\",\"sl" "ots\":{\"end\":[{\"plugin\":\"p.w\"},{\"plugin\":\"p.w\"},{\"id\":\"x\"}]}}]}");
        QVERIFY(Layout::read(dir.filePath("l.json"), &l, &error));
        QVERIFY(l.replaceTaskbar);
        QCOMPARE(l.surfaces.size(), 1); // one without a plugin is skipped
        QCOMPARE(l.surfaces[0].edge, QString("bottom"));
        const auto widgets = l.surfaces[0].widgetSlots.value("end");
        QCOMPARE(widgets.size(), 2);
        QVERIFY(widgets[0].instanceId != widgets[1].instanceId);
    }

    void activity()
    {
        QTemporaryDir dir;
        qputenv("USHELLNT_STATE_DIR", dir.path().toUtf8());
        ShellState::setActivity("test.one");
        QCOMPARE(ShellState::activity(), QString("test.one"));
        ShellState::setActivity(QString());
        QCOMPARE(ShellState::activity(), QString());
    }

    void colourSchemes()
    {
        // (A raw string literal here hid the class from moc.)
        const QJsonObject scheme = QJsonDocument::fromJson(
            "{ \"name\": \"Test\", \"palette\": { \"base\": \"#102030\", \"pink\": \"#ff00aa\" },"
            "  \"dark\": { \"accent\": \"$pink\", \"surface\": \"$base/50\", \"text\": \"#eeeeee\","
            "              \"error\": \"$nope\", \"card\": \"nonsense\" } }").object();
        bool dark = false; // the system says light ...
        QStringList errors;
        const QVariantMap c = Theme::schemeColors(scheme, &dark, &errors);
        QVERIFY(dark); // ... but a dark-only scheme fixes dark
        QCOMPARE(c.value("accent").toString(), QString("#ffff00aa"));
        QCOMPARE(c.value("surface").toString(), QString("#80102030")); // 50 % opacity
        QCOMPARE(c.value("text").toString(), QString("#ffeeeeee"));
        QVERIFY(!c.contains("error"));
        QVERIFY(!c.contains("card"));
        QCOMPARE(errors.size(), 2);

        // Laid over the theme: the scheme's tokens win, the rest stay.
        Theme *t = Theme::instance();
        t->load(QString(), {});
        t->setDark(false);
        const QString themeWarning = t->colors().value("warning").toString();
        t->setScheme(scheme);
        QVERIFY(t->dark());
        QCOMPARE(t->colors().value("accent").toString(), QString("#ffff00aa"));
        QVERIFY(!t->colors().value("background").toString().isEmpty());
        QCOMPARE(t->colorScheme(), QString("Test"));
        t->setScheme({});
        QVERIFY(!t->dark());
        QCOMPARE(t->colors().value("warning").toString(), themeWarning);
        QVERIFY(t->colorScheme().isEmpty());
    }

    // Every built-in scheme reads, resolves every reference and sets every token.
    void builtInSchemes_data()
    {
        QTest::addColumn<QString>("name");
        for (const QString &f : QDir(QStringLiteral(":/qt/qml/UShellNT/Theme/colors")).entryList({"*.json"}))
            QTest::newRow(qPrintable(f)) << QFileInfo(f).completeBaseName();
    }
    void builtInSchemes()
    {
        QFETCH(QString, name);
        const QString path = Host::colorsPath(name);
        QVERIFY2(!path.isEmpty(), qPrintable(name));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject scheme = QJsonDocument::fromJson(f.readAll()).object();
        QVERIFY(!scheme.value("name").toString().isEmpty());
        for (const bool wantDark : {false, true}) {
            bool dark = wantDark;
            QStringList errors;
            const QVariantMap c = Theme::schemeColors(scheme, &dark, &errors);
            QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
            for (const char *token : {"surface", "surfaceBorder", "highlight", "text", "textSecondary", "accent",
                                      "shadow", "error", "success", "warning", "background", "card"})
                QVERIFY2(c.contains(token), qPrintable(name + ": " + token));
            // Text must stand out from the panels' background.
            const QColor text = QColor::fromString(c.value("text").toString());
            const QColor bg = QColor::fromString(c.value("background").toString());
            QVERIFY2(qAbs(text.lightnessF() - bg.lightnessF()) > 0.45, qPrintable(name));
        }
        QVERIFY(Host::colorsPath("no-such-scheme").isEmpty());
        // Readable on glass too: some opacity of the surface holds the text.
        Theme *t = Theme::instance();
        t->load(QString(), {});
        t->setScheme(scheme);
        QVERIFY2(t->legible(), qPrintable(name));
        t->setScheme({});
    }

    static QJsonObject themeTokens(const QString &id)
    {
        QFile f(QStringLiteral(TEST_SOURCE "/themes/%1/tokens.json").arg(id));
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    static double surfaceAlpha() { return QColor::fromString(Theme::instance()->colors().value("surface").toString()).alphaF(); }

    // Light text on a dark ground is what the text and the ground are, not
    // which set of colours was taken: Gloss' light one is white on blue, and
    // the controls' fields came white with white text in them.
    void darkGroundIsWhatIsSeen_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("ground");
        for (const char *id : {"deckle", "gloss", "jig", "liquid", "nacre", "tallow"})
            for (const bool dark : {false, true})
                QTest::addRow("%s %s", id, dark ? "dark" : "light")
                    << QString("ushellnt.theme.%1").arg(id) << dark << (dark || id == std::string_view("gloss"));
    }
    void darkGroundIsWhatIsSeen()
    {
        QFETCH(QString, theme);
        QFETCH(bool, dark);
        QFETCH(bool, ground);
        Theme *t = Theme::instance();
        const QJsonObject tokens = themeTokens(theme);
        QVERIFY(!tokens.isEmpty());
        t->load(theme, tokens);
        t->setDark(dark);
        QCOMPARE(t->dark(), dark); // the set of colours is still the system's wish
        QCOMPARE(t->darkGround(), ground);
        t->setDark(false);
        t->load(QString(), {});
    }

    // Clear .. tinted, never below what keeps text readable.
    void glassTint()
    {
        Theme *t = Theme::instance();
        const QJsonObject liquid = themeTokens("ushellnt.theme.liquid");
        QVERIFY(!liquid.isEmpty());
        t->load("ushellnt.theme.liquid", liquid);
        t->setDark(false);
        const double own = QColor::fromString(liquid["colors"]["light"]["surface"].toString()).alphaF();
        t->setTint(0.5);
        QCOMPARE(qRound(surfaceAlpha() * 100), qRound(own * 100));
        t->setTint(1);
        QCOMPARE(surfaceAlpha(), 1.0);
        t->setTint(0);
        const double floor = t->glass().value("legibleAlpha").toDouble();
        QVERIFY(floor > 0.3 && floor < own);
        // Clear as the tint asks, but never below what keeps the text: the
        // legibility floor, or more where the gloss and the reflection
        // lighten the glass over anything behind (Theme::glassPlan, "glass
        // that holds up") - the worst case colors.surface stands for.
        const double worst = t->glassOver(0, 1, QColor(), 0).value("alpha").toDouble();
        QCOMPARE(qRound(surfaceAlpha() * 100), qRound(qMax(floor, worst) * 100));
        // At the floor, text over black and over white still reads at 4.5:1.
        QColor surface = QColor::fromString(t->colors().value("surface").toString());
        const QColor text = QColor::fromString(t->colors().value("text").toString());
        for (const QColor bg : {QColor(Qt::black), QColor(Qt::white)}) {
            const double a = surface.alphaF();
            const QColor mixed = QColor::fromRgbF(a * surface.redF() + (1 - a) * bg.redF(),
                                                  a * surface.greenF() + (1 - a) * bg.greenF(),
                                                  a * surface.blueF() + (1 - a) * bg.blueF());
            QVERIFY2(Theme::contrast(mixed, text) >= 4.45, qPrintable(QString::number(Theme::contrast(mixed, text))));
        }
        t->setTint(0.5);
    }

    void builtInThemesAreLegible_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("dark");
        for (const char *id : {"ushellnt.theme.liquid", "ushellnt.theme.gloss"})
            for (const bool dark : {false, true})
                QTest::addRow("%s %s", id, dark ? "dark" : "light") << QString::fromLatin1(id) << dark;
    }
    void builtInThemesAreLegible()
    {
        QFETCH(QString, id);
        QFETCH(bool, dark);
        Theme *t = Theme::instance();
        t->load(id, themeTokens(id));
        t->setDark(dark);
        QVERIFY(t->legible());
        // Popovers and menus: text on the card (opaque enough to ignore what is behind).
        const QColor card = QColor::fromString(t->colors().value("card").toString());
        const QColor text = QColor::fromString(t->colors().value("text").toString());
        const QColor secondary = QColor::fromString(t->colors().value("textSecondary").toString());
        QVERIFY2(Theme::contrast(card, text) >= 4.5, qPrintable(card.name() + " / " + text.name()));
        QVERIFY2(Theme::contrast(card, secondary) >= 3.0, qPrintable(card.name() + " / " + secondary.name()));
        t->setDark(false);
    }

    // Every bundled theme, light and dark: the panels' and cards' text on
    // the card and on the page background. Body text (text, textSecondary,
    // error messages) at least 4.5:1, the accent (icons, rings, large
    // marks) at least 3:1 - WCAG 2.1 AA.
    void bundledThemesTextOnCards_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("dark");
        const QStringList ids = QDir(TEST_SOURCE "/themes").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QVERIFY(ids.size() >= 5);
        for (const QString &id : ids)
            for (const bool dark : {false, true})
                QTest::addRow("%s %s", qPrintable(id), dark ? "dark" : "light") << id << dark;
    }
    void bundledThemesTextOnCards()
    {
        QFETCH(QString, id);
        QFETCH(bool, dark);
        Theme *t = Theme::instance();
        t->load(id, themeTokens(id));
        t->setDark(dark);
        auto colour = [t](const char *key) { return QColor::fromString(t->colors().value(QLatin1String(key)).toString()); };
        // Over white and over black: the card's few % of transparency count.
        auto worst = [](QColor fg, QColor bg) {
            double least = 21;
            for (const QColor &under : {QColor(Qt::white), QColor(Qt::black)}) {
                auto over = [](const QColor &top, const QColor &below) {
                    const double a = top.alphaF();
                    return QColor::fromRgbF(top.redF() * a + below.redF() * (1 - a),
                                            top.greenF() * a + below.greenF() * (1 - a),
                                            top.blueF() * a + below.blueF() * (1 - a));
                };
                const QColor b = over(bg, under);
                least = qMin(least, Theme::contrast(over(fg, b), b));
            }
            return least;
        };
        for (const char *bg : {"card", "background"}) {
            for (const char *fg : {"text", "textSecondary", "error"}) {
                const double r = worst(colour(fg), colour(bg));
                QVERIFY2(r >= 4.5, qPrintable(QString("%1 on %2: %3").arg(fg, bg).arg(r, 0, 'f', 2)));
            }
            const double r = worst(colour("accent"), colour(bg));
            QVERIFY2(r >= 3.0, qPrintable(QString("accent on %1: %2").arg(bg).arg(r, 0, 'f', 2)));
        }
        t->setDark(false);
    }

    // Gloss's own material: hover glow, shelf reflection, the orb; Liquid
    // has none of them (the defaults); high contrast turns them off.
    void glossMaterial()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        QCOMPARE(t->glass().value("glow").toDouble(), 0.0);
        QCOMPARE(t->glass().value("reflection").toDouble(), 0.0);
        QCOMPARE(t->shapes().value("startButton").toString(), QString("tiles"));
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        QVERIFY(t->glass().value("glow").toDouble() > 0);
        QVERIFY(t->glass().value("reflection").toDouble() > 0);
        QCOMPARE(t->shapes().value("startButton").toString(), QString("orb"));
        Theme::SystemPrefs p;
        p.highContrast = true;
        t->setSystemPrefs(p);
        QCOMPARE(t->glass().value("glow").toDouble(), 0.0);
        QCOMPARE(t->glass().value("reflection").toDouble(), 0.0);
        t->setSystemPrefs({});
    }

    // The wallpaper's accent: its strongest vivid hue, made bright enough;
    // none from a grey picture; the override wins over a scheme, high
    // contrast over the override.
    void wallpaperAccent()
    {
        QImage blue(200, 100, QImage::Format_RGB32);
        blue.fill(QColor("#1e3a8a")); // deep blue sky ...
        for (int y = 70; y < 100; ++y)          // ... over a grey street
            for (int x = 0; x < 200; ++x)
                blue.setPixelColor(x, y, QColor("#808080"));
        for (int x = 0; x < 20; ++x)            // a small orange sign
            blue.setPixelColor(x, 10, QColor("#ff8800"));
        const QColor accent = Accent::fromImage(blue);
        QVERIFY(accent.isValid());
        QVERIFY2(qAbs(accent.hsvHue() - QColor("#1e3a8a").hsvHue()) <= 10, qPrintable(accent.name()));
        QVERIFY(accent.valueF() >= 0.59 && accent.hsvSaturationF() >= 0.49);

        QImage grey(64, 64, QImage::Format_RGB32);
        grey.fill(QColor("#777777"));
        QVERIFY(!Accent::fromImage(grey).isValid());
        QVERIFY(!Accent::fromImage(QImage()).isValid());

        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        const QString own = t->colors().value("accent").toString();
        t->setAccent(QColor("#ff8800"));
        QCOMPARE(t->colors().value("accent").toString(), QString("#ffff8800"));
        Theme::SystemPrefs p;
        p.highContrast = true;
        p.contrastColors = {{"accent", "#ffd6b4fd"}};
        t->setSystemPrefs(p);
        QCOMPARE(t->colors().value("accent").toString(), QString("#ffd6b4fd"));
        t->setSystemPrefs({});
        t->setAccent(QColor());
        QCOMPARE(t->colors().value("accent").toString(), own);
    }

    // Colours from the wallpaper for Liquid: a picture's dominant colour,
    // the glass taking its hue with every text still readable on it, an
    // accent from outside kept 3:1 off the surface with its hue, a grey
    // picture giving nothing (the theme's own colours stay); a theme without
    // "tinting" and high contrast take no hue.
    void wallpaperPalette()
    {
        auto hueNear = [](const QColor &c, int want, int tolerance) {
            const int h = c.hslHue();
            if (h < 0)
                return false;
            const int d = qAbs(h - want) % 360;
            return qMin(d, 360 - d) <= tolerance;
        };
        auto colour = [](const char *key) {
            return QColor::fromString(Theme::instance()->colors().value(QLatin1String(key)).toString());
        };
        auto opaque = [](QColor c) {
            c.setAlphaF(1);
            return c;
        };

        QImage red(160, 90, QImage::Format_RGB32);
        red.fill(QColor("#b91c1c"));
        const Accent::Palette fromRed = Accent::paletteOf(red);
        QVERIFY(fromRed.dominant.isValid());
        QVERIFY(fromRed.accent.isValid());
        QVERIFY2(hueNear(fromRed.dominant, 0, 10), qPrintable(fromRed.dominant.name()));
        QVERIFY2(hueNear(fromRed.accent, 0, 10), qPrintable(fromRed.accent.name()));

        // A muted field with a thin vivid stripe: the field is the colour.
        QImage field(100, 100, QImage::Format_RGB32);
        field.fill(QColor("#556b2f")); // dark olive
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 100; ++x)
                field.setPixelColor(x, y, QColor("#ff00aa"));
        const QColor olive = Accent::paletteOf(field).dominant;
        QVERIFY2(hueNear(olive, QColor("#556b2f").hslHue(), 10), qPrintable(olive.name()));

        QImage grey(64, 64, QImage::Format_RGB32);
        grey.fill(QColor("#7a7a7a"));
        QVERIFY(!Accent::paletteOf(grey).dominant.isValid());
        QVERIFY(!Accent::paletteOf(grey).accent.isValid());
        QVERIFY(!Accent::paletteOf(QImage()).dominant.isValid());

        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        for (const bool dark : {false, true}) {
            t->setDark(dark);
            const QColor ownSurface = colour("surface");
            const QColor ownAccent = colour("accent");
            QVERIFY(!t->glassColour().isValid());
            // Red, yellow (bright: hard on a light glass), deep blue, green.
            for (const char *name : {"#b91c1c", "#facc15", "#1e3a8a", "#15803d"}) {
                const QColor wallpaper(name);
                t->setGlassColour(wallpaper);
                QCOMPARE(t->glassColour(), wallpaper);
                const QColor surface = colour("surface");
                QVERIFY2(surface != ownSurface, name);
                QVERIFY2(hueNear(surface, wallpaper.hslHue(), 20), qPrintable(QString("%1 -> %2").arg(name, surface.name())));
                // Readable on the glass itself and over anything behind it.
                QVERIFY2(Theme::contrast(opaque(surface), colour("text")) >= 4.5, name);
                QVERIFY2(Theme::contrast(opaque(surface), colour("textSecondary")) >= 3.0, name);
                QVERIFY(t->legible());
                QVERIFY2(t->glass().value("contrast").toDouble() >= 4.5, name);
                // An accent from outside, too pale for a light glass and too
                // dark for a dark one: its lightness moves, its hue stays.
                for (const char *outside : {"#ffe4e6", "#3b0764"}) {
                    t->setAccent(QColor(outside), true);
                    const QColor accent = colour("accent");
                    QVERIFY2(Theme::contrast(opaque(accent), opaque(colour("surface"))) >= 3.0,
                             qPrintable(QString("%1 on %2: %3").arg(outside, name, accent.name())));
                    QVERIFY2(hueNear(accent, QColor(outside).hslHue(), 5), qPrintable(accent.name()));
                    QVERIFY(Theme::contrast(opaque(accent), colour("onAccent")) >= 4.5);
                }
                // The user's own accent is theirs: not moved.
                t->setAccent(QColor("#ffe4e6"), false);
                QCOMPARE(colour("accent"), QColor("#ffe4e6"));
                t->setAccent(QColor());
                QCOMPARE(colour("accent"), ownAccent);
            }
            // A grey wallpaper has no colour: the theme's own glass.
            t->setGlassColour(Accent::paletteOf(grey).dominant);
            QVERIFY(!t->glassColour().isValid());
            QCOMPARE(colour("surface"), ownSurface);
            // The accent's hue instead of the wallpaper's.
            t->setGlassColour(QColor(), true);
            QCOMPARE(t->glassColour(), ownAccent);
            QVERIFY(hueNear(colour("surface"), ownAccent.hslHue(), 20));
            t->setGlassColour(QColor());
            QCOMPARE(colour("surface"), ownSurface);
        }
        t->setDark(false);

        // Gloss has no "tinting": it stays as it is.
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        const QColor glossSurface = colour("surface");
        t->setGlassColour(QColor("#b91c1c"));
        QVERIFY(!t->glassColour().isValid());
        QCOMPARE(colour("surface"), glossSurface);
        t->setGlassColour(QColor());

        // High contrast: the system's colours, no hue.
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        Theme::SystemPrefs p;
        p.highContrast = true;
        t->setSystemPrefs(p);
        t->setGlassColour(QColor("#b91c1c"));
        QVERIFY(!t->glassColour().isValid());
        t->setGlassColour(QColor());
        t->setSystemPrefs({});
    }

    // KDE Plasma colour schemes (.colors) become ours: mode from the window
    // background, the mapped colours, and readable on our glass.
    void kdeColorSchemes()
    {
        const QByteArray dark =
            "[ColorEffects:Disabled]\nColor=56,56,56\n"
            "[Colors:Selection]\nBackgroundNormal=61,174,233\nForegroundNormal=252,252,252\n"
            "[Colors:View]\nBackgroundNormal=20,22,24\nForegroundNormal=252,252,252\n"
            "[Colors:Window]\nBackgroundNormal=32,35,38\nForegroundNormal=252,252,252\n"
            "ForegroundInactive=161,169,177\nForegroundNegative=218,68,83\nForegroundPositive=39,174,96\n"
            "ForegroundNeutral=246,116,0\n"
            "[General]\nName=Test Dark\n";
        QString error;
        const QJsonObject scheme = KdeColors::toScheme(dark, "fallback", &error);
        QVERIFY2(!scheme.isEmpty(), qPrintable(error));
        QCOMPARE(scheme["name"].toString(), QString("Test Dark"));
        QVERIFY(scheme.contains("dark") && !scheme.contains("light"));
        bool isDark = false;
        QStringList errors;
        const QVariantMap colors = Theme::schemeColors(scheme, &isDark, &errors);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
        QVERIFY(isDark);
        QCOMPARE(colors["accent"].toString(), QString("#ff3daee9"));
        QCOMPARE(colors["card"].toString(), QString("#ff141618"));
        QCOMPARE(colors["textSecondary"].toString(), QString("#ffa1a9b1"));
        QCOMPARE(QColor::fromString(colors["surface"].toString()).alpha(), qRound(0.85 * 255));
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        t->setScheme(scheme);
        QVERIFY(t->dark());
        QVERIFY(t->legible());
        t->setScheme({});

        // A light one; missing groups fall back to the window's colours.
        const QJsonObject light = KdeColors::toScheme(
            "[Colors:Window]\nBackgroundNormal=239,240,241\nForegroundNormal=35,38,41\n", "Light File");
        QCOMPARE(light["name"].toString(), QString("Light File"));
        QVERIFY(light.contains("light") && !light.contains("dark"));

        QVERIFY(KdeColors::toScheme("[General]\nName=Nothing\n", "x", &error).isEmpty());
        QVERIFY(!error.isEmpty());

        // The layout's "colors" may name a .colors file.
        QTemporaryDir dir;
        const QString file = dir.filePath("Test.colors");
        write(file, dark);
        QCOMPARE(Host::colorsPath(file), QFileInfo(file).absoluteFilePath());
    }

    // Every Plasma scheme installed here converts; the ones our glass
    // cannot keep readable are listed (they are third-party: not a failure).
    void installedKdeColorSchemes()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        int converted = 0;
        QStringList unreadable;
        for (const QString &dir : KdeColors::searchDirs()) {
            for (const QFileInfo &fi : QDir(dir).entryInfoList({"*.colors"}, QDir::Files)) {
                QString error;
                const QJsonObject scheme = KdeColors::fromFile(fi.absoluteFilePath(), &error);
                QVERIFY2(!scheme.isEmpty(), qPrintable(fi.fileName() + ": " + error));
                t->setScheme(scheme);
                if (!t->legible())
                    unreadable << fi.fileName();
                ++converted;
            }
        }
        t->setScheme({});
        if (converted == 0)
            QSKIP("no KDE Plasma colour schemes installed");
        qInfo().noquote() << converted << "Plasma schemes converted;" << unreadable.size() << "not readable on glass:"
                          << unreadable.join(", ");
    }

    // The clock's iCalendar reader (plugins/ushellnt.widget.clock/ical.js)
    // run in a plain JS engine: folded lines, escapes, all-day, UTC, a
    // weekly repeat with an exception and a moved occurrence, a monthly
    // "last Friday", a cancelled event.
    void icalendar()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.widget.clock/ical.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QString code = QString::fromUtf8(f.readAll()).remove(".pragma library");
        QJSEngine js;
        js.installExtensions(QJSEngine::ConsoleExtension);
        const QJSValue loaded = js.evaluate(code);
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        const QString ics =
            "BEGIN:VCALENDAR\r\n"
            "BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:Stand-up\\, daily\r\nDTSTART;TZID=Europe/Warsaw:20261130T093000\r\n"
            "DTEND;TZID=Europe/Warsaw:20261130T094500\r\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE,FR;COUNT=6\r\n"
            "EXDATE;TZID=Europe/Warsaw:20261202T093000\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:a\r\nRECURRENCE-ID;TZID=Europe/Warsaw:20261204T093000\r\nSUMMARY:Stand-up (moved)\r\n"
            "DTSTART;TZID=Europe/Warsaw:20261204T113000\r\nDTEND;TZID=Europe/Warsaw:20261204T114500\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:b\r\nSUMMARY:Holiday\r\nDTSTART;VALUE=DATE:20261203\r\nDTEND;VALUE=DATE:20261205\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:c\r\nSUMMARY:A very long title that the calendar\r\n  folded\r\nLOCATION:Room 1\\nfloor 2\r\n"
            "DTSTART:20261203T120000Z\r\nDURATION:PT1H30M\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:d\r\nSUMMARY:Review\r\nDTSTART:20261127T150000\r\nDTEND:20261127T160000\r\n"
            "RRULE:FREQ=MONTHLY;BYDAY=-1FR\r\nEND:VEVENT\r\n"
            "BEGIN:VEVENT\r\nUID:e\r\nSUMMARY:Gone\r\nSTATUS:CANCELLED\r\nDTSTART:20261203T080000\r\nEND:VEVENT\r\n"
            "END:VCALENDAR\r\n";
        js.globalObject().setProperty("ics", ics);
        // Occurrences in a range, as "summary@yyyy-MM-dd hh:mm" (local).
        auto list = [&](const QString &from, const QString &to) {
            const QJSValue r = js.evaluate(
                "occurrences(parse(ics), new Date('" + from + "'), new Date('" + to + "')).map(o => o.summary + '@' + "
                "o.start.getFullYear() + '-' + String(o.start.getMonth() + 1).padStart(2, '0') + '-' + "
                "String(o.start.getDate()).padStart(2, '0') + ' ' + String(o.start.getHours()).padStart(2, '0') + ':' + "
                "String(o.start.getMinutes()).padStart(2, '0') + (o.allDay ? ' all-day' : '')).join(' | ')");
            return r.isError() ? r.toString() : r.toString();
        };
        // Week of 30 Nov: Mon 30, (Wed 2 excepted), Fri 4 moved to 11:30; the holiday on Thu 3 - Fri 4.
        const QString utcNoon = QDateTime(QDate(2026, 12, 3), QTime(12, 0), QTimeZone::UTC).toLocalTime().toString("hh:mm");
        QCOMPARE(list("2026-11-30T00:00:00", "2026-12-05T00:00:00"),
                 QString("Holiday@2026-12-03 00:00 all-day | Stand-up, daily@2026-11-30 09:30 | "
                         "A very long title that the calendar folded@2026-12-03 %1 | Stand-up (moved)@2026-12-04 11:30").arg(utcNoon));
        // COUNT=6 counts the excepted and the moved one too: Mon 7, Wed 9 and Fri 11 are the last three.
        QCOMPARE(list("2026-12-07T00:00:00", "2026-12-31T00:00:00"),
                 QString("Stand-up, daily@2026-12-07 09:30 | Stand-up, daily@2026-12-09 09:30 | "
                         "Stand-up, daily@2026-12-11 09:30 | Review@2026-12-25 15:00"));
        // The last Friday of January.
        QCOMPARE(list("2027-01-01T00:00:00", "2027-02-01T00:00:00"), QString("Review@2027-01-29 15:00"));
        // Location: escaped newline.
        QCOMPARE(js.evaluate("parse(ics).find(e => e.uid === 'c').location").toString(), QString("Room 1\nfloor 2"));
    }

    // What a calendar server (or an invitation's sender) cannot do to the
    // reader: a rule repeating a billion times, hundreds of events with
    // hundreds of BYDAY entries, a 10 MB line, a 10 MB file - all done in
    // well under the watchdog's 10 s; and a daily repeat from 2000 still
    // reaches today.
    void icalendarLimits()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.widget.clock/ical.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QJSEngine js;
        const QJSValue loaded = js.evaluate(QString::fromUtf8(f.readAll()).remove(".pragma library"));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));

        QElapsedTimer clock;
        clock.start();
        const QJSValue bomb = js.evaluate(
            "(function () {"
            "  let t = 'BEGIN:VCALENDAR\\nBEGIN:VEVENT\\nUID:a\\nSUMMARY:x\\nDTSTART:19700101T090000Z\\n'"
            "        + 'RRULE:FREQ=DAILY;COUNT=1000000000\\nEND:VEVENT\\n';"
            "  for (let i = 0; i < 300; ++i)"
            "    t += 'BEGIN:VEVENT\\nUID:b' + i + '\\nDTSTART:19700101T090000Z\\nRRULE:FREQ=MONTHLY;BYDAY='"
            "         + Array(500).fill('MO').join(',') + '\\nEND:VEVENT\\n';"
            "  t += 'BEGIN:VEVENT\\nUID:s\\nDTSTART:19700101T090000Z\\nRRULE:FREQ=SECONDLY\\nEND:VEVENT\\nEND:VCALENDAR\\n';"
            "  const events = parse(t);"
            "  return events.length + ' ' + occurrences(events, new Date(2026, 11, 1), new Date(2026, 11, 31)).length;"
            "})()");
        QVERIFY2(!bomb.isError(), qPrintable(bomb.toString()));
        // 302 events; the monthly ones on December's four Mondays (one
        // BYDAY each, the 499 copies dropped); an unknown FREQ is one start.
        // The billion-times daily rule jumps to December, counting what it
        // jumped over: its 30 days in the range are there too.
        QCOMPARE(bomb.toString(), QString("302 1230"));
        QVERIFY2(clock.elapsed() < 8000, qPrintable(QString::number(clock.elapsed()))); // the watchdog stops scripts at 10 s

        // A file of 10 MB (one line) is not read at all; a 300 KB line is
        // skipped and the event keeps the rest.
        QCOMPARE(js.evaluate("parse('BEGIN:VEVENT\\nDTSTART:20261201\\nDESCRIPTION:' + 'x'.repeat(10 * 1024 * 1024 - 100)"
                             " + '\\nSUMMARY:kept\\nEND:VEVENT\\n').length").toInt(), 0);
        QCOMPARE(js.evaluate("parse('BEGIN:VEVENT\\nDTSTART:20261201\\nDESCRIPTION:' + 'x'.repeat(300 * 1024)"
                             " + '\\nSUMMARY:kept\\nEND:VEVENT\\n').map(e => e.summary + '/' + e.description.length).join()").toString(),
                 QString("kept/0"));

        // Repeats that began long ago still land in the window.
        QCOMPARE(js.evaluate("occurrences(parse('BEGIN:VEVENT\\nUID:d\\nSUMMARY:daily\\nDTSTART:20000103T090000\\n"
                             "RRULE:FREQ=DAILY\\nEND:VEVENT\\nBEGIN:VEVENT\\nUID:w\\nSUMMARY:weekly\\nDTSTART:19990104T100000\\n"
                             "RRULE:FREQ=WEEKLY;BYDAY=MO\\nEND:VEVENT\\nBEGIN:VEVENT\\nUID:y\\nSUMMARY:yearly\\n"
                             "DTSTART;VALUE=DATE:19801212\\nRRULE:FREQ=YEARLY\\nEND:VEVENT\\n'), "
                             "new Date(2026, 11, 7), new Date(2026, 11, 9)).map(o => o.summary + o.start.getDate()).join()").toString(),
                 QString("daily7,weekly7,daily8"));
    }

    // The shell's time zones for calendars (core/host/timezones.h): IANA ids,
    // Windows' names, vendor prefixes; a time in a spring-forward gap.
    void timeZones()
    {
        QCOMPARE(TimeZones::ianaId("Europe/Warsaw"), QString("Europe/Warsaw"));
        QCOMPARE(TimeZones::ianaId("W. Europe Standard Time"), QString("Europe/Berlin"));
        QCOMPARE(TimeZones::ianaId("Central European Standard Time"), QString("Europe/Warsaw"));
        QCOMPARE(TimeZones::ianaId("/mozilla.org/20050126_1/Europe/Berlin"), QString("Europe/Berlin"));
        QCOMPARE(TimeZones::ianaId("\"America/New_York\""), QString("America/New_York"));
        QCOMPARE(TimeZones::ianaId("Custom Zone"), QString());
        QCOMPARE(TimeZones::offset("Europe/Warsaw", "2026-07-15T09:00:00").toInt(), 7200);
        QCOMPARE(TimeZones::offset("Europe/Warsaw", "2026-01-15T09:00").toInt(), 3600);
        QCOMPARE(TimeZones::offset("America/New_York", "2026-01-15T09:00:00").toInt(), -5 * 3600);
        // 02:30 on 29 March 2026 never shows on a Warsaw clock: read with the
        // offset before the switch, it is 01:30 UTC (03:30 summer time).
        QCOMPARE(TimeZones::offset("Europe/Warsaw", "2026-03-29T02:30:00").toInt(), 3600);
        QVERIFY(!TimeZones::offset("Custom Zone", "2026-07-15T09:00:00").isValid());
        QVERIFY(!TimeZones::offset("Europe/Warsaw", "not a time").isValid());
    }

    // ical.js with time zones: an event set in another zone is at its real
    // instant (IANA id, Windows name, vendor prefix, quoted), a zone only the
    // file's VTIMEZONE knows (before or after the events), a weekly New York
    // meeting across the weeks the US and Europe switch at different times
    // (it stays 9:00 New York), and COUNT rules from 2010 that still reach
    // this week - or are spent. All compared in UTC: the same on any machine.
    void icalendarZones()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.widget.clock/ical.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        ZoneOffsets zones;
        QJSEngine js;
        QJSEngine::setObjectOwnership(&zones, QJSEngine::CppOwnership);
        const QJSValue loaded = js.evaluate(QString::fromUtf8(f.readAll()).remove(".pragma library"));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        js.globalObject().setProperty("zones", js.newQObject(&zones));
        QVERIFY(!js.evaluate("var zone = (tzid, wall) => zones.offset(tzid, wall)").isError());
        // "summary@yyyy-MM-ddThh:mm" in UTC, for [from, to) given in UTC.
        auto list = [&](const QString &ics, const QString &from, const QString &to, bool withZone = true) {
            js.globalObject().setProperty("ics", ics);
            const QJSValue r = js.evaluate(
                "occurrences(parse(ics" + QString(withZone ? ", zone" : "") + "), new Date('" + from + "'), new Date('" + to + "'))"
                ".map(o => o.summary + '@' + o.start.toISOString().slice(0, 16)).join(' | ')");
            return r.toString();
        };
        auto calendar = [](const QStringList &lines) {
            return "BEGIN:VCALENDAR\r\n" + lines.join("\r\n") + "\r\nEND:VCALENDAR\r\n";
        };

        QCOMPARE(list(calendar({"BEGIN:VEVENT", "UID:a", "SUMMARY:w", "DTSTART;TZID=Europe/Warsaw:20260715T090000", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:b", "SUMMARY:ny", "DTSTART;TZID=America/New_York:20260115T090000", "END:VEVENT"}),
                      "2026-01-01T00:00:00Z", "2026-12-31T00:00:00Z"),
                 QString("ny@2026-01-15T14:00 | w@2026-07-15T07:00"));
        QCOMPARE(list(calendar({"BEGIN:VEVENT", "UID:a", "SUMMARY:we", "DTSTART;TZID=W. Europe Standard Time:20260115T090000", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:b", "SUMMARY:ce",
                                "DTSTART;TZID=\"Central European Standard Time\":20260715T090000", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:c", "SUMMARY:moz",
                                "DTSTART;TZID=/mozilla.org/20050126_1/Europe/Berlin:20260115T090000", "END:VEVENT"}),
                      "2026-01-01T00:00:00Z", "2026-12-31T00:00:00Z"),
                 QString("moz@2026-01-15T08:00 | we@2026-01-15T08:00 | ce@2026-07-15T07:00"));

        // Unknown to the shell: the file's VTIMEZONE, wherever it stands.
        const QStringList vtimezone = {
            "BEGIN:VTIMEZONE", "TZID:Custom Zone",
            "BEGIN:STANDARD", "DTSTART:19701025T030000", "TZOFFSETFROM:+0200", "TZOFFSETTO:+0100",
            "RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU", "END:STANDARD",
            "BEGIN:DAYLIGHT", "DTSTART:19700329T020000", "TZOFFSETFROM:+0100", "TZOFFSETTO:+0200",
            "RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU", "END:DAYLIGHT", "END:VTIMEZONE"};
        const QStringList custom = {
            "BEGIN:VEVENT", "UID:a", "SUMMARY:summer", "DTSTART;TZID=Custom Zone:20260715T090000", "END:VEVENT",
            "BEGIN:VEVENT", "UID:b", "SUMMARY:winter", "DTSTART;TZID=Custom Zone:20260115T090000", "END:VEVENT"};
        QCOMPARE(list(calendar(vtimezone + custom), "2026-01-01T00:00:00Z", "2026-12-31T00:00:00Z"),
                 QString("winter@2026-01-15T08:00 | summer@2026-07-15T07:00"));
        QCOMPARE(list(calendar(custom + vtimezone), "2026-01-01T00:00:00Z", "2026-12-31T00:00:00Z", false),
                 QString("winter@2026-01-15T08:00 | summer@2026-07-15T07:00"));

        // 9:00 New York every Monday: 14:00 UTC before 8 March and after
        // 1 November, 13:00 UTC between - so in Warsaw 15:00, then 14:00
        // until Europe switches on 29 March, then 15:00 again.
        const QString ny = calendar({"BEGIN:VEVENT", "UID:n", "SUMMARY:ny", "DTSTART;TZID=America/New_York:20260302T090000",
                                     "DTEND;TZID=America/New_York:20260302T093000", "RRULE:FREQ=WEEKLY;BYDAY=MO", "END:VEVENT"});
        QCOMPARE(list(ny, "2026-03-01T00:00:00Z", "2026-04-01T00:00:00Z"),
                 QString("ny@2026-03-02T14:00 | ny@2026-03-09T13:00 | ny@2026-03-16T13:00 | ny@2026-03-23T13:00 | ny@2026-03-30T13:00"));
        QCOMPARE(list(ny, "2026-10-18T00:00:00Z", "2026-11-03T00:00:00Z"),
                 QString("ny@2026-10-19T13:00 | ny@2026-10-26T13:00 | ny@2026-11-02T14:00"));

        // COUNT rules from 2010: counted up to December 2026 without
        // stepping through 16 years (the 5000-step limit stopped them before).
        QCOMPARE(list(calendar({"BEGIN:VEVENT", "UID:d", "SUMMARY:daily", "DTSTART:20100104T100000Z",
                                "RRULE:FREQ=DAILY;COUNT=100000", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:w", "SUMMARY:weekly", "DTSTART:20100104T110000Z",
                                "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=5000", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:x", "SUMMARY:spent", "DTSTART:20100104T120000Z",
                                "RRULE:FREQ=WEEKLY;BYDAY=MO;COUNT=100", "END:VEVENT",
                                "BEGIN:VEVENT", "UID:m", "SUMMARY:monthly", "DTSTART:20100107T130000Z",
                                "RRULE:FREQ=MONTHLY;COUNT=500", "END:VEVENT"}),
                      "2026-12-07T00:00:00Z", "2026-12-10T00:00:00Z", false),
                 QString("daily@2026-12-07T10:00 | weekly@2026-12-07T11:00 | monthly@2026-12-07T13:00 | "
                         "daily@2026-12-08T10:00 | daily@2026-12-09T10:00 | weekly@2026-12-09T11:00"));
        // The count comes out right where it ends: Tuesdays and Thursdays from
        // Wednesday 7 January, ten of them - the last on 10 February.
        QCOMPARE(list(calendar({"BEGIN:VEVENT", "UID:t", "SUMMARY:tt", "DTSTART:20260107T100000Z",
                                "RRULE:FREQ=WEEKLY;BYDAY=TU,TH;COUNT=10", "END:VEVENT"}),
                      "2026-02-04T00:00:00Z", "2026-02-20T00:00:00Z", false),
                 QString("tt@2026-02-05T10:00 | tt@2026-02-10T10:00"));
        // An alarm inside an event does not give the event its description.
        QCOMPARE(js.evaluate("parse('BEGIN:VEVENT\\nUID:a\\nDESCRIPTION:real\\nDTSTART:20261201T100000Z\\nBEGIN:VALARM\\n"
                             "DESCRIPTION:Reminder\\nTRIGGER:-PT15M\\nEND:VALARM\\nEND:VEVENT\\n')[0].description").toString(),
                 QString("real"));
    }

    // The "Get apps" panel's reading of winget's text: the spinner's
    // carriage returns, column starts from the header, ids cut with "…"
    // left out; `winget show`'s fields and a description over two lines.
    void wingetOutput()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.panel.getapps/winget.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QJSEngine js;
        const QJSValue loaded = js.evaluate(QString::fromUtf8(f.readAll()).remove(".pragma library"));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        const QString search = QString::fromUtf8(
            "   - \r   \\ \r   | \r"
            "Name                     Id                           Version   Match           Source\r\n"
            "--------------------------------------------------------------------------------------\r\n"
            "Mozilla Firefox          Mozilla.Firefox              146.0     Moniker: firef… winget\r\n"
            "Firefox Developer Editi… Mozilla.Firefox.DeveloperEd… 147.0b3   Tag: firefox    winget\r\n"
            "Mozilla Firefox (pl)     Mozilla.Firefox.pl           146.0                     winget\r\n");
        js.globalObject().setProperty("search", search);
        QCOMPARE(js.evaluate("JSON.stringify(searchResults(search))").toString(),
                 QString("[{\"name\":\"Mozilla Firefox\",\"id\":\"Mozilla.Firefox\",\"version\":\"146.0\"},"
                         "{\"name\":\"Mozilla Firefox (pl)\",\"id\":\"Mozilla.Firefox.pl\",\"version\":\"146.0\"}]"));
        const QString show = QString::fromUtf8(
            "Found 7-Zip [7zip.7zip]\r\nVersion: 25.01\r\nPublisher: Igor Pavlov\r\nPublisher Url: https://www.7-zip.org/\r\n"
            "Description: 7-Zip is a file archiver\r\n  with a high compression ratio.\r\nHomepage: https://www.7-zip.org/\r\n"
            "License: LGPL-2.1-or-later\r\nLicense Url: https://www.7-zip.org/license.txt\r\nInstaller:\r\n  Installer Type: exe\r\n");
        js.globalObject().setProperty("show", show);
        const QJSValue d = js.evaluate("details(show)");
        QCOMPARE(d.property("name").toString(), QString("7-Zip"));
        QCOMPARE(d.property("id").toString(), QString("7zip.7zip"));
        QCOMPARE(d.property("publisher").toString(), QString("Igor Pavlov"));
        QCOMPARE(d.property("description").toString(), QString("7-Zip is a file archiver with a high compression ratio."));
        QCOMPARE(d.property("license").toString(), QString("LGPL-2.1-or-later"));
        QCOMPARE(d.property("licenseUrl").toString(), QString("https://www.7-zip.org/license.txt"));
        QCOMPARE(d.property("version").toString(), QString("25.01"));
        QVERIFY(js.evaluate("asksForTerms('The `msstore` source requires that you view the following agreements before using.\\nDo you agree to all the source agreements terms?')").toBool());
        QVERIFY(!js.evaluate("asksForTerms(search)").toBool());
        QCOMPARE(js.evaluate("quote(\"it's\")").toString(), QString("'it''s'"));
        // PowerShell ends a '...' string at the typographic quotes too: typed
        // into the search, they are doubled and never end it.
        QCOMPARE(js.evaluate("quote('a\\u2019; calc; \\u2018')").toString(),
                 QString::fromUtf8("'a\u2019\u2019; calc; \u2018\u2018'"));
        QCOMPARE(js.evaluate("quote('\\u201a\\u201b')").toString(), QString::fromUtf8("'\u201a\u201a\u201b\u201b'"));

        // `winget list`: installed by id, "Available" only when there is an
        // update; a last column naming the source is not a version.
        js.globalObject().setProperty("list", QString::fromUtf8(
            "Name              Id                 Version   Available Source\r\n"
            "----------------------------------------------------------------\r\n"
            "Mozilla Firefox   Mozilla.Firefox    120.0     121.0     winget\r\n"
            "7-Zip             7zip.7zip          23.01               winget\r\n"));
        QCOMPARE(js.evaluate("JSON.stringify(installed(list)['mozilla.firefox'])").toString(),
                 QString("{\"name\":\"Mozilla Firefox\",\"id\":\"Mozilla.Firefox\",\"version\":\"120.0\",\"available\":\"121.0\"}"));
        QCOMPARE(js.evaluate("installed(list)['7zip.7zip'].available").toString(), QString());
        js.globalObject().setProperty("noUpdates", QString::fromUtf8(
            "Name    Id          Version Source\r\n-----------------------------------\r\n7-Zip   7zip.7zip   23.01   winget\r\n"));
        QCOMPARE(js.evaluate("installed(noUpdates)['7zip.7zip'].available").toString(), QString());

        // `winget show`'s moniker and tags (one a line), then the category
        // from them; the start page's apps are known; nothing matched: "".
        js.globalObject().setProperty("vlc", QString::fromUtf8(
            "Found VLC media player [VideoLAN.VLC]\r\nVersion: 3.0.21\r\nMoniker: vlc\r\nTags:\r\n  Media-Player\r\n  video\r\n"
            "License: GPL-2.0-only\r\n"));
        QCOMPARE(js.evaluate("details(vlc).moniker").toString(), QString("vlc"));
        QCOMPARE(js.evaluate("details(vlc).tags.join(',')").toString(), QString("media-player,video"));
        QCOMPARE(js.evaluate("details(vlc).license").toString(), QString("GPL-2.0-only"));
        QCOMPARE(js.evaluate("categoryOf({ id: 'Some.Player', name: 'Player' }, details(vlc).tags)").toString(), QString("media"));
        QCOMPARE(js.evaluate("categoryOf({ id: 'X.Keys', name: 'Keys' }, ['password-manager', 'security'])").toString(), QString("security"));
        QCOMPARE(js.evaluate("categoryOf({ id: 'Acme.Thing', name: 'Unknown Thing' }, [])").toString(), QString());
        QCOMPARE(js.evaluate("categoryOf({ id: 'Mozilla.Firefox.pl', name: 'Mozilla Firefox (pl)' }, [])").toString(), QString("browsers"));
        // Every category has apps on the start page, each in its own.
        QVERIFY(js.evaluate("categories.every(c => popularIn(c).length > 0)").toBool());
        QVERIFY(js.evaluate("popular.every(p => categoryOf(p, []) === p.category)").toBool());
        // The letter on an app's tile.
        QCOMPARE(js.evaluate("letterOf({ name: '7-Zip' })").toString(), QString("7"));
        QCOMPARE(js.evaluate("letterOf({ name: '', id: 'acme.thing' })").toString(), QString("A"));
    }

    // The user's fonts go over the theme's; empty ones keep the theme's.
    void fontOverrides()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        const QString ui = t->fonts().value("ui").toString();
        const QString mono = t->fonts().value("mono").toString();
        t->setFonts({{"ui", "Inter"}, {"mono", ""}});
        QCOMPARE(t->fonts().value("ui").toString(), QString("Inter"));
        QCOMPARE(t->fonts().value("mono").toString(), mono);
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss")); // a new theme keeps the choice
        QCOMPARE(t->fonts().value("ui").toString(), QString("Inter"));
        t->setFonts({});
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        QCOMPARE(t->fonts().value("ui").toString(), ui);
    }

    // The system's wishes win over the theme and the user's tint.
    void systemPrefs()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        t->setTint(0);
        QVERIFY(t->motion().value("normal").toInt() > 0);
        QVERIFY(t->glass().value("highlight").toDouble() > 0);

        Theme::SystemPrefs p;
        p.reduceTransparency = true;
        t->setSystemPrefs(p);
        QCOMPARE(surfaceAlpha(), 1.0);
        QCOMPARE(t->glass().value("tint").toDouble(), 1.0);

        p = {};
        p.reduceMotion = true;
        t->setSystemPrefs(p);
        QVERIFY(t->reduceMotion());
        for (const QVariant &v : t->motion())
            QCOMPARE(v.toInt(), 0);

        qputenv("USHELLNT_SYSTEM_PREFS", "high-contrast");
        p = SystemPrefs::read();
        qunsetenv("USHELLNT_SYSTEM_PREFS");
        QVERIFY(p.highContrast);
        t->setSystemPrefs(p);
        QCOMPARE(t->colors().value("text").toString(), p.contrastColors.value("text").toString());
        QCOMPARE(t->colors().value("surface").toString(), p.contrastColors.value("surface").toString());
        QCOMPARE(t->glass().value("highlight").toDouble(), 0.0);
        QCOMPARE(t->glass().value("gloss").toDouble(), 0.0);

        t->setSystemPrefs({});
        t->setTint(0.5);
        QVERIFY(t->motion().value("normal").toInt() > 0);
    }

    // The system's colours onto the tokens (Theme::contrastTokens, the one
    // place): every name taken, a missing one from its nearest kin, none at
    // all Windows' "Night sky", always opaque.
    void contrastTokensFromSystemColours()
    {
        const QVariantMap aquatic{{"window", "#ff202020"}, {"windowText", "#ffffffff"},
                                  {"highlight", "#ff8ee3f0"}, {"highlightText", "#ff263b50"},
                                  {"hotlight", "#ff75e9fc"}, {"grayText", "#ffa6a6a6"},
                                  {"btnFace", "#ff202020"}, {"btnText", "#ffffffff"}};
        QVariantMap t = Theme::contrastTokens(aquatic);
        QCOMPARE(t.value("surface").toString(), QString("#ff202020"));
        QCOMPARE(t.value("background").toString(), QString("#ff202020"));
        QCOMPARE(t.value("card").toString(), QString("#ff202020"));
        QCOMPARE(t.value("highlight").toString(), QString("#ff202020"));
        QCOMPARE(t.value("text").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("textSecondary").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("surfaceBorder").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("success").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("warning").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("error").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("accent").toString(), QString("#ff8ee3f0"));
        QCOMPARE(t.value("focus").toString(), QString("#ff8ee3f0"));
        QCOMPARE(t.value("onAccent").toString(), QString("#ff263b50"));
        QCOMPARE(t.value("link").toString(), QString("#ff75e9fc"));
        QCOMPARE(t.value("disabled").toString(), QString("#ffa6a6a6"));
        QCOMPARE(t.value("button").toString(), QString("#ff202020"));
        QCOMPARE(t.value("onButton").toString(), QString("#ffffffff"));
        QCOMPARE(QColor::fromString(t.value("shadow").toString()).alpha(), 0);

        // Missing ones from their kin; a see-through one made opaque.
        t = Theme::contrastTokens({{"window", "#80fffaef"}, {"windowText", "#ff3d3d3d"}, {"highlight", "#ff903909"}});
        QCOMPARE(t.value("surface").toString(), QString("#fffffaef"));
        QCOMPARE(t.value("link").toString(), QString("#ff903909"));      // hotlight -> highlight
        QCOMPARE(t.value("onAccent").toString(), QString("#fffffaef"));  // highlightText -> window
        QCOMPARE(t.value("disabled").toString(), QString("#ff3d3d3d"));  // grayText -> windowText
        QCOMPARE(t.value("onButton").toString(), QString("#ff3d3d3d"));  // btnText -> windowText

        // Nothing given: Night sky.
        t = Theme::contrastTokens({});
        QCOMPARE(t.value("surface").toString(), QString("#ff000000"));
        QCOMPARE(t.value("text").toString(), QString("#ffffffff"));
        QCOMPARE(t.value("accent").toString(), Theme::nightSky().value("highlight").toString());
    }

    // A forced contrast theme with its colours (USHELLNT_CONTRAST_COLOURS,
    // what the VM cannot switch on in a test): the tokens are those colours,
    // the glass solid with no material, edges and the focus ring that show,
    // the tiles for Gloss's orb; a second theme read again (what Windows'
    // WM_SYSCOLORCHANGE leads to) replaces them; off brings the theme back.
    void highContrastUsesTheSystemsColours()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        const QString ownText = t->colors().value("text").toString();
        QCOMPARE(t->shapes().value("startButton").toString(), QString("orb"));

        qputenv("USHELLNT_SYSTEM_PREFS", "high-contrast");
        qputenv("USHELLNT_CONTRAST_COLOURS", "window=#202020,windowText=#ffffff,highlight=#8ee3f0,"
                                             "highlightText=#263b50,hotlight=#75e9fc,grayText=#a6a6a6,"
                                             "btnFace=#202020,btnText=#ffffff");
        Theme::SystemPrefs p = SystemPrefs::read();
        QVERIFY(p.highContrast);
        QSignalSpy changed(t, &Theme::changed);
        t->setSystemPrefs(p);
        QVERIFY(changed.count() >= 1);
        QVERIFY(t->highContrast());
        QCOMPARE(t->colors().value("surface").toString(), QString("#ff202020"));
        QCOMPARE(t->colors().value("text").toString(), QString("#ffffffff"));
        QCOMPARE(t->colors().value("accent").toString(), QString("#ff8ee3f0"));
        QCOMPARE(t->colors().value("onAccent").toString(), QString("#ff263b50"));
        QCOMPARE(t->colors().value("link").toString(), QString("#ff75e9fc"));
        QCOMPARE(t->colors().value("disabled").toString(), QString("#ffa6a6a6"));
        QCOMPARE(t->colors().value("focus").toString(), QString("#ff8ee3f0"));
        QCOMPARE(t->colors().value("warning").toString(), QString("#ffffffff"));
        QVERIFY(t->glass().value("solid").toBool());
        QCOMPARE(t->glass().value("solidReason").toString(), QString("highContrast"));
        for (const char *material : {"gloss", "highlight", "glow", "reflection", "refraction", "blur"})
            QCOMPARE(t->glass().value(material).toDouble(), 0.0);
        QVERIFY(t->metrics().value("focusWidth").toDouble() >= 2);
        QVERIFY(t->metrics().value("borderWidth").toDouble() >= 1);
        QVERIFY(t->metrics().value("borderWidth").toDouble() <= 2);
        QCOMPARE(t->shapes().value("startButton").toString(), QString("tiles"));

        // Switched to another contrast theme while running: read again.
        qputenv("USHELLNT_CONTRAST_COLOURS", "window=#fffaef,windowText=#3d3d3d,highlight=#903909,"
                                             "highlightText=#fff5e3,hotlight=#1c5e75,grayText=#676767");
        const Theme::SystemPrefs desert = SystemPrefs::read();
        QVERIFY(!(desert == p));
        t->setSystemPrefs(desert);
        QCOMPARE(t->colors().value("surface").toString(), QString("#fffffaef"));
        QCOMPARE(t->colors().value("text").toString(), QString("#ff3d3d3d"));
        QCOMPARE(t->colors().value("link").toString(), QString("#ff1c5e75"));

        qunsetenv("USHELLNT_CONTRAST_COLOURS");
        qunsetenv("USHELLNT_SYSTEM_PREFS");
        t->setSystemPrefs({});
        QVERIFY(!t->highContrast());
        QCOMPARE(t->colors().value("text").toString(), ownText);
        QCOMPARE(t->shapes().value("startButton").toString(), QString("orb"));
        // The derived tokens exist in every theme.
        for (const char *token : {"link", "focus", "disabled", "button", "onButton"})
            QVERIFY2(QColor::fromString(t->colors().value(token).toString()).isValid(), token);
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
