// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

class PluginRegistry;

// What plugins asked for that the user, not the shell, has to give: the
// first start's "What is missing" (ROADMAP 0.8) and `ushellnt msg missing`.
//
// - Windows' privacy switches a manifest names in "permissions": {
//   "system": ["location", "microphone", "camera", "notifications"] }.
//   Read from the capability access manager's ConsentStore (HKLM: off for
//   the whole computer; HKCU: off for this user; "NonPackaged": the
//   "Let desktop apps access..." switch; when packaged, the package's own
//   key: not asked yet, allowed or denied). The notifications listener
//   needs the Store package (UserNotificationListener).
// - Hosts the net gate turned away this session: something asked for an
//   address no plugin's manifest names (a calendar link, say), or one only
//   a plugin that is turned off names (by the user: the plugin index can
//   turn it on; by the administrator's policy: only they can).
// - A "secret" setting a manifest marks "required": true (the plugin does
//   nothing without it - an API token) that is not in the secrets store.
//   Optional keys (the AI usage admin keys: the local logs work without
//   them) are not listed.
// - Plugins the administrator's policy turned off (DisablePlugins, not on
//   AllowPlugins): said once each, nothing for the user to do but ask.
//
// The shell never changes any of these: each need names the Settings page
// (an ms-settings: URI) where the user can. USHELLNT_PERMISSIONS_FAKE
// ("location=off-user,microphone=allowed") stands in for Windows in tests:
// a kind it does not name is allowed.
namespace Permissions {

struct Need
{
    QString kind;        // location, microphone, camera, notifications, network, secret, policy
    QString detail;      // the host (network), the setting's key (secret), the plugin id (policy)
    QStringList plugins; // who asked (none known for a refused host no plugin names)
    QStringList names;   // their names, in the UI language
    QString title;       // secret: the setting's title, in the UI language
    // allowed, off-device, off-user, off-desktop-apps, off-app, not-asked,
    // store-only, unknown (system); blocked, plugin-off, off-policy
    // (network); set, not-set (secret); off-policy (policy)
    QString state;
    QString settings;    // the ms-settings: page, or ""
    // Where in the shell the user can give it, or "": "secrets:<plugin id>"
    // (the welcome's key field for it), "panel:<plugin id>" (a panel - the
    // plugin index, to turn a plugin on again).
    QString open;
    bool ok = false;
};

// Every system permission some loaded plugin asked for, every required
// secret, and every host refused so far; ok ones too (the panel shows
// them as done). Then each plugin the policy turned off.
QList<Need> needs(const PluginRegistry &registry);

// The Settings page for a kind ("" if there is none), and whether `uri` is
// one the shell may open for the user (the pages here and the startup apps).
QString settingsPage(const QString &kind);
bool isSettingsPage(const QString &uri);

// Whether `host` is one a manifest's permissions.network names (an exact
// name or "*.domain", as the net gate reads them).
bool namesHost(const QJsonObject &manifest, const QString &host);

// Plain words for `msg missing`.
QString describe(const Need &need);

} // namespace Permissions
