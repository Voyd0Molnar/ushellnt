// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

// QML singleton `Services` of the UShellNT module:
//
//   readonly property var stats: Services.get("sysstats", 1, ["cpu", "memory"])
//   Text { text: stats.available ? Math.round(stats.cpuLoad * 100) + " %" : "-" }
//
// get() always returns an object at once (null only for an interface this
// core does not know); its properties hold the interface's defaults until
// the provider answers, and `available` says whether it is connected.
class Services : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit Services(QObject *parent = nullptr);

    // `owner` (optional): the interest ends when that object is destroyed,
    // e.g. Services.get("processes", 1, ["list"], root) in a panel.
    Q_INVOKABLE QObject *get(const QString &name, int major, const QStringList &interest = {},
                             QObject *owner = nullptr) const;
};
