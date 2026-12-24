// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The core's secrets store (ARCHITECTURE.md, base services): API keys and
// tokens a plugin needs, kept out of the layout, presets, exports and
// problem reports altogether - they are never in the layout to begin with.
//
// Where they live:
//   Windows   the user's Credential Manager: one generic credential per
//             secret, named "uShellNT/<plugin id>/<name>", kept on this
//             computer for this user (not roaming). The Store package
//             reaches the same store; removing the package does not remove
//             them, so forget() below is there for a plugin removed.
//   elsewhere <state>/secrets.json, readable by the user only - not
//             encrypted: the Linux port is not a target yet.
//   tests     USHELLNT_SECRETS_FAKE=<file>: a plain JSON file stands in on
//             every system ({"<plugin>/<name>": "<value>"}), so a test
//             never touches the user's real store; the host's provider
//             processes inherit it.
//
// Who reads what: QML never reads a value back (the core's SecretsForm
// writes one and shows only whether it is set and its last characters).
// A native provider reads its own through Store, made from the manifest
// the core hands its start(): the id comes from that manifest, and a
// manifest without "permissions": { "secrets": true } gets nothing.
// (A native provider is code the user installed, running as the user: the
// store keeps plugins apart by their ids; it is not a sandbox.)
namespace Secrets {

// A plugin id or a secret's name: letters, digits, '.', '_' and '-' only,
// so "uShellNT/<id>/<name>" cannot be made to name another plugin's.
bool validName(const QString &name);

// The value, or empty when there is none.
QString read(const QString &pluginId, const QString &name);
// False when the store refused it (or a name is not valid, or the value is
// empty or longer than kMaxLength characters).
bool write(const QString &pluginId, const QString &name, const QString &value);
// True when it is gone (or was never there).
bool remove(const QString &pluginId, const QString &name);
// The names a plugin has set.
QStringList names(const QString &pluginId);
// Every secret of a plugin removed (the plugin is gone); how many.
int forget(const QString &pluginId);

// Credential Manager keeps at most 2560 bytes; UTF-8 of this many
// characters fits whatever they are.
inline constexpr int kMaxLength = 640;

// What the user may see of a value: its last four characters behind dots
// ("••••3fA9"); only the dots for a value shorter than twelve; empty for
// none.
QString hint(const QString &value);
// Where they are kept, in plain words ("Windows Credential Manager").
QString where();

// A provider's own secrets, by the manifest the core gave it.
class Store
{
public:
    explicit Store(const QJsonObject &manifest);
    // The manifest asks for "secrets" and its id is valid.
    bool allowed() const { return m_allowed; }
    QString pluginId() const { return m_id; }
    QString read(const QString &name) const;
    bool write(const QString &name, const QString &value) const;
    bool remove(const QString &name) const;

private:
    QString m_id;
    bool m_allowed = false;
};

} // namespace Secrets
