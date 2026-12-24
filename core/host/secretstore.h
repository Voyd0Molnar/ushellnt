// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class PluginRegistry;

// The secrets store for QML, as `Secrets` (core/common/secrets.h): the
// "secret" settings of a plugin's manifest - an API key, a token - written
// into the store and taken out again, never read back. What QML sees of a
// set one is a hint (its last four characters behind dots). The core's
// SecretsForm is the page for them; a provider reads its own in its
// process (Secrets::Store).
//
// Only a plugin whose manifest asks for "secrets" and names the setting as
// "type": "secret" has any; kiosk mode changes none. A plugin may see, set
// and take out only its own and those of the providers of the services it
// names (keepersFor; core/host/caller.h knows which plugin is calling);
// the core's own pages - a widget's settings - and the official plugins'
// (the welcome's "What is missing") any keeper's. Nothing of this goes
// into the layout, so an export or a shared preset never carries a key.
class SecretStore : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Secrets)
    QML_SINGLETON

    // Where they are kept, in plain words ("Windows Credential Manager").
    Q_PROPERTY(QString where READ where CONSTANT)

public:
    explicit SecretStore(QObject *parent = nullptr);

    // The host's registry; set while a host runs.
    static void setRegistry(const PluginRegistry *registry);

    QString where() const;

    // The secret settings of `pluginId`, in the manifest's order:
    // [{ key, title, description, set (bool), hint }]; empty when the
    // plugin has none or may not keep secrets.
    Q_INVOKABLE QVariantList fields(const QString &pluginId) const;
    // Keeps `value` (spaces around it dropped) as `key` of `pluginId`;
    // false when that is not one of its secret settings, in kiosk mode, or
    // the store refused it.
    Q_INVOKABLE bool set(const QString &pluginId, const QString &key, const QString &value);
    // Takes it out of the store; false as for set().
    Q_INVOKABLE bool forget(const QString &pluginId, const QString &key);
    // Whose secrets a widget's settings page offers: the widget's own and
    // those of the providers of the services it requires (the AI usage
    // widget: the aiusage provider's API keys) - [{ id, name }], only
    // plugins with secret settings.
    Q_INVOKABLE QVariantList keepersFor(const QString &pluginId) const;

signals:
    // A secret of `pluginId` was set or taken out.
    void changed(const QString &pluginId);
};
