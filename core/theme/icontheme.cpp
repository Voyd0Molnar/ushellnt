// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "icontheme.h"

#include <QJSEngine>

IconTheme::IconTheme(QObject *parent)
    : QObject(parent)
{
}

IconTheme *IconTheme::instance()
{
    static IconTheme *theme = new IconTheme;
    return theme;
}

IconTheme *IconTheme::create(QQmlEngine *, QJSEngine *)
{
    // One object for every engine: never owned (and deleted) by one.
    IconTheme *t = instance();
    QJSEngine::setObjectOwnership(t, QJSEngine::CppOwnership);
    return t;
}

QUrl IconTheme::lookup(const QString &iconName, int size) const
{
    Q_UNUSED(iconName)
    Q_UNUSED(size)
    return {};
}

QUrl IconTheme::forApp(const QString &appId, const QUrl &fallback, int size) const
{
    Q_UNUSED(appId)
    Q_UNUSED(size)
    return fallback;
}
