// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "theme.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QSizeF>
#include <QString>

class QScreen;
class WallpaperWindow;

// The user's own wallpaper while there is no Explorer to paint it
// (noexplorer.h): one window per screen under all others, in no list of
// windows, with the picture, the position and the colour Windows has. It
// changes no setting. With Explorer there it is not there.
class Wallpaper : public QObject
{
    Q_OBJECT

public:
    explicit Wallpaper(QObject *parent = nullptr);
    ~Wallpaper() override;

    // On every screen, as `prefs` say; again: with what changed.
    void show(const Theme::SystemPrefs &prefs);
    void hide();
    bool shown() const { return m_shown; }

    // Where a picture goes on a screen, from the screen's top left; `all`
    // is every screen together, as the screen sees it ("span"). For "tile"
    // the first of them.
    static QRectF placeFor(const QString &position, const QSizeF &picture, const QSizeF &screen, const QRectF &all);

    // The windows (tests).
    QList<QWindow *> windows() const;

private:
    void sync();

    bool m_shown = false;
    Theme::SystemPrefs m_prefs;
    QHash<QScreen *, WallpaperWindow *> m_windows;
};
