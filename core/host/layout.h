// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QMap>
#include <QPoint>
#include <QString>
#include <QJsonObject>
#include <QJsonValue>
#include <QVariantMap>

// The user's layout (ARCHITECTURE.md, "Layout"): profiles → surfaces →
// slots → widget instances. One profile; edit mode changes it through
// LayoutEditor, which keeps the JSON and writes it back.
//
// {
//   "theme": "ushellnt.theme.liquid",
//   "colors": "catppuccin-mocha",        (optional colour scheme)
//   "glassTint": 0.5,                    (0 clear .. 1 fully tinted)
//   "followTextScale": true,             (fonts follow Windows' Accessibility > Text size)
//   "backdrop": "system",                (system: Windows blurs what is behind the popovers, 11 22H2
//                                         and later; drawn: the shell's own card only - Theme)
//   "effects": "auto",                   (auto: glass, blur and motion turn off by themselves where
//                                         they draw badly - software drawing, slow frames;
//                                         always: kept there too - core/host/plainlook.h)
//   "accent": "theme",                   (theme, system, wallpaper or "#rrggbb")
//   "glassColour": "theme",              (theme, wallpaper or accent: the hue the glass takes, for a
//                                         theme with "tinting" tokens - Liquid)
//   "fonts": { "ui": "Inter", "mono": "JetBrains Mono" },  (over the theme's)
//   "replaceTaskbar": false,
//   "shellSounds": true,                 (the shell's sounds through Windows' sound scheme - sounds.h)
//   "scratchpads": [ { "name": "terminal", "app": "<appId>", "key": "Ctrl+Alt+T",
//                      "size": [80, 50], "place": "top" } ],   (scratchpads.h)
//   "surfaces": [
//     { "plugin": "ushellnt.dock", "edge": "bottom", "screens": "all",
//       "mode": "reserve",
//       "slots": { "end": [ { "id": "clock-1", "plugin": "ushellnt.widget.clock",
//                             "size": "1x1", "settings": { "showSeconds": true } } ] } }
//   ]
// }
struct WidgetInstance
{
    QString instanceId;
    QString plugin;
    QString size;
    QVariantMap settings;
    // Which of its bar's screens it shows on: "all" (the default), "primary"
    // (the main screen only) or "others" (every screen but the main one;
    // with a single screen it shows there - a widget never vanishes from
    // every screen). A bar on every screen carries the whole tray, clock
    // and calendar to each of them unless a widget says otherwise.
    QString screens = QStringLiteral("all");
    // With nothing to show (no VPN, nothing playing) it stays on the bar as
    // its dimmed sign and says what it waits for ("showEmpty"). Set on what
    // the user adds: a widget that vanishes at once looks broken.
    bool showEmpty = false;
};

// A screen as far as finding it again is concerned: QScreen's own values,
// as plain data so the matching can be tested without real monitors.
struct ScreenInfo
{
    QString name;   // Windows: the monitor's friendly name ("DELL U2720Q")
    QString device; // Windows: the GDI device name ("\\.\DISPLAY2"); elsewhere the name
    QString manufacturer;
    QString model;
    QString serial;
    QPoint at;      // its top-left corner in the virtual desktop
    bool primary = false;

    // How a person knows it: the friendly name, else the model, else the device.
    QString label() const;
};

// Where a surface goes - "screens" in the layout:
//   "all", "primary", "others" (every screen no other surface names);
//   { "serial": …, "manufacturer": …, "model": …, "name": …, "device": …,
//     "x": …, "y": … } - one monitor, wherever it is plugged in (what "Keep on
//     this monitor" writes); found by serial, then manufacturer and model
//     (the nearest to x, y when there are two alike), then name, then device.
//     While it is not connected the surface waits and comes back with it;
//   older layouts: one string (a name, model, serial or device name - every
//     screen it fits) or a number (the n-th screen), still read as before.
struct ScreenSpec
{
    enum Kind { All, Primary, Others, One, Index, Monitor };
    Kind kind = All;
    QString text;       // One
    int index = -1;     // Index
    ScreenInfo monitor; // Monitor
    bool hasPosition = false;

    static ScreenSpec fromJson(const QJsonValue &value);
    QJsonValue toJson() const;
    // A Monitor spec for `screen` (with its position).
    static ScreenSpec of(const ScreenInfo &screen);
    // The screens (indexes into `screens`) it names; for Others none - the
    // host decides that against the other surfaces. Empty while a monitor
    // is away.
    QList<int> match(const QList<ScreenInfo> &screens) const;
    bool operator==(const ScreenSpec &other) const { return toJson() == other.toJson(); }
    bool operator!=(const ScreenSpec &other) const { return !(*this == other); }
};

struct SurfaceConfig
{
    int index = -1; // its place in "surfaces" (edit mode names surfaces by it)
    QString plugin;
    QString edge = QStringLiteral("bottom");
    ScreenSpec screens;
    // "primary": while its monitor is away, shown on the main screen for the
    // time being (the layout keeps the monitor). Empty: it waits, unseen.
    QString otherwise;
    // reserve, overlay, autohide, window (the sandbox); any other value is
    // read as reserve, with one warning per value (Layout::fromJson).
    QString mode = QStringLiteral("reserve");
    QVariantMap settings;
    QMap<QString, QList<WidgetInstance>> widgetSlots;
};

struct Layout
{
    QString theme;
    QString colors; // a colour scheme: its name or a file path
    double glassTint = 0.5;
    bool followTextScale = true;
    QString backdrop = QStringLiteral("system"); // system, drawn
    QString effects = QStringLiteral("auto");    // auto, always (PlainLook)
    QString accent = QStringLiteral("theme");
    QString glassColour = QStringLiteral("theme"); // theme, wallpaper, accent
    QVariantMap fonts;
    // Hide the Windows taskbar while the shell runs (the guard brings it
    // back if the shell dies). Off by default: µShellNT runs next to it.
    bool replaceTaskbar = false;
    QList<SurfaceConfig> surfaces;

    // The layout file's format ("format"; none = 1, every 0.x layout - they
    // were read leniently, never migrated: unknown bar modes as "reserve",
    // a screen's name matched by any of its names, widgets without an id
    // given one). A version that changes the file's shape raises this and
    // adds a step to migrate(). A file of a higher format (written by a
    // newer version) is kept as layout.json.newer before this version
    // writes over it (LayoutEditor::load, StateFile::keepNewer).
    static constexpr int kFormat = 1;
    // `root` from any older format up to kFormat, one step after another;
    // `from` (optional) gets the format it had. A newer file is returned
    // as it is.
    static QJsonObject migrate(QJsonObject root, int *from = nullptr);

    // Reads a layout file; returns false and says why on failure.
    static bool read(const QString &path, Layout *out, QString *error);
    static Layout fromJson(const QJsonObject &root);
    // Widgets without an "id" get one: "<plugin>-<n>", n counting every
    // widget of the layout in order (what fromJson calls them).
    static QJsonObject withIds(QJsonObject root);
};
