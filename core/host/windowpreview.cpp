// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "windowpreview.h"

#include "caller.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QTimerEvent>

#ifdef Q_OS_WIN
#  include <qt_windows.h>
#  include <dwmapi.h>
#endif

Q_LOGGING_CATEGORY(lcPreview, "ushellnt.preview")

namespace {

#ifdef Q_OS_WIN
class DwmPainter : public WindowPreview::Painter
{
public:
    quintptr attach(QQuickWindow *into, quint64 windowId) override
    {
        // winId() is a real window only on the windows platform (offscreen
        // has numbers of its own).
        if (QGuiApplication::platformName() != QLatin1String("windows"))
            return 0;
        const HWND source = reinterpret_cast<HWND>(quintptr(windowId));
        if (!IsWindow(source))
            return 0;
        HTHUMBNAIL picture = nullptr;
        const HRESULT hr = DwmRegisterThumbnail(reinterpret_cast<HWND>(into->winId()), source, &picture);
        if (FAILED(hr)) {
            qCInfo(lcPreview) << "no picture of window" << windowId << Qt::hex << quint32(hr);
            return 0;
        }
        return reinterpret_cast<quintptr>(picture);
    }
    void detach(quintptr picture) override { DwmUnregisterThumbnail(reinterpret_cast<HTHUMBNAIL>(picture)); }
    QSize sourceSize(quintptr picture) override
    {
        SIZE size = {};
        if (FAILED(DwmQueryThumbnailSourceSize(reinterpret_cast<HTHUMBNAIL>(picture), &size)))
            return {};
        return QSize(size.cx, size.cy);
    }
    bool update(quintptr picture, const QRect &source, const QRect &target, qreal opacity, bool visible) override
    {
        const auto rect = [](const QRect &r) { return RECT{r.x(), r.y(), r.x() + r.width(), r.y() + r.height()}; };
        DWM_THUMBNAIL_PROPERTIES p = {};
        p.dwFlags = DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE
                    | DWM_TNP_SOURCECLIENTAREAONLY;
        p.fVisible = visible;
        p.opacity = BYTE(qBound(0, qRound(opacity * 255), 255));
        p.rcDestination = rect(target);
        p.rcSource = rect(source);
        p.fSourceClientAreaOnly = FALSE;
        return SUCCEEDED(DwmUpdateThumbnailProperties(reinterpret_cast<HTHUMBNAIL>(picture), &p));
    }
};
#else
class DwmPainter : public WindowPreview::Painter
{
public:
    quintptr attach(QQuickWindow *, quint64) override { return 0; }
    void detach(quintptr) override {}
    QSize sourceSize(quintptr) override { return {}; }
    bool update(quintptr, const QRect &, const QRect &, qreal, bool) override { return false; }
};
#endif

WindowPreview::Painter *g_painter = nullptr;

WindowPreview::Painter *painter()
{
    static DwmPainter own;
    return g_painter ? g_painter : &own;
}

} // namespace

void WindowPreview::setPainter(Painter *painter)
{
    g_painter = painter;
}

WindowPreview::WindowPreview(QQuickItem *parent)
    : QQuickItem(parent)
{
    // Given its parent before it was one of these (C++; QML's come later).
    follow(window());
}

WindowPreview::~WindowPreview()
{
    m_watch.stop();
    if (m_picture)
        painter()->detach(m_picture);
}

void WindowPreview::setWindowId(quint64 id)
{
    if (m_windowId == id)
        return;
    drop();
    m_windowId = id;
    emit windowIdChanged();
    polish();
}

QRectF WindowPreview::fitted(const QSizeF &source, const QRectF &box)
{
    if (source.isEmpty() || box.isEmpty())
        return {};
    const QSizeF size = source.width() <= box.width() && source.height() <= box.height()
                            ? source
                            : source.scaled(box.size(), Qt::KeepAspectRatio);
    return QRectF(box.x() + (box.width() - size.width()) / 2, box.y() + (box.height() - size.height()) / 2,
                  size.width(), size.height());
}

// Whoever made it: asked once QML has set it up, as WinNumbers does.
bool WindowPreview::mine() const
{
    if (m_mine >= 0)
        return m_mine == 1;
    const bool yes = Caller::internal(QStringLiteral("show other windows' pictures"), this);
    if (QQmlEngine::contextForObject(this))
        m_mine = yes ? 1 : 0;
    return yes;
}

void WindowPreview::itemChange(ItemChange change, const ItemChangeData &data)
{
    if (change == ItemSceneChange)
        follow(data.window);
    else if (change == ItemVisibleHasChanged)
        polish();
    QQuickItem::itemChange(change, data);
}

void WindowPreview::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickItem::geometryChange(now, before);
    polish();
}

// The picture belongs to the window the item is in. Its place there changes
// with anything above the item (a card growing in, a list scrolling), so it
// is worked out on each frame that window draws - none while nothing moves.
void WindowPreview::follow(QQuickWindow *window)
{
    if (m_window == window)
        return;
    drop();
    if (m_window)
        disconnect(m_window, nullptr, this, nullptr);
    m_window = window;
    if (!window)
        return;
    connect(window, &QQuickWindow::afterAnimating, this, &WindowPreview::sync);
    // Its native window goes when it is closed, the picture with it.
    connect(window, &QWindow::visibleChanged, this, [this](bool visible) {
        if (visible)
            polish();
        else
            drop();
    });
    polish();
}

void WindowPreview::updatePolish()
{
    sync();
}

void WindowPreview::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == m_watch.timerId())
        sync(); // the other window resized, or gone
    else
        QQuickItem::timerEvent(event);
}

void WindowPreview::sync()
{
    if (!m_window || !m_window->isVisible() || !m_window->handle() || !m_windowId || !isComponentComplete())
        return;
    if (!m_picture) {
        if (m_refused || !isVisible())
            return;
        m_picture = mine() ? painter()->attach(m_window, m_windowId) : 0;
        if (!m_picture) {
            m_refused = true;
            return;
        }
        m_watch.start(500, this);
    }
    const QSize size = painter()->sourceSize(m_picture);
    if (size.isEmpty()) { // the window has gone
        drop();
        m_refused = true;
        return;
    }

    qreal opacity = 1;
    QRectF clip(QPointF(0, 0), QSizeF(m_window->size()));
    for (const QQuickItem *i = this; i; i = i->parentItem()) {
        opacity *= i->opacity();
        if (i->clip())
            clip &= i->mapRectToScene(i->clipRect());
    }
    // In the item's own coordinates the window's pixels are smaller by its
    // scale and the monitor's: "not enlarged" is meant on the monitor.
    const qreal dpr = m_window->effectiveDevicePixelRatio();
    const QRectF box = mapRectToScene(boundingRect());
    const QRectF place = fitted(QSizeF(size) / dpr, box);
    const QRectF seen = place & clip;
    QRect source, target;
    if (!seen.isEmpty()) {
        const qreal sx = size.width() / place.width(), sy = size.height() / place.height();
        source = QRectF((seen.x() - place.x()) * sx, (seen.y() - place.y()) * sy, seen.width() * sx, seen.height() * sy)
                     .toRect();
        target = QRectF(seen.topLeft() * dpr, seen.size() * dpr).toRect();
    }
    const bool visible = isVisible() && !source.isEmpty() && !target.isEmpty();
    if (source == m_source && target == m_target && visible == m_visible && qAbs(opacity - m_opacity) < 0.002)
        return;
    if (!painter()->update(m_picture, source, target, opacity, visible)) {
        drop();
        m_refused = true;
        return;
    }
    m_source = source;
    m_target = target;
    m_opacity = opacity;
    m_visible = visible;
    setShowing(visible);
}

void WindowPreview::drop()
{
    m_watch.stop();
    if (m_picture)
        painter()->detach(m_picture);
    m_picture = 0;
    m_refused = false;
    m_source = m_target = QRect();
    m_opacity = -1;
    m_visible = false;
    setShowing(false);
}

void WindowPreview::setShowing(bool showing)
{
    if (m_showing == showing)
        return;
    m_showing = showing;
    emit showingChanged();
}
