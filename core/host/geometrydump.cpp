// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "geometrydump.h"
#include "surface.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>

namespace GeometryDump {

namespace {

// Past this many items a window's list stops: a panel with a long list
// would otherwise make a line of megabytes.
constexpr int kMaxItems = 400;

QJsonArray rectJson(const QRectF &r)
{
    return QJsonArray{qRound(r.x()), qRound(r.y()), qRound(r.width()), qRound(r.height())};
}

QJsonObject itemJson(const QString &name, const QQuickItem *item, const QScreen *screen)
{
    const QPointF topLeft = item->mapToGlobal(QPointF(0, 0));
    const QRectF logical(topLeft, QSizeF(item->width(), item->height()));
    return QJsonObject{{QStringLiteral("name"), name},
                       {QStringLiteral("rect"), rectJson(logical)},
                       {QStringLiteral("physical"), rectJson(toPhysical(logical, screen))},
                       {QStringLiteral("visible"), item->isVisible() && item->opacity() > 0}};
}

// Depth first, children in paint order: the items `keep` takes, while
// fewer than kMaxItems are listed.
void collect(const QQuickItem *item, const QScreen *screen, bool (*keep)(const QString &), QJsonArray *out)
{
    if (!item || out->size() >= kMaxItems)
        return;
    const QString name = item->objectName();
    if (!name.isEmpty() && keep(name))
        out->append(itemJson(name, item, screen));
    const QList<QQuickItem *> children = item->childItems();
    for (const QQuickItem *child : children)
        collect(child, screen, keep, out);
}

bool anyName(const QString &name)
{
    return !name.isEmpty();
}

// A popup in its own window (Popup.Window): its item's QObject parent is
// the QQuickPopup, whose objectName ("vpnCard", "thumbStrip") says which.
QString popupName(const QQuickWindow *window, QString *kind)
{
    const QList<QQuickItem *> top = window->contentItem() ? window->contentItem()->childItems() : QList<QQuickItem *>();
    for (const QQuickItem *item : top) {
        const QObject *owner = item->parent();
        if (owner && owner->inherits("QQuickPopup")) {
            *kind = QString::fromLatin1(owner->metaObject()->className());
            return owner->objectName();
        }
    }
    *kind = QString::fromLatin1(window->metaObject()->className());
    return window->objectName();
}

} // namespace

QRectF toPhysical(const QRectF &logical, const QScreen *screen)
{
    if (!screen)
        return logical;
    const QPointF origin = screen->geometry().topLeft();
    const qreal dpr = screen->devicePixelRatio();
    return QRectF(origin + (logical.topLeft() - origin) * dpr, logical.size() * dpr);
}

bool isAimedAt(const QString &objectName)
{
    static const QStringList prefixes{QStringLiteral("tile:"), QStringLiteral("app:"), QStringLiteral("launcher:"),
                                      QStringLiteral("tray:"), QStringLiteral("workspace:"), QStringLiteral("more:"),
                                      QStringLiteral("add:")};
    static const QStringList exact{QStringLiteral("startButton"), QStringLiteral("shellWork"), QStringLiteral("trayMore")};
    if (exact.contains(objectName))
        return true;
    for (const QString &p : prefixes)
        if (objectName.startsWith(p) && objectName.size() > p.size())
            return true;
    return false;
}

QJsonObject json(const QList<Surface *> &bars)
{
    QJsonArray screens;
    const QList<QScreen *> all = QGuiApplication::screens();
    for (const QScreen *s : all) {
        const QRectF r = s->geometry();
        screens.append(QJsonObject{{QStringLiteral("name"), s->name()},
                                   {QStringLiteral("rect"), rectJson(r)},
                                   {QStringLiteral("physical"), rectJson(toPhysical(r, s))},
                                   {QStringLiteral("dpr"), s->devicePixelRatio()},
                                   {QStringLiteral("primary"), s == QGuiApplication::primaryScreen()}});
    }

    QJsonArray barList;
    QList<const QWindow *> seen;
    for (const Surface *bar : bars) {
        if (!bar)
            continue;
        seen << bar;
        const QScreen *screen = bar->screen();
        QJsonArray items;
        collect(bar->contentItem(), screen, &isAimedAt, &items);
        const QRectF r = bar->geometry();
        barList.append(QJsonObject{{QStringLiteral("bar"), bar->layoutIndex()},
                                   {QStringLiteral("plugin"), bar->pluginId()},
                                   {QStringLiteral("screen"), screen ? screen->name() : QString()},
                                   {QStringLiteral("visible"), bar->isVisible()},
                                   {QStringLiteral("rect"), rectJson(r)},
                                   {QStringLiteral("physical"), rectJson(toPhysical(r, screen))},
                                   {QStringLiteral("items"), items}});
    }

    QJsonArray windows;
    const QList<QWindow *> tops = QGuiApplication::topLevelWindows();
    for (const QWindow *w : tops) {
        const auto *quick = qobject_cast<const QQuickWindow *>(w);
        if (!quick || !w->isVisible() || seen.contains(w))
            continue;
        QString kind;
        const QString name = popupName(quick, &kind);
        const QScreen *screen = w->screen();
        QJsonArray items;
        collect(quick->contentItem(), screen, &anyName, &items);
        const QRectF r = w->geometry();
        windows.append(QJsonObject{{QStringLiteral("kind"), kind},
                                   {QStringLiteral("name"), name},
                                   {QStringLiteral("rect"), rectJson(r)},
                                   {QStringLiteral("physical"), rectJson(toPhysical(r, screen))},
                                   {QStringLiteral("items"), items}});
    }

    return QJsonObject{{QStringLiteral("screens"), screens},
                       {QStringLiteral("bars"), barList},
                       {QStringLiteral("windows"), windows}};
}

} // namespace GeometryDump
