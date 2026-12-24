// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "trial.h"
#include "noactivate.h"
#include "screenplace.h"
#include "surface.h"
#include "windowlook.h"
#include "sounds.h"
#include "notices.h"

#include <QCursor>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QtMath>

Q_LOGGING_CATEGORY(lcTrial, "ushellnt.trial")

namespace {
Trial *g_instance = nullptr;

// Whether a bar on `screen` sees a full-screen app there (a game, a video,
// a presentation): then the trial's bar never takes the keyboard from it.
bool fullscreenOn(QScreen *screen)
{
    const auto windows = QGuiApplication::topLevelWindows();
    for (QWindow *w : windows) {
        const auto *surface = qobject_cast<const Surface *>(w);
        if (surface && surface->screen() == screen && surface->fullscreenApp())
            return true;
    }
    return false;
}
// The screens a trial is about that pin one monitor (or one screen of an
// older layout): All, Primary and Others name no screen of their own.
bool namesAScreen(const ScreenSpec &spec)
{
    return spec.kind == ScreenSpec::Monitor || spec.kind == ScreenSpec::One || spec.kind == ScreenSpec::Index;
}
} // namespace

Trial::Trial(QQmlEngine *engine, QObject *parent) : QObject(parent), m_engine(engine)
{
    g_instance = this;
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Trial::tick);
    // Windows' arrangement changing while a trial counts: looked at once the
    // burst has settled (a dock station or Remote Desktop sends several
    // changes within a second; the host waits as long - Host::queueScreenSync).
    m_screensSettle.setSingleShot(true);
    bool ok = false;
    const int settle = qEnvironmentVariableIntValue("USHELLNT_SCREEN_SETTLE_MS", &ok);
    m_screensSettle.setInterval(ok && settle >= 0 ? settle + 100 : 600);
    connect(&m_screensSettle, &QTimer::timeout, this, &Trial::checkScreens);
    auto arrangementChanged = [this] {
        if (active() && !m_screens.isEmpty())
            m_screensSettle.start();
    };
    connect(qApp, &QGuiApplication::screenAdded, this, arrangementChanged);
    connect(qApp, &QGuiApplication::screenRemoved, this, arrangementChanged);
}

Trial::~Trial()
{
    delete m_bar;
    if (g_instance == this)
        g_instance = nullptr;
}

Trial *Trial::instance()
{
    return g_instance;
}

void Trial::start(const QString &description, std::function<void()> back, int seconds, const QString &key,
                  const QList<ScreenSpec> &screens)
{
    if (active() && !key.isEmpty() && key == m_key) {
        // The same change once more (the same bar moved again): still one
        // trial, and Back goes to where it all began - so the screens of
        // that beginning stay among those it is about.
        qCInfo(lcTrial).noquote() << "trying" << description << "instead of" << m_description;
        const QList<ScreenInfo> now = connectedScreens();
        for (const ScreenSpec &spec : screens)
            if (!m_screens.contains(spec) && (!namesAScreen(spec) || !spec.match(now).isEmpty()))
                m_screens.append(spec);
    } else {
        // Only the screens there now: a monitor already away when the trial
        // begins (a bar pinned to it, not shown) is no reason to go back.
        m_screens.clear();
        const QList<ScreenInfo> now = connectedScreens();
        for (const ScreenSpec &spec : screens)
            if (!namesAScreen(spec) || !spec.match(now).isEmpty())
                m_screens.append(spec);
        if (active())
            keep(); // the one before stays
        m_back = std::move(back);
        qCInfo(lcTrial).noquote() << "trying" << description << "-" << seconds << "s to keep it";
        if (Sounds::instance())
            Sounds::instance()->play(QStringLiteral("window-question")); // keep it?
    }
    m_description = description;
    m_key = key;
    // Tests shorten every trial (the 15 s of a bar moved, say).
    bool shorter = false;
    const int testSeconds = qEnvironmentVariableIntValue("USHELLNT_TRIAL_SECONDS", &shorter);
    m_left = shorter && testSeconds > 0 ? testSeconds : seconds;
    m_timer.start();
    if (!m_bar) {
        // Its own window, on top of everything: the bars themselves may be
        // what changed, or gone.
        m_bar = new QQuickView(m_engine, nullptr);
        m_bar->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
        // Marked: over a full-screen app (the flag up) it never takes the
        // keyboard; otherwise place() asks for it, the user having just
        // changed something.
        NoActivate::apply(m_bar);
        WindowLook::prepare(m_bar, false);
        m_bar->setResizeMode(QQuickView::SizeViewToRootObject);
        m_bar->setSource(QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/TrialBar.qml")));
        // As wide as its words, in the middle also when they change.
        connect(m_bar, &QWindow::widthChanged, this, [this] {
            if (m_bar->isVisible())
                placeOn(m_bar->screen());
        });
        // Its screen changed size or left while it asks: still in sight.
        m_follower = new ScreenPlace::Follower(m_bar, [this] { followScreen(); }, {}, this);
    }
    // First the words, then the window: placed with the last trial's words
    // it came too narrow for a longer one, "Back" cut in half, and off the middle.
    emit changed();
    // The window follows its content an event later only.
    if (const QQuickItem *root = m_bar->rootObject())
        m_bar->resize(qCeil(root->width()), qCeil(root->height()));
    place();
    emit started();
}

// Where the trial's bar goes: the first screen it is about that is
// connected (where the change went), else the one under the pointer.
QScreen *Trial::screenToShowOn() const
{
    const QList<QScreen *> all = QGuiApplication::screens();
    const QList<ScreenInfo> infos = Surface::screenInfos();
    for (const ScreenSpec &spec : m_screens) {
        if (spec.kind == ScreenSpec::Primary && QGuiApplication::primaryScreen())
            return QGuiApplication::primaryScreen();
        if (!namesAScreen(spec))
            continue;
        const QList<int> at = spec.match(infos);
        if (!at.isEmpty() && at.first() >= 0 && at.first() < all.size())
            return all.at(at.first());
    }
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    return screen ? screen : QGuiApplication::primaryScreen();
}

QList<ScreenInfo> Trial::connectedScreens() const
{
    return m_connected ? m_connected() : Surface::screenInfos();
}

QScreen *Trial::screen() const
{
    return m_bar && m_bar->isVisible() ? m_bar->screen() : nullptr;
}

// Windows' arrangement changed while the trial counts: on as long as every
// screen it is about is still connected; once one is gone, back - with a
// notice, the bar having vanished from under the user's eyes, or being
// about to.
void Trial::checkScreens()
{
    m_screensSettle.stop();
    if (!active() || m_screens.isEmpty())
        return;
    const QList<ScreenInfo> infos = connectedScreens();
    for (const ScreenSpec &spec : std::as_const(m_screens)) {
        if (!namesAScreen(spec) || !spec.match(infos).isEmpty())
            continue;
        const QString what = m_description;
        qCInfo(lcTrial).noquote() << "a screen of the trial left:" << spec.monitor.label() << "- back from" << what;
        if (Notices *notices = Notices::instance())
            notices->post(tr("A screen was disconnected"),
                          tr("%1: back to how it was. A bar whose monitor is gone shows on the main screen until it "
                             "returns.").arg(what));
        revert();
        return;
    }
    // Still all there: the bar follows its screen (moved, or now another).
    if (m_bar && m_bar->isVisible())
        placeOn(screenToShowOn());
}

// On the screen under the pointer, where the user is looking. It takes the
// keyboard (Enter keeps, Esc goes back) unless a full-screen app is on that
// screen: a game or a presentation keeps its focus, the mouse still works.
// A trial about given screens: on the first of them that is connected.
void Trial::place()
{
    QScreen *screen = screenToShowOn();
    if (!screen)
        return;
    m_takesKeys = !fullscreenOn(screen);
    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool;
    if (!m_takesKeys)
        flags |= Qt::WindowDoesNotAcceptFocus;
    if (m_bar->flags() != flags) {
        m_bar->hide(); // the flags change on a hidden window
        m_bar->setFlags(flags);
        NoActivate::sync(m_bar);
    }
    placeOn(screen);
    m_bar->show();
    if (m_takesKeys)
        m_bar->requestActivate();
}

// The top middle of the screen's free area, 24 px in.
void Trial::placeOn(QScreen *screen)
{
    if (!m_bar || !screen)
        return;
    ScreenPlace::moveTo(m_bar, screen,
                        ScreenPlace::position(ScreenPlace::area(screen), m_bar->size(), ScreenPlace::Spot::TopCenter, 24));
}

// While it shows: placed again only - its keyboard stays as place() decided
// (moving a window never activates it).
void Trial::followScreen()
{
    if (m_bar && m_bar->isVisible())
        placeOn(ScreenPlace::screenFor(m_bar));
}

void Trial::tick()
{
    if (--m_left <= 0) {
        qCInfo(lcTrial).noquote() << "no answer: back from" << m_description;
        revert();
        return;
    }
    emit changed();
}

void Trial::keep()
{
    if (!active())
        return;
    qCInfo(lcTrial).noquote() << "kept" << m_description;
    m_back = nullptr;
    finish();
}

void Trial::revert()
{
    if (!active())
        return;
    auto back = std::move(m_back);
    m_back = nullptr;
    finish();
    back();
}

void Trial::finish()
{
    m_timer.stop();
    m_screensSettle.stop();
    m_screens.clear();
    m_left = 0;
    m_key.clear();
    if (m_bar)
        m_bar->hide();
    emit changed();
}
