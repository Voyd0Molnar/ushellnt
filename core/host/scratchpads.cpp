// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "scratchpads.h"

#include "hotkey.h"
#include "modes.h"
#include "noexplorer.h"
#include "theme.h"

#include <QAbstractItemModel>
#include <QCursor>
#include <QGuiApplication>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRemoteObjectReplica>
#include <QScreen>

Q_LOGGING_CATEGORY(lcScratchpads, "ushellnt.scratchpads")

namespace {
constexpr int kLaunchWaitMs = 15000;
const char kPlaceSignature[] = "place(quint64,int,int,int,int)";
// windows/1.3
const char kSlideInSignature[] = "slideIn(quint64,int,int,int,int,int,int,int)";
const char kSlideAwaySignature[] = "slideAway(quint64,int,int,int)";
Scratchpads *g_instance = nullptr;
} // namespace

Scratchpads::Scratchpads(Service windows, bool hotkeys, QObject *parent)
    : QObject(parent), m_windows(std::move(windows)), m_hotkeys(hotkeys)
{
    m_wait.setInterval(200);
    connect(&m_wait, &QTimer::timeout, this, &Scratchpads::checkLaunched);
    g_instance = this;
}

Scratchpads::~Scratchpads()
{
    if (g_instance == this)
        g_instance = nullptr;
}

Scratchpads *Scratchpads::instance()
{
    return g_instance;
}

void Scratchpads::setConfig(const QJsonArray &config)
{
    if (config == m_config)
        return;
    m_config = config;
    // Windows already found stay with their scratchpad (by name).
    QHash<QString, quint64> kept;
    for (const Pad &p : std::as_const(m_pads)) {
        kept.insert(p.name, p.window);
        delete p.hotkey;
    }
    m_pads.clear();
    for (const QJsonValue &v : config) {
        const QJsonObject o = v.toObject();
        Pad p;
        p.name = o.value(QStringLiteral("name")).toString();
        p.app = o.value(QStringLiteral("app")).toString();
        p.title = o.value(QStringLiteral("title")).toString().trimmed();
        if (p.name.isEmpty() || (p.app.isEmpty() && p.title.isEmpty()))
            continue;
        p.key = o.value(QStringLiteral("key")).toString();
        p.place = o.value(QStringLiteral("place")).toString(QStringLiteral("top"));
        const QJsonArray size = o.value(QStringLiteral("size")).toArray();
        if (size.size() == 2) {
            p.width = qBound(10.0, size.at(0).toDouble(60), 100.0);
            p.height = qBound(10.0, size.at(1).toDouble(50), 100.0);
        }
        p.window = kept.value(p.name);
        m_pads.append(p);
    }
    // The keys, once the list is settled (Pad is copied while it grows).
    for (Pad &p : m_pads) {
        if (!m_hotkeys || p.key.isEmpty())
            continue;
        p.hotkey = new GlobalHotkey(p.key, this);
        const QString name = p.name;
        connect(p.hotkey, &GlobalHotkey::pressed, this, [this, name] {
            QString error;
            if (!toggle(name, &error))
                qCWarning(lcScratchpads).noquote() << "scratchpad" << name << "-" << error;
        });
#ifdef Q_OS_WIN // elsewhere the desktop's shortcuts run `ushellnt msg scratchpad`
        if (!p.hotkey->registered())
            qCWarning(lcScratchpads).noquote() << "scratchpad" << p.name << "- the key" << p.key << "is taken or not a key";
#endif
    }
}

QStringList Scratchpads::names() const
{
    QStringList out;
    for (const Pad &p : m_pads)
        out << p.name;
    return out;
}

QString Scratchpads::stateOf(const Pad &pad, const QList<Row> &rows) const
{
    if (pad.window)
        for (const Row &r : rows)
            if (r.id == pad.window)
                return r.hidden ? QStringLiteral("away") : QStringLiteral("shown");
    return QStringLiteral("closed");
}

QVariantList Scratchpads::list() const
{
    const QList<Row> now = rows();
    QVariantList out;
    for (const Pad &p : m_pads) {
        const QString what = p.title.isEmpty() ? p.app
                             : p.app.isEmpty() ? QStringLiteral("\u201c%1\u201d").arg(p.title)
                                               : QStringLiteral("%1 \u201c%2\u201d").arg(p.app, p.title);
        out << QVariantMap{{QStringLiteral("name"), p.name}, {QStringLiteral("key"), p.key},
                           {QStringLiteral("what"), what}, {QStringLiteral("state"), stateOf(p, now)}};
    }
    return out;
}

QStringList Scratchpads::describe() const
{
    const QList<Row> now = rows();
    QStringList out;
    for (const Pad &p : m_pads) {
        const QString state = stateOf(p, now);
        const QString where = state == QLatin1String("shown")  ? QStringLiteral("shown")
                              : state == QLatin1String("away") ? QStringLiteral("put away")
                                                               : QStringLiteral("not open");
        const QString what = p.title.isEmpty() ? p.app
                             : p.app.isEmpty() ? QStringLiteral("\u201c%1\u201d").arg(p.title)
                                               : QStringLiteral("%1 \u201c%2\u201d").arg(p.app, p.title);
        out << QStringLiteral("%1: %2%3 - %4").arg(p.name, what, p.key.isEmpty() ? QString() : QStringLiteral(" (") + p.key + QLatin1Char(')'), where);
    }
    return out;
}

QObject *Scratchpads::replica() const
{
    QObject *proxy = m_windows ? m_windows() : nullptr;
    QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    if (!r || r->metaObject()->indexOfMethod(kPlaceSignature) < 0)
        return nullptr; // no provider, or one older than windows/1.2
    auto *rep = qobject_cast<QRemoteObjectReplica *>(r);
    return rep && rep->isReplicaValid() ? r : nullptr;
}

// The windows there are - shown, then those put away.
QList<Scratchpads::Row> Scratchpads::rows(int *filling) const
{
    QList<Row> out;
    if (filling)
        *filling = 0;
    QObject *r = replica();
    if (!r)
        return out;
    if (auto *model = r->property("windows").value<QAbstractItemModel *>()) {
        const QHash<int, QByteArray> names = model->roleNames();
        const int idRole = names.key("windowId", -1), appRole = names.key("appId", -1), screenRole = names.key("screen", -1),
                  titleRole = names.key("title", -1);
        for (int i = 0; i < model->rowCount(); ++i) {
            const QModelIndex index = model->index(i, 0);
            Row row;
            row.id = model->data(index, idRole).toULongLong();
            row.appId = model->data(index, appRole).toString();
            row.screen = model->data(index, screenRole).toString();
            row.title = model->data(index, titleRole).toString();
            if (row.id) // rows arrive empty and fill in a moment later
                out.append(row);
            else if (filling)
                ++*filling;
        }
    }
    for (const QVariant &v : r->property("hiddenWindows").toList()) {
        const QVariantMap m = v.toMap();
        out.append({m.value(QStringLiteral("windowId")).toULongLong(), m.value(QStringLiteral("appId")).toString(),
                    m.value(QStringLiteral("screen")).toString(), true, m.value(QStringLiteral("title")).toString()});
    }
    return out;
}

bool Scratchpads::owned(quint64 window, const Pad *except) const
{
    for (const Pad &p : m_pads)
        if (&p != except && p.window == window)
            return true;
    return false;
}

// The app's, if it names one; with the text in its title, if it names one.
bool Scratchpads::fits(const Row &row, const Pad &pad)
{
    return (pad.app.isEmpty() || row.appId == pad.app)
           && (pad.title.isEmpty() || row.title.contains(pad.title, Qt::CaseInsensitive));
}

bool Scratchpads::toggle(const QString &name, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    Pad *pad = nullptr;
    for (Pad &p : m_pads)
        if (p.name == name)
            pad = &p;
    if (!pad)
        return fail(m_pads.isEmpty() ? QStringLiteral("the layout has no scratchpads")
                                     : QStringLiteral("no scratchpad \"%1\" (%2)").arg(name, names().join(QStringLiteral(", "))));
    QObject *r = replica();
    if (!r)
        return fail(QStringLiteral("no windows provider that can place windows (windows/1.2)"));

    int filling = 0;
    const QList<Row> now = rows(&filling);
    const Row *mine = nullptr;
    for (const Row &row : now)
        if (row.id == pad->window)
            mine = &row;
    // Its window may be a row the model replica has not filled in yet (a
    // window shown again comes back as a new row): asked again in a moment
    // rather than taken for closed and started a second time (VM run 12:
    // the scratchpad shown just before was not found, nothing was hidden).
    if (!mine && filling > 0 && pad->waits < 20) {
        ++pad->waits;
        QTimer::singleShot(50, this, [this, name] { toggle(name, nullptr); });
        return true;
    }
    pad->waits = 0;
    if (!mine) { // closed, or never found: the app's first window no one has
        pad->window = 0;
        for (const Row &row : now)
            if (fits(row, *pad) && !owned(row.id, pad)) {
                pad->window = row.id;
                mine = &row;
                break;
            }
    }
    if (!mine && pad->app.isEmpty())
        return fail(QStringLiteral("no open window has \u201c%1\u201d in its title").arg(pad->title));
    if (!mine) {
        if (pad->launched.isValid() && pad->launched.elapsed() < kLaunchWaitMs)
            return true; // started already; its window is on the way
        QObject *proxy = m_windows();
        if (QObject *gate = proxy->property("gate").value<QObject *>())
            QMetaObject::invokeMethod(gate, "allow");
        if (!NoExplorer::instance() || !NoExplorer::instance()->holdBack(pad->app))
            QMetaObject::invokeMethod(r, "launch", Q_ARG(QString, pad->app));
        pad->launched.start();
        m_wait.start();
        return true;
    }
    const bool inFront = !mine->hidden && r->property("activeWindowId").toULongLong() == pad->window;
    if (inFront)
        putAway(*pad, *mine);
    else
        show(*pad, now);
    return true;
}

bool Scratchpads::putAway(const QString &name, QString *error)
{
    for (const Pad &p : std::as_const(m_pads)) {
        if (p.name != name)
            continue;
        if (!replica()) {
            if (error)
                *error = QStringLiteral("no windows provider that can place windows (windows/1.2)");
            return false;
        }
        const QList<Row> now = rows();
        for (const Row &row : now)
            if (p.window && row.id == p.window && !row.hidden)
                putAway(p, row);
        return true;
    }
    if (error)
        *error = QStringLiteral("no scratchpad \"%1\"").arg(name);
    return false;
}

QScreen *Scratchpads::screenNamed(const QString &name)
{
    if (!name.isEmpty())
        for (QScreen *s : QGuiApplication::screens())
            if (s->name() == name)
                return s;
    return nullptr;
}

// Out past its edge (windows/1.3, when slides are on), else hidden at once.
void Scratchpads::putAway(const Pad &pad, const Row &row)
{
    QObject *r = replica();
    if (!r)
        return;
    const int ms = slideMs();
    QScreen *screen = screenNamed(row.screen);
    if (!screen)
        screen = QGuiApplication::screenAt(QCursor::pos());
    if (ms > 0 && screen && r->metaObject()->indexOfMethod(kSlideAwaySignature) >= 0) {
        const QPoint to = slideEdge(screen, pad.place, geometryFor(screen, pad.place, pad.width, pad.height));
        QMetaObject::invokeMethod(r, "slideAway", Q_ARG(quint64, pad.window), Q_ARG(int, to.x()), Q_ARG(int, to.y()),
                                  Q_ARG(int, ms));
        return;
    }
    QMetaObject::invokeMethod(r, "setHidden", Q_ARG(quint64, pad.window), Q_ARG(bool, true));
}

int Scratchpads::slideMs()
{
    bool set = false;
    const int forced = qEnvironmentVariableIntValue("USHELLNT_SCRATCHPAD_ANIMATION_MS", &set);
    if (set)
        return qBound(0, forced, 1000);
    if (Modes *modes = Modes::instance(); modes && modes->quiet())
        return 0;
    // 0 while the theme's motion is off: Windows' "Animation effects" off,
    // high contrast, Game mode's animations.
    Theme *theme = Theme::instance();
    return theme ? qBound(0, theme->motion().value(QStringLiteral("fast")).toInt(), 400) : 0;
}

QPoint Scratchpads::slideEdge(QScreen *screen, const QString &place, const QRect &target)
{
    // The whole screen in physical pixels, as geometryFor counts.
    const QRect g = screen->geometry();
    const qreal dpr = screen->devicePixelRatio();
    const QRect whole(g.x(), g.y(), qRound(g.width() * dpr), qRound(g.height() * dpr));
    if (place == QLatin1String("bottom"))
        return QPoint(target.x(), whole.bottom() + 1);
    if (place == QLatin1String("left"))
        return QPoint(whole.x() - target.width(), target.y());
    if (place == QLatin1String("right"))
        return QPoint(whole.right() + 1, target.y());
    if (place == QLatin1String("center"))
        return QPoint(target.x(), target.y() + qMax(24, target.height() / 12)); // rises a little
    return QPoint(target.x(), whole.y() - target.height()); // "top": from above
}

void Scratchpads::show(Pad &pad, const QList<Row> &rows)
{
    QObject *r = replica();
    if (!r)
        return;
    // The active window's screen, else the mouse's.
    QScreen *screen = nullptr;
    const quint64 active = r->property("activeWindowId").toULongLong();
    for (const Row &row : rows)
        if (row.id == active && !row.screen.isEmpty())
            for (QScreen *s : QGuiApplication::screens())
                if (s->name() == row.screen)
                    screen = s;
    if (!screen)
        screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const QRect g = geometryFor(screen, pad.place, pad.width, pad.height);
    if (QObject *gate = m_windows()->property("gate").value<QObject *>())
        QMetaObject::invokeMethod(gate, "allow"); // it may come to the front
    const int ms = slideMs();
    if (ms > 0 && r->metaObject()->indexOfMethod(kSlideInSignature) >= 0) {
        const QPoint from = slideEdge(screen, pad.place, g);
        QMetaObject::invokeMethod(r, "slideIn", Q_ARG(quint64, pad.window), Q_ARG(int, from.x()), Q_ARG(int, from.y()),
                                  Q_ARG(int, g.x()), Q_ARG(int, g.y()), Q_ARG(int, g.width()), Q_ARG(int, g.height()),
                                  Q_ARG(int, ms));
        return;
    }
    QMetaObject::invokeMethod(r, "place", Q_ARG(quint64, pad.window), Q_ARG(int, g.x()), Q_ARG(int, g.y()),
                              Q_ARG(int, g.width()), Q_ARG(int, g.height()));
}

QRect Scratchpads::geometryFor(QScreen *screen, const QString &place, double widthPercent, double heightPercent)
{
    // Qt keeps a screen's native top-left and scales its size: the free
    // area in physical pixels is the screen's origin plus the scaled rest.
    const QRect g = screen->geometry();
    const QRect a = screen->availableGeometry();
    const qreal dpr = screen->devicePixelRatio();
    const QRect free(qRound(g.x() + (a.x() - g.x()) * dpr), qRound(g.y() + (a.y() - g.y()) * dpr),
                     qRound(a.width() * dpr), qRound(a.height() * dpr));
    const int w = qRound(free.width() * widthPercent / 100);
    const int h = qRound(free.height() * heightPercent / 100);
    int x = free.x() + (free.width() - w) / 2;
    int y = free.y() + (free.height() - h) / 2;
    if (place == QLatin1String("top") || place.isEmpty())
        y = free.y();
    else if (place == QLatin1String("bottom"))
        y = free.bottom() + 1 - h;
    else if (place == QLatin1String("left"))
        x = free.x();
    else if (place == QLatin1String("right"))
        x = free.right() + 1 - w;
    return QRect(x, y, w, h);
}

// An app started for a scratchpad: its first new window becomes it.
void Scratchpads::checkLaunched()
{
    bool waiting = false;
    const QList<Row> now = rows();
    for (Pad &pad : m_pads) {
        if (!pad.launched.isValid())
            continue;
        if (pad.launched.elapsed() > kLaunchWaitMs) {
            qCWarning(lcScratchpads).noquote() << "scratchpad" << pad.name << "- no window of" << pad.app << "came";
            pad.launched.invalidate();
            continue;
        }
        for (const Row &row : now) {
            if (fits(row, pad) && !row.hidden && !owned(row.id, &pad)) {
                pad.window = row.id;
                pad.launched.invalidate();
                show(pad, now);
                break;
            }
        }
        waiting = waiting || pad.launched.isValid();
    }
    if (!waiting)
        m_wait.stop();
}
