// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "screenplace.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QScreen>
#include <QWindow>

Q_LOGGING_CATEGORY(lcScreenPlace, "ushellnt.screenplace")

namespace ScreenPlace {

namespace {

std::function<QRect(QScreen *)> &areaOverride()
{
    static std::function<QRect(QScreen *)> f;
    return f;
}

// The followers alive, told by screensSettled().
QList<QPointer<Follower>> &followers()
{
    static QList<QPointer<Follower>> list;
    return list;
}

// Screens said to have left (Follower::screenGone) until the host's sync is
// done: Qt takes one out of QGuiApplication::screens() before it says so,
// and a test cannot unplug an offscreen screen - it says so instead.
QList<QPointer<QScreen>> &leaving()
{
    static QList<QPointer<QScreen>> list;
    return list;
}

} // namespace

QPoint position(const QRect &area, const QSize &size, Spot spot, int margin)
{
    int x = 0;
    int y = 0;
    switch (spot) {
    case Spot::TopCenter:
        x = area.left() + (area.width() - size.width()) / 2;
        y = area.top() + margin;
        break;
    case Spot::BottomCenter:
        x = area.left() + (area.width() - size.width()) / 2;
        y = area.top() + area.height() - margin - size.height();
        break;
    case Spot::TopRight:
        x = area.left() + area.width() - margin - size.width();
        y = area.top() + margin;
        break;
    }
    // A window bigger than the room: its top-left corner stays on the
    // screen, the rest goes past the far edge.
    x = qMax(area.left(), qMin(x, area.left() + area.width() - size.width()));
    y = qMax(area.top(), qMin(y, area.top() + area.height() - size.height()));
    return {x, y};
}

QRect area(QScreen *screen)
{
    if (!screen)
        return {};
    if (const auto &f = areaOverride()) {
        const QRect r = f(screen);
        if (r.isValid())
            return r;
    }
    const QRect free = screen->availableGeometry();
    return free.isValid() ? free : screen->geometry();
}

QScreen *screenFor(QWindow *window)
{
    QScreen *own = window ? window->screen() : nullptr;
    if (own && QGuiApplication::screens().contains(own) && !leaving().contains(own))
        return own;
    QScreen *primary = QGuiApplication::primaryScreen();
    if (primary && !leaving().contains(primary))
        return primary;
    for (QScreen *s : QGuiApplication::screens())
        if (!leaving().contains(s))
            return s;
    return primary;
}

void moveTo(QWindow *window, QScreen *screen, const QPoint &pos)
{
    if (!window || !screen)
        return;
    if (window->screen() != screen)
        window->setScreen(screen);
    if (window->position() != pos)
        window->setPosition(pos);
}

void screensSettled()
{
    leaving().clear(); // gone from QGuiApplication::screens() by now, or back
    auto &list = followers();
    list.removeAll(nullptr);
    for (const QPointer<Follower> &f : std::as_const(list))
        if (f)
            f->refresh();
}

void setAreaForTests(std::function<QRect(QScreen *)> area)
{
    areaOverride() = std::move(area);
}

Follower::Follower(QWindow *window, std::function<void()> place, std::function<void()> gone, QObject *parent)
    : QObject(parent), m_window(window), m_place(std::move(place)), m_gone(std::move(gone))
{
    followers().append(this);
    if (!m_window)
        return;
    connect(m_window, &QWindow::screenChanged, this, [this](QScreen *screen) {
        watch(screen);
        queue();
    });
    connect(m_window, &QWindow::visibleChanged, this, [this](bool visible) {
        if (visible)
            watch(m_window->screen());
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, &Follower::screenGone);
    connect(qApp, &QGuiApplication::primaryScreenChanged, this, &Follower::queue);
    watch(m_window->screen());
}

void Follower::watch(QScreen *screen)
{
    if (screen == m_screen && !m_screenConnections.isEmpty())
        return;
    for (const QMetaObject::Connection &c : std::as_const(m_screenConnections))
        disconnect(c);
    m_screenConnections.clear();
    m_screen = screen;
    if (!screen)
        return;
    m_screenConnections << connect(screen, &QScreen::geometryChanged, this, &Follower::queue)
                        << connect(screen, &QScreen::availableGeometryChanged, this, &Follower::queue)
                        << connect(screen, &QScreen::logicalDotsPerInchChanged, this, &Follower::queue);
}

// A burst (a resolution change sends geometry, free area and scale one
// after the other): placed once, after it.
void Follower::queue()
{
    if (m_queued)
        return;
    m_queued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_queued = false;
        refresh();
    }, Qt::QueuedConnection);
}

void Follower::refresh()
{
    if (!m_window || !m_window->isVisible() || !m_place)
        return;
    watch(m_window->screen());
    ++m_placed;
    m_place();
}

// Its screen unplugged while it shows: Qt moves the window to the main
// screen right after this; `gone` decides (the OSD just goes, a notice or
// the trial line is placed again there).
void Follower::screenGone(QScreen *screen)
{
    if (!screen)
        return;
    if (!leaving().contains(screen))
        leaving().append(screen);
    if (!m_window || !m_window->isVisible())
        return;
    if (screen != m_screen && screen != m_window->screen())
        return;
    for (const QMetaObject::Connection &c : std::as_const(m_screenConnections))
        disconnect(c);
    m_screenConnections.clear();
    m_screen = nullptr;
    qCInfo(lcScreenPlace).noquote() << m_window->title() << "- its screen left";
    if (m_gone) {
        m_gone();
        return;
    }
    // Placed on the main screen once Qt has moved it (screenFor skips the
    // screen that left: it is out of QGuiApplication::screens() already).
    queue();
}

} // namespace ScreenPlace
