// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// The scratchpads for the bars' menu, as QML singleton `ScratchpadList`:
// each with its key and whether it is shown, put away or not open, the
// same toggle as its key, and adding one to the layout's "scratchpads"
// (Scratchpads has the format).
//
//   for (const p of ScratchpadList.list()) …      { name, key, what, state }
//   ScratchpadList.toggle("terminal")             "" or why not
//   ScratchpadList.add({ name, app, title, key, place, width, height })
//
// add() is one undo step; refused ("readonly", "locked", "kiosk") as other
// layout changes are, and for a bad entry: "name" (empty or longer than 40),
// "exists", "what" (neither app nor title), "key" (not one key), "place".
class ScratchpadList : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ScratchpadList(QObject *parent = nullptr);

    Q_INVOKABLE QVariantList list() const;
    Q_INVOKABLE QString toggle(const QString &name) const;
    Q_INVOKABLE QString canAdd() const;
    Q_INVOKABLE QString add(const QVariantMap &pad);
    // The places a scratchpad can have, in the menu's order.
    Q_INVOKABLE static QStringList places();

signals:
    // The layout changed: the list may have.
    void changed();
};
