// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "layout.h"

#include <QPointer>
#include <QQuickView>
#include <QScreen>

class AppBar;
class AutoHide;
struct Manifest;
class PluginRegistry;

// One instance of a surface plugin on one screen: a frameless, always-on-top
// window that does not take focus, glued to an edge (ARCHITECTURE.md,
// "Surfaces"). The plugin's QML root item is loaded into it and gets these
// initial properties if it declares them:
//
//   property string edge          "top", "bottom", "left", "right"
//   property string screenName
//   property var settings         the surface's settings, defaults filled in
//
// Widgets in its slots get `settings`, `vertical` and `screen` (see
// screenId()) if they declare them.
//
// and may set `property int thickness` (device-independent pixels) to tell
// the core how much of the edge it needs.
class Surface : public QQuickView
{
    Q_OBJECT
    // How it takes its edge (the layout's "mode"): with "reserve" no window
    // is ever behind it, only the wallpaper - GlassSurface reads it as
    // Window.window.mode and measures the wallpaper instead of assuming
    // the worst.
    Q_PROPERTY(QString mode READ mode CONSTANT)

public:
    Surface(QQmlEngine *engine, const Manifest &plugin, const SurfaceConfig &config,
            const PluginRegistry &registry, QScreen *screen);
    ~Surface() override;

    // Widget instances of one slot, for WidgetSlot.qml: a list of
    // { instanceId, plugin, size, url, settings }. Those of plugins turned
    // off are in it too (their tiles stay empty while Shell.pluginOff() says
    // so).
    QVariantList widgets(const QString &slot) const;
    // Edit mode: new widgets for the slots, the bar itself stays (the
    // slots read them again when Shell.layoutRevision changes).
    void setWidgets(const SurfaceConfig &config, const PluginRegistry &registry);
    // Its own settings changed (the settings page): the bar gets them in
    // place, its `thickness` and the edge it reserves follow.
    void setSettings(const Manifest &plugin, const SurfaceConfig &config);

    QString pluginId() const { return m_pluginId; }
    QString mode() const { return m_config.mode; }
    // The layout's "mode" changed between reserve, overlay and autohide
    // (Hide automatically): the same window, its edge held the new way.
    void setMode(const QString &mode);
    // Whether a widget in it shows the apps (an attention peek is for it).
    bool showsApps() const;
    // Hidden by a mode (Cinema): the window goes and its edge is given back;
    // false shows it and takes the edge again. A full-screen app still
    // hides it on its own.
    void setHidden(bool hidden);
    bool hiddenByMode() const { return m_hidden; }
    bool fullscreenApp() const { return m_fullscreen; }
    // After sleep, unlock, a reconnected session or a display change
    // (SystemEvents): shown at its edge again, at its size, topmost - unless
    // a mode or a full-screen app keeps it hidden.
    void resync();
    // Its edge (none for a window): tests drive Explorer restarts and
    // full-screen apps through it.
    AppBar *appBar() const { return m_appBar; }
    // Its sliding away (none for a window); tests drive the pointer through it.
    AutoHide *autoHide() const { return m_autoHide; }

signals:
    // A full-screen app opened or closed on this bar's screen.
    void fullscreenChanged(bool fullscreen);
    void modeChanged();

public:
    // The screen it was built for, which it never changes: Qt or Windows
    // may move the window to another screen (its own leaving, a monitor
    // rearranged), but the bar belongs to this one - its widgets' `screen`,
    // its edge, "Keep on this monitor". Null once that screen is gone.
    QScreen *home() const { return m_home; }
    // Its screen is leaving: hidden and its edge given back at once, before
    // Qt moves the window to another screen (where it would take that
    // screen's edge a second time until it is deleted).
    void retire();
    bool retired() const { return m_retired; }

    // Its place in the layout's "surfaces" (edit mode).
    int layoutIndex() const { return m_config.index; }
    const SurfaceConfig &config() const { return m_config; }

    // How providers name a screen (windows/1 "screen"): the device name on
    // Windows, QScreen::name() elsewhere. Widgets get it as `screen`.
    static QString screenId(QScreen *screen);
    // What a layout's "screens" matches it by (ScreenSpec).
    static ScreenInfo screenInfo(QScreen *screen);
    // Whether a widget with this "screens" value (WidgetInstance::screens)
    // shows on `screen`; `screenCount` is how many screens there are.
    static bool widgetWanted(const QString &screens, bool primary, int screenCount);
    static QList<ScreenInfo> screenInfos(); // QGuiApplication::screens(), in order
    QString loadError() const { return m_loadError; }

protected:
    bool event(QEvent *event) override;

private slots:
    void readThickness();
    // The bar's "overhang" (room past its strip; a dock's icons grow into
    // it) and "overhangOpen" (the whole window takes clicks now): granted
    // only while it does not hide itself, told back as "overhangGranted".
    void readOverhang();

private:
    void onStatusChanged(QQuickView::Status status);
    void followScreen(QScreen *screen);

    QString m_pluginId;
    QString m_loadError;
    SurfaceConfig m_config;
    QHash<QString, QVariantList> m_widgets;
    AppBar *m_appBar = nullptr;
    AutoHide *m_autoHide = nullptr;
    QQuickItem *m_editControls = nullptr;
    bool m_hidden = false;
    bool m_fullscreen = false;
    bool m_retired = false;
    QPointer<QScreen> m_home;
    QMetaObject::Connection m_screenGeometry;
};
