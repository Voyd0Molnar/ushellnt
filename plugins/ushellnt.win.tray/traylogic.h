// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The tray provider's decisions that need no Windows: when an icon blinks,
// how many balloons an app may show, what a tooltip from an app becomes,
// and a second copy's icon id. Header only, so tests/tst_traylogic.cpp runs
// them on every platform.

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>

namespace TrayLogic {

// One new picture of an icon: when, and a hash of its pixels.
struct IconChange
{
    qint64 at = 0;
    QByteArray hash;
};

constexpr int kBlinkChanges = 4;      // the last few pictures looked at
constexpr qint64 kBlinkWindowMs = 3000;

// Blinking for attention: the icon went back and forth between two
// pictures (the icon and a blank one, or two colours) a few times within a
// few seconds. An icon that draws a meter (CPU, network) also changes every
// second, but into ever new pictures: that is no blinking.
inline bool isBlinking(const QList<IconChange> &changes)
{
    if (changes.size() < kBlinkChanges)
        return false;
    const qsizetype first = changes.size() - kBlinkChanges;
    if (changes.last().at - changes.at(first).at >= kBlinkWindowMs)
        return false;
    QList<QByteArray> seen;
    for (qsizetype i = first; i < changes.size(); ++i) {
        if (!seen.contains(changes.at(i).hash))
            seen.append(changes.at(i).hash);
        if (i > first && changes.at(i).hash == changes.at(i - 1).hash)
            return false; // the same picture twice in a row is no change
    }
    return seen.size() == 2;
}

// Keeps the last few changes only.
inline void addChange(QList<IconChange> &changes, qint64 at, const QByteArray &hash)
{
    changes.append(IconChange{at, hash});
    while (changes.size() > kBlinkChanges)
        changes.removeFirst();
}

constexpr int kBalloonsPerWindow = 3;
constexpr qint64 kBalloonWindowMs = 10000;

// May the icon show one more balloon now? At most a few within a few
// seconds; an app that sends more (a loop, a hostile one) is not shown
// until it slows down. Records the balloon when it may.
inline bool balloonAllowed(QList<qint64> &times, qint64 now, int most = kBalloonsPerWindow,
                           qint64 windowMs = kBalloonWindowMs)
{
    while (!times.isEmpty() && now - times.first() >= windowMs)
        times.removeFirst();
    if (times.size() >= most)
        return false;
    times.append(now);
    return true;
}

// A tooltip as an app wrote it, made plain: Windows' line ends (\r\n, \r)
// become \n, other control characters a space, trailing blanks go.
inline QString normalisedTip(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    for (QChar &c : text)
        if (c.unicode() < 0x20 && c != QLatin1Char('\n'))
            c = QLatin1Char(' ');
    while (!text.isEmpty() && text.back().isSpace())
        text.chop(1);
    return text;
}

// The icon id for a new icon: base itself, else base~2, base~3 ... - built
// from base each time, so an exe path with "~" in it (short 8.3 names)
// keeps its whole path.
inline QString uniqueId(const QString &base, const std::function<bool(const QString &)> &taken)
{
    QString id = base;
    for (int i = 2; taken(id); ++i)
        id = base + QLatin1Char('~') + QString::number(i);
    return id;
}

} // namespace TrayLogic
