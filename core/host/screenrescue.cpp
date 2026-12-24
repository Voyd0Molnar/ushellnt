// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "screenrescue.h"

#include <QtGlobal>

namespace ScreenRescue {

bool onSomeScreen(const QRect &bar, const QList<QRect> &screens)
{
    if (!bar.isValid())
        return false;
    for (const QRect &screen : screens) {
        const QRect shared = bar.intersected(screen);
        if (shared.width() >= kMinVisible && shared.height() >= kMinVisible)
            return true;
    }
    return false;
}

QRect placedOn(const QRect &bar, const QRect &screen, const QString &edge)
{
    const bool vertical = edge == QLatin1String("left") || edge == QLatin1String("right");
    if (vertical) {
        const int thickness = qBound(1, bar.width(), screen.width());
        const int length = qBound(1, bar.height(), screen.height());
        const int x = edge == QLatin1String("left") ? screen.left() : screen.right() + 1 - thickness;
        const int y = screen.top() + (screen.height() - length) / 2;
        return QRect(x, y, thickness, length);
    }
    const int thickness = qBound(1, bar.height(), screen.height());
    const int length = qBound(1, bar.width(), screen.width());
    const int y = edge == QLatin1String("top") ? screen.top() : screen.bottom() + 1 - thickness;
    const int x = screen.left() + (screen.width() - length) / 2;
    return QRect(x, y, length, thickness);
}

} // namespace ScreenRescue
