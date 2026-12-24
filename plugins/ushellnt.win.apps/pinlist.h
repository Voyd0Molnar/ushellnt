// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The user's pins and those of them the docks show. A pin whose app is gone
// (uninstalled, or its Start entry removed) is not shown - Windows' own
// taskbar leaves it out too - but stays in the list: an app that comes back
// is pinned where it was.

#include <QString>
#include <QStringList>

#include <functional>

namespace PinList {

// The pins whose app is there, in the user's order.
inline QStringList shown(const QStringList &pins, const std::function<bool(const QString &)> &isThere)
{
    QStringList out;
    for (const QString &id : pins)
        if (isThere(id))
            out.append(id);
    return out;
}

// appId pinned at `index` of the shown ones (as apps/1's pin(): counted
// without appId itself; -1 or past the last: at the end). Hidden pins keep
// their places around it.
inline QStringList withPin(QStringList pins, const QStringList &shown, const QString &appId, int index)
{
    pins.removeAll(appId);
    QStringList others = shown;
    others.removeAll(appId);
    const qsizetype at = index < 0 || index >= others.size() ? qsizetype(-1) : pins.indexOf(others.at(index));
    pins.insert(at < 0 ? pins.size() : at, appId);
    return pins;
}

} // namespace PinList
