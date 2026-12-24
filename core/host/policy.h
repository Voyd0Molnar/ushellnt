// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>


// Deployment (ROADMAP 0.6): what an administrator sets for every user of a
// machine, or for some users; read when the shell starts and again when the
// policy changes (Policy::Watcher: gpupdate, Intune).
//
// Windows: Software\Policies\uShellNT under HKEY_LOCAL_MACHINE (computer
// policy) and HKEY_CURRENT_USER (user policy). Both are read, by the Store
// package too (the Policies keys are not virtualised); a value the computer
// sets wins over the same value set for the user, and Settings key by key.
//   LockLayout           DWORD         1: the layout is locked - no edit
//                                      mode, no unlocking
//   DefaultLayout        REG_SZ        a layout file for users who have none
//   ForceLayout          REG_SZ        a layout file every user gets, read
//                                      only (a share: the last good copy is
//                                      used while it cannot be reached)
//   Settings             REG_SZ        JSON: layout values that win over the
//                                      user's ({"theme": "ushellnt.theme.gloss",
//                                      "kiosk": …}) and cannot be changed
//   DisablePlugins       REG_MULTI_SZ  plugin ids not loaded
//   AllowPlugins         REG_MULTI_SZ  when set: the only plugins not shipped
//                                      with uShellNT that load or install
//   DisablePluginInstall DWORD         1: users cannot add plugins
//   DisableWelcome       DWORD         1: the welcome does not open by itself
//                                      at the first start
//   UpdateWhenLocked     DWORD         0/1: the Store edition restarts for a
//                                      downloaded update while the session is
//                                      locked (the layout's "updateWhenLocked")
// packaging/policy holds the administrative template (ADMX/ADML) for them;
// a value added here goes there too (tools/check-sources.py and
// tst_deployment check that both agree).
// Linux: /etc/xdg/ushellnt/policy.json - { "lockLayout": true,
// "defaultLayout": "…", "forceLayout": "…", "settings": { … },
// "disablePlugins": [ … ], "allowPlugins": [ … ], "disablePluginInstall":
// true, "disableWelcome": true, "updateWhenLocked": false }.
// USHELLNT_POLICY_FILE names such a JSON file instead, on any platform
// (tests); { "machine": { … }, "user": { … } } there stands for the two
// hives.
//
// Without DefaultLayout, a machine-wide layout.json is used for users who
// have none: %ProgramData%\uShellNT\layout.json, /etc/xdg/ushellnt/layout.json
// (USHELLNT_MACHINE_DIR names the folder instead).
namespace Policy {

struct Rules
{
    bool lockLayout = false;
    QString defaultLayout;
    QString forceLayout;
    QJsonObject settings;
    QStringList disabledPlugins;
    QStringList allowedPlugins; // empty: no list
    bool pluginInstallOff = false;
    bool welcomeOff = false;
    int updateWhenLocked = -1; // -1: not set, else 0 or 1
    QString source;            // where they came from, for people
    QSet<QString> present;     // the value names set (merge: which part wins)

    bool any() const { return !present.isEmpty(); }
    // The values laid over the user's layout: the settings, "locked" and
    // "updateWhenLocked".
    QJsonObject forced() const;
    // Empty when this plugin may be installed; else why not.
    QString installRefusal(const QString &id) const;
    // Of these ids, the ones AllowPlugins leaves out; the plugins uShellNT
    // ships (ushellnt.*) are never left out.
    QStringList notAllowed(const QStringList &ids) const;
    QJsonObject toJson() const;
    bool operator==(const Rules &o) const { return toJson() == o.toJson(); }
    bool operator!=(const Rules &o) const { return !(*this == o); }
};

// One part in the JSON form ({"lockLayout": true, …}).
Rules fromJson(const QJsonObject &o, const QString &source);
// The computer's part wins value by value, the Settings key by key.
Rules merge(const Rules &machine, const Rules &user);

Rules read();
// What the shell goes by now: read() at the first call, then what the
// host set after a change. `ushellnt install` (a process of its own)
// reads it once. A copy: an install checks it on a worker thread.
Rules current();
void setCurrent(const Rules &rules);

// The layout for a user who has none: DefaultLayout, else the machine-wide
// layout.json; empty when neither is there.
QString machineLayout(const Rules &rules);
// ForceLayout: the file to load - a copy in cacheDir, refreshed from the
// share whenever it can be read and is a JSON object; the last good copy
// while it cannot. Empty when no layout is forced, or neither the file nor
// a copy is there. *note says what happened when it is not the plain case.
QString forcedLayout(const Rules &rules, const QString &cacheDir, QString *note = nullptr);
// "Settings locked: theme, accent" ... for `ushellnt msg policy`.
QStringList describe(const Rules &rules);

// Says when the policy may have changed: the Policies keys of both hives
// on Windows (RegNotifyChangeKeyValue on a thread of its own), the policy
// file elsewhere and in tests. changed() comes on the watcher's own
// thread, half a second after the last change (gpupdate writes many keys).
class Watcher : public QObject
{
    Q_OBJECT
public:
    explicit Watcher(QObject *parent = nullptr);
    ~Watcher() override;
    void poke(); // as if it changed (`msg policy refresh`, WM_SETTINGCHANGE "Policy")

signals:
    void changed();

private:
    struct Private;
    Private *d;
};

} // namespace Policy
