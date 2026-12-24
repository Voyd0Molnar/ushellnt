// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "surface.h"
#include "stoppedplugins.h"
#include "noactivate.h"
#include "windowlook.h"

#include "appbar.h"
#include "autohide.h"
#include "manifest.h"
#include "pluginregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "translations.h"

#include <QLoggingCategory>
#include <QQmlError>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QGuiApplication>
#include <QScreen>

#ifdef Q_OS_WIN
#  include <QtGui/qscreen_platform.h>
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcSurface, "ushellnt.surface")

namespace {

AppBar::Edge parseEdge(const QString &edge)
{
    if (edge == QLatin1String("top"))
        return AppBar::Top;
    if (edge == QLatin1String("left"))
        return AppBar::Left;
    if (edge == QLatin1String("right"))
        return AppBar::Right;
    return AppBar::Bottom;
}

} // namespace

QString Surface::screenId(QScreen *screen)
{
#ifdef Q_OS_WIN
    // The GDI device name ("\\.\DISPLAY1"): what providers see with
    // MonitorFromWindow; QScreen::name() is the monitor's friendly name.
    if (auto *ws = screen->nativeInterface<QNativeInterface::QWindowsScreen>()) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(ws->handle(), &mi))
            return QString::fromWCharArray(mi.szDevice);
    }
#endif
    return screen->name();
}

ScreenInfo Surface::screenInfo(QScreen *screen)
{
    ScreenInfo info;
    info.name = screen->name();
    info.device = screenId(screen);
    info.manufacturer = screen->manufacturer();
    info.model = screen->model();
    info.serial = screen->serialNumber();
    info.at = screen->geometry().topLeft();
    info.primary = screen == QGuiApplication::primaryScreen();
    return info;
}

QList<ScreenInfo> Surface::screenInfos()
{
    QList<ScreenInfo> list;
    for (QScreen *s : QGuiApplication::screens())
        list.append(screenInfo(s));
    return list;
}

Surface::Surface(QQmlEngine *engine, const Manifest &plugin, const SurfaceConfig &config,
                 const PluginRegistry &registry, QScreen *screen)
    : QQuickView(engine, nullptr), m_pluginId(plugin.id), m_config(config), m_home(screen)
{
    setScreen(screen);
    // "window": an ordinary window instead of a bar at the edge, over a
    // backdrop (the widget sandbox).
    const bool windowed = config.mode == QLatin1String("window");
    setTitle(windowed ? QStringLiteral("µShellNT sandbox")
                      : QStringLiteral("µShellNT %1 on %2").arg(plugin.id, screen->name()));
    if (!windowed) {
        setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
        NoActivate::apply(this); // the keyboard only when asked for (BarFocus)
    }
    if (windowed)
        WindowLook::prepare(this, true); // the sandbox's window in the theme's colours
    else
        setColor(QColor(Qt::transparent));
    setResizeMode(QQuickView::SizeRootObjectToView);

    setWidgets(config, registry);

    QVariantMap settings = plugin.settingDefaults();
    for (auto s = config.settings.begin(); s != config.settings.end(); ++s)
        settings.insert(s.key(), s.value());
    QVariantMap initial{{QStringLiteral("edge"), config.edge},
                        {QStringLiteral("screenName"), screen->name()},
                        {QStringLiteral("settings"), settings}};
    if (windowed)
        initial.insert(QStringLiteral("surfaceUrl"), plugin.qmlUrl());
    setInitialProperties(initial);

    if (!windowed) {
        const bool autoHide = config.mode == QLatin1String("autohide");
        m_appBar = new AppBar(this, parseEdge(config.edge), config.mode == QLatin1String("reserve"), this);
        m_appBar->setScreen(screen); // its edge stays on this screen
        m_appBar->setMode(config.mode == QLatin1String("reserve"), autoHide);
        m_autoHide = new AutoHide(this, parseEdge(config.edge), this);
        m_autoHide->blocked = [this] { return m_hidden; };
        // Edit mode keeps every bar out: its widgets are being moved.
        m_autoHide->extraHold = [this] {
            auto *shell = this->engine() ? this->engine()->singletonInstance<Shell *>("UShellNT", "Shell") : nullptr;
            return shell && shell->editMode();
        };
        m_autoHide->setEnabled(autoHide);
        // Over a full-screen app: the press against the edge shows it on
        // top, sliding away hides the window again.
        connect(m_autoHide, &AutoHide::fullscreenReveal, this, [this](bool reveal) {
            if (!m_appBar)
                return;
            if (reveal && !m_hidden && !m_retired) {
                show();
                m_appBar->place();
            } else if (!reveal && m_fullscreen) {
                hide();
            }
        });
        connect(this, &QWindow::widthChanged, m_autoHide, &AutoHide::reapply);
        connect(this, &QWindow::heightChanged, m_autoHide, &AutoHide::reapply);
        connect(m_appBar, &AppBar::fullscreenChanged, this, [this](bool fullscreen) {
            qCInfo(lcSurface) << m_pluginId << "fullscreen app" << (fullscreen ? "opened" : "closed");
            m_fullscreen = fullscreen;
            m_autoHide->setFullscreen(fullscreen);
            if (fullscreen) {
                hide();
            } else if (!m_hidden && !m_retired) {
                // A game may have changed the resolution while the bar was
                // hidden: placed again for the screen as it is now.
                show();
                m_appBar->place();
            }
            emit fullscreenChanged(fullscreen);
        });
        followScreen(screen);
        // Qt or Windows moved the window to another screen: a monitor moved
        // in Display settings, a resolution change, a game. The bar belongs
        // to its own screen - placed back there, at that screen's scale. Its
        // own screen leaving retires it first (Host::removeSurfacesOn): it
        // is hidden then, and never takes the other screen's edge.
        connect(this, &QWindow::screenChanged, this, [this](QScreen *now) {
            if (m_retired || !m_appBar || !now || now == m_home)
                return;
            if (!m_home || !QGuiApplication::screens().contains(m_home.data()))
                return; // its screen left: the host takes it away
            qCInfo(lcSurface).noquote() << m_pluginId << "moved to" << now->name() << "- back to" << m_home->name();
            if (isVisible())
                m_appBar->place();
        });
    }
    connect(this, &QQuickView::statusChanged, this, &Surface::onStatusChanged);
    ShellState::setActivity(plugin.id);
    setSource(windowed ? QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/SandboxFrame.qml")) : plugin.qmlUrl());
}

void Surface::setWidgets(const SurfaceConfig &config, const PluginRegistry &registry)
{
    m_config.widgetSlots = config.widgetSlots;
    m_widgets.clear();
    // Its own screen, not the one Qt may have moved the window to: the
    // widgets show that monitor's windows and are kept to it.
    QScreen *screen = m_home ? m_home.data() : this->screen();
    // Widget instances per slot, with their plugin's file and settings.
    for (auto it = config.widgetSlots.begin(); it != config.widgetSlots.end(); ++it) {
        QVariantList list;
        for (const WidgetInstance &w : it.value()) {
            const Manifest *wp = registry.find(w.plugin);
            // Turned off in the plugin index (or by the administrator's
            // policy): not an error tile. Kept in the list with what its
            // manifest says, the same entry as when it is on - so turning it
            // off or on changes no slot's list (no widget around it is made
            // again): its tile holds nothing and takes no room while it is
            // off (WidgetSlot, Shell.pluginOff), and loads it in place when it
            // is on again, without a restart.
            if (!wp && registry.turnedOff(w.plugin)) {
                wp = registry.findTurnedOff(w.plugin);
                if (!wp)
                    continue;
            }
            // Kept to the main screen, or to the others: not on this one.
            if (!widgetWanted(w.screens, screen && screen == QGuiApplication::primaryScreen(),
                              int(QGuiApplication::screens().size())))
                continue;
            QVariantMap item;
            item.insert(QStringLiteral("instanceId"), w.instanceId);
            item.insert(QStringLiteral("plugin"), w.plugin);
            item.insert(QStringLiteral("size"), w.size);
            item.insert(QStringLiteral("screen"), screenId(screen));
            if (!wp || wp->kind != QLatin1String("widget")) {
                item.insert(QStringLiteral("error"),
                            wp ? QStringLiteral("%1 is not a widget").arg(w.plugin)
                               : QStringLiteral("plugin %1 is not installed or not valid").arg(w.plugin));
            } else {
                QVariantMap settings = wp->settingDefaults();
                for (auto s = w.settings.begin(); s != w.settings.end(); ++s)
                    settings.insert(s.key(), s.value());
                item.insert(QStringLiteral("url"), wp->qmlUrl());
                item.insert(QStringLiteral("name"), wp->name());
                item.insert(QStringLiteral("settings"), settings);
                const QJsonObject about = wp->json.value(QStringLiteral("widget")).toObject();
                item.insert(QStringLiteral("glyph"), about.value(QStringLiteral("glyph")).toString());
                item.insert(QStringLiteral("waits"), Translations::text(about.value(QStringLiteral("waits"))));
                item.insert(QStringLiteral("showEmpty"), w.showEmpty);
                // Stopped for good (its script froze the shell, maybe at the
                // last start): an error tile that offers to try again.
                const QString stopped = StoppedPlugins::reason(w.plugin, wp->version);
                if (!stopped.isEmpty()) {
                    item.insert(QStringLiteral("error"), stopped);
                    item.insert(QStringLiteral("retry"), true);
                }
            }
            list.append(item);
        }
        m_widgets.insert(it.key(), list);
    }
}

bool Surface::showsApps() const
{
    for (const QVariantList &list : m_widgets)
        for (const QVariant &w : list)
            if (w.toMap().value(QStringLiteral("plugin")).toString() == QLatin1String("ushellnt.widget.apps"))
                return true;
    return false;
}

void Surface::setMode(const QString &mode)
{
    if (mode == m_config.mode || !m_appBar || mode == QLatin1String("window"))
        return;
    qCInfo(lcSurface) << m_pluginId << "mode" << m_config.mode << "->" << mode;
    m_config.mode = mode;
    const bool autoHide = mode == QLatin1String("autohide");
    // Reserved space given back (or taken) at once; the window stays.
    m_appBar->setMode(mode == QLatin1String("reserve"), autoHide);
    m_autoHide->setEnabled(autoHide);
    readOverhang(); // none while it hides itself
    emit modeChanged();
}

bool Surface::widgetWanted(const QString &screens, bool primary, int screenCount)
{
    if (screens == QLatin1String("primary"))
        return primary;
    if (screens == QLatin1String("others"))
        return !primary || screenCount < 2; // one screen: it still shows
    return true;
}

void Surface::setSettings(const Manifest &plugin, const SurfaceConfig &config)
{
    m_config.settings = config.settings;
    QVariantMap settings = plugin.settingDefaults();
    for (auto s = config.settings.begin(); s != config.settings.end(); ++s)
        settings.insert(s.key(), s.value());
    if (QQuickItem *root = rootObject())
        root->setProperty("settings", settings);
}

Surface::~Surface()
{
    // Before the window goes: it moves the window's content and mask.
    delete m_autoHide;
    m_autoHide = nullptr;
    // The edge given back (and the auto-hide claim) while the window is
    // still whole: as a child, ~AppBar would run only after ~QWindow, when
    // there is no window handle left to name in ABM_REMOVE. Deleted here
    // too, not left to ~QObject: its native event filter stays installed
    // until ~AppBar, and ~QWindow destroying the native window sends it
    // messages for a window half taken apart (and its fullscreen signal
    // reaches this Surface's lambdas after this destructor ran).
    if (m_appBar) {
        m_appBar->remove();
        delete m_appBar;
        m_appBar = nullptr;
    }
}

void Surface::retire()
{
    if (m_retired)
        return;
    m_retired = true;
    qCInfo(lcSurface).noquote() << m_pluginId << "retired: its screen is leaving";
    if (m_autoHide)
        m_autoHide->setEnabled(false);
    hide();
    if (m_appBar)
        m_appBar->remove();
}

// The bar's screen changed its size, place or scale (a resolution change, a
// game, RDP): placed again on it. Only its own screen counts.
void Surface::followScreen(QScreen *screen)
{
    disconnect(m_screenGeometry);
    if (!screen || !m_appBar)
        return;
    m_screenGeometry = connect(screen, &QScreen::geometryChanged, this, [this] {
        if (isVisible())
            m_appBar->place();
    });
}

void Surface::resync()
{
    if (!m_appBar) // a window (the sandbox): nothing to keep at an edge
        return;
    if (m_hidden || m_fullscreen || m_retired)
        return; // shown and placed again when the mode or the app ends
    readThickness();
    if (!isVisible())
        show();
    m_appBar->place();
    m_autoHide->reapply();
}

bool Surface::event(QEvent *event)
{
    // The pointer on the bar (or on its hot edge while it is away).
    if (m_autoHide && event->type() == QEvent::Enter)
        m_autoHide->pointerEntered();
    else if (m_autoHide && event->type() == QEvent::Leave)
        m_autoHide->pointerLeft();
    const bool handled = QQuickView::event(event);
    // The bar's thickness in pixels follows the scale. Placed again once
    // the event is through too: on Windows Qt resizes the window to the
    // rectangle WM_DPICHANGED suggests after this, which is not the edge.
    // Not a retired bar: its screen leaving moves it to another one at
    // another scale, and placing it then would take that screen's edge again.
    if (event->type() == QEvent::DevicePixelRatioChange && m_appBar && isVisible() && !m_retired) {
        m_appBar->place();
        QMetaObject::invokeMethod(this, [this] {
            if (m_appBar && isVisible() && !m_retired)
                m_appBar->place();
        }, Qt::QueuedConnection);
    }
    return handled;
}

QVariantList Surface::widgets(const QString &slot) const
{
    return m_widgets.value(slot);
}

void Surface::onStatusChanged(QQuickView::Status status)
{
    if (status == QQuickView::Error) {
        QStringList messages;
        for (const QQmlError &e : errors())
            messages.append(e.toString());
        m_loadError = messages.join(QLatin1Char('\n'));
        qCWarning(lcSurface).noquote() << m_pluginId << "failed to load:\n" << m_loadError;
        return;
    }
    if (status != QQuickView::Ready)
        return;
    if (QQuickItem *root = rootObject()) {
        QQmlProperty thickness(root, QStringLiteral("thickness"));
        if (thickness.isValid())
            thickness.connectNotifySignal(this, SLOT(readThickness()));
        for (const char *name : {"overhang", "overhangOpen"}) {
            QQmlProperty p(root, QString::fromLatin1(name));
            if (p.isValid())
                p.connectNotifySignal(this, SLOT(readOverhang()));
        }
        connect(this, &QWindow::heightChanged, this, &Surface::readOverhang, Qt::UniqueConnection);
        connect(this, &QWindow::widthChanged, this, &Surface::readOverhang, Qt::UniqueConnection);
        readOverhang();
    }
    // Edit mode on: an auto-hidden bar comes out (and stays) at once.
    if (m_autoHide)
        if (auto *shell = engine()->singletonInstance<Shell *>("UShellNT", "Shell"))
            connect(shell, &Shell::editChanged, m_autoHide, &AutoHide::reconsider, Qt::UniqueConnection);
    // The core's layer under the bar: its right-click menu and edit mode's toolbar.
    if (m_appBar && !m_editControls) {
        QQmlComponent component(engine(), QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/EditControls.qml")));
        m_editControls = qobject_cast<QQuickItem *>(component.create(engine()->rootContext()));
        if (m_editControls)
            m_editControls->setParentItem(contentItem());
        else
            qCWarning(lcSurface).noquote() << "edit controls:" << component.errorString();
    }
    if (!m_appBar) { // a window: its frame's size to start with
        if (QQuickItem *root = rootObject())
            resize(qMax(1, int(root->implicitWidth())), qMax(1, int(root->implicitHeight())));
        show();
        return;
    }
    readThickness();
    if (m_hidden || m_retired)
        return; // a mode hides it: shown when the mode ends (retired: never)
    // Made on its own screen, not at 0,0 of the main one before it is placed.
    if (m_home && !isVisible())
        setPosition(m_home->geometry().topLeft());
    show();
    m_appBar->place();
}

void Surface::setHidden(bool hidden)
{
    if (hidden == m_hidden)
        return;
    m_hidden = hidden;
    if (!m_appBar)
        return;
    if (hidden) {
        hide();
        m_appBar->remove();
    } else if (!m_fullscreen && !m_retired) {
        show();
        m_appBar->place();
    }
}

void Surface::readThickness()
{
    if (!m_appBar)
        return;
    const QQuickItem *root = rootObject();
    const int thickness = root ? root->property("thickness").toInt() : 0;
    m_appBar->setThickness(thickness > 0 ? thickness : 48);
    readOverhang();
}

void Surface::readOverhang()
{
    if (!m_appBar || !m_autoHide)
        return;
    QQuickItem *root = rootObject();
    const QVariant wanted = root ? root->property("overhang") : QVariant();
    const int granted = wanted.isValid() && m_config.mode != QLatin1String("autohide")
                            ? qBound(0, wanted.toInt(), 400) : 0;
    if (root && root->property("overhangGranted").isValid() && root->property("overhangGranted").toInt() != granted)
        root->setProperty("overhangGranted", granted);
    m_appBar->setOverhang(granted);
    // Clicks: on the strip only, unless the bar says its icons are out.
    QRegion mask;
    if (granted > 0 && !(root && root->property("overhangOpen").toBool())) {
        const int t = root ? root->property("thickness").toInt() : 0;
        const int w = width(), h = height();
        switch (parseEdge(m_config.edge)) {
        case AppBar::Left: mask = QRegion(0, 0, t, h); break;
        case AppBar::Right: mask = QRegion(w - t, 0, t, h); break;
        case AppBar::Top: mask = QRegion(0, 0, w, t); break;
        case AppBar::Bottom: mask = QRegion(0, h - t, w, t); break;
        }
    }
    m_autoHide->setRestMask(mask);
}
