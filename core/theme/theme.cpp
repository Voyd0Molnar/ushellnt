// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "theme.h"
#include "fontfaces.h"
#include "pointerwatch.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <QColor>
#include <QDateTime>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImageReader>
#include <QOperatingSystemVersion>
#include <QQuickItem>
#include <QQuickWindow>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QQmlEngine>
#include <QScreen>
#include <QThreadPool>

namespace {

// Neutral defaults: every token a widget may read exists, whatever the theme.
const char kDefaults[] = R"JSON({
  "colors": {
    "light": {
      "surface": "#d9f5f5f7", "surfaceBorder": "#40ffffff", "highlight": "#99ffffff",
      "text": "#1c1c1e", "textSecondary": "#6c6c70", "accent": "#0a84ff",
      "shadow": "#33000000", "error": "#d70015",
      "background": "#f3f3f3", "card": "#fbfbfb", "success": "#0f7b0f", "warning": "#9d5d00"
    },
    "dark": {
      "surface": "#d91c1c1e", "surfaceBorder": "#26ffffff", "highlight": "#33ffffff",
      "text": "#f5f5f7", "textSecondary": "#a1a1a6", "accent": "#0a84ff",
      "shadow": "#66000000", "error": "#ff5c52",
      "background": "#202020", "card": "#2b2b2b", "success": "#6ccb5f", "warning": "#fce100"
    }
  },
  "metrics": { "radius": 16, "radiusSmall": 10, "spacing": 8, "padding": 10,
               "borderWidth": 1, "focusWidth": 2, "iconSize": 40 },
  "glass": { "blur": 30, "refraction": 0, "gloss": 0, "highlight": 0.5, "glow": 0, "reflection": 0,
             "backdropFill": 0.7 },
  "shapes": { "startButton": "tiles" },
  "motion": { "fast": 120, "normal": 220, "slow": 360, "exit": 80 },
  "fonts": { "ui": "Segoe UI Variable Text", "display": "Segoe UI Variable Display", "mono": "Cascadia Mono" }
})JSON";

QJsonObject merged(QJsonObject base, const QJsonObject &over)
{
    for (auto it = over.begin(); it != over.end(); ++it) {
        if (it->isObject() && base.value(it.key()).isObject())
            base[it.key()] = merged(base.value(it.key()).toObject(), it->toObject());
        else
            base[it.key()] = *it;
    }
    return base;
}

Theme *g_instance = nullptr;
Theme::BackdropApplier g_backdropApplier;

} // namespace

Theme::Theme(QObject *parent) : QObject(parent)
{
    // Made before any bar shows: the pointer is known from its first move
    // (see PointerWatch).
    PointerWatch::start();
    load(QString(), {});
}

Theme *Theme::instance()
{
    if (!g_instance)
        g_instance = new Theme;
    return g_instance;
}

Theme *Theme::create(QQmlEngine *, QJSEngine *engine)
{
    Theme *t = instance();
    PointerWatch::start(); // the theme made before the application object
    engine->setObjectOwnership(t, QJSEngine::CppOwnership);
    return t;
}

bool Theme::systemBackdropFor(const QString &setting, int windowsBuild, const SystemPrefs &prefs)
{
    if (setting == QLatin1String("drawn") || windowsBuild < kBackdropBuild)
        return false;
    // The system's wishes win, as for the drawn glass: solid then.
    return !prefs.reduceTransparency && !prefs.highContrast && !prefs.energySaver && prefs.plainLook.isEmpty();
}

int Theme::windowsBuild()
{
#ifdef Q_OS_WIN
    static const int build = QOperatingSystemVersion::current().microVersion();
    return build;
#else
    return 0;
#endif
}

void Theme::setBackdropSetting(const QString &setting)
{
    const QString value = setting == QLatin1String("drawn") ? setting : QStringLiteral("system");
    if (value == m_backdropSetting)
        return;
    m_backdropSetting = value;
    resolve();
}

void Theme::setBackdropApplier(BackdropApplier applier)
{
    g_backdropApplier = std::move(applier);
}

bool Theme::blurBehind(QObject *item, const QString &kind)
{
    auto *quickItem = qobject_cast<QQuickItem *>(item);
    QQuickWindow *window = quickItem ? quickItem->window() : nullptr;
    if (!window || !g_backdropApplier)
        return false;
    const bool on = systemBackdrop();
    return g_backdropApplier(window, kind, on) && on;
}

void Theme::load(const QString &id, const QJsonObject &tokens)
{
    m_id = id;
    m_tokens = merged(QJsonDocument::fromJson(kDefaults).object(), tokens);
    resolve();
}

void Theme::setDark(bool dark)
{
    if (dark == m_systemDark)
        return;
    m_systemDark = dark;
    resolve();
}

void Theme::setScheme(const QJsonObject &scheme)
{
    m_scheme = scheme;
    resolve();
}

void Theme::setTint(double tint)
{
    tint = qBound(0.0, tint, 1.0);
    if (qFuzzyCompare(tint + 1, m_tint + 1))
        return;
    m_tint = tint;
    resolve();
}

void Theme::setFonts(const QVariantMap &fonts)
{
    if (fonts == m_fonts)
        return;
    m_fonts = fonts;
    resolve();
}

void Theme::setAccent(const QColor &accent, bool fitted)
{
    if (accent == m_accent && fitted == m_accentFitted)
        return;
    m_accent = accent;
    m_accentFitted = fitted;
    resolve();
}

void Theme::setGlassColour(const QColor &colour, bool fromAccent)
{
    if (colour == m_glassColour && fromAccent == m_glassFromAccent)
        return;
    m_glassColour = colour;
    m_glassFromAccent = fromAccent;
    resolve();
}

void Theme::setEnvironmentColor(const QColor &color)
{
    if (color == m_environment)
        return;
    m_environment = color;
    emit environmentColorChanged();
}

void Theme::setSystemPrefs(const SystemPrefs &prefs)
{
    if (prefs == m_prefs)
        return;
    const double scale = textScale();
    m_prefs = prefs;
    resolve();
    if (!qFuzzyCompare(scale, textScale()))
        emit textScaleChanged();
}

void Theme::setFollowTextScale(bool follow)
{
    if (follow == m_followTextScale)
        return;
    const double scale = textScale();
    m_followTextScale = follow;
    if (!qFuzzyCompare(scale, textScale()))
        emit textScaleChanged();
}

namespace {
double linear(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
double luminance(double r, double g, double b)
{
    return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b);
}
double ratio(double la, double lb)
{
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}
// sRGB value of a grey whose relative luminance is l.
double encode(double l)
{
    l = qBound(0.0, l, 1.0);
    return l <= 0.0031308 ? 12.92 * l : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
}

struct Rgb
{
    double r, g, b;
};
double luminanceOf(const Rgb &c)
{
    return luminance(c.r, c.g, c.b);
}
Rgb rgb(const QColor &c)
{
    return {c.redF(), c.greenF(), c.blueF()};
}
// `top` at opacity a over `under`, on the sRGB values as the compositor does.
Rgb over(const Rgb &top, double a, const Rgb &under)
{
    return {a * top.r + (1 - a) * under.r, a * top.g + (1 - a) * under.g, a * top.b + (1 - a) * under.b};
}

// How much white the gloss and the reflection lay where text sits, per unit
// of the token (GlassSurface.qml): text spans about 30 % to 70 % of a bar's
// height. The gloss fades from 0.55 at the top to 0.12 at half height, so
// 0.29 at 30 %; the reflection's band (the lower 40 %, at most 22 px) is
// 0.065 at 70 %.
constexpr double kGlossAtText = 0.292;
constexpr double kReflectionAtText = 0.065;

QColor opaque(QColor c)
{
    c.setAlphaF(1);
    return c;
}

// `c` taking `amount` (0..1) of `hue`'s hue: its sRGB values moved that far
// towards the hue at mid lightness (at most 0.75 saturated, the hue's own if
// less), its opacity kept: a white highlight takes a light wash of it.
QColor withHue(const QColor &c, const QColor &hue, double amount)
{
    const float h = hue.hslHueF();
    if (h < 0 || amount <= 0)
        return c;
    const QColor towards = QColor::fromHslF(h, std::min(hue.hslSaturationF(), 0.75f), 0.5f);
    const double k = qBound(0.0, amount, 1.0);
    QColor out = QColor::fromRgbF(float(c.redF() + (towards.redF() - c.redF()) * k),
                                  float(c.greenF() + (towards.greenF() - c.greenF()) * k),
                                  float(c.blueF() + (towards.blueF() - c.blueF()) * k));
    out.setAlphaF(c.alphaF());
    return out;
}

// `c` with its HSL lightness moved away from `from` until the two stand
// `wanted`:1 apart (both taken opaque) - lighter or darker, whichever gets
// there sooner; as far as it goes when neither does. Hue, saturation and
// opacity are kept.
QColor fitLightness(const QColor &c, const QColor &from, double wanted)
{
    if (Theme::contrast(opaque(c), opaque(from)) >= wanted)
        return c;
    float h, s, l, a;
    c.getHslF(&h, &s, &l, &a);
    QColor best = c;
    double bestRatio = Theme::contrast(opaque(c), opaque(from));
    int bestSteps = 1000;
    for (const int dir : {1, -1}) {
        for (int step = 1; step <= 100; ++step) {
            const float nl = l + dir * step * 0.01f;
            if (nl < 0 || nl > 1)
                break;
            // Measured as it is kept - 8 bits a channel (a token's #aarrggbb):
            // the finer colour can pass at 3.00 and fall to 2.99 once
            // written (VM run 13: #a13bf1 on a deep blue glass).
            const QColor t = QColor::fromRgba(QColor::fromHslF(h < 0 ? 0 : h, s, nl, a).rgba());
            const double r = Theme::contrast(opaque(t), opaque(from));
            if (r >= wanted) {
                if (step < bestSteps || bestRatio < wanted) {
                    best = t;
                    bestSteps = step;
                    bestRatio = r;
                }
                break;
            }
            if (bestRatio < wanted && r > bestRatio) {
                best = t;
                bestRatio = r;
            }
        }
    }
    return best;
}
} // namespace

double Theme::contrast(const QColor &a, const QColor &b)
{
    return ratio(luminance(a.redF(), a.greenF(), a.blueF()), luminance(b.redF(), b.greenF(), b.blueF()));
}

double Theme::legibleAlpha(const QColor &surface, const QColor &text, double wanted)
{
    const double lt = luminance(text.redF(), text.greenF(), text.blueF());
    // Blending is done on the sRGB values, as the compositor does.
    for (int i = 0; i <= 100; ++i) {
        const double a = i / 100.0;
        bool ok = true;
        for (double bg : {0.0, 1.0}) {
            const double l = luminance(a * surface.redF() + (1 - a) * bg, a * surface.greenF() + (1 - a) * bg,
                                       a * surface.blueF() + (1 - a) * bg);
            if (ratio(l, lt) < wanted)
                ok = false;
        }
        if (ok)
            return a;
    }
    return 2;
}

QVariantMap Theme::glassPlan(const QColor &surface, double wished, const QColor &text, const QColor &secondary,
                             double gloss, double reflection, const QColor &environment,
                             double environmentOpacity, double lo, double hi)
{
    const Rgb s = rgb(surface);
    const Rgb e = rgb(environment);
    const bool tinted = environment.isValid() && environment.alpha() > 0 && environmentOpacity > 0;
    const double lt = luminance(text.redF(), text.greenF(), text.blueF());
    const bool hasSecondary = secondary.isValid();
    const double ls = hasSecondary ? luminance(secondary.redF(), secondary.greenF(), secondary.blueF()) : 0;
    lo = qBound(0.0, lo, 1.0);
    hi = qBound(lo, hi, 1.0);
    const Rgb dark{encode(lo), encode(lo), encode(lo)};
    const Rgb light{encode(hi), encode(hi), encode(hi)};
    const Rgb white{1, 1, 1};

    // Does the text hold at opacity a, the overlays at k, the tint at ke?
    // Everything on the glass is a blend with positive weights, so what is
    // behind moves the result one way: the darkest and the brightest
    // backdrop bound it - unless the text's own luminance lies between them,
    // where somewhere the glass matches the text (contrast 1).
    auto holds = [&](double a, double k, double ke, double *least) {
        bool ok = true;
        *least = 100;
        for (const double w : {kGlossAtText * gloss * k, kReflectionAtText * reflection * k}) {
            Rgb lower = over(s, a, dark);
            Rgb upper = over(s, a, light);
            if (tinted) {
                lower = over(e, environmentOpacity * ke, lower);
                upper = over(e, environmentOpacity * ke, upper);
            }
            const double l1 = luminanceOf(over(white, w, lower));
            const double l2 = luminanceOf(over(white, w, upper));
            const double textRatio = lt >= l1 && lt <= l2 ? 1.0 : qMin(ratio(l1, lt), ratio(l2, lt));
            *least = qMin(*least, textRatio);
            if (textRatio < 4.5)
                ok = false;
            if (hasSecondary && ((ls >= l1 && ls <= l2) || qMin(ratio(l1, ls), ratio(l2, ls)) < 3.0))
                ok = false;
        }
        return ok;
    };

    wished = qBound(0.0, wished, 1.0);
    double a = wished, k = 1, ke = 1, least = 0;
    bool done = false;
    // First more opacity, a hundredth at a time ...
    for (int i = int(std::floor(wished * 100)); i <= 100 && !done; ++i) {
        a = qMax(wished, i / 100.0);
        done = holds(a, 1, 1, &least);
    }
    // ... solid and still not enough: fade the gloss and the reflection ...
    for (int i = 20; i >= 0 && !done; --i) {
        a = 1;
        k = i / 20.0;
        done = holds(a, k, 1, &least);
    }
    // ... then the environment tint.
    for (int i = 20; i >= 0 && !done; --i) {
        k = 0;
        ke = i / 20.0;
        done = holds(a, k, ke, &least);
    }
    if (!done) { // nothing helps: the theme's colours themselves are too close
        a = 1;
        k = 0;
        ke = 0;
        holds(a, k, ke, &least);
    }
    QColor out = surface;
    out.setAlphaF(a);
    return {{QStringLiteral("alpha"), a},
            {QStringLiteral("surface"), out.name(QColor::HexArgb)},
            {QStringLiteral("gloss"), gloss * k},
            {QStringLiteral("reflection"), reflection * k},
            {QStringLiteral("environment"), tinted ? environmentOpacity * ke : 0.0},
            {QStringLiteral("contrast"), least},
            {QStringLiteral("solid"), a >= 1},
            {QStringLiteral("legible"), done}};
}

QVariantMap Theme::glassOver(double lo, double hi, const QColor &environment, double environmentOpacity,
                             double lift) const
{
    QColor surface = QColor::fromString(m_colors.value(QStringLiteral("surface")).toString());
    if (lift > 0 && surface.isValid() && !m_prefs.highContrast) {
        const auto lighter = [lift](float c) { return float(c + (1 - c) * qMin(lift, 1.0)); };
        surface = QColor::fromRgbF(lighter(surface.redF()), lighter(surface.greenF()), lighter(surface.blueF()),
                                   surface.alphaF());
    }
    const QColor text = QColor::fromString(m_colors.value(QStringLiteral("text")).toString());
    const QColor secondary = QColor::fromString(m_colors.value(QStringLiteral("textSecondary")).toString());
    const QVariantMap glass = m_groups.value(QStringLiteral("glass"));
    if (!surface.isValid() || !text.isValid())
        return {{QStringLiteral("alpha"), 1.0},
                {QStringLiteral("surface"), m_colors.value(QStringLiteral("surface"))},
                {QStringLiteral("gloss"), 0.0},
                {QStringLiteral("reflection"), 0.0},
                {QStringLiteral("environment"), 0.0},
                {QStringLiteral("contrast"), 0.0},
                {QStringLiteral("solid"), true},
                {QStringLiteral("legible"), false},
                {QStringLiteral("solidReason"), QStringLiteral("theme")}};
    QVariantMap plan = glassPlan(surface, m_wish, text, secondary, glass.value(QStringLiteral("gloss")).toDouble(),
                                 glass.value(QStringLiteral("reflection")).toDouble(), environment,
                                 environmentOpacity, lo, hi);
    plan.insert(QStringLiteral("solidReason"), solidReason(plan));
    return plan;
}

QString Theme::solidReason(const QVariantMap &plan) const
{
    if (!plan.value(QStringLiteral("solid")).toBool())
        return QString();
    // The system's wishes first: they make it solid whatever is behind.
    if (m_prefs.highContrast)
        return QStringLiteral("highContrast");
    if (m_prefs.reduceTransparency)
        return QStringLiteral("transparency");
    if (m_prefs.energySaver)
        return QStringLiteral("energySaver");
    if (!m_prefs.plainLook.isEmpty())
        return QStringLiteral("plainLook");
    if (m_wish >= 1)
        return QStringLiteral("tinted");
    if (!m_legible || !plan.value(QStringLiteral("legible"), true).toBool())
        return QStringLiteral("theme");
    return QStringLiteral("backdrop");
}

QPair<double, double> Theme::luminanceUnder(const QImage &picture, const QSizeF &screen, const QRectF &area,
                                            const QString &position, const QSize &original, double pixelRatio,
                                            const QColor &desktop)
{
    if (screen.isEmpty() || area.isEmpty())
        return {-1, -1};
    const QRectF on = area.intersected(QRectF(QPointF(0, 0), screen));
    if (on.isEmpty())
        return {-1, -1};
    const bool placed = !picture.isNull();
    if (!placed && !desktop.isValid())
        return {-1, -1};
    const double desktopL = desktop.isValid() ? luminance(desktop.redF(), desktop.greenF(), desktop.blueF()) : -1;

    // Where the picture is on the screen, in the screen's units: its top
    // left and the size of one of its (small) pixels across and down.
    const double pw = placed ? picture.width() : 1;
    const double ph = placed ? picture.height() : 1;
    // Its own size on the screen ("center", "tile"): pixels over the ratio.
    const QSizeF own = (original.isValid() ? QSizeF(original) : QSizeF(pw, ph)) / qMax(0.1, pixelRatio);
    double sx = 1, sy = 1;
    QPointF at;
    bool tiled = false;
    if (position == QLatin1String("stretch") || position == QLatin1String("span")) {
        sx = screen.width() / pw;
        sy = screen.height() / ph;
    } else if (position == QLatin1String("center") || position == QLatin1String("tile")) {
        sx = own.width() / pw;
        sy = own.height() / ph;
        tiled = position == QLatin1String("tile");
        if (!tiled)
            at = QPointF((screen.width() - own.width()) / 2, (screen.height() - own.height()) / 2);
    } else {
        // "fill" covers the screen, cut at the long side; "fit" shows all of
        // it, the desktop's colour beside it.
        const double scale = position == QLatin1String("fit") ? qMin(screen.width() / pw, screen.height() / ph)
                                                               : qMax(screen.width() / pw, screen.height() / ph);
        sx = sy = scale;
        at = QPointF((screen.width() - pw * scale) / 2, (screen.height() - ph * scale) / 2);
    }

    // Looked at on a grid over the area - at most 128 across and 32 down,
    // never closer than two of the screen's pixels - each point the
    // picture's pixel there or, off the picture, the desktop's colour.
    const int nx = qBound(1, int(std::ceil(on.width() / 2)), 128);
    const int ny = qBound(1, int(std::ceil(on.height() / 2)), 32);
    std::vector<double> values;
    values.reserve(size_t(nx) * size_t(ny));
    for (int j = 0; j < ny; ++j) {
        const double y = on.top() + (j + 0.5) * on.height() / ny;
        for (int i = 0; i < nx; ++i) {
            const double x = on.left() + (i + 0.5) * on.width() / nx;
            double px = (x - at.x()) / sx;
            double py = (y - at.y()) / sy;
            if (tiled && placed) {
                px = std::fmod(px, pw);
                py = std::fmod(py, ph);
                if (px < 0)
                    px += pw;
                if (py < 0)
                    py += ph;
            }
            if (placed && px >= 0 && py >= 0 && px < pw && py < ph) {
                const QColor c = picture.pixelColor(int(px), int(py));
                values.push_back(luminance(c.redF(), c.greenF(), c.blueF()));
            } else if (desktopL >= 0) {
                values.push_back(desktopL);
            }
        }
    }
    if (values.empty())
        return {-1, -1};
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    return {values[size_t(double(n - 1) * 0.02)], values[size_t(double(n - 1) * 0.98)]};
}

QVariantMap Theme::backdrop(const QRectF &screen, const QRectF &area, const QString &screenName)
{
    const QVariantMap unknown{{QStringLiteral("known"), false}, {QStringLiteral("lo"), 0.0}, {QStringLiteral("hi"), 1.0}};
    if (m_prefs.highContrast || m_prefs.wallpaperSlideshow)
        return unknown;
    const QString position = m_prefs.wallpaperPosition.isEmpty() ? QStringLiteral("fill") : m_prefs.wallpaperPosition;
    const QString path = m_prefs.screenWallpapers.value(screenName, m_prefs.wallpaper).toString();
    // The screen's pixel ratio ("center" and "tile" show the picture at its
    // own size); "span": one picture over the box around all screens.
    QRectF box = screen;
    double pixelRatio = 1;
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        const QList<QScreen *> screens = QGuiApplication::screens();
        for (QScreen *s : screens)
            if (s->name() == screenName || (screenName.isEmpty() && QRectF(s->geometry()).intersects(area)))
                pixelRatio = s->devicePixelRatio();
        if (position == QLatin1String("span") && !screens.isEmpty())
            box = screens.first()->virtualGeometry();
    }
    auto answer = [&unknown](QPair<double, double> range) {
        if (range.first < 0)
            return unknown;
        return QVariantMap{{QStringLiteral("known"), true}, {QStringLiteral("lo"), range.first},
                           {QStringLiteral("hi"), range.second}};
    };
    const QRectF there = area.translated(-box.topLeft());
    if (path.isEmpty()) // no picture: the desktop's colour, if known
        return answer(luminanceUnder(QImage(), box.size(), there, position, QSize(), pixelRatio, m_prefs.desktopColour));
    const QFileInfo file(path);
    if (!file.isFile())
        return unknown;
    const QString key = file.absoluteFilePath() + QLatin1Char('|')
                        + QString::number(file.lastModified().toMSecsSinceEpoch());
    const auto found = m_pictures.constFind(key);
    if (found != m_pictures.constEnd()) {
        if (found->small.isNull())
            return unknown; // read, but not a picture
        return answer(luminanceUnder(found->small, box.size(), there, position, found->original, pixelRatio,
                                     m_prefs.desktopColour));
    }
    // Read small, and not here: a 4K photo decoded on the interface's thread
    // would stall the bars. The glass is planned again when it is in
    // (glassRevision goes up).
    if (!m_reading.contains(key)) {
        m_reading.insert(key);
        // Pictures of files no longer shown go; a changing wallpaper's
        // would pile up.
        QSet<QString> shown{QFileInfo(m_prefs.wallpaper).absoluteFilePath()};
        for (const QVariant &v : std::as_const(m_prefs.screenWallpapers))
            shown.insert(QFileInfo(v.toString()).absoluteFilePath());
        for (auto it = m_pictures.begin(); it != m_pictures.end();) {
            if (shown.contains(it.key().section(QLatin1Char('|'), 0, 0)))
                ++it;
            else
                it = m_pictures.erase(it);
        }
        const QString name = file.absoluteFilePath();
        const QPointer<Theme> self(this);
        QThreadPool::globalInstance()->start([self, key, name] {
            Picture read;
            QImageReader reader(name);
            reader.setAutoTransform(true);
            read.original = reader.size();
            if (read.original.isValid() && (read.original.width() > 256 || read.original.height() > 256))
                reader.setScaledSize(read.original.scaled(256, 256, Qt::KeepAspectRatio));
            const QImage image = reader.read();
            if (!image.isNull())
                read.small = image.convertToFormat(QImage::Format_RGB32);
            if (!read.original.isValid())
                read.original = read.small.size();
            // From a thread that may outlive the application (the exit does not wait for it).
            if (QCoreApplication *app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app,
                [self, key, read] {
                    if (!self)
                        return;
                    self->m_reading.remove(key);
                    self->m_pictures.insert(key, read);
                    ++self->m_glassRevision;
                    emit self->changed();
                },
                Qt::QueuedConnection);
        });
    }
    QVariantMap reading = unknown;
    reading.insert(QStringLiteral("reading"), true);
    return reading;
}

double Theme::tintFor(double alpha) const
{
    const double own = qBound(0.01, m_ownSurface.isValid() ? m_ownSurface.alphaF() : 0.85, 0.99);
    alpha = qBound(0.0, alpha, 1.0);
    return alpha <= own ? alpha / own / 2 : 0.5 + (alpha - own) / (1 - own) / 2;
}

QRectF Theme::screenArea(const QPointF &globalPoint) const
{
    QScreen *screen = QGuiApplication::screenAt(globalPoint.toPoint());
    return screen ? QRectF(screen->availableGeometry()) : QRectF();
}

double Theme::tintFloorOver(double lo, double hi) const
{
    const QColor text = QColor::fromString(m_colors.value(QStringLiteral("text")).toString());
    const QColor secondary = QColor::fromString(m_colors.value(QStringLiteral("textSecondary")).toString());
    if (!m_ownSurface.isValid() || !text.isValid())
        return 0;
    if (m_prefs.reduceTransparency || m_prefs.highContrast || m_prefs.energySaver || !m_prefs.plainLook.isEmpty())
        return 1; // solid anyway
    const QVariantMap glass = m_groups.value(QStringLiteral("glass"));
    const QVariantMap plan = glassPlan(m_ownSurface, 0, text, secondary, glass.value(QStringLiteral("gloss")).toDouble(),
                                       glass.value(QStringLiteral("reflection")).toDouble(), QColor(), 0,
                                       qBound(0.0, lo, 1.0), qBound(0.0, hi, 1.0));
    double alpha = plan.value(QStringLiteral("alpha")).toDouble();
    if (lo <= 0 && hi >= 1)
        alpha = qMax(alpha, qMin(m_legibleFloor, 1.0)); // what colors.surface keeps over anything
    return tintFor(alpha);
}

QVariantMap Theme::schemeColors(const QJsonObject &scheme, bool *dark, QStringList *errors)
{
    const bool hasDark = scheme.value(QStringLiteral("dark")).isObject();
    const bool hasLight = scheme.value(QStringLiteral("light")).isObject();
    const QString mode = scheme.value(QStringLiteral("mode")).toString();
    if (mode == QLatin1String("dark") || (hasDark && !hasLight))
        *dark = true;
    else if (mode == QLatin1String("light") || (hasLight && !hasDark))
        *dark = false;

    const QJsonObject palette = scheme.value(QStringLiteral("palette")).toObject();
    static const QRegularExpression ref(QStringLiteral("^\\$([A-Za-z0-9_-]+)(?:/([0-9]{1,3}))?$"));
    QVariantMap out;
    const QJsonObject set = scheme.value(*dark ? QStringLiteral("dark") : QStringLiteral("light")).toObject();
    for (auto it = set.begin(); it != set.end(); ++it) {
        QString value = it->toString();
        int alpha = -1;
        const QRegularExpressionMatch m = ref.match(value);
        if (m.hasMatch()) {
            if (!palette.contains(m.captured(1))) {
                if (errors)
                    errors->append(QStringLiteral("%1: unknown palette colour \"%2\"").arg(it.key(), m.captured(1)));
                continue;
            }
            value = palette.value(m.captured(1)).toString();
            if (!m.captured(2).isEmpty())
                alpha = qBound(0, m.captured(2).toInt(), 100);
        }
        QColor c = QColor::fromString(value);
        if (!c.isValid()) {
            if (errors)
                errors->append(QStringLiteral("%1: \"%2\" is not a colour").arg(it.key(), it->toString()));
            continue;
        }
        if (alpha >= 0)
            c.setAlphaF(alpha / 100.0);
        out.insert(it.key(), c.name(QColor::HexArgb));
    }
    return out;
}

QVariantMap Theme::nightSky()
{
    return {{QStringLiteral("window"), QStringLiteral("#ff000000")},
            {QStringLiteral("windowText"), QStringLiteral("#ffffffff")},
            {QStringLiteral("highlight"), QStringLiteral("#ffd6b4fd")},
            {QStringLiteral("highlightText"), QStringLiteral("#ff2b2b2b")},
            {QStringLiteral("hotlight"), QStringLiteral("#ff8080ff")},
            {QStringLiteral("grayText"), QStringLiteral("#ffa6a6a6")},
            {QStringLiteral("btnFace"), QStringLiteral("#ff000000")},
            {QStringLiteral("btnText"), QStringLiteral("#ffffffff")}};
}

QVariantMap Theme::contrastTokens(const QVariantMap &system)
{
    const QVariantMap fallback = nightSky();
    auto sys = [&](const char *key, const char *kin) {
        const QString k = QLatin1String(key);
        QColor c = QColor::fromString(system.value(k).toString());
        if (!c.isValid() && kin)
            c = QColor::fromString(system.value(QLatin1String(kin)).toString());
        if (!c.isValid())
            c = QColor::fromString(fallback.value(k).toString());
        c.setAlpha(255); // opaque: nothing shows through
        return c.name(QColor::HexArgb);
    };
    const QString window = sys("window", nullptr);
    const QString text = sys("windowText", nullptr);
    const QString selection = sys("highlight", nullptr);
    return {
        {QStringLiteral("surface"), window},
        {QStringLiteral("background"), window},
        {QStringLiteral("card"), window},
        // A hover fill under text in the text colour: none (Window), the
        // ring and the border mark it instead.
        {QStringLiteral("highlight"), window},
        {QStringLiteral("surfaceBorder"), text},
        {QStringLiteral("text"), text},
        {QStringLiteral("textSecondary"), text},
        // Status says it with a shape or text too, never colour alone.
        {QStringLiteral("success"), text},
        {QStringLiteral("warning"), text},
        {QStringLiteral("error"), text},
        {QStringLiteral("accent"), selection},
        {QStringLiteral("focus"), selection},
        {QStringLiteral("onAccent"), sys("highlightText", "window")},
        {QStringLiteral("link"), sys("hotlight", "highlight")},
        {QStringLiteral("disabled"), sys("grayText", "windowText")},
        {QStringLiteral("button"), sys("btnFace", "window")},
        {QStringLiteral("onButton"), sys("btnText", "windowText")},
        {QStringLiteral("shadow"), QStringLiteral("#00000000")},
    };
}

void Theme::resolve()
{
    m_dark = m_systemDark;
    QVariantMap scheme;
    if (!m_scheme.isEmpty())
        scheme = schemeColors(m_scheme, &m_dark);
    const QJsonObject colors = m_tokens.value(QStringLiteral("colors")).toObject();
    m_colors = colors.value(m_dark ? QStringLiteral("dark") : QStringLiteral("light"))
                   .toObject()
                   .toVariantMap();
    m_colors.insert(scheme); // the scheme wins
    if (m_accent.isValid())
        m_colors.insert(QStringLiteral("accent"), m_accent.name(QColor::HexArgb)); // the user's accent wins

    // Colours from outside the theme: the glass takes a little of the
    // wallpaper's (or the accent's) hue where the theme's "tinting" says,
    // then the surface's lightness keeps the text readable on it.
    auto colour = [this](const char *key) { return QColor::fromString(m_colors.value(QLatin1String(key)).toString()); };
    const QJsonObject tinting = m_tokens.value(QStringLiteral("tinting")).toObject();
    const QColor hue = m_glassFromAccent ? colour("accent") : m_glassColour;
    m_shownGlassColour = QColor();
    if (hue.isValid() && hue.hslHueF() >= 0 && !tinting.isEmpty() && !m_prefs.highContrast) {
        for (auto it = tinting.begin(); it != tinting.end(); ++it) {
            const QColor c = QColor::fromString(m_colors.value(it.key()).toString());
            if (c.isValid())
                m_colors.insert(it.key(), withHue(c, hue, it->toDouble()).name(QColor::HexArgb));
        }
        QColor surface = colour("surface");
        const QColor text = colour("text");
        const QColor secondary = colour("textSecondary");
        if (surface.isValid() && text.isValid()) {
            surface = fitLightness(surface, text, 4.5);
            if (secondary.isValid() && contrast(opaque(surface), opaque(secondary)) < 3.0) {
                // Away from the secondary text too, in the direction that
                // keeps the main text.
                const QColor fitted = fitLightness(surface, secondary, 3.0);
                if (contrast(opaque(fitted), opaque(text)) >= 4.5)
                    surface = fitted;
            }
            m_colors.insert(QStringLiteral("surface"), surface.name(QColor::HexArgb));
        }
        m_shownGlassColour = hue;
    }
    // An accent from outside stands 3:1 off the surface, its hue kept.
    if (m_accentFitted && m_accent.isValid()) {
        const QColor surface = colour("surface");
        if (surface.isValid())
            m_colors.insert(QStringLiteral("accent"), fitLightness(colour("accent"), surface, 3.0).name(QColor::HexArgb));
    }
    if (m_prefs.highContrast)
        m_colors.insert(m_prefs.contrastColors.isEmpty() ? contrastTokens(nightSky()) : m_prefs.contrastColors); // the system wins over both
    // Tokens every theme has, from its own when it does not name them.
    auto derive = [this](const char *key, const char *from) {
        const QString k = QLatin1String(key);
        if (!m_colors.contains(k) && m_colors.contains(QLatin1String(from)))
            m_colors.insert(k, m_colors.value(QLatin1String(from)));
    };
    derive("link", "accent");
    derive("focus", "accent");
    derive("disabled", "textSecondary");
    derive("button", "card");
    derive("onButton", "text");
    // What reads on the accent: white or black, unless the colours say.
    if (!m_colors.contains(QStringLiteral("onAccent"))) {
        const QColor accent = colour("accent");
        if (accent.isValid())
            m_colors.insert(QStringLiteral("onAccent"),
                            contrast(opaque(accent), Qt::white) >= contrast(opaque(accent), Qt::black)
                                ? QStringLiteral("#ffffffff")
                                : QStringLiteral("#ff000000"));
    }
    // The card over Windows' own blur (systemBackdrop): lighter by the
    // theme's "backdropFill", but never below what keeps the text at 4.5:1
    // over black and white - the blur itself is not counted on.
    {
        QColor card = colour("card");
        const QColor text = colour("text");
        if (card.isValid() && text.isValid()) {
            const double fill = qBound(0.0, m_tokens.value(QStringLiteral("glass")).toObject()
                                                 .value(QStringLiteral("backdropFill")).toDouble(0.7), 1.0);
            const double needed = legibleAlpha(opaque(card), opaque(text), 4.5);
            const double own = card.alphaF();
            card.setAlphaF(qMin(1.0, qMin(qMax(fill * own, needed), qMax(own, needed))));
            m_colors.insert(QStringLiteral("cardBlurred"), card.name(QColor::HexArgb));
        }
    }
    {
        const QColor text = colour("text");
        QColor ground = colour("background");
        for (const char *next : {"card", "surface"})
            if (!ground.isValid())
                ground = colour(next);
        m_darkGround = text.isValid() && ground.isValid() ? text.lightnessF() > ground.lightnessF() : m_dark;
    }
    m_groups.clear();
    for (const char *group : {"metrics", "glass", "motion", "fonts", "shapes"}) {
        const QString key = QString::fromLatin1(group);
        m_groups.insert(key, m_tokens.value(key).toObject().toVariantMap());
    }

    // A theme's font this machine does not have would leave Qt to pick any
    // face (a typewriter one on Windows): the next of its kin that is here,
    // else the system's own. Windows lists Segoe UI Variable as one family,
    // so "Segoe UI Variable Text" (a named instance) is never found by name.
    QVariantMap &fontGroup = m_groups[QStringLiteral("fonts")];
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        const QStringList have = QFontDatabase::families();
        const auto here = [&have](const QString &family) {
            return have.contains(family, Qt::CaseInsensitive);
        };
        for (auto it = fontGroup.begin(); it != fontGroup.end(); ++it) {
            const QString wanted = it.value().toString();
            if (wanted.isEmpty() || here(wanted))
                continue;
            QStringList kin;
            if (wanted.startsWith(QLatin1String("Segoe UI Variable")))
                kin = {QStringLiteral("Segoe UI Variable"), QStringLiteral("Segoe UI")};
            else if (wanted.startsWith(QLatin1String("Inter")))
                kin = {QStringLiteral("Inter Variable"), QStringLiteral("Inter")};
            else if (wanted.startsWith(QLatin1String("Cascadia")))
                kin = {QStringLiteral("Cascadia Mono"), QStringLiteral("Cascadia Code"), QStringLiteral("Consolas")};
            QString found;
            for (const QString &k : std::as_const(kin))
                if (here(k)) {
                    found = k;
                    break;
                }
            if (found.isEmpty())
                found = it.key() == QLatin1String("mono") ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family()
                                                          : QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
            it.value() = found;
        }
    }

    // The user's fonts win over the theme's.
    for (auto it = m_fonts.begin(); it != m_fonts.end(); ++it)
        if (!it.value().toString().isEmpty())
            fontGroup.insert(it.key(), it.value());
    // Each by the name that has all its weights (fontfaces.h).
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        const QStringList have = QFontDatabase::families();
        for (auto it = fontGroup.begin(); it != fontGroup.end(); ++it)
            it.value() = FontFaces::whole(it.value().toString(), have);
    }

    // High contrast: edges that show, a ring that shows.
    if (m_prefs.highContrast) {
        QVariantMap &metrics = m_groups[QStringLiteral("metrics")];
        metrics.insert(QStringLiteral("borderWidth"), qBound(1.0, metrics.value(QStringLiteral("borderWidth")).toDouble(), 2.0));
        metrics.insert(QStringLiteral("focusWidth"), qMax(2.0, metrics.value(QStringLiteral("focusWidth")).toDouble()));
        // Gloss's orb is a picture in its own colours: the plain tiles.
        m_groups[QStringLiteral("shapes")].insert(QStringLiteral("startButton"), QStringLiteral("tiles"));
    }

    // A card goes quicker than it came: a theme that gives its own "fast"
    // but not "exit" (jig: 60) would otherwise leave on the default's 80.
    {
        QVariantMap &motion = m_groups[QStringLiteral("motion")];
        const int fast = motion.value(QStringLiteral("fast")).toInt();
        const QString exitKey = QStringLiteral("exit");
        if (fast > 0 && motion.value(exitKey).toInt() > fast)
            motion.insert(exitKey, fast);
    }

    // Motion: off when the system says so, and in the plain look.
    if (m_prefs.reduceMotion || !m_prefs.plainLook.isEmpty()) {
        QVariantMap &motion = m_groups[QStringLiteral("motion")];
        for (auto it = motion.begin(); it != motion.end(); ++it)
            it.value() = 0;
    }

    // Glass: the tint decides the surface's opacity, from clear through the
    // theme's own (0.5) to opaque; legibility sets the floor.
    QVariantMap &glass = m_groups[QStringLiteral("glass")];
    // Transparency off, high contrast, the energy saver or the plain look: solid.
    const bool plain = !m_prefs.plainLook.isEmpty();
    const double tint = m_prefs.reduceTransparency || m_prefs.highContrast || m_prefs.energySaver || plain ? 1.0 : m_tint;
    if (m_prefs.highContrast || plain) {
        glass.insert(QStringLiteral("gloss"), 0);
        glass.insert(QStringLiteral("highlight"), 0);
        glass.insert(QStringLiteral("refraction"), 0);
        glass.insert(QStringLiteral("glow"), 0);
        glass.insert(QStringLiteral("reflection"), 0);
        glass.insert(QStringLiteral("blur"), 0);
    }
    QColor surface = QColor::fromString(m_colors.value(QStringLiteral("surface")).toString());
    const QColor text = QColor::fromString(m_colors.value(QStringLiteral("text")).toString());
    const QColor secondary = QColor::fromString(m_colors.value(QStringLiteral("textSecondary")).toString());
    double floor = 0;
    if (surface.isValid() && text.isValid()) {
        floor = legibleAlpha(surface, text, 4.5);
        if (secondary.isValid())
            floor = qMax(floor, legibleAlpha(surface, secondary, 3.0));
        const double own = surface.alphaF();
        m_ownSurface = surface;
        m_legibleFloor = floor;
        const double alpha = tint <= 0.5 ? own * tint * 2 : own + (1 - own) * (tint - 0.5) * 2;
        m_legible = floor <= 1;
        m_wish = qBound(0.0, alpha, 1.0);
        // The worst case - anything behind - with the gloss and the
        // reflection counted: what colors.surface says for every glass that
        // does not know better.
        const QVariantMap plan = glassPlan(surface, m_wish, text, secondary,
                                           glass.value(QStringLiteral("gloss")).toDouble(),
                                           glass.value(QStringLiteral("reflection")).toDouble(), QColor(), 0, 0, 1);
        surface.setAlphaF(qBound(0.0, qMax(plan.value(QStringLiteral("alpha")).toDouble(), qMin(floor, 1.0)), 1.0));
        m_colors.insert(QStringLiteral("surface"), surface.name(QColor::HexArgb));
        glass.insert(QStringLiteral("shownGloss"), plan.value(QStringLiteral("gloss")));
        glass.insert(QStringLiteral("shownReflection"), plan.value(QStringLiteral("reflection")));
        glass.insert(QStringLiteral("contrast"), plan.value(QStringLiteral("contrast")));
        glass.insert(QStringLiteral("solid"), surface.alphaF() >= 1);
        QVariantMap shown = plan;
        shown.insert(QStringLiteral("solid"), surface.alphaF() >= 1);
        glass.insert(QStringLiteral("solidReason"), solidReason(shown));
        // The tint below which the glass looks the same over anything: the
        // Glass slider shows where the theme holds it.
        glass.insert(QStringLiteral("tintFloor"), tintFloorOver(0, 1));
    } else {
        m_ownSurface = QColor();
        glass.insert(QStringLiteral("tintFloor"), 0.0);
        glass.insert(QStringLiteral("shownGloss"), glass.value(QStringLiteral("gloss")));
        glass.insert(QStringLiteral("shownReflection"), glass.value(QStringLiteral("reflection")));
        glass.insert(QStringLiteral("solid"), false);
        glass.insert(QStringLiteral("solidReason"), QString());
    }
    glass.insert(QStringLiteral("tint"), tint);
    glass.insert(QStringLiteral("legibleAlpha"), qMin(floor, 1.0));
    ++m_glassRevision;
    emit changed();
}
