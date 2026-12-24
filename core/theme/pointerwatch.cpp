// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "pointerwatch.h"

#include <QCoreApplication>
#include <QEnterEvent>
#include <QGuiApplication>
#include <QList>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QPointer>
#include <QPointingDevice>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QStyleHints>
#include <QTimer>
#include <QTouchEvent>

Q_LOGGING_CATEGORY(lcPointer, "ushellnt.pointer")

namespace {

QPointF g_pos;
bool g_known = false;

QRectF onScreen(QQuickItem *item)
{
    return QRectF(item->mapToGlobal(QPointF(0, 0)), QSizeF(item->width(), item->height()));
}

// Clicks past an open card (PointerWatch::passClicks): one at a time, kept
// from the window it was meant for until it was released and the card's
// window has gone, then sent there whole. Given up after a second.
//
// Kept from it, not only repeated: Qt gives the press to that window too,
// and the release to the card's or to that window, whichever is quicker -
// and either way the button let go of its press as the card went (measured
// on Windows 11: lost every time without this, about one in ten with only
// the missing part sent).
class ClickPasser : public QObject
{
public:
    explicit ClickPasser(QObject *parent) : QObject(parent)
    {
        m_giveUp.setSingleShot(true);
        m_giveUp.setInterval(1000);
        connect(&m_giveUp, &QTimer::timeout, this, &ClickPasser::drop);
        // A moment after the card's window went: its going may hand the
        // foreground to another program, told to Qt an event later, and Qt
        // closes every popup then - also the one this click opens.
        m_soon.setSingleShot(true);
        m_soon.setInterval(20);
        connect(&m_soon, &QTimer::timeout, this, [this] {
            if (m_target && m_released && !(m_popup && m_popup->isVisible()))
                pass();
        });
    }

    void setCard(QQuickItem *card, QQuickItem *opener)
    {
        m_cards.removeIf([card](const Card &c) { return !c.card || c.card == card; });
        if (card)
            m_cards.append(Card{card, opener});
    }

    // Heard before the window it goes to; true: that window does not get it.
    bool heard(QWindow *window, QMouseEvent *event)
    {
        if (m_sending)
            return false;
        const bool its = m_target && m_target == window && event->button() == m_button;
        if (event->type() == QEvent::MouseButtonPress) {
            if (its && !m_released)
                return true; // the same press, going on to its window
            pressed(window, event->button(), event->globalPosition(), event->timestamp());
            m_modifiers = event->modifiers();
            m_device = event->pointingDevice();
            return false;
        }
        if (m_target && event->button() == m_button && !m_released) {
            m_released = true;
            m_releaseAt = event->globalPosition();
            m_releaseTime = event->timestamp();
            m_soon.start();
        }
        return its;
    }

    // The same for a finger: Qt gives its press to the open card, which
    // closes, and the widget tapped needed a second tap. Passed on as a left
    // click. Not a swipe, and not a hold (Windows' own right click, which
    // comes after one, goes to the window under it).
    bool touched(QWindow *window, QTouchEvent *event)
    {
        if (m_sending || event->points().isEmpty())
            return false;
        const bool its = m_finger && m_target && m_target == window;
        const QPointF at = event->points().constFirst().globalPosition();
        switch (event->type()) {
        case QEvent::TouchBegin:
            if (its && !m_released)
                return true;
            pressed(window, Qt::LeftButton, at, event->timestamp());
            m_modifiers = Qt::NoModifier;
            m_device = nullptr; // the mouse
            m_finger = m_target != nullptr;
            break;
        case QEvent::TouchEnd:
            if (m_finger && m_target && !m_released) {
                const QStyleHints *hints = QGuiApplication::styleHints();
                if ((at - m_pressAt).manhattanLength() > hints->startDragDistance()
                    || event->timestamp() - m_pressTime >= quint64(hints->mousePressAndHoldInterval())) {
                    drop();
                } else {
                    m_released = true;
                    m_releaseAt = at;
                    m_releaseTime = event->timestamp();
                    m_soon.start();
                }
            }
            break;
        case QEvent::TouchCancel:
            if (m_finger)
                drop();
            break;
        default:
            break;
        }
        return its;
    }

private:
    struct Card {
        QPointer<QQuickItem> card;
        QPointer<QQuickItem> opener;
    };

    void pressed(QWindow *window, Qt::MouseButton button, const QPointF &at, quint64 time)
    {
        drop(); // another press: the one before is over
        const Card *open = nullptr;
        for (const Card &c : std::as_const(m_cards))
            if (c.card && c.card->window() == window)
                open = &c;
        if (!open || (window->flags() & Qt::WindowType_Mask) != Qt::Popup || window->geometry().contains(at.toPoint()))
            return;
        QWindow *target = QGuiApplication::topLevelAt(at.toPoint());
        if (!target || target == window || !target->isVisible()
            || (target->flags() & Qt::WindowType_Mask) == Qt::Popup
            || (target->flags() & Qt::WindowType_Mask) == Qt::ToolTip)
            return;
        m_target = target;
        // On the widget the card belongs to: the click only closed it.
        m_closesOnly = open->opener && button == Qt::LeftButton && onScreen(open->opener).contains(at);
        m_button = button;
        m_pressAt = at;
        m_pressTime = time;
        m_popup = window;
        m_hidden = connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
            if (!visible)
                m_soon.start();
        });
        m_giveUp.start();
    }

    void pass()
    {
        const QPointer<QWindow> target = m_target;
        const bool closesOnly = m_closesOnly;
        const Qt::MouseButton button = m_button;
        const Qt::KeyboardModifiers modifiers = m_modifiers;
        const QPointingDevice *device = m_device ? m_device.data() : QPointingDevice::primaryPointingDevice();
        const QPointF pressAt = m_pressAt, releaseAt = m_releaseAt;
        const ulong pressTime = ulong(m_pressTime), releaseTime = ulong(m_releaseTime);
        drop();
        if (closesOnly || !target->isVisible())
            return;
        qCInfo(lcPointer) << "a click past an open card passed on to" << target->title();
        // As the click itself would have (a bar never takes the keyboard).
        if (!target->flags().testFlag(Qt::WindowDoesNotAcceptFocus))
            target->requestActivate();
        const auto send = [&](QEvent::Type type, const QPointF &at, ulong time) {
            if (!target)
                return;
            const QPointF local = target->mapFromGlobal(at);
            QMouseEvent e(type, local, local, at, button,
                          type == QEvent::MouseButtonPress ? Qt::MouseButtons(button) : Qt::NoButton, modifiers, device);
            e.setTimestamp(time);
            QCoreApplication::sendEvent(target, &e);
        };
        m_sending = true;
        send(QEvent::MouseButtonPress, pressAt, pressTime);
        send(QEvent::MouseButtonRelease, releaseAt, releaseTime);
        m_sending = false;
    }

    void drop()
    {
        m_giveUp.stop();
        m_soon.stop();
        disconnect(m_hidden);
        m_target = nullptr;
        m_popup = nullptr;
        m_released = false;
        m_closesOnly = false;
        m_finger = false;
    }

    QList<Card> m_cards;
    QPointer<QWindow> m_target; // set: a click is being kept
    QPointer<QWindow> m_popup;
    QMetaObject::Connection m_hidden;
    Qt::MouseButton m_button = Qt::NoButton;
    Qt::KeyboardModifiers m_modifiers;
    QPointF m_pressAt, m_releaseAt;
    quint64 m_pressTime = 0, m_releaseTime = 0;
    QPointer<const QPointingDevice> m_device;
    bool m_released = false;
    bool m_closesOnly = false;
    bool m_finger = false; // kept from a finger, not from the mouse
    bool m_sending = false;
    QTimer m_giveUp;
    QTimer m_soon;
};

QPointer<ClickPasser> g_clicks;
bool g_holdTaken = false;

// The mouse click Windows makes of a finger, for programs that know only
// the mouse: a left click after a tap, a right click after a hold. The
// shell has had the finger itself by then, and Qt gives such a click to an
// open popup as a press outside it: the card a tap had just opened closed
// again, and so did every menu of a hold (0.1.0.13, tools/winvm/touch-tour.ps1).
// The right click stays where nothing answered the hold (a panel's lists).
bool madeOfTheFinger(const QMouseEvent *event)
{
    return event->source() == Qt::MouseEventSynthesizedBySystem
        && (event->button() != Qt::RightButton || g_holdTaken);
}

// The windows this finger went down in.
QList<QPointer<QWindow>> g_fingerIn;
quint64 g_fingerSince = 0;

void fingerDown(QWindow *window, quint64 time)
{
    if (time != g_fingerSince || g_fingerIn.isEmpty()) { // not the same press told to an open popup and then to the window
        g_fingerIn.clear();
        g_fingerSince = time;
        g_holdTaken = false;
    }
    g_fingerIn.append(window);
}

// A menu that opened under a held finger: Qt tells the finger's lifting to
// the open popup first, and a menu clicks the entry it is over - holding an
// empty part of a bar opened the menu and then the settings from it. The
// finger that opened a menu chooses nothing in it; the next one does.
bool fingerThatOpened(QWindow *window)
{
    return g_holdTaken && (window->flags() & Qt::WindowType_Mask) == Qt::Popup && !g_fingerIn.contains(window);
}

// Every window's events pass the application first: one filter hears the
// pointer wherever Qt delivers it (to the popup that grabbed it too).
class Listener : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        // Windows only: an item's own copy of the event says the same again.
        if (!watched->isWindowType())
            return false;
        switch (event->type()) {
        case QEvent::TouchBegin:
            fingerDown(static_cast<QWindow *>(watched), static_cast<QTouchEvent *>(event)->timestamp());
            return g_clicks && g_clicks->touched(static_cast<QWindow *>(watched), static_cast<QTouchEvent *>(event));
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
            if (fingerThatOpened(static_cast<QWindow *>(watched))) {
                event->ignore(); // so that Qt gives it to the window the finger went down in
                return true;
            }
            return g_clicks && g_clicks->touched(static_cast<QWindow *>(watched), static_cast<QTouchEvent *>(event));
        case QEvent::MouseButtonDblClick:
            return madeOfTheFinger(static_cast<QMouseEvent *>(event));
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
            PointerWatch::setPosition(static_cast<QMouseEvent *>(event)->globalPosition());
            if (madeOfTheFinger(static_cast<QMouseEvent *>(event))) {
                qCDebug(lcPointer) << "a click made of a finger left out" << event;
                return true;
            }
            return g_clicks && g_clicks->heard(static_cast<QWindow *>(watched), static_cast<QMouseEvent *>(event));
        case QEvent::MouseMove:
            PointerWatch::setPosition(static_cast<QMouseEvent *>(event)->globalPosition());
            break;
        case QEvent::Enter:
            PointerWatch::setPosition(static_cast<QEnterEvent *>(event)->globalPosition());
            break;
        default:
            break;
        }
        return false;
    }
};

QPointer<Listener> g_listener;

} // namespace

PointerWatch::PointerWatch(QObject *parent)
    : QObject(parent)
{
    start();
}

void PointerWatch::start()
{
    QCoreApplication *app = QCoreApplication::instance();
    if (!app || g_listener)
        return;
    g_clicks = new ClickPasser(app);
    g_listener = new Listener(app);
    app->installEventFilter(g_listener);
}

bool PointerWatch::known() const
{
    return g_known;
}

QPointF PointerWatch::position() const
{
    return g_pos;
}

bool PointerWatch::over(QQuickItem *item, qreal margin) const
{
    if (!g_known || !item || !item->window())
        return false;
    return onScreen(item).adjusted(-margin, -margin, margin, margin).contains(g_pos);
}

void PointerWatch::passClicks(QQuickItem *card, QQuickItem *opener)
{
    if (g_clicks)
        g_clicks->setCard(card, opener);
}

void PointerWatch::holdTaken()
{
    g_holdTaken = true;
}

void PointerWatch::setPosition(const QPointF &global)
{
    g_pos = global;
    g_known = true;
}
