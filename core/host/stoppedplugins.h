// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

// Plugins whose widgets the shell stopped for good: the watchdog had to
// end a script of theirs that froze every bar. Kept in the state folder
// (stopped-plugins.json), so the next start does not freeze again a
// moment after the bars appear: their tiles are error tiles ("Stopped:
// its script ran too long") until the user picks "Try again" on one, or
// the plugin is updated (a new version starts with a clean slate).
// GUI thread only.
namespace StoppedPlugins {

// Why `pluginId` is stopped, or empty. `version`: the installed one; a
// record made for another version does not count (and is dropped).
QString reason(const QString &pluginId, const QString &version = QString());

// Stopped from now on (and across restarts) for `version`.
void stop(const QString &pluginId, const QString &version, const QString &reason);

// "Try again": back. Whether it was stopped.
bool clear(const QString &pluginId);

QStringList all();

// Forget what was read (tests switch USHELLNT_STATE_DIR).
void reload();

} // namespace StoppedPlugins
