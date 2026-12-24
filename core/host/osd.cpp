// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "osd.h"

#include "noactivate.h"
#include "panels.h"
#include "screenplace.h"
#include "serviceregistry.h"
#include "windowlook.h"

#include <QCursor>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>

Q_LOGGING_CATEGORY(lcOsd, "ushellnt.osd")

namespace {
const QString kControlCenter = QStringLiteral("ushellnt.panel.control");
}

Osd::Osd(QQmlEngine *engine, QObject *parent)
    : QObject(parent), m_engine(engine), m_place(defaultPlace())
{
    m_hide.setSingleShot(true);
    m_hide.setInterval(1500);
    connect(&m_hide, &QTimer::timeout, this, [this] {
        if (m_view)
            m_view->hide();
    });
}

// Its window and QML: not before the bars' first frame (the host calls this
// once that frame is out), or at the first thing to show, whichever comes
// first. Nothing on screen needs them sooner.
void Osd::prepare()
{
    if (m_view || !m_engine)
        return;
    m_view = new QQuickView(m_engine, nullptr);
    // A card on top of everything that never takes the focus and lets the
    // clicks through to what is under it.
    m_view->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus
                     | Qt::WindowTransparentForInput);
    m_view->setTitle(QStringLiteral("µShellNT OSD"));
    NoActivate::apply(m_view); // a volume key in a full-screen game: the game keeps the keyboard
    WindowLook::prepare(m_view, false);
    m_view->setResizeMode(QQuickView::SizeViewToRootObject);
    m_view->setSource(QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/Osd.qml")));
    m_follower = new ScreenPlace::Follower(m_view, [this] { followScreen(); }, [this] { screenLeft(); }, this);
    QQuickItem *root = m_view->rootObject();
    if (!root) {
        for (const QQmlError &e : m_view->errors())
            qCWarning(lcOsd).noquote() << e.toString();
        return;
    }
    connect(root, SIGNAL(request(QString, double, bool, QString)), this, SLOT(show(QString, double, bool, QString)));
    // Only services the shell already uses (a widget, a card): the OSD
    // never starts a provider of its own.
    if (ServiceRegistry *services = ServiceRegistry::instance()) {
        auto watch = [root](const QString &name, int major) {
            if (major != 1)
                return;
            if (name == QLatin1String("audio"))
                root->setProperty("watchAudio", true);
            else if (name == QLatin1String("brightness"))
                root->setProperty("watchBrightness", true);
        };
        for (const char *name : {"audio", "brightness"})
            if (services->inUse(QString::fromLatin1(name), 1))
                watch(QString::fromLatin1(name), 1);
        connect(services, &ServiceRegistry::handedOut, root, watch, Qt::QueuedConnection); // not inside a binding
    }
}

QQuickView *Osd::window()
{
    prepare();
    return m_view;
}

Osd::~Osd()
{
    delete m_view;
}

QString Osd::defaultPlace()
{
#ifdef Q_OS_WIN
    return QStringLiteral("top");
#else
    return QStringLiteral("bottom");
#endif
}

void Osd::setPlace(const QString &place)
{
    m_place = place == QLatin1String("top") || place == QLatin1String("bottom") || place == QLatin1String("off")
                  ? place
                  : defaultPlace();
    if (m_place == QLatin1String("off") && m_view)
        m_view->hide();
}

bool Osd::isShowing() const
{
    return m_view && m_view->isVisible();
}

void Osd::showMicrophone(bool muted, const QString &name)
{
    show(QStringLiteral("microphone"), muted ? 0.0 : 1.0, muted, name);
}

void Osd::show(const QString &kind, double value, bool muted, const QString &label)
{
    if (m_place != QLatin1String("off"))
        prepare();
    if (!m_view || !m_view->rootObject() || m_place == QLatin1String("off"))
        return;
    const bool microphone = kind == QLatin1String("microphone");
    if (Panels *panels = Panels::instance(); !microphone && panels && panels->isOpen(kControlCenter))
        return; // its sliders say it already
    QQuickItem *root = m_view->rootObject();
    root->setProperty("kind", kind);
    root->setProperty("value", value);
    root->setProperty("muted", muted);
    root->setProperty("label", label);
    // Said again even when it says the same as last time (the microphone
    // muted twice from two places); a held volume key is still said once.
    if (root->metaObject()->indexOfMethod("say()") >= 0)
        QMetaObject::invokeMethod(root, "say");

    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    placeOn(screen);
    const bool wasShown = m_view->isVisible();
    if (!wasShown) {
        if (root->metaObject()->indexOfMethod("appear()") >= 0)
            QMetaObject::invokeMethod(root, "appear");
        m_view->show(); // WindowDoesNotAcceptFocus: shown without activating
    }
    m_hide.start();
}

// Top or bottom middle of the screen's free area, a twelfth of its height in.
void Osd::placeOn(QScreen *screen)
{
    if (!m_view || !m_view->rootObject() || !screen)
        return;
    QQuickItem *root = m_view->rootObject();
    const QRect area = ScreenPlace::area(screen);
    const QSize size(qRound(root->width()), qRound(root->height()));
    const int margin = qMax(24, area.height() / 12);
    const auto spot = m_place == QLatin1String("top") ? ScreenPlace::Spot::TopCenter : ScreenPlace::Spot::BottomCenter;
    ScreenPlace::moveTo(m_view, screen, ScreenPlace::position(area, size, spot, margin));
}

void Osd::followScreen()
{
    if (isShowing())
        placeOn(ScreenPlace::screenFor(m_view));
}

// It says something only for a moment: on the screen that left, it just goes.
void Osd::screenLeft()
{
    m_hide.stop();
    if (m_view)
        m_view->hide();
}
