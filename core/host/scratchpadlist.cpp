// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "scratchpadlist.h"

#include "caller.h"
#include "kiosk.h"
#include "layouteditor.h"
#include "layoutio.h"
#include "scratchpads.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>

namespace {
const QString kKey = QStringLiteral("scratchpads");
} // namespace

ScratchpadList::ScratchpadList(QObject *parent)
    : QObject(parent)
{
    if (LayoutEditor *editor = LayoutEditor::instance())
        connect(editor, &LayoutEditor::changed, this, &ScratchpadList::changed);
}

QVariantList ScratchpadList::list() const
{
    const Scratchpads *pads = Scratchpads::instance();
    return pads ? pads->list() : QVariantList();
}

// From the menu the bar has the click, not the scratchpad: one that is
// shown is put away (its key would bring it to the front first).
QString ScratchpadList::toggle(const QString &name) const
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    Scratchpads *pads = Scratchpads::instance();
    if (!pads)
        return QStringLiteral("no scratchpads");
    bool shown = false;
    for (const QVariant &v : pads->list()) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("name")).toString() == name)
            shown = m.value(QStringLiteral("state")).toString() == QLatin1String("shown");
    }
    QString error;
    const bool done = shown ? pads->putAway(name, &error) : pads->toggle(name, &error);
    return done ? QString() : error;
}

QStringList ScratchpadList::places()
{
    return {QStringLiteral("top"), QStringLiteral("bottom"), QStringLiteral("left"), QStringLiteral("right"),
            QStringLiteral("center")};
}

QString ScratchpadList::canAdd() const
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

QString ScratchpadList::add(const QVariantMap &pad)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    const QString why = canAdd();
    if (!why.isEmpty())
        return why;
    const QString name = pad.value(QStringLiteral("name")).toString().trimmed();
    const QString app = pad.value(QStringLiteral("app")).toString().trimmed();
    const QString title = pad.value(QStringLiteral("title")).toString().trimmed();
    const QString key = pad.value(QStringLiteral("key")).toString().trimmed();
    const QString place = pad.value(QStringLiteral("place"), QStringLiteral("top")).toString();
    if (name.isEmpty() || name.size() > 40)
        return QStringLiteral("name");
    if (app.isEmpty() && title.isEmpty())
        return QStringLiteral("what");
    if (!places().contains(place))
        return QStringLiteral("place");
    if (!key.isEmpty()) {
        const QKeySequence sequence = QKeySequence::fromString(key, QKeySequence::PortableText);
        if (sequence.count() != 1 || sequence[0].key() == Qt::Key_unknown)
            return QStringLiteral("key");
    }

    LayoutEditor *editor = LayoutEditor::instance();
    QJsonArray list = editor->json().value(kKey).toArray();
    for (const QJsonValue &v : std::as_const(list))
        if (v.toObject().value(QStringLiteral("name")).toString().compare(name, Qt::CaseInsensitive) == 0)
            return QStringLiteral("exists");

    QJsonObject entry{{QStringLiteral("name"), name}, {QStringLiteral("place"), place}};
    if (!app.isEmpty())
        entry.insert(QStringLiteral("app"), app);
    if (!title.isEmpty())
        entry.insert(QStringLiteral("title"), title);
    if (!key.isEmpty())
        entry.insert(QStringLiteral("key"), key);
    const double width = pad.value(QStringLiteral("width"), 60).toDouble();
    const double height = pad.value(QStringLiteral("height"), 50).toDouble();
    entry.insert(QStringLiteral("size"), QJsonArray{qBound(10.0, width, 100.0), qBound(10.0, height, 100.0)});
    list.append(entry);
    editor->setValue(kKey, list); // one undo step
    return QString();
}
