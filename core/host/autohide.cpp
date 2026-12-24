// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "autohide.h"

#include "barfocus.h"
#include "panels.h"
#include "theme.h"

#include <cmath>

#include <QCursor>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegion>
#include <QScreen>

namespace {
// How often the pointer is looked at over a full-screen app (only then).
constexpr int kEdgePollMs = 100;
} // namespace

AutoHide::AutoHide(QQuickWindow *window, AppBar::Edge edge, QObject *parent)
    : QObject(parent), m_window(window), m_edge(edge)
{
    m_showTimer.setSingleShot(true);
    m_showTimer.setInterval(kShowDelay);
    connect(&m_showTimer, &QTimer::timeout, this, [this] {
        if (m_inside && m_enabled && !m_fullscreen)
            setWantShown(true);
    });
    m_hideTimer.setSingleShot(true);
    m_hideTimer.setInterval(kHideDelay);
    connect(&m_hideTimer, &QTimer::timeout, this, &AutoHide::hideTimeout);
    m_peekTimer.setSingleShot(true);
    m_edgePoll.setInterval(kEdgePollMs);
    connect(&m_edgePoll, &QTimer::timeout, this, &AutoHide::pollEdge);

    m_slide.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_offset = v.toDouble();
        apply();
    });
    connect(&m_slide, &QVariantAnimation::finished, this, [this] {
        apply();
        // Slid away over a full-screen app: the window goes again, and the
        // edge is watched for the next press.
        if (!m_wantShown && m_revealed) {
            m_revealed = false;
            emit fullscreenReveal(false);
            if (m_fullscreen && m_enabled)
                m_edgePoll.start();
        }
    });

    // The keyboard into this bar (Win+T, Win+B): out at once, and held
    // while it has it.
    connect(BarFocus::instance(), &BarFocus::windowChanged, this, [this] {
        if (m_enabled && m_window && BarFocus::instance()->window() == m_window && !m_fullscreen) {
            setWantShown(true);
            m_hideTimer.start();
        }
    });

    // A panel opened from this bar (Control Center, the task manager):
    // held while it is open, and the hide delay starts again when it
    // closes - not a leftover of the timer that kept looking meanwhile.
    if (Panels *panels = Panels::instance())
        connect(panels, &Panels::changed, this, &AutoHide::reconsider);
}

AutoHide::~AutoHide() = default;

void AutoHide::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    m_showTimer.stop();
    m_hideTimer.stop();
    m_peekTimer.stop();
    m_edgePoll.stop();
    m_slide.stop();
    if (on) {
        // Seen once where it is, then away (unless the pointer or a card
        // that turned it on holds it).
        m_wantShown = true;
        m_offset = 0;
        apply();
        if (m_fullscreen) {
            m_wantShown = false;
            m_offset = 1;
            apply();
            m_edgePoll.start();
        } else {
            m_hideTimer.start();
        }
    } else {
        m_wantShown = true;
        m_offset = 0;
        apply();
        if (m_revealed) { // an ordinary bar stays away from a full-screen app
            m_revealed = false;
            emit fullscreenReveal(false);
        }
    }
    emit shownChanged();
}

void AutoHide::pointerEntered()
{
    m_inside = true;
    m_hideTimer.stop();
    if (m_enabled && !m_wantShown && !m_fullscreen)
        m_showTimer.start();
}

void AutoHide::pointerLeft()
{
    m_inside = false;
    m_showTimer.stop();
    if (m_enabled && m_wantShown)
        m_hideTimer.start();
}

void AutoHide::peek(int ms)
{
    // Never over a full-screen app, nor while a mode hides the bar.
    if (!m_enabled || m_fullscreen || (blocked && blocked()) || !m_window || !m_window->isVisible())
        return;
    m_peekTimer.start(ms);
    setWantShown(true);
    m_hideTimer.start();
}

void AutoHide::setFullscreen(bool on)
{
    if (on == m_fullscreen)
        return;
    m_fullscreen = on;
    m_showTimer.stop();
    m_peekTimer.stop();
    m_pressed.invalidate();
    if (!m_enabled)
        return;
    m_slide.stop();
    m_revealed = false;
    // Either way it starts slid away: over the app only the press brings
    // it; after the app the strip is there again.
    m_wantShown = false;
    m_offset = 1;
    apply();
    if (on)
        m_edgePoll.start();
    else
        m_edgePoll.stop();
    emit shownChanged();
}

bool AutoHide::held() const
{
    if (!m_window)
        return false;
    if (m_inside || pointerInside() || m_peekTimer.isActive())
        return true;
    if (BarFocus::instance()->window() == m_window)
        return true;
    if (extraHold && extraHold())
        return true;
    // A panel opened from the bar (a window of its own, not linked to it).
    if (Panels::instance() && Panels::instance()->holds(m_window))
        return true;
    // A popover or menu of the bar: a window of its own, the bar its
    // transient parent (Popup.Window, Menu).
    const QWindowList windows = QGuiApplication::topLevelWindows();
    for (QWindow *w : windows) {
        if (w == m_window || !w->isVisible())
            continue;
        for (QWindow *p = w->transientParent(); p; p = p->transientParent())
            if (p == m_window)
                return true;
    }
    return false;
}

void AutoHide::reconsider()
{
    if (!m_enabled || m_fullscreen)
        return;
    if (held()) {
        setWantShown(true);
        m_hideTimer.start();
    } else if (m_wantShown && !m_inside) {
        m_hideTimer.start();
    }
}

void AutoHide::reapply()
{
    apply();
}

void AutoHide::hideTimeout()
{
    if (!m_enabled || !m_wantShown)
        return;
    // Held (a popover open, the keyboard in it): looked at again a little
    // later - only while it is out and the pointer is elsewhere.
    if (held()) {
        m_hideTimer.start();
        return;
    }
    setWantShown(false);
}

void AutoHide::pollEdge()
{
    if (!m_enabled || !m_fullscreen || m_revealed || (blocked && blocked())) {
        m_pressed.invalidate();
        return;
    }
    if (!(pointerAtEdge ? pointerAtEdge() : cursorAtEdge())) {
        m_pressed.invalidate();
        return;
    }
    if (!m_pressed.isValid()) {
        m_pressed.start();
        return;
    }
    if (m_pressed.elapsed() < kFullscreenPress)
        return;
    m_pressed.invalidate();
    m_edgePoll.stop();
    m_revealed = true;
    emit fullscreenReveal(true);
    setWantShown(true);
    m_hideTimer.start();
}

// The pointer on the bar, as the platform says (a missed Leave or Enter -
// a popover opening under it - must not make it hide under the pointer).
// Not in tests: the offscreen platform's cursor is nowhere real.
bool AutoHide::pointerInside() const
{
    if (!m_window || QGuiApplication::platformName() == QLatin1String("offscreen"))
        return false;
    return m_window->isVisible() && m_window->geometry().contains(QCursor::pos(m_window->screen()));
}

bool AutoHide::cursorAtEdge() const
{
    if (!m_window || !m_window->screen())
        return false;
    const QRect g = m_window->screen()->geometry();
    const QPoint p = QCursor::pos(m_window->screen());
    if (!g.contains(p))
        return false;
    switch (m_edge) {
    case AppBar::Left: return p.x() < g.left() + kHotEdge;
    case AppBar::Right: return p.x() > g.right() - kHotEdge;
    case AppBar::Top: return p.y() < g.top() + kHotEdge;
    case AppBar::Bottom: break;
    }
    return p.y() > g.bottom() - kHotEdge;
}

int AutoHide::duration() const
{
    Theme *theme = Theme::instance();
    if (!theme || theme->reduceMotion())
        return 0;
    return qMax(0, theme->motion().value(QStringLiteral("normal")).toInt());
}

void AutoHide::setWantShown(bool shown, bool animate)
{
    if (shown == m_wantShown && (m_slide.state() == QAbstractAnimation::Running || m_offset == (shown ? 0.0 : 1.0)))
        return;
    m_wantShown = shown;
    const double target = shown ? 0.0 : 1.0;
    m_slide.stop();
    const int ms = animate ? duration() : 0;
    if (ms <= 0 || !m_window || !m_window->isVisible()) {
        m_offset = target;
        apply();
        emit shownChanged();
        if (!shown && m_revealed) {
            m_revealed = false;
            emit fullscreenReveal(false);
            if (m_fullscreen && m_enabled)
                m_edgePoll.start();
        }
        return;
    }
    m_slide.setStartValue(m_offset);
    m_slide.setEndValue(target);
    m_slide.setDuration(ms);
    m_slide.start();
    apply(); // the mask goes as soon as it starts coming out
    emit shownChanged();
}

void AutoHide::setRestMask(const QRegion &mask)
{
    if (mask == m_restMask)
        return;
    m_restMask = mask;
    apply();
}

// The content where the offset puts it, and the mask: only the strip while
// it is all the way out of sight.
void AutoHide::apply()
{
    if (!m_window)
        return;
    QQuickItem *content = m_window->contentItem();
    const int w = m_window->width();
    const int h = m_window->height();
    const double off = m_enabled ? m_offset : 0.0;
    QPointF at;
    switch (m_edge) {
    case AppBar::Left: at = QPointF(-off * w, 0); break;
    case AppBar::Right: at = QPointF(off * w, 0); break;
    case AppBar::Top: at = QPointF(0, -off * h); break;
    case AppBar::Bottom: at = QPointF(0, off * h); break;
    }
    if (content)
        content->setPosition(at);

    const bool sliding = m_slide.state() == QAbstractAnimation::Running;
    const bool away = m_enabled && m_offset >= 1.0 && !sliding;
    // Going away: only what is still on screen takes clicks. Coming out:
    // the whole window at once (the pointer is on the strip, and a click on
    // the bar as it arrives must not fall through).
    QRegion mask;
    if (away)
        mask = hotStrip(m_edge, w, h);
    else if (m_enabled && sliding && !m_wantShown)
        mask = slideMask(m_edge, w, h, m_offset);
    else
        mask = m_restMask;
    if (m_window->mask() != mask)
        m_window->setMask(mask);

    // Away, nothing is drawn on the strip any more, and a pixel with no
    // alpha at all may let the pointer through (a layered window): the
    // window is cleared with the faintest alpha while only the strip is
    // left, so the strip is still there to be touched.
    if (away && !m_faint) {
        m_savedColor = m_window->color();
        m_window->setColor(QColor(0, 0, 0, 1));
        m_faint = true;
    } else if (!away && m_faint) {
        m_window->setColor(m_savedColor);
        m_faint = false;
    }
}

// The strip left along the edge while away (window coordinates, in
// device-independent pixels). One pixel past the window's outer edge: Qt
// scales the mask to device pixels and rounds, and at 125 % or 175 % the
// strip must still reach the screen's last row or column - the part past
// the window is cut off anyway.
QRegion AutoHide::hotStrip(AppBar::Edge edge, int w, int h)
{
    switch (edge) {
    case AppBar::Left: return QRegion(-1, 0, kHotEdge + 1, h);
    case AppBar::Right: return QRegion(w - kHotEdge, 0, kHotEdge + 1, h);
    case AppBar::Top: return QRegion(0, -1, w, kHotEdge + 1);
    case AppBar::Bottom: break;
    }
    return QRegion(0, h - kHotEdge, w, kHotEdge + 1);
}

// The part of a w x h bar still on screen `offset` of the way out of sight,
// with the strip. Rounded outwards (floor on the near side, ceil on the
// far one): never a row of the bar's content that does not take clicks.
QRegion AutoHide::slideMask(AppBar::Edge edge, int w, int h, double offset)
{
    const double off = qBound(0.0, offset, 1.0);
    QRect band;
    switch (edge) {
    case AppBar::Left: band = QRect(0, 0, int(std::ceil(w * (1 - off))), h); break;
    case AppBar::Right: {
        const int left = int(std::floor(w * off));
        band = QRect(left, 0, w - left, h);
        break;
    }
    case AppBar::Top: band = QRect(0, 0, w, int(std::ceil(h * (1 - off)))); break;
    case AppBar::Bottom: {
        const int top = int(std::floor(h * off));
        band = QRect(0, top, w, h - top);
        break;
    }
    }
    return hotStrip(edge, w, h).united(band);
}

void AttentionRelay::attentionRequested(quint64 windowId)
{
    emit attention(windowId);
}
