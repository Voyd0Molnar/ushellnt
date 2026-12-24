// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>

// What the host and the guard tell each other through files, so it survives
// a crash of either (ARCHITECTURE.md, "Guard").
namespace ShellState {

// Host exit codes the guard understands. Anything else is a crash.
inline constexpr int kExitQuit = 0;     // the user quit: the guard ends too
inline constexpr int kExitRunning = 73;  // another shell runs in this session: the guard ends, gives nothing back
inline constexpr int kExitUpdate = 74;  // a Store update is staged: the guard installs it, the taskbar stays as it is
inline constexpr int kExitRestart = 75; // start me again, no crash counted
inline constexpr int kExitHung = 76;    // the watchdog ended a frozen shell: counted as a crash
inline constexpr int kExitSafeMode = 77; // start me again in safe mode (asked for), no crash counted
inline constexpr int kExitConfig = 78;  // cannot start (bad layout, no surface): retrying will not help

// The state folder: %LOCALAPPDATA%\uShellNT on Windows,
// ~/.local/share/uShellNT on Linux; USHELLNT_STATE_DIR overrides it (tests).
QString dir();
// The user's settings folder (layout, presets, colours, icons, terminal):
// Qt's AppConfigLocation, or USHELLNT_CONFIG_DIR (tests - XDG_CONFIG_HOME
// does nothing on Windows, and a test must never write the real one).
QString configDir();

// Portable mode (ROADMAP 0.6, deployment): a file called "portable" next
// to the program keeps everything beside it - settings in
// <program>/data/config, state in <program>/data/state, the user's plugins
// in <program>/data/plugins. usePortable() looks (once the application
// object exists) and, when it is there, points USHELLNT_CONFIG_DIR and
// USHELLNT_STATE_DIR there (unless already set), so every process started
// from here follows. `programDir` is for tests.
// Never in the Store package: its folder is read-only (packaged() below).
bool usePortable(const QString &programDir = QString());
bool portable();
QString portableDir(); // <program>/data, or empty when not portable

// Running from an MSIX package (the Store build, ROADMAP 1.0): Windows
// gives the process a package identity, which every process it starts (the
// host, the providers) inherits. Then the program's folder is read-only,
// and writes to %LOCALAPPDATA% and HKCU land in the package's private copy
// (removed with it) - dir() and configDir() keep their paths, Windows
// redirects them. Always false off Windows. USHELLNT_PACKAGED=1 or 0
// pretends either way (tests).
bool packaged();

// The plugin the host is loading right now, so the guard can name it when
// the host crashes. Empty: nothing is loading.
void setActivity(const QString &pluginId);
QString activity();

} // namespace ShellState
