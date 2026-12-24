// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "mycards.h"

#include "caller.h"

#include "kiosk.h"
#include "layouteditor.h"
#include "layoutio.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace {

const QString kKey = QStringLiteral("myCards");
constexpr int kMaxCards = MyCards::kMaxCards;
constexpr int kMaxItems = MyCards::kMaxItems;
constexpr int kMaxText = MyCards::kMaxText;

// One word of a shell command: a name, an id, a scheme's name - never a
// path, a switch or anything a shell would read.
bool word(const QString &s)
{
    static const QRegularExpression re(QStringLiteral(R"(^[\p{L}\p{N}][\p{L}\p{N}._ -]{0,99}$)"));
    return re.match(s).hasMatch();
}

bool oneOf(const QString &s, std::initializer_list<const char *> list)
{
    return std::any_of(list.begin(), list.end(), [&s](const char *x) { return s == QLatin1String(x); });
}

QString text(const QJsonValue &v)
{
    return v.toString().simplified().left(kMaxText);
}

QStringList strings(const QJsonValue &v)
{
    QStringList list;
    for (const QJsonValue &s : v.toArray())
        list << s.toString();
    return list;
}

QJsonArray stored()
{
    const LayoutEditor *editor = LayoutEditor::instance();
    return editor ? editor->json().value(kKey).toArray() : QJsonArray();
}

int indexOf(const QJsonArray &cards, const QString &id)
{
    for (int i = 0; i < cards.size(); ++i)
        if (cards.at(i).toObject().value(QStringLiteral("id")).toString() == id)
            return i;
    return -1;
}

} // namespace

MyCards::MyCards(QObject *parent)
    : QObject(parent)
{
    if (LayoutEditor *editor = LayoutEditor::instance())
        connect(editor, &LayoutEditor::changed, this, &MyCards::changed);
}

bool MyCards::allowedAction(const QStringList &a)
{
    if (a.isEmpty() || a.size() > 3)
        return false;
    for (const QString &s : a)
        if (!word(s))
            return false;
    const QString cmd = a.first();
    const QString arg = a.value(1);
    if (cmd == QLatin1String("mode"))
        return a.size() == 2 && oneOf(arg, {"cinema", "game", "presentation", "off"});
    if (cmd == QLatin1String("preset"))
        return a.size() >= 2 && !oneOf(arg, {"keep", "back", "save"}) && (a.size() == 2 || oneOf(a.at(2), {"bars", "look"}));
    if (cmd == QLatin1String("panel"))
        return a.size() >= 2 && (a.size() == 2 || oneOf(a.at(2), {"open", "close", "toggle"}));
    if (cmd == QLatin1String("scratchpad") || cmd == QLatin1String("colors")
        || cmd == QLatin1String("theme"))
        return a.size() == 2;
    if (cmd == QLatin1String("palette"))
        return a.size() == 2 && arg == QLatin1String("open");
    if (cmd == QLatin1String("layout"))
        return a.size() == 2 && oneOf(arg, {"lock", "unlock"});
    return false;
}

QStringList MyCards::switches()
{
    return {QStringLiteral("mode:cinema"), QStringLiteral("mode:game"), QStringLiteral("mode:presentation"),
            QStringLiteral("layoutLock"), QStringLiteral("followTextScale")};
}

bool MyCards::followsTextScale()
{
    const LayoutEditor *editor = LayoutEditor::instance();
    return !editor || editor->json().value(QStringLiteral("followTextScale")).toBool(true);
}

bool MyCards::allowedTarget(const QString &target)
{
    if (target.isEmpty() || target.size() > 2000)
        return false;
    // A page of Windows' Settings by its name alone: no query, no path.
    if (target.startsWith(QLatin1String("ms-settings:"), Qt::CaseInsensitive)) {
        static const QRegularExpression page(QStringLiteral("^ms-settings:[a-z0-9][a-z0-9-]{0,79}$"),
                                             QRegularExpression::CaseInsensitiveOption);
        return page.match(target).hasMatch();
    }
    const QUrl url(target, QUrl::StrictMode);
    if (url.isValid() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")))
        return !url.host().isEmpty();
    // A file or folder on this computer: absolute, never going up.
    return QDir::isAbsolutePath(target) && !target.contains(QLatin1String("..")) && !target.contains(QLatin1Char('\n'));
}

bool MyCards::allowed(const QJsonObject &item)
{
    const QString kind = item.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("switch"))
        return switches().contains(item.value(QStringLiteral("state")).toString());
    if (kind == QLatin1String("shell"))
        return allowedAction(strings(item.value(QStringLiteral("action"))));
    if (kind == QLatin1String("app")) {
        const QString app = item.value(QStringLiteral("app")).toString();
        return !app.isEmpty() && app.size() <= 1000 && !app.contains(QLatin1Char('\n'));
    }
    if (kind == QLatin1String("open"))
        return allowedTarget(item.value(QStringLiteral("target")).toString());
    return false;
}

QJsonObject MyCards::cleanItem(const QVariantMap &item)
{
    // Only the keys of its kind travel into the layout.
    const QJsonObject in = QJsonObject::fromVariantMap(item);
    const QString kind = in.value(QStringLiteral("kind")).toString();
    QJsonObject clean{{QStringLiteral("kind"), kind}, {QStringLiteral("label"), text(in.value(QStringLiteral("label")))}};
    const char *key = kind == QLatin1String("switch") ? "state"
                    : kind == QLatin1String("shell")  ? "action"
                    : kind == QLatin1String("app")    ? "app"
                    : kind == QLatin1String("open")   ? "target"
                                                      : nullptr;
    if (key && in.contains(QLatin1String(key)))
        clean.insert(QLatin1String(key), in.value(QLatin1String(key)));
    if (clean.value(QStringLiteral("action")).isArray())
        clean.insert(QStringLiteral("action"), QJsonArray::fromStringList(strings(clean.value(QStringLiteral("action")))));
    return clean;
}

QVariantList MyCards::cardsIn(const QJsonObject &layout)
{
    QVariantList out;
    for (const QJsonValue &v : layout.value(kKey).toArray()) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (!word(id))
            continue;
        QVariantList items;
        int left = 0;
        for (const QJsonValue &i : o.value(QStringLiteral("items")).toArray()) {
            const QJsonObject item = i.toObject();
            if (!allowed(item)) {
                ++left;
                continue;
            }
            QVariantMap m = item.toVariantMap();
            m.insert(QStringLiteral("label"), text(item.value(QStringLiteral("label"))));
            items << m;
        }
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("title"), text(o.value(QStringLiteral("title")))},
                           {QStringLiteral("items"), items},
                           {QStringLiteral("left"), left}};
    }
    return out;
}

QVariantList MyCards::cards() const
{
    const LayoutEditor *editor = LayoutEditor::instance();
    return editor ? cardsIn(editor->json()) : QVariantList();
}

QVariantMap MyCards::card(const QString &id) const
{
    for (const QVariant &v : cards())
        if (v.toMap().value(QStringLiteral("id")).toString() == id)
            return v.toMap();
    return {};
}

QString MyCards::canChange() const
{
    const LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked())
        return QStringLiteral("locked");
    if (Kiosk::instance() && Kiosk::instance()->active())
        return QStringLiteral("kiosk");
    return QString();
}

QString MyCards::write(const QJsonArray &cards)
{
    LayoutEditor *editor = LayoutEditor::instance();
    editor->setValue(kKey, cards.isEmpty() ? QJsonValue() : QJsonValue(cards)); // one undo step
    return QString();
}

QVariantMap MyCards::addCard(const QString &title)
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("reason"), QStringLiteral("refused")}, {QStringLiteral("id"), QString()}});
    auto answer = [](const QString &reason, const QString &id = QString()) {
        return QVariantMap{{QStringLiteral("reason"), reason}, {QStringLiteral("id"), id}};
    };
    const QString why = canChange();
    if (!why.isEmpty())
        return answer(why);
    const QString name = title.simplified().left(kMaxText);
    if (name.isEmpty())
        return answer(QStringLiteral("invalid"));
    QJsonArray cards = stored();
    if (cards.size() >= kMaxCards)
        return answer(QStringLiteral("invalid"));
    int n = 1;
    while (indexOf(cards, QStringLiteral("c%1").arg(n)) >= 0)
        ++n;
    const QString id = QStringLiteral("c%1").arg(n);
    cards.append(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("title"), name}, {QStringLiteral("items"), QJsonArray()}});
    write(cards);
    return answer(QString(), id);
}

QString MyCards::renameCard(const QString &id, const QString &title)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    const QString name = title.simplified().left(kMaxText);
    if (name.isEmpty())
        return QStringLiteral("invalid");
    QJsonObject o = cards.at(i).toObject();
    if (o.value(QStringLiteral("title")).toString() == name)
        return QString(); // so already: no step
    o.insert(QStringLiteral("title"), name);
    cards.replace(i, o);
    return write(cards);
}

QString MyCards::removeCard(const QString &id)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    cards.removeAt(i);
    return write(cards);
}

QString MyCards::addItem(const QString &id, const QVariantMap &item)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    const QJsonObject clean = cleanItem(item);
    if (!allowed(clean))
        return QStringLiteral("invalid");
    QJsonObject o = cards.at(i).toObject();
    QJsonArray items = o.value(QStringLiteral("items")).toArray();
    if (items.size() >= kMaxItems)
        return QStringLiteral("invalid");
    items.append(clean);
    o.insert(QStringLiteral("items"), items);
    cards.replace(i, o);
    return write(cards);
}

// Items count as the card shows them: the ones not allowed are skipped.
static int storedIndex(const QJsonArray &items, int shown)
{
    int seen = -1;
    for (int k = 0; k < items.size(); ++k)
        if (MyCards::allowed(items.at(k).toObject()) && ++seen == shown)
            return k;
    return -1;
}

QString MyCards::removeItem(const QString &id, int index)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    QJsonObject o = cards.at(i).toObject();
    QJsonArray items = o.value(QStringLiteral("items")).toArray();
    const int k = storedIndex(items, index);
    if (k < 0)
        return QStringLiteral("unknown");
    items.removeAt(k);
    o.insert(QStringLiteral("items"), items);
    cards.replace(i, o);
    return write(cards);
}

QString MyCards::moveItem(const QString &id, int from, int to)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    QJsonObject o = cards.at(i).toObject();
    const QJsonArray all = o.value(QStringLiteral("items")).toArray();
    // Moved among the shown items; the others keep their places at the end.
    QJsonArray shown, hidden;
    for (const QJsonValue &v : all)
        (allowed(v.toObject()) ? shown : hidden).append(v);
    if (from < 0 || from >= shown.size())
        return QStringLiteral("unknown");
    to = std::clamp(to, 0, int(shown.size()) - 1);
    if (to == from)
        return QString();
    const QJsonValue moving = shown.at(from);
    shown.removeAt(from);
    shown.insert(to, moving);
    for (const QJsonValue &v : std::as_const(hidden))
        shown.append(v);
    o.insert(QStringLiteral("items"), shown);
    cards.replace(i, o);
    return write(cards);
}

QString MyCards::updateItem(const QString &id, int index, const QVariantMap &item)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canChange();
    if (!why.isEmpty())
        return why;
    QJsonArray cards = stored();
    const int i = indexOf(cards, id);
    if (i < 0)
        return QStringLiteral("unknown");
    QJsonObject o = cards.at(i).toObject();
    QJsonArray items = o.value(QStringLiteral("items")).toArray();
    const int k = storedIndex(items, index);
    if (k < 0)
        return QStringLiteral("unknown");
    const QJsonObject clean = cleanItem(item);
    if (!allowed(clean))
        return QStringLiteral("invalid");
    if (items.at(k).toObject() == clean)
        return QString(); // so already: no step
    items.replace(k, clean);
    o.insert(QStringLiteral("items"), items);
    cards.replace(i, o);
    return write(cards);
}

QString MyCards::open(const QString &target) const
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    if (Kiosk::instance() && Kiosk::instance()->active())
        return QStringLiteral("kiosk");
    if (!allowedTarget(target))
        return QStringLiteral("invalid");
    if (target.startsWith(QLatin1String("ms-settings:"), Qt::CaseInsensitive))
        return QDesktopServices::openUrl(QUrl(target.toLower())) ? QString() : QStringLiteral("failed");
    QUrl url(target, QUrl::StrictMode);
    if (!(url.isValid() && url.scheme().startsWith(QLatin1String("http")))) {
        if (!QFileInfo::exists(target))
            return QStringLiteral("failed");
        url = QUrl::fromLocalFile(target);
    }
    return QDesktopServices::openUrl(url) ? QString() : QStringLiteral("failed");
}
