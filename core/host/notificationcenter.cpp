// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "notificationcenter.h"

#include "caller.h"

#include "notices.h"

#include <QList>

namespace {
QList<NotificationCenter *> &centres()
{
    static QList<NotificationCenter *> list;
    return list;
}
} // namespace

NotificationCenter::NotificationCenter(QObject *parent) : QObject(parent)
{
    centres().append(this);
    follow();
}

NotificationCenter::~NotificationCenter()
{
    centres().removeOne(this);
}

void NotificationCenter::follow()
{
    if (Notices *n = Notices::instance())
        connect(n, &Notices::changed, this, &NotificationCenter::changed, Qt::UniqueConnection);
}

void NotificationCenter::noticesMade()
{
    const QList<NotificationCenter *> all = centres(); // a copy: changed() runs QML
    for (NotificationCenter *c : all) {
        c->follow();
        emit c->changed(); // what was read before there were any
    }
}

QString NotificationCenter::access() const
{
    return Notices::instance() ? Notices::instance()->access() : QStringLiteral("unsupported");
}

int NotificationCenter::unseen() const
{
    return Notices::instance() ? Notices::instance()->unseen() : 0;
}

QVariantList NotificationCenter::history() const
{
    USHELLNT_INTERNAL_ONLY(QVariantList());
    return Notices::instance() ? Notices::instance()->centre() : QVariantList();
}

QVariantList NotificationCenter::apps() const
{
    USHELLNT_INTERNAL_ONLY(QVariantList());
    return Notices::instance() ? Notices::instance()->apps() : QVariantList();
}

QVariantList NotificationCenter::search(const QString &text) const
{
    USHELLNT_INTERNAL_ONLY(QVariantList());
    return Notices::instance() ? Notices::instance()->search(text) : QVariantList();
}

void NotificationCenter::requestAccess() const
{
    USHELLNT_INTERNAL_ONLY();
    if (Notices *n = Notices::instance())
        n->requestAccess();
}

bool NotificationCenter::setRule(const QString &appId, const QString &rule) const
{
    USHELLNT_INTERNAL_ONLY(false);
    return Notices::instance() && Notices::instance()->setRule(appId, rule);
}

void NotificationCenter::seen() const
{
    USHELLNT_INTERNAL_ONLY();
    if (Notices *n = Notices::instance())
        n->seen();
}

void NotificationCenter::refresh() const
{
    USHELLNT_INTERNAL_ONLY();
    if (Notices *n = Notices::instance())
        n->refresh();
}

bool NotificationCenter::forget(const QString &id) const
{
    USHELLNT_INTERNAL_ONLY(false);
    return Notices::instance() && Notices::instance()->forget(id);
}

void NotificationCenter::clear() const
{
    USHELLNT_INTERNAL_ONLY();
    if (Notices *n = Notices::instance())
        n->clear();
}

bool NotificationCenter::openApp(const QString &appId) const
{
    USHELLNT_INTERNAL_ONLY(false);
    return Notices::instance() && Notices::instance()->openApp(appId);
}
