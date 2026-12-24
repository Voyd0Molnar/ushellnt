// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Glass that holds up (ROADMAP 0.8, "From the forums"): the text on a bar
// keeps 4.5:1 over a light, a dark and a busy backdrop with the gloss, the
// reflection and the environment tint counted; the glass goes solid on its
// own when it must, fades its effects when even solid is not enough, follows
// the system's "no transparency" and high contrast, measures the wallpaper
// under a reserving bar only, and never takes colour from the icons on it.
// The wallpaper is read away from the interface's thread, placed as Windows
// places it (fill, fit, stretch, tile, center, span; a picture per screen;
// a desktop of one colour; a slideshow is anything); the least tint the
// Glass slider can show drops over a calm wallpaper and rises over a busy
// one; Gloss puts a halo behind the bar's text over a busy backdrop only.
// Fake wallpapers only: pictures written here, given through the prefs or
// USHELLNT_WALLPAPER - never the machine's own.

#include "host.h"
#include "testtime.h"
#include "serviceregistry.h"
#include "surface.h"
#include "theme.h"

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <functional>
#include <tuple>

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

namespace {

double lin(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
double lum(double r, double g, double b)
{
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b);
}
double grey(double l)
{
    return l <= 0.0031308 ? 12.92 * l : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
}

// Worked out here on its own, as GlassSurface.qml draws it: the surface at
// `alpha` over a grey backdrop of luminance `backdrop`, the tint, then white
// where the text sits (the gloss at 30 % of the height, the reflection at
// 70 %); the lower of the two ratios against `text`.
double textContrast(const QVariantMap &plan, const QColor &surface, const QColor &text, const QColor &tint,
                    double backdrop)
{
    const double a = plan.value("alpha").toDouble();
    const double e = plan.value("environment").toDouble();
    const double g = grey(backdrop);
    double worst = 100;
    for (const double w : {0.292 * plan.value("gloss").toDouble(), 0.065 * plan.value("reflection").toDouble()}) {
        double c[3] = {a * surface.redF() + (1 - a) * g, a * surface.greenF() + (1 - a) * g,
                       a * surface.blueF() + (1 - a) * g};
        if (tint.isValid()) {
            c[0] = e * tint.redF() + (1 - e) * c[0];
            c[1] = e * tint.greenF() + (1 - e) * c[1];
            c[2] = e * tint.blueF() + (1 - e) * c[2];
        }
        for (double &v : c)
            v = w + (1 - w) * v;
        const double l1 = lum(c[0], c[1], c[2]);
        const double l2 = lum(text.redF(), text.greenF(), text.blueF());
        worst = qMin(worst, (qMax(l1, l2) + 0.05) / (qMin(l1, l2) + 0.05));
    }
    return worst;
}

QJsonObject themeTokens(const QString &id)
{
    QFile f(QStringLiteral(TEST_SOURCE "/themes/%1/tokens.json").arg(id));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

} // namespace

class TestGlass : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // A picture: `top` over the upper half, `bottom` under it, or stripes
    // of black and white (busy) when `busy`.
    QString wallpaper(const QString &name, const QColor &top, const QColor &bottom, bool busy = false)
    {
        QImage image(400, 200, QImage::Format_RGB32);
        if (busy) {
            for (int x = 0; x < image.width(); ++x)
                for (int y = 0; y < image.height(); ++y)
                    image.setPixelColor(x, y, (x / 4) % 2 ? Qt::white : Qt::black);
        } else {
            QPainter p(&image);
            p.fillRect(0, 0, 400, 100, top);
            p.fillRect(0, 100, 400, 100, bottom);
        }
        const QString path = m_dir.filePath(name);
        image.save(path);
        return path;
    }
    void setWallpaper(const QString &path)
    {
        Theme::SystemPrefs p = Theme::instance()->systemPrefs();
        p.wallpaper = path;
        Theme::instance()->setSystemPrefs(p);
    }
    // Theme::backdrop once the picture is read (it is read on the thread
    // pool: the first ask says "reading").
    static QVariantMap settled(const QRectF &screen, const QRectF &area, const QString &screenName = QString())
    {
        QVariantMap b = Theme::instance()->backdrop(screen, area, screenName);
        for (int i = 0; i < 300 && b.value("reading").toBool(); ++i) {
            QTest::qWait(10);
            b = Theme::instance()->backdrop(screen, area, screenName);
        }
        return b;
    }

    void start(const QString &menuBarMode)
    {
        const QJsonObject layout{
            {"surfaces", QJsonArray{QJsonObject{{"plugin", "ushellnt.menubar"}, {"edge", "top"}, {"mode", menuBarMode}},
                                    QJsonObject{{"plugin", "ushellnt.dock"}, {"edge", "bottom"}}}}};
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(layout).toJson());
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(), qPrintable(m_host->services()->notAvailable()),
                                  TestTime::ms(20000));
    }
    // A dock with the apps widget (in "center") and a clock (in "end"),
    // the mock provider's windows and pins on it.
    void startDockWithApps()
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"sl" "ots\": {"
                " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"id\": \"apps\" } ],"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.clock\", \"id\": \"clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(m_host->services()->allAvailable(), qPrintable(m_host->services()->notAvailable()),
                                  TestTime::ms(20000));
    }
    static bool layered(QQuickItem *item)
    {
        const QObject *layer = item->property("layer").value<QObject *>();
        return layer && layer->property("enabled").toBool();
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
    QQuickItem *glass(const char *plugin)
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left" && s->pluginId() == plugin)
                return find(s->contentItem(), [](QQuickItem *i) {
                    return i->objectName() == "glassSurface" && i->isVisible();
                });
        return nullptr;
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_WALLPAPER");
        qunsetenv("USHELLNT_WALLPAPER_POSITION");
        Theme::instance()->setSystemPrefs({});
        Theme::instance()->setTint(0.5);
        Theme::instance()->setDark(false);
        Theme::instance()->load(QString(), {});
    }

    // Light, dark and busy backdrops, every built-in theme, light and dark,
    // with and without the environment tag's red, clear to tinted: the text
    // always holds 4.5:1 with everything on the glass counted.
    void textHolds_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("lo");
        QTest::addColumn<double>("hi");
        QTest::addColumn<bool>("tag");
        for (const char *id : {"ushellnt.theme.liquid", "ushellnt.theme.gloss", "ushellnt.theme.deckle",
                               "ushellnt.theme.jig", "ushellnt.theme.tallow", "ushellnt.theme.nacre"})
            for (const bool dark : {false, true})
                for (const auto &[name, lo, hi] : {std::tuple{"light", 0.85, 1.0}, std::tuple{"dark", 0.0, 0.03},
                                                   std::tuple{"busy", 0.0, 1.0}})
                    for (const bool tag : {false, true})
                        QTest::addRow("%s %s %s%s", id, dark ? "dark" : "light", name, tag ? " PROD" : "")
                            << QString::fromLatin1(id) << dark << lo << hi << tag;
    }
    void textHolds()
    {
        QFETCH(QString, theme);
        QFETCH(bool, dark);
        QFETCH(double, lo);
        QFETCH(double, hi);
        QFETCH(bool, tag);
        Theme *t = Theme::instance();
        t->load(theme, themeTokens(theme));
        t->setDark(dark);
        const QColor red("#d70015");
        for (const double tint : {0.0, 0.5, 1.0}) {
            t->setTint(tint);
            const QVariantMap plan = t->glassOver(lo, hi, tag ? red : QColor(), dark ? 0.3 : 0.22);
            QVERIFY(plan.value("legible").toBool());
            const QColor surface = QColor::fromString(t->colors().value("surface").toString());
            const QColor text = QColor::fromString(t->colors().value("text").toString());
            QVERIFY2(plan.value("contrast").toDouble() >= 4.5, qPrintable(QString::number(plan.value("contrast").toDouble())));
            for (const double behind : {lo, hi}) {
                const double c = textContrast(plan, surface, text, tag ? red : QColor(), behind);
                QVERIFY2(c >= 4.45, qPrintable(QStringLiteral("tint %1, behind %2: %3").arg(tint).arg(behind).arg(c)));
            }
            // Never below what the user asked for.
            QVERIFY(plan.value("alpha").toDouble() >= (tint >= 1 ? 1.0 : 0.0));
            // A dark dock's lighter glass: lighter, and the text holds as well.
            if (dark) {
                const QVariantMap lifted = t->glassOver(lo, hi, tag ? red : QColor(), 0.3, 0.12);
                QVERIFY(lifted.value("legible").toBool());
                QVERIFY2(lifted.value("contrast").toDouble() >= 4.5, qPrintable(lifted.value("contrast").toString()));
                QVERIFY(QColor::fromString(lifted.value("surface").toString()).lightnessF()
                        > QColor::fromString(plan.value("surface").toString()).lightnessF() + 0.03);
            }
        }
    }

    // A calm wallpaper lets the glass be clearer than the worst case; a busy
    // one never makes it less opaque than the worst case.
    void calmIsClearerBusyIsNot()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.liquid", themeTokens("ushellnt.theme.liquid"));
        t->setDark(true); // light text
        t->setTint(0);
        const double worst = t->glassOver(0, 1, QColor(), 0).value("alpha").toDouble();
        const double calm = t->glassOver(0.0, 0.02, QColor(), 0).value("alpha").toDouble();
        const double busy = t->glassOver(0.0, 1.0, QColor(), 0).value("alpha").toDouble();
        QVERIFY2(calm < worst, qPrintable(QStringLiteral("%1 / %2").arg(calm).arg(worst)));
        QCOMPARE(busy, worst);
        // Light text over a white wallpaper: much more glass.
        QVERIFY(t->glassOver(0.95, 1.0, QColor(), 0).value("alpha").toDouble() > calm);
        // colors.surface is the worst case.
        QCOMPARE(qRound(QColor::fromString(t->colors().value("surface").toString()).alphaF() * 100), qRound(worst * 100));
    }

    // The order of the steps: opacity first; when even solid is not enough
    // the gloss and the reflection fade; then the tint; colours that can
    // never hold give a solid glass with no effects, marked not legible.
    void solidThenEffectsFade()
    {
        const QColor blue("#336a93");
        const QColor white("#ffffff");
        // A little gloss: more opacity is enough.
        QVariantMap plan = Theme::glassPlan(blue, 0.3, white, QColor(), 0.2, 0, QColor(), 0, 0, 1);
        QVERIFY(plan.value("legible").toBool());
        QVERIFY(plan.value("alpha").toDouble() > 0.3);
        QCOMPARE(plan.value("gloss").toDouble(), 0.2);
        // Full gloss on a mid blue: solid, and the gloss fades.
        plan = Theme::glassPlan(blue, 0.3, white, QColor(), 1.0, 1.0, QColor(), 0, 0, 1);
        QVERIFY(plan.value("legible").toBool());
        QVERIFY(plan.value("solid").toBool());
        QVERIFY(plan.value("gloss").toDouble() < 1.0);
        QVERIFY(plan.value("contrast").toDouble() >= 4.5);
        // A light tint on a surface that only just holds: the tint fades last.
        const QColor navy("#1a3a52");
        plan = Theme::glassPlan(navy, 1.0, white, QColor(), 0, 0, QColor("#ffd0d0"), 0.6, 0, 1);
        QVERIFY(plan.value("legible").toBool());
        QVERIFY(plan.value("environment").toDouble() < 0.6);
        // White text on white glass: nothing helps.
        plan = Theme::glassPlan(white, 0.5, white, QColor(), 0.8, 0.6, QColor(), 0, 0, 1);
        QVERIFY(!plan.value("legible").toBool());
        QVERIFY(plan.value("solid").toBool());
        QCOMPARE(plan.value("gloss").toDouble(), 0.0);
        QCOMPARE(plan.value("reflection").toDouble(), 0.0);
    }

    // A grey text whose luminance lies inside what is behind must not pass
    // because black and white each pass: somewhere the glass matches it.
    void textInsideTheBackdropFails()
    {
        // #767676 (luminance 0.18) reads at 4.5:1 over pure black and over
        // pure white, yet a clear glass over a mid grey would hide it.
        const QColor black("#000000");
        const QColor midGrey("#767676");
        QCOMPARE(Theme::legibleAlpha(black, midGrey, 4.5), 0.0); // black and white alone pass at 0
        const QVariantMap plan = Theme::glassPlan(black, 0, midGrey, QColor(), 0, 0, QColor(), 0, 0, 1);
        QVERIFY2(plan.value("alpha").toDouble() > 0.9, qPrintable(QString::number(plan.value("alpha").toDouble())));
        QVERIFY(plan.value("contrast").toDouble() >= 4.5);
    }

    // The Gloss theme counts its own gloss: worst-case glass and
    // Theme.glass say what is shown.
    void glossThemeCountsItsGloss()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        for (const bool dark : {false, true}) {
            t->setDark(dark);
            const QVariantMap glass = t->glass();
            QVERIFY(glass.value("contrast").toDouble() >= 4.5);
            QVERIFY(glass.value("shownGloss").toDouble() <= glass.value("gloss").toDouble());
            QVERIFY(glass.value("shownReflection").toDouble() <= glass.value("reflection").toDouble());
            QCOMPARE(glass.value("solid").toBool(),
                     QColor::fromString(t->colors().value("surface").toString()).alphaF() >= 1);
        }
    }

    // The system's wishes: no transparency means solid; high contrast means
    // solid in the system's colours with no gloss at all.
    void systemWishes()
    {
        Theme *t = Theme::instance();
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        t->setTint(0);
        Theme::SystemPrefs p;
        p.reduceTransparency = true;
        t->setSystemPrefs(p);
        QVERIFY(t->glass().value("solid").toBool());
        QVERIFY(t->glassOver(0, 0.02, QColor(), 0).value("solid").toBool()); // a calm wallpaper changes nothing
        p = {};
        p.highContrast = true;
        p.contrastColors = {{"surface", "#ff000000"}, {"text", "#ffffffff"}, {"textSecondary", "#ffffff00"}};
        t->setSystemPrefs(p);
        QVERIFY(t->glass().value("solid").toBool());
        QCOMPARE(t->glass().value("shownGloss").toDouble(), 0.0);
        QCOMPARE(t->glass().value("shownReflection").toDouble(), 0.0);
        const QVariantMap plan = t->glassOver(0, 1, QColor("#d70015"), 0.3);
        QCOMPARE(plan.value("gloss").toDouble(), 0.0);
        // No wallpaper reading in high contrast.
        p.wallpaper = wallpaper("hc.png", Qt::black, Qt::black);
        t->setSystemPrefs(p);
        QVERIFY(!t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30)).value("known").toBool());
    }

    // The wallpaper under an area, the picture filling the screen.
    void backdropFromTheWallpaper()
    {
        Theme *t = Theme::instance();
        QVERIFY(!t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30)).value("known").toBool());
        setWallpaper(m_dir.filePath("no-such.png"));
        QVERIFY(!t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30)).value("known").toBool());

        setWallpaper(wallpaper("half.png", Qt::black, Qt::white));
        // Not read here: the first ask starts it and says so.
        const QVariantMap first = t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(!first.value("known").toBool());
        QVERIFY(first.value("reading").toBool());
        const QVariantMap top = settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(top.value("known").toBool());
        QVERIFY(top.value("hi").toDouble() < 0.05);
        const QVariantMap bottom = t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 1030, 1920, 50));
        QVERIFY(bottom.value("lo").toDouble() > 0.9);
        const QVariantMap across = t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(800, 300, 300, 400));
        QVERIFY(across.value("lo").toDouble() < 0.05);
        QVERIFY(across.value("hi").toDouble() > 0.9);
        // Desktop coordinates: a second screen to the right.
        const QVariantMap right = t->backdrop(QRectF(1920, 0, 1707, 960), QRectF(1920, 0, 1707, 30));
        QVERIFY(right.value("known").toBool());
        QVERIFY(right.value("hi").toDouble() < 0.05);
        // Off the screen: unknown.
        QVERIFY(!t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(5000, 0, 10, 10)).value("known").toBool());

        // The pure function: "Fill" crops the long side and keeps the short.
        QImage tall(100, 400, QImage::Format_RGB32);
        tall.fill(Qt::white);
        QPainter(&tall).fillRect(0, 0, 100, 10, Qt::black); // cut off on a wide screen
        const auto range = Theme::luminanceUnder(tall, QSizeF(1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(range.first > 0.9);
    }

    // Placed as Windows places it. A 400x200 picture, black on its left
    // half and white on its right, on a 1920x1080 screen.
    void placedAsWindowsPlacesIt()
    {
        QImage halves(400, 200, QImage::Format_RGB32);
        halves.fill(Qt::white);
        QPainter(&halves).fillRect(0, 0, 200, 200, Qt::black);
        const QSizeF screen(1920, 1080);
        const QColor red("#c00000");
        const double redL = lum(red.redF(), red.greenF(), red.blueF());
        auto under = [&](const QString &position, const QRectF &area, const QColor &desktop = QColor()) {
            return Theme::luminanceUnder(halves, screen, area, position, QSize(400, 200), 1, desktop);
        };
        // Fill: cropped top and bottom; the left quarter is black.
        QVERIFY(under("fill", QRectF(0, 0, 400, 30)).second < 0.05);
        // Stretch: the same halves, squeezed.
        QVERIFY(under("stretch", QRectF(0, 0, 900, 30)).second < 0.05);
        QVERIFY(under("stretch", QRectF(1000, 0, 900, 30)).first > 0.9);
        // Fit: 1920x960, centred - the desktop's colour in the 60 px above.
        const auto fitTop = under("fit", QRectF(0, 0, 1920, 50), red);
        QVERIFY(qAbs(fitTop.first - redL) < 0.01 && qAbs(fitTop.second - redL) < 0.01);
        QVERIFY(under("fit", QRectF(0, 0, 1920, 50)).first < 0); // no colour known: nothing there
        // Center: the picture at its own size in the middle; the menu bar
        // sees only the desktop.
        const auto centerTop = under("center", QRectF(0, 0, 1920, 30), red);
        QVERIFY(qAbs(centerTop.second - redL) < 0.01);
        QVERIFY(under("center", QRectF(760, 440, 190, 200)).second < 0.05); // its black half
        // Tile: again and again from the top left - black, white, black ...
        const auto tiles = under("tile", QRectF(0, 0, 1920, 30));
        QVERIFY(tiles.first < 0.05 && tiles.second > 0.9);
        QVERIFY(under("tile", QRectF(400, 0, 190, 30)).second < 0.05); // the second tile's black half
        // A picture read smaller keeps its own size on the screen.
        QImage small = halves.scaled(100, 50);
        QVERIFY(Theme::luminanceUnder(small, screen, QRectF(760, 440, 190, 200), "center", QSize(400, 200), 1, red)
                    .second < 0.05);
        // A screen at 150 %: "center" shows it at 267x133 there.
        QVERIFY(Theme::luminanceUnder(halves, screen, QRectF(760, 440, 190, 200), "center", QSize(400, 200), 1.5, red)
                    .second > redL - 0.01);
    }

    // Through the theme: a desktop of one colour is known; a slideshow is
    // anything; a picture of its own per screen.
    void desktopsOfTheirOwn()
    {
        Theme *t = Theme::instance();
        Theme::SystemPrefs p;
        p.desktopColour = QColor("#202020");
        t->setSystemPrefs(p);
        const QVariantMap colour = t->backdrop(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(colour.value("known").toBool());
        QCOMPARE(colour.value("lo").toDouble(), colour.value("hi").toDouble());
        QVERIFY(colour.value("hi").toDouble() < 0.05);

        p.wallpaper = wallpaper("white.png", Qt::white, Qt::white);
        p.wallpaperSlideshow = true;
        t->setSystemPrefs(p);
        QVERIFY(!settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30)).value("known").toBool());

        p.wallpaperSlideshow = false;
        p.screenWallpapers = {{"left", wallpaper("black.png", Qt::black, Qt::black)}, {"right", p.wallpaper}};
        t->setSystemPrefs(p);
        QVERIFY(settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30), "left").value("hi").toDouble() < 0.05);
        QVERIFY(settled(QRectF(1920, 0, 1707, 960), QRectF(1920, 0, 1707, 30), "right").value("lo").toDouble() > 0.9);
        // A screen not in the list: the one wallpaper.
        QVERIFY(settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30), "other").value("lo").toDouble() > 0.9);

        // "span": one picture over both screens (3627 wide), black on the
        // left half - all of the left screen's top.
        QImage halves(400, 200, QImage::Format_RGB32);
        halves.fill(Qt::white);
        QPainter(&halves).fillRect(0, 0, 200, 200, Qt::black);
        const QString spanned = m_dir.filePath("span.png");
        QVERIFY(halves.save(spanned));
        p = {};
        p.wallpaper = spanned;
        p.wallpaperPosition = "span";
        t->setSystemPrefs(p);
        QVERIFY(settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1700, 30), "left").value("hi").toDouble() < 0.05);
        QVERIFY(settled(QRectF(1920, 0, 1707, 960), QRectF(1920, 0, 1707, 30), "right").value("lo").toDouble() > 0.9);
    }

    // The least tint the slider can show: over a calm dark wallpaper it is
    // lower than over anything, over a busy one it is the same - for the
    // light text of a dark theme.
    void floorFollowsTheWallpaper()
    {
        Theme *t = Theme::instance();
        t->setDark(true);
        const double anything = t->glass().value("tintFloor").toDouble();
        QCOMPARE(t->tintFloorOver(0, 1), anything);
        QVERIFY(anything > 0); // the default dark glass needs some tint over white

        setWallpaper(wallpaper("calm-dark.png", QColor("#101418"), QColor("#101418")));
        const QVariantMap calm = settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(calm.value("known").toBool());
        const double calmFloor = t->tintFloorOver(calm.value("lo").toDouble(), calm.value("hi").toDouble());
        QVERIFY2(calmFloor < anything, qPrintable(QStringLiteral("%1 / %2").arg(calmFloor).arg(anything)));

        setWallpaper(wallpaper("busy-floor.png", Qt::black, Qt::white, true));
        const QVariantMap busy = settled(QRectF(0, 0, 1920, 1080), QRectF(0, 0, 1920, 30));
        QVERIFY(busy.value("known").toBool());
        const double busyFloor = t->tintFloorOver(busy.value("lo").toDouble(), busy.value("hi").toDouble());
        QVERIFY(busyFloor > calmFloor);
        QVERIFY(busyFloor > anything - 0.1); // about the worst case

        // No transparency: solid, whatever is behind.
        Theme::SystemPrefs p = t->systemPrefs();
        p.reduceTransparency = true;
        t->setSystemPrefs(p);
        QCOMPARE(t->tintFloorOver(calm.value("lo").toDouble(), calm.value("hi").toDouble()), 1.0);
    }

    // Gloss's text glow: on a reserving bar over a busy wallpaper (given as
    // USHELLNT_WALLPAPER, as the shell reads it at start), not over a calm
    // one, never without gloss, in Game mode (quiet) or without
    // transparency; the bar's slots carry the halo only while it is on.
    void textGlowOverBusy()
    {
        Theme *t = Theme::instance();
        const QString busy = wallpaper("busy-glow.png", Qt::black, Qt::white, true);
        qputenv("USHELLNT_WALLPAPER", busy.toUtf8());
        start("reserve");
        QCOMPARE(t->systemPrefs().wallpaper, busy);
        t->setTint(0);
        QQuickItem *g = nullptr;
        QTRY_VERIFY((g = glass("ushellnt.menubar")));
        QTRY_VERIFY_WITH_TIMEOUT(g->property("backdrop").toMap().value("known").toBool(), TestTime::ms(3000));
        QVERIFY(g->property("busy").toBool());
        // The default look has no gloss: no glow.
        QCOMPARE(g->property("textGlow").toDouble(), 0.0);

        Surface *bar = nullptr;
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left" && s->pluginId() == "ushellnt.menubar")
                bar = s;
        QVERIFY(bar);
        // A slot without app icons: those never take the halo.
        QQuickItem *slot = find(bar->contentItem(), [](QQuickItem *i) {
            return i->objectName().startsWith("slot:") && !i->property("holdsAppIcons").toBool();
        });
        QVERIFY(slot);
        auto layered = [&] { return slot->property("layer").value<QObject *>()->property("enabled").toBool(); };
        QVERIFY(!layered());
        // The halo needs shaders: the software renderer (the tests' default)
        // gets none, its text would vanish.
        const bool shaders = bar->rendererInterface()->graphicsApi() != QSGRendererInterface::Software;

        // Gloss, light and dark: a glow wherever the glass is not solid
        // (solid glass hides the backdrop), and at least once.
        t->load("ushellnt.theme.gloss", themeTokens("ushellnt.theme.gloss"));
        bool glowed = false;
        for (const bool dark : {false, true}) {
            t->setDark(dark);
            QTRY_VERIFY_WITH_TIMEOUT(g->property("backdrop").toMap().value("known").toBool(), TestTime::ms(3000));
            if (g->property("solid").toBool()) {
                QCOMPARE(g->property("textGlow").toDouble(), 0.0);
                continue;
            }
            QVERIFY(g->property("textGlow").toDouble() > 0);
            QCOMPARE(g->property("halo").toBool(), shaders);
            if (shaders)
                QTRY_VERIFY(layered());
            else
                QVERIFY(!layered());
            glowed = true;
        }
        QVERIFY(glowed);
        t->setDark(false);
        if (g->property("solid").toBool())
            t->setDark(true);

        // Game mode (the bar says it is quiet): none.
        g->setProperty("quiet", true);
        QCOMPARE(g->property("textGlow").toDouble(), 0.0);
        QTRY_VERIFY(!layered());
        g->setProperty("quiet", false);
        QVERIFY(g->property("textGlow").toDouble() > 0);

        // Calm wallpaper: none.
        setWallpaper(wallpaper("calm-glow.png", QColor("#808080"), QColor("#808080")));
        QTRY_VERIFY_WITH_TIMEOUT(!g->property("busy").toBool(), TestTime::ms(3000));
        QCOMPARE(g->property("textGlow").toDouble(), 0.0);
        QTRY_VERIFY(!layered());

        // Busy again, but no transparency: solid, none.
        setWallpaper(busy);
        QTRY_VERIFY_WITH_TIMEOUT(g->property("busy").toBool(), TestTime::ms(3000));
        Theme::SystemPrefs p = t->systemPrefs();
        p.reduceTransparency = true;
        t->setSystemPrefs(p);
        QCOMPARE(g->property("textGlow").toDouble(), 0.0);
    }

    // On a bar: the menu bar reserves its edge, so its glass measures the
    // wallpaper - clearer over a calm one, solid-er over a busy one, the
    // text holding either way. An overlaying bar assumes the worst.
    void onABar()
    {
        Theme *t = Theme::instance();
        start("reserve");
        t->setTint(0);
        // Calm: a wallpaper far from the text's own lightness.
        const QColor calm = t->dark() ? QColor("#101418") : QColor("#f4f4f4");
        setWallpaper(wallpaper("calm.png", calm, calm));
        QQuickItem *g = nullptr;
        QTRY_VERIFY((g = glass("ushellnt.menubar")));
        QCOMPARE(g->property("behind").toString(), QString("wallpaper"));
        // Wait for the measure of this picture, not any measure: before it
        // the backdrop may still be the desktop colour's (no picture yet) -
        // and the calm light one has hi 0.9 already, so "hi > 0.9" alone
        // passed at once over the busy picture with the calm plan still in
        // place (the Windows VM: surfaceAlpha 0).
        const auto backdrop = [g] { return g->property("backdrop").toMap(); };
        const bool dark = t->dark();
        QTRY_VERIFY_WITH_TIMEOUT(backdrop().value("known").toBool()
                                     && (dark ? backdrop().value("hi").toDouble() < 0.1 : backdrop().value("lo").toDouble() > 0.5),
                                 TestTime::ms(3000));
        const double worst = t->glassOver(0, 1, QColor(), 0).value("alpha").toDouble();
        QVERIFY(g->property("contrast").toDouble() >= 4.5);
        const double calmAlpha = g->property("surfaceAlpha").toDouble();
        QVERIFY2(calmAlpha < worst, qPrintable(QStringLiteral("%1 / %2").arg(calmAlpha).arg(worst)));

        setWallpaper(wallpaper("busy.png", Qt::black, Qt::white, true));
        // Black and white stripes, read at 256 px: dark and bright parts
        // both (the calm picture had no dark part).
        QTRY_VERIFY_WITH_TIMEOUT(backdrop().value("known").toBool() && backdrop().value("lo").toDouble() < 0.5
                                     && backdrop().value("hi").toDouble() > 0.9,
                                 TestTime::ms(3000));
        QVERIFY(g->property("contrast").toDouble() >= 4.5);
        // As the plan over what was measured, and clearly more than over the calm one.
        const QVariantMap busy = backdrop();
        const double planned = t->glassOver(busy.value("lo").toDouble(), busy.value("hi").toDouble(), QColor(), 0)
                                   .value("alpha").toDouble();
        QCOMPARE(qRound(g->property("surfaceAlpha").toDouble() * 100), qRound(planned * 100));
        QVERIFY2(g->property("surfaceAlpha").toDouble() > calmAlpha,
                 qPrintable(QStringLiteral("%1 / %2").arg(g->property("surfaceAlpha").toDouble()).arg(calmAlpha)));
        QVERIFY(planned <= worst);

        delete m_host;
        m_host = nullptr;
        start("overlay");
        t->setTint(0);
        setWallpaper(wallpaper("calm2.png", calm, calm));
        QTRY_VERIFY((g = glass("ushellnt.menubar")));
        QCOMPARE(g->property("behind").toString(), QString("anything"));
        QTest::qWait(600);
        QVERIFY(!g->property("backdrop").toMap().value("known").toBool());
        QCOMPARE(qRound(g->property("surfaceAlpha").toDouble() * 100),
                 qRound(t->glassOver(0, 1, QColor(), 0).value("alpha").toDouble() * 100));
    }

    // The three looks of their own colours (Deckle, Jig, Tallow), light and
    // dark: opaque text on panels and cards at 4.5:1 (Jig 7:1), secondary
    // text at 3:1 (Jig 4.5:1), the accent 3:1 off the bar and the cards;
    // Deckle and Jig are paper and metal - no glass effects; Jig at its own
    // tint is solid with its text at 7:1 over anything; Tallow keeps blue
    // low; the wallpaper's hue in the glass keeps the text; the colour
    // scheme of the same name gives the theme's colours.
    void newLooks_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<double>("text");
        QTest::addColumn<double>("secondary");
        for (const auto &[id, text, secondary] : {std::tuple{"ushellnt.theme.deckle", 4.5, 3.0},
                                                  std::tuple{"ushellnt.theme.jig", 7.0, 4.5},
                                                  std::tuple{"ushellnt.theme.tallow", 4.5, 3.0}})
            for (const bool dark : {false, true})
                QTest::addRow("%s %s", id, dark ? "dark" : "light") << QString::fromLatin1(id) << dark << text << secondary;
    }
    void newLooks()
    {
        QFETCH(QString, theme);
        QFETCH(bool, dark);
        QFETCH(double, text);
        QFETCH(double, secondary);
        const QJsonObject tokens = themeTokens(theme);
        QVERIFY2(!tokens.isEmpty(), qPrintable(theme));
        Theme *t = Theme::instance();
        t->load(theme, tokens);
        t->setDark(dark);
        t->setTint(0.5);
        const auto colour = [t](const char *name) {
            QColor c = QColor::fromString(t->colors().value(QString::fromLatin1(name)).toString());
            c.setAlphaF(1);
            return c;
        };
        for (const char *ground : {"background", "card", "surface"}) {
            QVERIFY2(Theme::contrast(colour("text"), colour(ground)) >= text, ground);
            QVERIFY2(Theme::contrast(colour("textSecondary"), colour(ground)) >= secondary, ground);
        }
        for (const char *ground : {"card", "surface"})
            QVERIFY2(Theme::contrast(colour("accent"), colour(ground)) >= 3.0, ground);
        for (const char *state : {"error", "success", "warning"})
            QVERIFY2(Theme::contrast(colour(state), colour("card")) >= 3.0, state);
        QVERIFY(t->legible());

        const QString id = theme.section('.', -1);
        if (id != QLatin1String("tallow")) {
            for (const char *effect : {"blur", "gloss", "reflection", "refraction", "glow"})
                QCOMPARE(t->glass().value(QString::fromLatin1(effect)).toDouble(), 0.0);
            QVERIFY(t->glass().value("solid").toBool()); // at its own tint
        }
        if (id == QLatin1String("jig")) {
            const QVariantMap plan = t->glassOver(0, 1, QColor(), 0);
            QVERIFY(plan.value("solid").toBool());
            QVERIFY2(plan.value("contrast").toDouble() >= 7.0, qPrintable(QString::number(plan.value("contrast").toDouble())));
            QVERIFY(t->metrics().value("focusWidth").toInt() >= 3);
            QVERIFY(t->metrics().value("radius").toInt() <= 4);
            QVERIFY(Theme::contrast(colour("surfaceBorder"), colour("card")) >= 3.0); // edges you can see
        }
        if (id == QLatin1String("tallow")) {
            // Little blue: the colours it is seen in most lean warm.
            for (const char *name : {"text", "background", "card", "surface", "accent"})
                QVERIFY2(colour(name).blueF() < colour(name).redF(), name);
            // Dimmed, not clear: more glass than the default theme's, and still glass.
            QVERIFY(t->glass().value("blur").toDouble() > 0);
        }

        // The wallpaper's hue in the glass (a blue one, the hardest for
        // Tallow): the text still reads at 4.5:1 on the bar.
        t->setGlassColour(QColor("#2a6fdb"));
        QVERIFY2(Theme::contrast(colour("text"), colour("surface")) >= 4.5, qPrintable(t->colors().value("surface").toString()));
        t->setGlassColour(QColor());

        // The colour scheme of the same name over the default theme: the same
        // text and accent as the theme's own.
        QFile f(QStringLiteral(TEST_SOURCE "/core/theme/colors/%1.json").arg(id));
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
        bool schemeDark = dark;
        QStringList errors;
        const QJsonObject scheme = QJsonDocument::fromJson(f.readAll()).object();
        Theme::schemeColors(scheme, &schemeDark, &errors);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
        const QColor themeText = colour("text");
        const QColor themeAccent = colour("accent");
        t->load(QString(), {});
        t->setDark(dark);
        t->setScheme(scheme);
        QCOMPARE(colour("text").rgb(), themeText.rgb());
        QCOMPARE(colour("accent").rgb(), themeAccent.rgb());
        t->setScheme({});
    }

    // Solid on its own, and why: the system's wishes, the user's full tint,
    // colours that never hold, and a backdrop no clearer glass can take -
    // Theme.glass for the worst case and glassOver() for a bar's own.
    void solidSaysWhy()
    {
        Theme *t = Theme::instance();
        // Full gloss and reflection on Gloss's mid blue: over anything only
        // solid glass keeps the white text at 4.5:1.
        QJsonObject tokens = themeTokens("ushellnt.theme.gloss");
        QJsonObject glass = tokens.value("glass").toObject();
        glass.insert("gloss", 1.0);
        glass.insert("reflection", 1.0);
        tokens.insert("glass", glass);
        t->load("ushellnt.theme.gloss", tokens);
        t->setDark(false);
        t->setTint(0);
        QVariantMap plan = t->glassOver(0, 1, QColor(), 0);
        QVERIFY(plan.value("legible").toBool());
        QVERIFY(plan.value("solid").toBool());
        QCOMPARE(plan.value("solidReason").toString(), QString("backdrop"));
        QCOMPARE(t->glass().value("solidReason").toString(), QString("backdrop"));
        QVERIFY(plan.value("contrast").toDouble() >= 4.5);
        // The user's own full tint is a wish, not a failure.
        t->setTint(1);
        QCOMPARE(t->glassOver(0, 1, QColor(), 0).value("solidReason").toString(), QString("tinted"));
        t->setTint(0);
        // Not solid: no reason.
        QCOMPARE(t->solidReason({{"solid", false}}), QString());

        // The system's wishes win, whatever is behind (a calm backdrop too).
        Theme::SystemPrefs p;
        p.energySaver = true;
        t->setSystemPrefs(p);
        QVERIFY(t->energySaver());
        plan = t->glassOver(0, 0.02, QColor(), 0);
        QVERIFY(plan.value("solid").toBool());
        QCOMPARE(plan.value("solidReason").toString(), QString("energySaver"));
        QCOMPARE(t->glass().value("solidReason").toString(), QString("energySaver"));
        QCOMPARE(t->tintFloorOver(0, 0.02), 1.0);
        p = {};
        p.reduceTransparency = true;
        t->setSystemPrefs(p);
        QCOMPARE(t->glassOver(0, 1, QColor(), 0).value("solidReason").toString(), QString("transparency"));
        p = {};
        p.highContrast = true;
        p.contrastColors = {{"surface", "#ff000000"}, {"text", "#ffffffff"}, {"textSecondary", "#ffffff00"}};
        t->setSystemPrefs(p);
        QCOMPARE(t->glass().value("solidReason").toString(), QString("highContrast"));
        t->setSystemPrefs({});

        // Text the colour of its own surface: nothing helps, the theme says so.
        QJsonObject colours = tokens.value("colors").toObject();
        QJsonObject light = colours.value("light").toObject();
        light.insert("text", "#336a93");
        colours.insert("light", light);
        tokens.insert("colors", colours);
        t->load("ushellnt.theme.gloss", tokens);
        plan = t->glassOver(0, 1, QColor(), 0);
        QVERIFY(!plan.value("legible").toBool());
        QCOMPARE(plan.value("solidReason").toString(), QString("theme"));
    }

    // On the dock: the glass takes its colour from the theme and what is
    // behind only, never from the icons on it; each app icon is drawn as
    // its app made it - no layer (mask, halo, recolouring) on it or above
    // it, nothing under it in its button, not cropped; and the slot holding
    // the apps never takes the text halo, even when the bar asks for it.
    void iconsAsTheirAppsDrewThem()
    {
        Theme *t = Theme::instance();
        startDockWithApps();
        QQuickItem *root = m_host->surfaces().first()->contentItem();
        QQuickItem *button = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((button = find(root, [](QQuickItem *i) {
                                      return i->objectName().startsWith("app:") && i->isVisible();
                                  })),
                                 5000);
        QQuickItem *face = find(button, [](QQuickItem *i) { return i->objectName() == "face"; });
        QVERIFY(face);
        QVERIFY(!face->childItems().isEmpty());
        QQuickItem *icon = face->childItems().first();
        QCOMPARE(QByteArray(icon->metaObject()->className()).startsWith("QQuickImage"), true);
        QCOMPARE(icon->property("fillMode").toInt(), 1); // Image.PreserveAspectFit: never cropped to a shape
        QVERIFY(!face->clip());
        for (QQuickItem *i = icon; i && i != root; i = i->parentItem())
            QVERIFY2(!layered(i), qPrintable(QString::fromLatin1(i->metaObject()->className()) + " " + i->objectName()));

        // The glass: the theme's own plan over what is behind it.
        QQuickItem *g = find(root, [](QQuickItem *i) { return i->objectName() == "glassSurface" && i->isVisible(); });
        QVERIFY(g);
        const QVariantMap b = g->property("backdrop").toMap();
        const bool wallpaper = g->property("behind").toString() == "wallpaper" && b.value("known").toBool();
        const QVariantMap own = t->glassOver(wallpaper ? b.value("lo").toDouble() : 0,
                                             wallpaper ? b.value("hi").toDouble() : 1, QColor(Qt::transparent),
                                             t->dark() ? 0.3 : 0.22);
        QCOMPARE(g->property("plan").toMap().value("surface").toString(), own.value("surface").toString());

        // The apps' slot: no halo over app icons. The clock's may have one.
        QQuickItem *apps = find(root, [](QQuickItem *i) { return i->objectName() == "slot:center"; });
        QQuickItem *clock = find(root, [](QQuickItem *i) { return i->objectName() == "slot:end"; });
        QVERIFY(apps && clock);
        QTRY_VERIFY(apps->property("holdsAppIcons").toBool());
        QVERIFY(!clock->property("holdsAppIcons").toBool());
        apps->setProperty("halo", true);
        apps->setProperty("haloStrength", 1.0);
        QVERIFY(!layered(apps));
        apps->setProperty("halo", false);
        apps->setProperty("haloStrength", 0.0);
    }

    // Icons are left as they are: nothing on the dock or the app buttons
    // recolours, masks or tiles them, and the glass samples no icon. A
    // guard over the QML: these would all be ways to do it.
    void iconsLeftAsTheyAre()
    {
        const QStringList files{"plugins/ushellnt.dock/Dock.qml", "plugins/ushellnt.widget.apps/Apps.qml",
                                "core/theme/GlassSurface.qml", "core/theme/Capsule.qml", "core/theme/Glow.qml"};
        const QStringList forbidden{"MultiEffect", "ColorOverlay", "colorization", "OpacityMask", "maskSource",
                                    "layer.effect", "grabToImage", "Accent.fromImage", "ShaderEffect"};
        for (const QString &name : files) {
            QFile f(QStringLiteral(TEST_SOURCE "/") + name);
            QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(name));
            const QString text = QString::fromUtf8(f.readAll());
            for (const QString &word : forbidden)
                QVERIFY2(!text.contains(word), qPrintable(name + ": " + word));
        }
    }
};

QTEST_MAIN(TestGlass)
#include "tst_glass.moc"
