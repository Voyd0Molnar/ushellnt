// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QPair>
#include <QRectF>
#include <QSet>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QQmlEngine;
class QJSEngine;
class QQuickWindow;

// The tokens of the active theme plugin, as QML singleton `Theme`:
//
//   Theme.colors.surface     colours for the current light/dark scheme
//   Theme.metrics.radius     sizes in device-independent pixels
//                            (focusWidth: the ring round what has the
//                            keyboard's focus)
//   Theme.glass.gloss        material parameters: gloss (bright upper
//                            half), highlight (top edge line), glow (a halo
//                            around what the pointer is on), reflection
//                            (a lit band along a bar's lower edge), 0..1
//   Theme.motion.normal      durations in ms
//   Theme.fonts.ui           font families
//   Theme.shapes.startButton "tiles" (four squares) or "orb" (a round,
//                            glossy button - Gloss)
//
// A theme's tokens.json has the same groups; "colors" holds a "light" and a
// "dark" set. Missing tokens fall back to the built-in defaults, so a theme
// can set only what it changes.
//
// A colour scheme (setScheme) is laid over the theme's colours, so any
// theme can wear any palette - Liquid in Catppuccin, Gloss in Nord:
//
//   { "name": "Catppuccin Mocha",
//     "palette": { "base": "#1e1e2e", "mauve": "#cba6f7", ... },
//     "dark": { "accent": "$mauve", "surface": "$base/85", ... },
//     "light": { ... } }
//
// "$name" is a palette colour, "$name/85" the same at 85 % opacity. A
// scheme with only "dark" (or only "light", or "mode") fixes the mode;
// with both it follows the system. See sdk/schema/colors.schema.json.
//
// Glass (ARCHITECTURE.md, "Visual principles"): the user's tint goes from
// clear (0) to fully tinted (1); 0.5 is the theme's own surface. Whatever
// the tint, colors.surface keeps the opacity at which text stays readable
// over any wallpaper - 4.5:1 for text, 3:1 for textSecondary, against black
// and white behind it. The system's wishes win: transparency off means fully
// tinted, high contrast means the system's colours and no glass, animations
// off means every motion token is 0. So does the plain look (the host's
// decision, core/host/plainlook.h: safe mode, drawing in software, frames
// that come slow): solid glass, no blur, no motion, whatever the system says.
//
// Glass that holds up: the gloss and the reflection lighten the glass right
// where the text is, so they count too. glassPlan() raises the surface's
// opacity step by step until the text keeps 4.5:1 (textSecondary 3:1) with
// them on top; when even a solid surface cannot, it fades the gloss and the
// reflection, then the environment tag's tint, and the glass is solid in the
// theme's own colour. Theme.glass carries the plan for the worst case
// (anything behind): "shownGloss", "shownReflection", "contrast" (the text's
// lowest ratio), "solid", "solidReason" (why it is solid - see
// solidReason()). A GlassSurface on a reserving bar - only the
// wallpaper ever behind it (ARCHITECTURE.md, "Cheap glass") - asks for its
// own plan over what the wallpaper really is there (backdrop(), glassOver()),
// so it may be clearer over a calm picture and goes solid over a busy one.
// Icons are never part of it: the glass takes no colour from them.
//
// Colours from the wallpaper (the layout's "glassColour"): a theme that
// wants it says in its tokens how much of an outside hue each of its colours
// takes - "tinting": { "surface": 0.14, "surfaceBorder": 0.3, ... } - and
// setGlassColour() gives the hue. The surface keeps its readability (only
// its lightness moves for that); an accent from outside (setAccent's fitted)
// keeps 3:1 off the surface the same way. colors.onAccent is white or black,
// whichever reads better on the accent, unless the theme or scheme names one.
//
// Tokens every theme has, derived when the theme does not name them:
// link (accent), focus (accent: the keyboard's ring), disabled
// (textSecondary), button (card) and onButton (text).
//
// High contrast (Windows' contrast themes - Aquatic, Desert, Dusk, Night
// sky): Theme.highContrast is true and every colour token comes from the
// system's colours (contrastTokens(), the one place they are mapped); the
// glass is solid with no gloss, highlight, glow, reflection, refraction or
// blur, no wallpaper or environment hue, the shadow clear, borders at
// least 1 px in the text colour and the focus ring 2 px in the
// selection colour. success, warning and error are the text colour then:
// a widget never says something with colour alone (a shape, a mark or
// text says it too).
//
// Blur behind (the layout's "backdrop": "system", the default, or "drawn"):
// on Windows 11 22H2 and later Windows itself blurs what is behind a
// popover (its own material, DWM's system backdrop), and the card's colour
// is laid over it lighter - colors.cardBlurred, never so light that the
// text drops below 4.5:1 over black or white. systemBackdrop says whether
// it applies now: off for "drawn", an older Windows, transparency effects
// off, high contrast and the energy saver, and then the card is as before.
// Only windows that take the keyboard get it: Windows draws the material
// solid in a window that is not active, so the bars keep the drawn glass.
//
// Motion: every duration a widget animates with comes from Theme.motion
// (fast, normal, slow, and exit - how fast a card goes, shorter than it
// came). All of them are 0 when Windows' animation effects are off, in the
// Game mode (Host::setMotionOff) and in the tests that ask for no motion.
class Theme : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString id READ id NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    // Light text on a dark ground - not always what `dark` says: that is the
    // set of colours taken, and a theme's light set may be dark blue with
    // white text (Gloss). Controls, title bars and shadows go by this one.
    Q_PROPERTY(bool darkGround READ darkGround NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(QVariantMap metrics READ metrics NOTIFY changed)
    Q_PROPERTY(QVariantMap glass READ glass NOTIFY changed)
    Q_PROPERTY(QVariantMap motion READ motion NOTIFY changed)
    Q_PROPERTY(QVariantMap fonts READ fonts NOTIFY changed)
    Q_PROPERTY(QVariantMap shapes READ shapes NOTIFY changed)
    // The colour scheme's name, empty for the theme's own colours.
    Q_PROPERTY(QString colorScheme READ colorScheme NOTIFY changed)
    // What the system asks for (SystemPrefs in the host).
    Q_PROPERTY(bool reduceTransparency READ reduceTransparency NOTIFY changed)
    Q_PROPERTY(bool energySaver READ energySaver NOTIFY changed)
    Q_PROPERTY(bool highContrast READ highContrast NOTIFY changed)
    Q_PROPERTY(bool reduceMotion READ reduceMotion NOTIFY changed)
    // Why the shell keeps to the plain look ("" when it does not):
    // "safeMode", "software", "slowFrames" (core/host/plainlook.h).
    // reduceTransparency and reduceMotion are true then too.
    Q_PROPERTY(QString plainLook READ plainLook NOTIFY changed)
    // Windows blurs what is behind the shell's popovers (see above), and
    // the layout's "backdrop" as it is ("system" or "drawn").
    Q_PROPERTY(bool systemBackdrop READ systemBackdrop NOTIFY changed)
    Q_PROPERTY(QString backdropSetting READ backdropSetting NOTIFY changed)
    // This Windows can blur behind a window at all (kBackdropBuild).
    Q_PROPERTY(bool backdropPossible READ backdropPossible CONSTANT)
    // Windows' Accessibility > Text size (1.0 .. 2.25), unless the user
    // turned "Follow Windows text size" off (then 1). Every font size in
    // panels and cards is multiplied by it:
    //     font.pixelSize: Math.round(13 * Theme.textScale)
    // barTextScale is the same, kept to 1.5 at most: text on the bars and
    // in the widgets' own popups, so a bar stays a bar (the bars grow with
    // it - Dock and MenuBar add its share to their thickness).
    Q_PROPERTY(double textScale READ textScale NOTIFY textScaleChanged)
    Q_PROPERTY(double barTextScale READ barTextScale NOTIFY textScaleChanged)
    // False when even a fully tinted surface cannot keep text readable.
    Q_PROPERTY(bool legible READ legible NOTIFY changed)
    // Goes up when the glass may have to be planned again: the theme, the
    // tint, the system's wishes or the wallpaper changed.
    Q_PROPERTY(int glassRevision READ glassRevision NOTIFY changed)
    // The environment tag's colour ("PROD" in red): the bars take a light
    // tint of it. Set by the "This machine" widget while one of its tag
    // rules matches; invalid (the default) for none.
    Q_PROPERTY(QColor environmentColor READ environmentColor WRITE setEnvironmentColor RESET resetEnvironmentColor NOTIFY environmentColorChanged)

public:
    struct SystemPrefs
    {
        bool reduceTransparency = false;
        bool highContrast = false;
        bool reduceMotion = false;
        // Windows' text size (Accessibility > Text size), 1.0 .. 2.25.
        double textScale = 1.0;
        // Windows' text size alone (never USHELLNT_TEXT_SCALE's; 1
        // elsewhere): the most the system's own font may already carry of
        // it (Host, the application font).
        double systemTextScale = 1.0;
        // Windows' battery or energy saver is on: the glass goes solid
        // until it is off, as with transparency effects off.
        bool energySaver = false;
        // The plain look and why (core/host/plainlook.h): "" (effects as
        // the system and the theme say), "safeMode", "software" or
        // "slowFrames". Solid glass, no blur behind popovers, no motion.
        QString plainLook;
        // In high contrast: the system's colours by token name (surface,
        // text, textSecondary, accent, background, card, highlight, ...),
        // made by contrastTokens() from the system's own colours.
        QVariantMap contrastColors;
        // The system's accent colour (Windows' "Accent colour") and the
        // desktop wallpaper's file: what the "system" and "wallpaper"
        // accents of the layout follow.
        QColor systemAccent;
        QString wallpaper;
        // When the wallpaper's file last changed: a slideshow, or a new
        // picture saved under the same name, is a change too.
        QDateTime wallpaperTime;
        // How the picture sits on a screen: "fill" (Windows' default),
        // "fit", "stretch", "tile", "center" or "span" (one picture across
        // all screens).
        QString wallpaperPosition = QStringLiteral("fill");
        // The desktop's colour: the whole wallpaper when there is no
        // picture, and around a picture that does not cover the screen
        // ("fit", "center"). Invalid when not known.
        QColor desktopColour;
        // A slideshow changes the picture behind the bars at any time:
        // the glass then assumes anything behind it.
        bool wallpaperSlideshow = false;
        // A picture of its own per screen, by the screen's name (Windows'
        // "\\.\DISPLAY1", QScreen::name()); empty when every screen shows
        // `wallpaper`.
        QVariantMap screenWallpapers;
        bool operator==(const SystemPrefs &) const = default;
    };

    static Theme *instance();
    static Theme *create(QQmlEngine *, QJSEngine *);

    // The first Windows build whose DWM blurs behind a window on request
    // (DWMWA_SYSTEMBACKDROP_TYPE): Windows 11 22H2.
    static constexpr int kBackdropBuild = 22621;
    // Whether Windows' own blur goes behind the popovers, for the layout's
    // "backdrop" setting ("drawn" turns it off; anything else, "system"),
    // the Windows build (0 elsewhere) and the system's wishes.
    static bool systemBackdropFor(const QString &setting, int windowsBuild, const SystemPrefs &prefs);
    // The running Windows' build number; 0 on another system.
    static int windowsBuild();
    // The layout's "backdrop" ("system", "drawn"; empty: "system").
    void setBackdropSetting(const QString &setting);
    QString backdropSetting() const { return m_backdropSetting; }
    bool systemBackdrop() const { return systemBackdropFor(m_backdropSetting, windowsBuild(), m_prefs); }
    bool backdropPossible() const { return windowsBuild() >= kBackdropBuild; }
    // What turns the blur on or off for a window (WindowLook, in the host:
    // the theme knows no DWM): kind "popover"; returns whether the window
    // now has it. None set (tests, tools): nothing is ever blurred.
    using BackdropApplier = std::function<bool(QQuickWindow *window, const QString &kind, bool on)>;
    static void setBackdropApplier(BackdropApplier applier);
    // A popover asks when it opens, with an item of its own window: true
    // when Windows blurs behind it now (it then draws colors.cardBlurred).
    Q_INVOKABLE bool blurBehind(QObject *item, const QString &kind);

    // Loads a theme's tokens; an empty object means the built-in defaults.
    void load(const QString &id, const QJsonObject &tokens);
    // The system's light/dark; a scheme may fix the mode instead.
    void setDark(bool dark);
    // Lays a colour scheme over the theme's colours; an empty object removes it.
    void setScheme(const QJsonObject &scheme);
    // The user's glass tint, 0 (clear) .. 1 (fully tinted).
    void setTint(double tint);
    double tint() const { return m_tint; }
    void setSystemPrefs(const SystemPrefs &prefs);
    // The layout's "followTextScale" (default true): false keeps every
    // font at the theme's size whatever Windows' text size says.
    void setFollowTextScale(bool follow);
    bool followTextScale() const { return m_followTextScale; }
    // The user's accent over the theme's and the scheme's (the system's,
    // the wallpaper's or their own colour); invalid: the theme's own. High
    // contrast still wins.
    // fitted: the accent came from outside - the wallpaper, the system -
    // not from the user or the theme: its lightness is moved until it stands
    // 3:1 off the surface (WCAG's for parts of the interface), its hue kept.
    void setAccent(const QColor &accent, bool fitted = false);
    // A colour from outside the theme for its glass: the wallpaper's
    // dominant colour, or (fromAccent) the accent in use, whatever it is.
    // The colours the theme's "tinting" tokens name (surface, surfaceBorder,
    // highlight ...) take that hue, each as strongly as its number there
    // says; a theme without "tinting" stays as it is. The surface's
    // lightness then moves, if it must, until the text keeps 4.5:1 and the
    // secondary text 3:1 on it - the hue is never changed for that. Invalid
    // and false: the theme's own glass.
    void setGlassColour(const QColor &colour, bool fromAccent = false);
    // The hue the glass took (invalid: none - not asked, a theme without
    // "tinting", or high contrast).
    QColor glassColour() const { return m_shownGlassColour; }
    // The user's fonts over the theme's: { "ui": "Inter", "mono": ... };
    // an empty map (or empty values) keeps the theme's.
    void setFonts(const QVariantMap &fonts);
    QColor accentOverride() const { return m_accent; }
    QColor environmentColor() const { return m_environment; }
    void setEnvironmentColor(const QColor &color);
    void resetEnvironmentColor() { setEnvironmentColor(QColor()); }
    const SystemPrefs &systemPrefs() const { return m_prefs; }

    // The lowest opacity of `surface` at which `text` keeps `ratio` (WCAG
    // contrast) over black and over white behind it; above 1 if none does.
    static double legibleAlpha(const QColor &surface, const QColor &text, double ratio);
    // The theme's colour tokens for a contrast theme's system colours, by
    // Windows' names (GetSysColor): "window" (COLOR_WINDOW), "windowText",
    // "highlight", "highlightText", "hotlight" (links), "grayText"
    // (disabled), "btnFace" and "btnText". A missing one falls back to its
    // nearest kin (highlightText to window, hotlight to highlight, ...);
    // all missing gives Windows' "Night sky". "#aarrggbb" values.
    static QVariantMap contrastTokens(const QVariantMap &system);
    // Windows' "Night sky" contrast theme, in contrastTokens()'s names: the
    // colours where the system has none to give (Linux, a forced test).
    static QVariantMap nightSky();
    static double contrast(const QColor &a, const QColor &b);

    // The glass over a backdrop whose relative luminance lies in [lo, hi]
    // (0, 1: anything): the lowest opacity at or above `wished` at which
    // `text` keeps 4.5:1 and `secondary` 3:1 with the gloss, the reflection
    // and the environment tint (its colour at `environmentOpacity`; an
    // invalid or clear colour for none) on top, as GlassSurface draws them.
    // When a solid surface is not enough, the gloss and reflection fade, then
    // the tint. { alpha, surface ("#aarrggbb"), gloss, reflection,
    // environment (the opacities to draw), contrast (the text's lowest
    // ratio), solid, legible (false: nothing helps) }.
    static QVariantMap glassPlan(const QColor &surface, double wished, const QColor &text, const QColor &secondary,
                                 double gloss, double reflection, const QColor &environment,
                                 double environmentOpacity, double lo, double hi);
    // The same for the active theme, its colours and the user's tint, plus
    // "solidReason" (see solidReason()).
    // `lift` (0..1) mixes that much white into the glass' colour first: a dark
    // dock a tone lighter, so dark icons do not vanish on it. Not in high contrast.
    Q_INVOKABLE QVariantMap glassOver(double lo, double hi, const QColor &environment,
                                      double environmentOpacity, double lift = 0) const;
    // What the wallpaper is under `area` of a screen at `screen` (both in
    // desktop coordinates) named `screenName` (QScreen::name(); empty: the
    // one wallpaper), the picture placed as Windows places it (systemPrefs'
    // wallpaperPosition): { known, lo, hi } - the relative luminance of its
    // darker and brighter parts there (2nd and 98th percentile). A desktop
    // of one colour is known too (lo = hi). known false (lo 0, hi 1)
    // without a wallpaper, during a slideshow, in high contrast, and while
    // the picture is still being read: that happens once per file, away
    // from the interface's thread, kept small; glassRevision goes up when
    // it is ready, so a glass asks again.
    Q_INVOKABLE QVariantMap backdrop(const QRectF &screen, const QRectF &area, const QString &screenName = QString());
    // The luminance range of `picture` under `area` (relative to the
    // screen's top left) of a screen of `screen` size, the picture placed
    // by `position` ("fill" and the others above); `original` is the
    // picture's own size in pixels (it may have been read smaller) and
    // `pixelRatio` the screen's, for "center" and "tile", which show it at
    // its own size; `desktop` is the colour around a picture that does not
    // cover the screen (invalid: those parts are left out). {-1, -1} when
    // the area misses the screen or nothing of it is known.
    static QPair<double, double> luminanceUnder(const QImage &picture, const QSizeF &screen, const QRectF &area,
                                                const QString &position = QStringLiteral("fill"),
                                                const QSize &original = QSize(), double pixelRatio = 1,
                                                const QColor &desktop = QColor());
    // A tint (0 clear .. 1 fully tinted) for an opacity of the theme's
    // surface, the opposite of how setTint() picks the opacity.
    double tintFor(double alpha) const;
    // Why a glass with this plan is solid: "" (it is not), "highContrast",
    // "transparency" (Windows' transparency effects off), "energySaver",
    // "plainLook" (the shell keeps to the plain look: Theme.plainLook says why),
    // "tinted" (the user asked for fully tinted glass), "theme" (the
    // theme's text and surface colours are too close for any glass) or
    // "backdrop" (over what is behind, nothing clearer keeps the text at
    // 4.5:1). The Glass slider says it in words.
    QString solidReason(const QVariantMap &plan) const;
    // The least tint the glass keeps over a backdrop from `lo` to `hi`
    // (relative luminance; 0 and 1: anything) so its text stays readable:
    // a tint below it looks the same. Theme.glass.tintFloor is this over
    // anything; the Glass slider asks for its bar's own wallpaper.
    Q_INVOKABLE double tintFloorOver(double lo, double hi) const;
    // The free part of the monitor under a point of the virtual desktop
    // (QScreen::availableGeometry: without the room bars and Explorer's
    // taskbar keep); an empty rect when no monitor is there. Popover keeps
    // its card inside it.
    Q_INVOKABLE QRectF screenArea(const QPointF &globalPoint) const;

    // A scheme's colours for the light or dark mode, references resolved
    // ("#aarrggbb"). *dark is changed when the scheme fixes the mode.
    // Problems (unknown "$name", bad colour) are added to *errors.
    static QVariantMap schemeColors(const QJsonObject &scheme, bool *dark, QStringList *errors = nullptr);

    QString id() const { return m_id; }
    bool dark() const { return m_dark; }
    bool darkGround() const { return m_darkGround; }
    QVariantMap colors() const { return m_colors; }
    QVariantMap metrics() const { return m_groups.value(QStringLiteral("metrics")); }
    QVariantMap glass() const { return m_groups.value(QStringLiteral("glass")); }
    QVariantMap motion() const { return m_groups.value(QStringLiteral("motion")); }
    QVariantMap fonts() const { return m_groups.value(QStringLiteral("fonts")); }
    QVariantMap shapes() const { return m_groups.value(QStringLiteral("shapes")); }
    QString colorScheme() const { return m_scheme.value(QStringLiteral("name")).toString(); }
    bool reduceTransparency() const { return m_prefs.reduceTransparency || !m_prefs.plainLook.isEmpty(); }
    bool energySaver() const { return m_prefs.energySaver; }
    bool highContrast() const { return m_prefs.highContrast; }
    bool reduceMotion() const { return m_prefs.reduceMotion || !m_prefs.plainLook.isEmpty(); }
    QString plainLook() const { return m_prefs.plainLook; }
    double textScale() const { return m_followTextScale ? qBound(1.0, m_prefs.textScale, 2.25) : 1.0; }
    double barTextScale() const { return qMin(textScale(), 1.5); }
    bool legible() const { return m_legible; }
    int glassRevision() const { return m_glassRevision; }

signals:
    void changed();
    void environmentColorChanged();
    void textScaleChanged();

private:
    explicit Theme(QObject *parent = nullptr);
    void resolve();

    QString m_id;
    QColor m_accent;
    bool m_accentFitted = false;
    QColor m_glassColour;           // asked for
    bool m_glassFromAccent = false;
    QColor m_shownGlassColour;      // taken, after resolve()
    QColor m_environment;
    QVariantMap m_fonts;
    bool m_dark = false;       // what widgets see
    bool m_darkGround = false; // light text on a dark ground
    bool m_systemDark = false; // what the system says
    QJsonObject m_tokens;
    QJsonObject m_scheme;
    QVariantMap m_colors;
    QHash<QString, QVariantMap> m_groups;
    double m_tint = 0.5;
    SystemPrefs m_prefs;
    bool m_followTextScale = true;
    bool m_legible = true;
    double m_wish = 0.5;        // the surface's opacity from the tint alone
    int m_glassRevision = 0;
    // Wallpapers read small, by "path|mtime"; a null picture once read
    // means it could not be. Read on the thread pool (m_reading).
    struct Picture
    {
        QImage small;
        QSize original;
    };
    QHash<QString, Picture> m_pictures;
    QSet<QString> m_reading;
    QColor m_ownSurface;        // the theme's own surface, at its own opacity (tint 0.5)
    double m_legibleFloor = 0;  // the opacity the text needs over anything
    QString m_backdropSetting = QStringLiteral("system");
};
