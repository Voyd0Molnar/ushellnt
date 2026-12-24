// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// The user's own cards in the Control Center: buttons and switches the user
// put together, kept in the layout's "myCards":
//
//   "myCards": [ { "id": "c1", "title": "Evening",
//                  "items": [ { "kind": "switch", "label": "Cinema", "state": "mode:cinema" },
//                             { "kind": "shell",  "label": "Calm look", "action": ["preset", "calm"] },
//                             { "kind": "app",    "label": "Notes", "app": "<appId>" },
//                             { "kind": "open",   "label": "Reports", "target": "C:/Users/…/Reports" },
//                             { "kind": "open",   "label": "Sound", "target": "ms-settings:sound" } ] } ]
//
// What an item may do is a short, closed list - nothing the user types is
// run as a script or a command line:
//   switch  a shell state with a known on and off (switches())
//   shell   one of the shell's own commands, as `ushellnt msg` takes them,
//           from the list the editor offers (allowedAction())
//   app     an installed app, started like the dock starts it (windows/1)
//   open    a file, a folder or a web address (http, https) the user picked,
//           or a page of Windows' Settings ("ms-settings:<page>", the page's
//           name only: letters, digits and dashes)
//
// No item runs a program the user names with arguments of their own, or
// reads a switch's state from one: a card is one click away for anyone at
// the keyboard and a layout can be shared, so it stays a list of known
// things (ada673f, 088ee6d) - a program of one's own goes in an app shortcut
// the "app" kind starts.
//
// Each change is one undo step; refused while the layout is locked, in
// kiosk mode or when nothing can be saved (safe mode). An exported layout
// keeps the cards; an item's file path or address stays on this computer
// (Redact), so such an item comes without its target and is left out
// until the user picks one again. A Settings page travels: its name says
// nothing about this computer or its user. Items the layout holds but this list does
// not allow (a hand-edited file) are not shown and never run.
//
// The cards show in the Control Center as "my/<id>" (ControlCenter), where
// the order and hiding work as for any other card.
class MyCards : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit MyCards(QObject *parent = nullptr);

    // The cards with only their allowed items: [{ id, title, items: [{ kind,
    // label, action | app | target | state }], left (items not shown) }].
    static QVariantList cardsIn(const QJsonObject &layout);
    Q_INVOKABLE QVariantList cards() const;
    Q_INVOKABLE QVariantMap card(const QString &id) const;

    // Editing. Each returns "" when done, else why not: "readonly" (safe
    // mode), "locked" (the layout is locked), "kiosk", "unknown" (no such
    // card or item), "invalid" (an item this list does not allow, an empty
    // title). addCard answers { reason, id }.
    Q_INVOKABLE QVariantMap addCard(const QString &title);
    Q_INVOKABLE QString renameCard(const QString &id, const QString &title);
    Q_INVOKABLE QString removeCard(const QString &id);
    Q_INVOKABLE QString addItem(const QString &id, const QVariantMap &item);
    Q_INVOKABLE QString removeItem(const QString &id, int index);
    Q_INVOKABLE QString moveItem(const QString &id, int from, int to);
    // An item changed in place (its name, or what it does), counted as the
    // card shows them; the same rules as addItem. Nothing changed: "" and
    // no step.
    Q_INVOKABLE QString updateItem(const QString &id, int index, const QVariantMap &item);

    // The "followTextScale" switch's state: the layout's value, on unless
    // it says false (Shell.setTweak("look/followTextScale") changes it).
    Q_INVOKABLE static bool followsTextScale();

    // Opens an "open" item's file, folder or address with the program
    // Windows has for it. "" or why not: "kiosk", "invalid", "failed".
    Q_INVOKABLE QString open(const QString &target) const;

    // What an item may hold.
    Q_INVOKABLE static bool allowedAction(const QStringList &action);
    Q_INVOKABLE static QStringList switches(); // "mode:cinema", …, "layoutLock", "followTextScale"
    Q_INVOKABLE static bool allowedTarget(const QString &target);
    static bool allowed(const QJsonObject &item);
    // An item as the layout keeps it: only its kind's keys, the label cut
    // to its length, an action's words as strings.
    static QJsonObject cleanItem(const QVariantMap &item);

    // The limits: cards, items on one, characters of a title or a label.
    static constexpr int kMaxCards = 20;
    static constexpr int kMaxItems = 24;
    static constexpr int kMaxText = 60;

signals:
    void changed();

private:
    QString canChange() const;
    QString write(const QJsonArray &cards);
};
