// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class PluginRegistry;

// The Control Center's cards for QML (the panel ushellnt.panel.control).
// Any loaded plugin may offer cards in its manifest:
//
//   "cards": [ { "id": "volume", "qml": "Card.qml", "order": 10,
//                "name": { "en": "Sound", "pl": "Dźwięk" } } ]
//
// The layout's "controlCenter" keeps the user's order and the hidden ones:
//
//   "controlCenter": { "order": ["ushellnt.widget.volume/volume", ...],
//                      "hidden": ["ushellnt.widget.battery/battery"] }
//
// Cards the user never moved follow in their manifests' "order" (then by
// name), after the ones the user placed; the user's own cards (the layout's
// "myCards", MyCards) come last until moved. Each change is one undo step.
class ControlCenter : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ControlCenter(QObject *parent = nullptr);

    // The host's registry; set while a host runs.
    static void setRegistry(const PluginRegistry *registry);

    // Every card, in the order shown; the hidden ones too. Each:
    //   id      QString  "<plugin>/<card>"
    //   plugin  QString
    //   name    QString  the card's name, or its plugin's
    //   url     QUrl     its QML file
    //   hidden  bool
    //   mine    bool     the user's own card (MyCards): id "my/<cardId>",
    //                    no plugin, no url - the panel shows it itself
    //   cardId  QString
    static QVariantList cardsFor(const PluginRegistry &registry, const QJsonObject &layout);
    Q_INVOKABLE QVariantList cards() const;

    // Hides or shows a card / moves it to place `to` among all cards. Each
    // is one undo step. Returns "" or why not: "readonly" (safe mode,
    // nowhere to save), "locked" (the layout is locked), "unknown".
    Q_INVOKABLE QString setHidden(const QString &id, bool hidden);
    Q_INVOKABLE QString move(const QString &id, int to);

signals:
    // The layout changed: the order or the hidden ones may have.
    void changed();

private:
    QString write(const QStringList &order, const QStringList &hidden);
};
