// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "controlcenter.h"

#include "caller.h"

#include "layouteditor.h"
#include "layoutio.h"
#include "manifest.h"
#include "mycards.h"
#include "pluginindex.h"
#include "pluginregistry.h"
#include "translations.h"

#include <QDir>
#include <QJsonArray>
#include <QLocale>
#include <QUrl>
#include <algorithm>

namespace {

const PluginRegistry *g_registry = nullptr;
const QString kKey = QStringLiteral("controlCenter");

// In the shell's language (Translations).
QString localized(const QJsonValue &v)
{
    return Translations::text(v);
}

QStringList strings(const QJsonValue &v)
{
    QStringList list;
    for (const QJsonValue &s : v.toArray())
        if (!s.toString().isEmpty())
            list << s.toString();
    return list;
}

// A file inside the plugin's folder: relative, no "..", no drive.
bool inside(const QString &path)
{
    return !path.isEmpty() && !QDir::isAbsolutePath(path) && !path.contains(QLatin1String(".."))
           && !path.contains(QLatin1Char('\\')) && !path.contains(QLatin1Char(':'));
}

struct Card
{
    QString id;
    QString plugin;
    QString name;
    QUrl url;
    int order = 100;
    QString mine; // the user's own card (MyCards): its id
};

// The plugins' cards, then the user's own ("my/<id>", MyCards) after them.
QList<Card> offered(const PluginRegistry &registry, const QJsonObject &layout)
{
    QList<Card> cards;
    for (const Manifest &m : registry.plugins()) {
        for (const QJsonValue &v : m.json.value(QStringLiteral("cards")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            const QString qml = o.value(QStringLiteral("qml")).toString();
            if (id.isEmpty() || id.contains(QLatin1Char('/')) || !inside(qml))
                continue;
            Card c;
            c.id = m.id + QLatin1Char('/') + id;
            c.plugin = m.id;
            c.name = localized(o.value(QStringLiteral("name")));
            if (c.name.isEmpty())
                c.name = m.name();
            c.url = QUrl::fromLocalFile(QDir(m.folder).absoluteFilePath(qml));
            c.order = o.value(QStringLiteral("order")).toInt(100);
            cards.append(c);
        }
    }
    std::stable_sort(cards.begin(), cards.end(), [](const Card &a, const Card &b) {
        if (a.order != b.order)
            return a.order < b.order;
        return a.name.localeAwareCompare(b.name) < 0;
    });
    for (const QVariant &v : MyCards::cardsIn(layout)) {
        const QVariantMap m = v.toMap();
        Card c;
        c.mine = m.value(QStringLiteral("id")).toString();
        c.id = QStringLiteral("my/") + c.mine;
        c.name = m.value(QStringLiteral("title")).toString();
        c.order = 1000;
        cards.append(c);
    }
    return cards;
}

// The ids in the order shown: the user's first, the rest after.
QStringList ordered(const QList<Card> &cards, const QJsonObject &layout)
{
    QStringList known;
    for (const Card &c : cards)
        known << c.id;
    QStringList ids;
    for (const QString &id : strings(layout.value(kKey).toObject().value(QStringLiteral("order"))))
        if (known.contains(id) && !ids.contains(id))
            ids << id;
    for (const QString &id : std::as_const(known))
        if (!ids.contains(id))
            ids << id;
    return ids;
}

} // namespace

ControlCenter::ControlCenter(QObject *parent)
    : QObject(parent)
{
    if (LayoutEditor *editor = LayoutEditor::instance())
        connect(editor, &LayoutEditor::changed, this, &ControlCenter::changed);
    // Plugins installed, removed, turned off or on: their cards come and go.
    connect(PluginEvents::instance(), &PluginEvents::changed, this, &ControlCenter::changed);
}

void ControlCenter::setRegistry(const PluginRegistry *registry)
{
    g_registry = registry;
}

QVariantList ControlCenter::cardsFor(const PluginRegistry &registry, const QJsonObject &layout)
{
    const QList<Card> cards = offered(registry, layout);
    const QStringList hidden = strings(layout.value(kKey).toObject().value(QStringLiteral("hidden")));
    QVariantList list;
    for (const QString &id : ordered(cards, layout)) {
        const auto c = std::find_if(cards.begin(), cards.end(), [&id](const Card &x) { return x.id == id; });
        list.append(QVariantMap{{QStringLiteral("id"), c->id},
                                {QStringLiteral("plugin"), c->plugin},
                                {QStringLiteral("name"), c->name},
                                {QStringLiteral("url"), c->url},
                                {QStringLiteral("hidden"), hidden.contains(c->id)},
                                {QStringLiteral("mine"), !c->mine.isEmpty()},
                                {QStringLiteral("cardId"), c->mine}});
    }
    return list;
}

QVariantList ControlCenter::cards() const
{
    if (!g_registry)
        return {};
    const LayoutEditor *editor = LayoutEditor::instance();
    return cardsFor(*g_registry, editor ? editor->json() : QJsonObject());
}

QString ControlCenter::write(const QStringList &order, const QStringList &hidden)
{
    LayoutEditor *editor = LayoutEditor::instance();
    QJsonObject o;
    o.insert(QStringLiteral("order"), QJsonArray::fromStringList(order));
    if (!hidden.isEmpty())
        o.insert(QStringLiteral("hidden"), QJsonArray::fromStringList(hidden));
    editor->setValue(kKey, o);
    return QString();
}

QString ControlCenter::setHidden(const QString &id, bool hidden)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    LayoutEditor *editor = LayoutEditor::instance();
    if (!g_registry || !editor || editor->savePath().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked())
        return QStringLiteral("locked");
    const QJsonObject layout = editor->json();
    const QStringList order = ordered(offered(*g_registry, layout), layout);
    if (!order.contains(id))
        return QStringLiteral("unknown");
    QStringList list = strings(layout.value(kKey).toObject().value(QStringLiteral("hidden")));
    if (hidden == list.contains(id))
        return QString(); // so already
    if (hidden)
        list << id;
    else
        list.removeAll(id);
    return write(order, list);
}

QString ControlCenter::move(const QString &id, int to)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    LayoutEditor *editor = LayoutEditor::instance();
    if (!g_registry || !editor || editor->savePath().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked())
        return QStringLiteral("locked");
    const QJsonObject layout = editor->json();
    QStringList order = ordered(offered(*g_registry, layout), layout);
    const qsizetype from = order.indexOf(id);
    if (from < 0)
        return QStringLiteral("unknown");
    to = std::clamp(to, 0, int(order.size()) - 1);
    if (to == from)
        return QString();
    order.move(from, to);
    return write(order, strings(layout.value(kKey).toObject().value(QStringLiteral("hidden"))));
}
