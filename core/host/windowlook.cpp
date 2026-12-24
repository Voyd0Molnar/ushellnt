// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "windowlook.h"

#include "theme.h"

#include <QPointer>
#include <QSurfaceFormat>
#include <QQuickWindow>
#include <QTimer>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace {

QColor themeColour(const char *token)
{
    const QVariant v = Theme::instance()->colors().value(QString::fromLatin1(token));
    if (v.metaType().id() == QMetaType::QColor)
        return v.value<QColor>();
    return QColor::fromString(v.toString());
}

// Windows' title bar in the theme's colours. Windows 10 knows only dark
// mode (20); the caption and its text colour (35, 36) are Windows 11's,
// and an older Windows refuses them without harm.
void styleTitleBar(QQuickWindow *window)
{
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL dark = Theme::instance()->darkGround() ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    auto colorRef = [](const QColor &c) { return COLORREF(RGB(c.red(), c.green(), c.blue())); };
    const QColor caption = themeColour("background");
    const QColor text = themeColour("text");
    if (caption.isValid()) {
        const COLORREF ref = colorRef(caption);
        DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &ref, sizeof ref);
    }
    if (text.isValid()) {
        const COLORREF ref = colorRef(text);
        DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &ref, sizeof ref);
    }
#else
    Q_UNUSED(window)
#endif
}

void setCloaked(QQuickWindow *window, bool cloaked)
{
    window->setProperty("ushellntCloaked", cloaked);
#ifdef Q_OS_WIN
    const BOOL value = cloaked ? TRUE : FALSE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 13 /* DWMWA_CLOAK */, &value, sizeof value);
#endif
}

void apply(QQuickWindow *window, bool framed)
{
    window->setColor(WindowLook::clearColour(framed));
    if (framed)
        styleTitleBar(window);
}

} // namespace

bool WindowLook::setBackdrop(QQuickWindow *window, const QString &kind, bool on)
{
    if (!window)
        return false;
    // Qt's popup windows (Popup.Window) only: never a bar or a panel, even
    // when a popover fell back to an item in its bar's window.
    const bool popupWindow = (window->flags() & Qt::WindowType_Mask) == Qt::Popup
                             || window->inherits("QQuickPopupWindow");
    if (kind != QLatin1String("popover") || !popupWindow)
        return false;
    const bool had = window->property("ushellntBackdrop").toString() == kind;
    if (!on && !had)
        return false;
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    // The material in the theme's light or dark, as the card over it.
    const BOOL dark = Theme::instance()->darkGround() ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    // The whole window is "frame" to DWM, so the material shows through
    // wherever the card is not opaque.
    const MARGINS margins = on ? MARGINS{-1, -1, -1, -1} : MARGINS{0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    const int corner = on ? 2 /* DWMWCP_ROUND */ : 0 /* DWMWCP_DEFAULT */;
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
    const int type = on ? 3 /* DWMSBT_TRANSIENTWINDOW */ : 1 /* DWMSBT_NONE */;
    const HRESULT result = DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &type, sizeof type);
    if (on && FAILED(result)) {
        // Refused (an older build after all): the card stays as it was.
        const MARGINS none{0, 0, 0, 0};
        DwmExtendFrameIntoClientArea(hwnd, &none);
        window->setProperty("ushellntBackdrop", QString());
        return false;
    }
    if (on)
        window->setColor(Qt::transparent);
    window->setProperty("ushellntBackdrop", on ? kind : QString());
    return on;
#else
    Q_UNUSED(had)
    window->setProperty("ushellntBackdrop", QString());
    return false;
#endif
}

QColor WindowLook::clearColour(bool framed)
{
    if (!framed)
        return QColor(Qt::transparent);
    const QColor background = themeColour("background");
    return background.isValid() ? background : QColor(Theme::instance()->dark() ? 0x202020 : 0xf3f3f3);
}

void WindowLook::prepare(QQuickWindow *window, bool framed)
{
    if (!window)
        return;
    window->setProperty("ushellntFramed", framed);
    // A frameless card clears to transparent, which needs an alpha channel
    // from the start: asked for before cloaking makes the native window
    // (setColor asks too, but only when the alpha differs from the last).
    if (!framed && !window->handle()) {
        QSurfaceFormat format = window->requestedFormat();
        if (format.alphaBufferSize() < 8) {
            format.setAlphaBufferSize(8);
            window->setFormat(format);
        }
    }
    apply(window, framed);
    QObject::connect(Theme::instance(), &Theme::changed, window, [window, framed] { apply(window, framed); });
    cloakUntilFrame(window);
}

void WindowLook::cloakUntilFrame(QQuickWindow *window)
{
    if (!window)
        return;
    setCloaked(window, true);
    window->setProperty("ushellntShownBy", QString());
    // The first frame swapped after this: shown. frameSwapped may come from
    // the render thread, hence queued to the window's own thread.
    auto *once = new QObject(window);
    QPointer<QQuickWindow> guard(window);
    // "ushellntShownBy" tells the tests (and a log) which way it came out.
    auto uncloak = [guard, once](const char *by) {
        if (!guard || !guard->property("ushellntCloaked").toBool())
            return;
        setCloaked(guard, false);
        guard->setProperty("ushellntShownBy", QString::fromLatin1(by));
        once->deleteLater();
    };
    QObject::connect(window, &QQuickWindow::frameSwapped, once, [uncloak] { uncloak("frame"); },
                     Qt::QueuedConnection);
    // Never left invisible: a window that does not render (no screen, a
    // stuck scene graph) shows after a while whatever it has. Three seconds,
    // not one: a first start on a slow machine compiles a panel's QML for
    // longer than a second (VM run 12: every panel came out by the timeout,
    // so the user would have seen its empty window first).
    QTimer::singleShot(WindowLook::kCloakFallbackMs, once, [uncloak] { uncloak("timeout"); });
}
