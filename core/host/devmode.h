// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

class QFileSystemWatcher;

// `ushellnt dev <folder>` (docs/plugin-api.md, "Trying a plugin while you
// write it"): a plugin folder of the author's, anywhere on the disk, loaded
// into the running shell for this session and loaded again a moment after
// every save. Nothing is installed or copied; `ushellnt dev off`, the end of
// the session or another folder ends it.
//
// The Store edition does it only with Windows' Developer Mode on (Settings,
// System, For developers): a switch a plugin author turns on, and an
// administrator can turn off for everyone (policy AllowDevelopmentWithoutDevLicense).
// The plugin still goes through everything an installed one does: the
// administrator's policy (DisablePluginInstall, AllowPlugins, DisablePlugins),
// its permissions, the shell's checks - and an id in ushellnt.* is refused,
// so a folder cannot stand in for a plugin that comes with the shell.
namespace DevMode {

// Empty when `ushellnt dev` may load a folder now; else why not, in words.
QString refusal();
// Windows' Developer Mode: HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\
// AppModelUnlock, AllowDevelopmentWithoutDevLicense = 1 (a packaged app may
// read HKLM). USHELLNT_DEVELOPER_MODE=on|off stands in for it in tests.
bool windowsDeveloperMode();

} // namespace DevMode

// Watches one plugin folder: changed() half a second after the last change
// to a file in it (an editor's save writes and renames several times).
class DevWatch : public QObject
{
    Q_OBJECT
public:
    explicit DevWatch(QObject *parent = nullptr);

    // The folder: a plugin folder (plugin.json in it). Empty on success,
    // else why not - nothing changes then.
    QString watch(const QString &folder);
    void stop();
    // The manifest read again after a change: the id may have changed. Empty
    // when it may still be tried, else why not (the caller stops).
    QString recheck();

    bool active() const { return !m_folder.isEmpty(); }
    QString folder() const { return m_folder; }
    // The plugin's id when watch() began; a changed id is a new plugin
    // (read again on every change).
    QString pluginId() const { return m_id; }
    // The last reload in words ("loaded", or the problems), for `msg dev`.
    QString lastResult() const { return m_last; }
    void setLastResult(const QString &text) { m_last = text; }

    static constexpr int kSettleMs = 500;

signals:
    void changed();

private:
    void rewatch();

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_settle;
    QString m_folder;
    QString m_id;
    QString m_last;
};
