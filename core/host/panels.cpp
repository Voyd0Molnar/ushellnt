// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "panels.h"

#include "kiosk.h"

#include "barfocus.h"
#include "pluginregistry.h"
#include "shellstate.h"
#include "windowlook.h"

#include "theme.h"

#include <QCursor>
#include <QGuiApplication>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QtMath>

Q_LOGGING_CATEGORY(lcPanels, "ushellnt.panels")

namespace {
Panels *g_instance = nullptr;
QRect g_freeOverride;

// What a frame adds around a framed panel (title bar, borders): kept free
// so the whole window fits, not only its inside. The frame is taken as
// 8 px on the left and 20 px above the inside, as before.
constexpr int kFrameWidth = 32;
constexpr int kFrameHeight = 72;
constexpr QPoint kFrameOffset(8, 20);
// A frameless card's distance from the room's edges.
constexpr int kCardMargin = 8;
// A panel that drops from a bar: off that bar, as a popover (Popover.gap).
constexpr int kBarGap = 6;
// Fitting again once a burst of screen or text-size changes settles - the
// bars move first (as popovers do).
constexpr int kRefitMs = 250;

double currentTextScale()
{
    return Theme::instance() ? Theme::instance()->textScale() : 1.0;
}

int implicitWidthOf(const QQuickView *w)
{
    const QQuickItem *root = w ? w->rootObject() : nullptr;
    return root ? qCeil(root->implicitWidth()) : 0;
}

int implicitHeightOf(const QQuickView *w)
{
    const QQuickItem *root = w ? w->rootObject() : nullptr;
    return root ? qCeil(root->implicitHeight()) : 0;
}

// Layouts work out their implicit size when they are first polished, just
// before the first frame: asked here, deepest first, so a "drop" panel is
// placed at its whole height and not grown after its first frame (VM run
// r210452, panelsFirstFrame: the Control Center's first frame was 69% the
// grown window's empty part). Layouts and positioners (Column, Row) only:
// polishing every item (effects too) made the Control Center's cold opening
// take 6.7 s (VM run r211939).
void settleLayouts(QQuickItem *item)
{
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children)
        settleLayouts(child);
    if (item->inherits("QQuickLayout") || item->inherits("QQuickBasePositioner"))
        item->ensurePolished();
}

void apply(QQuickView *w, const Panels::Fit &f, bool frameless)
{
    w->setMinimumSize(f.minimum);
    // A frameless panel drawn whole at its new size from the next frame on:
    // its root follows the window only once the resize comes back from the
    // system, and a frame in between showed the grown part empty (VM run
    // r213004, panelsFirstFrame: a "drop" panel grown by its cards).
    if (QQuickItem *root = frameless ? w->rootObject() : nullptr)
        root->setSize(f.geometry.size());
    w->resize(f.geometry.size());
    if (frameless)
        w->setPosition(f.geometry.topLeft());
    else
        w->setFramePosition(f.geometry.topLeft() - kFrameOffset);
}
}

Panels::Fit Panels::fit(const QJsonObject &size, const QRect &free, double textScale, int implicitWidth,
                        int implicitHeight)
{
    const bool frameless = size.value(QStringLiteral("frameless")).toBool();
    const double scale = qBound(1.0, textScale, 2.25);
    // The manifest's size is for text at 100 %: its text grows, so does it.
    QSize wanted(qRound(size.value(QStringLiteral("width")).toInt(900) * scale),
                 qRound(size.value(QStringLiteral("height")).toInt(600) * scale));
    if (implicitWidth > wanted.width())
        wanted.setWidth(implicitWidth); // its content asks for more: up to the room
    if (implicitHeight > 0 && size.value(QStringLiteral("drop")).toBool())
        wanted.setHeight(qMin(wanted.height(), implicitHeight)); // as tall as it is
    const QSize room = frameless ? free.size() - QSize(2 * kCardMargin, 2 * kCardMargin)
                                 : free.size() - QSize(kFrameWidth, kFrameHeight);
    const QSize fitted = wanted.boundedTo(room.expandedTo(QSize(1, 1)));
    Fit f;
    f.minimum = QSize(size.value(QStringLiteral("minWidth")).toInt(480),
                      size.value(QStringLiteral("minHeight")).toInt(320))
                    .boundedTo(fitted);
    QPoint at;
    if (frameless) {
        // A quarter down the room, centred; never past its edges.
        at = free.topLeft() + QPoint((free.width() - fitted.width()) / 2, free.height() / 4 - fitted.height() / 4);
        at.setY(qBound(free.top() + kCardMargin, at.y(), qMax(free.top() + kCardMargin, free.bottom() + 1 - kCardMargin - fitted.height())));
    } else {
        // Centred; its frame stays inside the room too.
        at = free.topLeft() + QPoint((free.width() - fitted.width()) / 2, (free.height() - fitted.height()) / 2);
        at.setX(qMax(at.x(), free.left() + kFrameOffset.x()));
        at.setY(qMax(at.y(), free.top() + kFrameOffset.y() + 12));
    }
    f.geometry = QRect(at, fitted);
    return f;
}

QRect Panels::dropFrom(const QSize &size, const QRect &from, const QRect &free)
{
    const int left = free.left() + kCardMargin;
    const int right = qMax(left, free.right() + 1 - kCardMargin - size.width());
    const int x = qBound(left, from.center().x() - size.width() / 2, right);
    // Under a bar in the upper half (the room starts below it, or - a bar
    // that hides - under the item itself); over one in the lower half.
    const bool under = from.center().y() <= free.center().y();
    const int top = free.top() + (under ? kBarGap : kCardMargin);
    const int bottom = qMax(top, free.bottom() + 1 - (under ? kCardMargin : kBarGap) - size.height());
    const int y = under ? qBound(top, from.bottom() + 1 + kBarGap, bottom)
                        : qBound(top, from.top() - kBarGap - size.height(), bottom);
    return QRect(QPoint(x, y), size);
}

Panels::Fit Panels::fitFor(const QQuickView *w, const QString &pluginId, const QJsonObject &size, const QRect &free) const
{
    Fit f = fit(size, free, currentTextScale(), implicitWidthOf(w), implicitHeightOf(w));
    const QRect from = m_from.value(pluginId);
    if (from.isValid() && size.value(QStringLiteral("drop")).toBool() && size.value(QStringLiteral("frameless")).toBool())
        f.geometry = dropFrom(f.geometry.size(), from, free);
    return f;
}

QRect Panels::freeArea(const QScreen *screen)
{
    if (g_freeOverride.isValid())
        return g_freeOverride;
    return screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
}

void Panels::setFreeAreaOverride(const QRect &area)
{
    g_freeOverride = area;
}

Panels::Panels(const PluginRegistry &plugins, QQmlEngine *engine, QObject *parent)
    : QObject(parent), m_plugins(plugins), m_engine(engine)
{
    g_instance = this;
    m_refit.setSingleShot(true);
    m_refit.setInterval(kRefitMs);
    connect(&m_refit, &QTimer::timeout, this, [this] {
        const bool regrow = m_regrow;
        m_regrow = false;
        refitAll(regrow);
    });
    if (Theme *theme = Theme::instance())
        connect(theme, &Theme::textScaleChanged, this, [this] { scheduleRefit(true); });
    for (QScreen *screen : QGuiApplication::screens())
        watchScreen(screen);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *screen) {
        watchScreen(screen);
        scheduleRefit(false);
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Panels::screenGone);
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, [this] { scheduleRefit(false); });
}

void Panels::watchScreen(QScreen *screen)
{
    if (!screen)
        return;
    // Once per screen: screenAdded can come for a screen already watched
    // (a display flapping, tst_screens2's replayed signals), and every
    // extra connection would refit once more on each change.
    disconnect(screen, nullptr, this, nullptr);
    const auto later = [this] { scheduleRefit(false); };
    connect(screen, &QScreen::geometryChanged, this, later);
    connect(screen, &QScreen::availableGeometryChanged, this, later);
    connect(screen, &QScreen::logicalDotsPerInchChanged, this, later);
}

void Panels::scheduleRefit(bool regrow)
{
    if (m_windows.isEmpty())
        return; // a kept one is placed again when it opens
    m_regrow = m_regrow || regrow;
    m_refit.start();
}

void Panels::refitAll(bool regrow)
{
    m_refit.stop();
    m_regrow = false;
    for (const QString &id : m_windows.keys())
        refit(id, regrow);
}

void Panels::refit(const QString &pluginId, bool regrow)
{
    QQuickView *w = window(pluginId);
    if (!w || !w->isVisible())
        return;
    QScreen *screen = m_homes.value(pluginId).data();
    if (!screen)
        screen = w->screen();
    const QRect free = freeArea(screen);
    const QJsonObject size = m_sizes.value(pluginId);
    const bool frameless = size.value(QStringLiteral("frameless")).toBool();
    const Fit f = fitFor(w, pluginId, size, free);
    if (!regrow && !frameless) {
        // A size and a place the user gave are kept, only brought back
        // within the room: the inside moved (position(), frame or not),
        // never the frame again - that would creep by its margins.
        const QSize kept = w->size().boundedTo(f.geometry.size()).expandedTo(f.minimum);
        const int left = free.left() + kFrameOffset.x();
        const int top = free.top() + kFrameOffset.y() + 12;
        const QPoint was = w->position();
        QPoint at = was;
        at.setX(qBound(left, at.x(), qMax(left, free.right() + 1 - kFrameOffset.x() - kept.width())));
        at.setY(qBound(top, at.y(), qMax(top, free.bottom() + 1 - 12 - kept.height())));
        if (kept == w->size() && at == was && w->minimumSize() == f.minimum)
            return;
        w->setMinimumSize(f.minimum);
        w->resize(kept);
        if (at != was)
            w->setPosition(at);
        qCInfo(lcPanels).noquote() << "kept within its screen" << pluginId << QRect(at, kept);
        return;
    }
    if (w->size() == f.geometry.size() && w->minimumSize() == f.minimum
        && (!frameless || w->position() == f.geometry.topLeft()))
        return;
    apply(w, f, frameless);
    qCInfo(lcPanels).noquote() << "fitted again" << pluginId << f.geometry;
}

void Panels::screenGone(QScreen *screen)
{
    for (const QString &id : m_windows.keys()) {
        QQuickView *w = window(id);
        if (!w)
            continue;
        const QScreen *at = m_homes.value(id).data();
        if (at && at != screen && w->screen() != screen)
            continue;
        qCInfo(lcPanels).noquote() << "its screen went away: closing" << id;
        w->close(); // as with Esc: hidden (kept) or gone, the keyboard back where it came from
    }
    // A kept one is placed on a screen that is there when it opens again.
    for (auto it = m_homes.begin(); it != m_homes.end();) {
        if (!it.value() || it.value().data() == screen)
            it = m_homes.erase(it);
        else
            ++it;
    }
}

QScreen *Panels::home(const QString &pluginId) const
{
    return m_homes.value(pluginId).data();
}

// Size and place a panel's window: on the screen under the pointer, within
// what the bars leave free. `size` is the manifest's "panel" object.
void Panels::place(QQuickView *w, const QString &pluginId, const QJsonObject &size)
{
    const QRect from = m_from.value(pluginId);
    QScreen *screen = from.isValid() ? QGuiApplication::screenAt(from.center()) : nullptr;
    if (!screen)
        screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const Fit f = fitFor(w, pluginId, size, freeArea(screen));
    w->setScreen(screen);
    apply(w, f, size.value(QStringLiteral("frameless")).toBool());
    m_homes.insert(pluginId, screen);
    m_sizes.insert(pluginId, size);
}

Panels::~Panels()
{
    for (const QPointer<QQuickView> &w : std::as_const(m_windows))
        delete w.data();
    for (const QPointer<QQuickView> &w : std::as_const(m_kept))
        delete w.data();
    if (g_instance == this)
        g_instance = nullptr;
}

Panels *Panels::instance()
{
    return g_instance;
}

// The bar a panel is opened from when the caller did not say: the one with
// the keyboard (Win+T, Enter on the widget), else the one under the
// pointer (a click on the widget, or on a menu of the bar: open() follows
// its transient parent to the bar). Any other window found here never
// matches a bar in holds(), so a wrong guess holds nothing.
QWindow *Panels::guessOpener()
{
    if (QWindow *w = BarFocus::instance()->window())
        return w;
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        return nullptr; // its pointer is nowhere real
    return QGuiApplication::topLevelAt(QCursor::pos());
}

bool Panels::holds(const QWindow *bar) const
{
    if (!bar)
        return false;
    for (auto it = m_openers.cbegin(); it != m_openers.cend(); ++it) {
        if (it.value().data() != bar)
            continue;
        const QQuickView *w = window(it.key());
        if (w && w->isVisible())
            return true;
    }
    return false;
}

QWindow *Panels::opener(const QString &pluginId) const
{
    return m_openers.value(pluginId).data();
}

bool Panels::open(const QString &pluginId, QWindow *opener, bool guess, const QRect &from)
{
    if (Kiosk::instance() && Kiosk::instance()->active()) {
        qCInfo(lcPanels).noquote() << "kiosk mode: no panel" << pluginId;
        return false;
    }
    if (!opener && guess)
        opener = guessOpener();
    // A menu or popover of the bar (its own window) opened it: the bar.
    while (opener && opener->transientParent())
        opener = opener->transientParent();
    // Before it shows: the bar's auto-hide asks holds() as soon as the
    // panel takes the focus.
    m_openers.insert(pluginId, opener);
    m_from.insert(pluginId, from);
    if (QQuickView *shown = window(pluginId)) // before it can take the keyboard
        BarFocus::markOpenedFrom(shown, opener);
    const bool opened = openWindow(pluginId);
    if (!opened) {
        m_openers.remove(pluginId);
    } else {
        // The keyboard's way back (BarFocus): to the bar it was opened
        // from, or - opened from none, a kept window too - to no bar.
        BarFocus::markOpenedFrom(window(pluginId), opener);
        emit changed(); // the holder too, also for a panel shown again
    }
    return opened;
}

void Panels::retitle()
{
    for (const auto *windows : {&m_windows, &m_kept})
        for (auto it = windows->cbegin(); it != windows->cend(); ++it)
            if (const Manifest *m = m_plugins.find(it.key()); m && it.value())
                it.value()->setTitle(m->name());
}

bool Panels::openWindow(const QString &pluginId)
{
    if (QQuickView *w = window(pluginId)) {
        w->show();
        w->raise();
        w->requestActivate();
        BarFocus::makeSure(w);
        return true;
    }
    const Manifest *m = m_plugins.find(pluginId);
    if (!m || m->kind != QLatin1String("panel") || m->qmlUrl().isEmpty()) {
        qCWarning(lcPanels).noquote() << "no panel" << pluginId;
        if (QQuickView *kept = m_kept.take(pluginId))
            delete kept; // its plugin is gone
        return false;
    }
    const QJsonObject size = m->json.value(QStringLiteral("panel")).toObject();
    // Kept from the last time: the same window, shown again at once.
    if (QPointer<QQuickView> kept = m_kept.take(pluginId)) {
        place(kept, pluginId, size);
        kept->setProperty("ushellntWasActive", false);
        QQuickItem *root = kept->rootObject();
        if (root && root->metaObject()->indexOfMethod("reopened()") >= 0)
            QMetaObject::invokeMethod(root, "reopened");
        m_windows.insert(pluginId, kept);
        WindowLook::cloakUntilFrame(kept); // not a frame of its last use
        kept->show();
        kept->requestActivate();
        BarFocus::makeSure(kept);
        qCInfo(lcPanels).noquote() << "opened again" << pluginId;
        emit changed();
        return true;
    }
    ShellState::setActivity(pluginId); // a crash while loading names it
    auto *w = new QQuickView(m_engine, nullptr);
    w->setResizeMode(QQuickView::SizeRootObjectToView);
    w->setTitle(m->name());
    // "frameless": a card of its own (the command palette) - no title bar,
    // on top, a quarter down the screen; "closeOnDeactivate": gone as soon
    // as the user looks elsewhere.
    const bool frameless = size.value(QStringLiteral("frameless")).toBool();
    if (frameless)
        w->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    // The theme's colours from the first frame: no white window, no light
    // title bar on a dark theme, nothing shown before the panel has drawn.
    WindowLook::prepare(w, !frameless);
    place(w, pluginId, size);
    if (size.value(QStringLiteral("closeOnDeactivate")).toBool()) {
        connect(w, &QWindow::activeChanged, w, [w] {
            // Only once it has been active: a window that never got the
            // focus (offscreen tests) is not closed by this.
            if (w->isActive())
                w->setProperty("ushellntWasActive", true);
            else if (w->property("ushellntWasActive").toBool())
                w->close();
        });
    }
    w->setSource(m->qmlUrl());
    ShellState::setActivity(QString());
    if (w->status() != QQuickView::Ready || !w->rootObject()) {
        for (const QQmlError &e : w->errors())
            qCWarning(lcPanels).noquote() << pluginId << e.toString();
        delete w;
        return false;
    }
    QQuickItem *root = w->rootObject();
    // The keyboard in the panel, never on the window's own root item: there
    // no Keys handler of the panel's hears it, so Esc closed nothing (VM
    // runs 19, 23 and 24, Qt 6.8: "Esc went to QQuickRootItem"). Whenever the
    // active window's keyboard lands on that item - on activation, or when
    // the item that had it goes - the panel's root takes it, and with it
    // whatever inside it asked for the focus.
    // Queued: not from inside Qt's own focus change, and only if the
    // keyboard is still nowhere in the panel once it has settled.
    const auto keyboardIntoPanel = [w] {
        QQuickItem *panelRoot = w->rootObject();
        QQuickItem *now = w->activeFocusItem();
        if (panelRoot && w->isActive() && (!now || now == w->contentItem()))
            panelRoot->forceActiveFocus(Qt::ActiveWindowFocusReason);
    };
    connect(w, &QQuickWindow::activeFocusItemChanged, w, keyboardIntoPanel, Qt::QueuedConnection);
    connect(w, &QWindow::activeChanged, w, keyboardIntoPanel, Qt::QueuedConnection);
    if (root->metaObject()->indexOfProperty("pluginId") >= 0)
        root->setProperty("pluginId", pluginId);
    if (root->metaObject()->indexOfProperty("settings") >= 0)
        root->setProperty("settings", m->settingDefaults());
    // Its content is there now: its implicitWidth (longer text at a large
    // text size) may ask for more than the manifest - up to the room.
    // One with "drop" is as tall as its content: placed again now, and
    // fitted again when its content grows or shrinks.
    const bool drop = size.value(QStringLiteral("drop")).toBool();
    if (drop)
        settleLayouts(root);
    if (qCeil(root->implicitWidth()) > w->width() || drop)
        place(w, pluginId, size);
    if (drop)
        connect(root, &QQuickItem::implicitHeightChanged, w, [this, pluginId] { refit(pluginId, false); },
                Qt::QueuedConnection);
    // Closed (the window's X, or the panel itself): gone, with its services'
    // interest - or, with "keep", hidden until it opens again.
    const bool keep = size.value(QStringLiteral("keep")).toBool();
    connect(w, &QWindow::visibleChanged, this, [this, pluginId, w, keep](bool visible) {
        if (visible)
            return;
        m_windows.remove(pluginId);
        m_openers.remove(pluginId); // its bar may go away now
        if (!keep || w->property("ushellntForget").toBool()) {
            m_homes.remove(pluginId);
            m_sizes.remove(pluginId);
            m_from.remove(pluginId);
        }
        if (keep && !w->property("ushellntForget").toBool()) {
            w->releaseResources();
            m_kept.insert(pluginId, w);
        } else {
            w->deleteLater();
        }
        emit changed();
    });
    m_windows.insert(pluginId, w);
    w->show();
    w->requestActivate();
    BarFocus::makeSure(w);
    qCInfo(lcPanels).noquote() << "opened" << pluginId;
    emit changed();
    return true;
}

void Panels::close(const QString &pluginId)
{
    if (QQuickView *w = window(pluginId))
        w->close();
}

void Panels::closeAll()
{
    for (const QString &id : m_windows.keys())
        close(id);
}

void Panels::forgetKept()
{
    for (const QPointer<QQuickView> &w : std::as_const(m_kept))
        if (w)
            w->deleteLater(); // the reload may come from QML: not under its feet
    m_kept.clear();
    for (const QPointer<QQuickView> &w : std::as_const(m_windows))
        if (w)
            w->setProperty("ushellntForget", true); // gone when it closes, not kept
}

void Panels::forgetKept(const QString &pluginId)
{
    if (const QPointer<QQuickView> kept = m_kept.take(pluginId))
        kept->deleteLater(); // may come from QML (the plugin index's switch): not under its feet
    if (const QPointer<QQuickView> open = m_windows.value(pluginId))
        open->setProperty("ushellntForget", true); // gone when it closes, not kept
}

int Panels::keptCount() const
{
    int n = 0;
    for (const QPointer<QQuickView> &w : m_kept)
        n += w ? 1 : 0;
    return n;
}

void Panels::toggle(const QString &pluginId, QWindow *opener, bool guess, const QRect &from)
{
    QQuickView *w = window(pluginId);
    if (w && w->isActive())
        w->close();
    else
        open(pluginId, opener, guess, from);
}

bool Panels::isOpen(const QString &pluginId) const
{
    return window(pluginId) != nullptr;
}

QQuickView *Panels::window(const QString &pluginId) const
{
    return m_windows.value(pluginId).data();
}
