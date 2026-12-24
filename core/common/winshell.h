// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// Windows shell helpers the official Windows providers share, so they
// agree on appIds, names and icons. Windows only; COM must be initialised
// on the calling thread.

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <windows.h>

struct IShellItem;

namespace WinShell {

inline constexpr int kIconSize = 128;

QString exePath(HWND window);
// The AUMID a window sets for itself (property store), if any.
QString windowAumid(HWND window);
// The AUMID of a window's process when it is a packaged (Store) app.
QString processAumid(HWND window);

// The shell item behind an appId: shell:AppsFolder\<AUMID>, or the exe.
// The caller releases it.
IShellItem *shellItemFor(const QString &appId);
// Whether the app is still there: its entry in shell:AppsFolder, or the exe.
// True when that cannot be told at once - an exe on a server, a network
// drive or a drive that is not here now - so nothing waits for a network.
bool isThere(const QString &appId);
// The app's display name ("File Explorer", "Notepad").
QString displayName(const QString &appId);
// A kIconSize px PNG of the app's icon in the icon cache (made once);
// empty if the shell has none.
QUrl iconFor(const QString &appId);
// Starts the app (a new window when it already runs).
void launch(const QString &appId);
// A packaged (Store) app: its appId is an AUMID with "!" in it
// (PackageFamilyName!App). Such an app cannot run as administrator.
bool isPackagedAppId(const QString &appId);
// Starts the app as administrator ("runas"): Windows asks the user (UAC)
// first. False when it did not start, with *reason "packaged", "noApp",
// "cancelled" (the user said no in the UAC prompt) or "failed", and why in
// *error (English, for the log).
bool launchElevated(const QString &appId, QString *error = nullptr, QString *reason = nullptr);
// The rule launchWithFiles() holds each path to (windows/1.7): an existing
// local file or folder by its absolute path - a drive letter or a
// \\server\share, never a \\?\ or \\.\ device path - with no quote or
// control character, no alternate stream, no device name (the shape is
// DropPaths::hasDroppableShape, core/common/droppaths.h). An absolute path
// cannot be read as a switch.
bool isDroppablePath(const QString &path);
// Opens the files with the app, as a drop on its taskbar button does: a
// desktop app gets them as quoted arguments after its shortcut's own
// (ShellExecuteEx with the program - an .exe only, never a script cmd.exe
// would read); a packaged app
// through IApplicationActivationManager::ActivateForFile ("open"). False,
// with *reason "paths", "tooMany" (over 100 paths or longer than a command
// line), "unsupported" (the app takes no files - nothing is opened with
// another app) or "failed", and why in *detail (English, for the log).
bool launchWithFiles(const QString &appId, const QStringList &paths, QString *reason = nullptr,
                     QString *detail = nullptr);

// The appId a shortcut (.lnk) points to: its AUMID property if set (Store
// apps, Edge, ...), else its target exe in lowercase; File Explorer's maps
// to explorer.exe like its windows. Empty if none.
QString appIdOfShortcut(const QString &lnkPath);

// The appIds Windows' own taskbar has pinned, in its order, from its
// "Favorites" list (HKCU\...\Explorer\Taskband): one item ID list per pin -
// a shortcut in User Pinned\TaskBar (an appId as appIdOfShortcut gives) or,
// for a Store app pinned from Start, the app in shell:AppsFolder (its AUMID).
// Explorer writes no shortcut for those, only this list. Damaged or
// unknown items are skipped; an empty list for anything else.
QStringList appIdsOfTaskband(const QByteArray &favorites);

// The item ID lists in such a list, each checked to be whole (exposed for
// the tests).
QList<QByteArray> taskbandItems(const QByteArray &favorites);

// What a Start entry, a pin or a dropped path stands for: a shortcut is
// the app it starts, a program or a Start entry with a path (desktop apps
// shell:AppsFolder lists as "{known folder}\app.exe") its lowercase native
// path, anything else (an AUMID) as it is.
QString appIdOfEntry(const QString &entry);

// The user's desktop takes input: false while the session is locked (the
// lock screen is another desktop), on UAC's secure desktop or with no
// console. Polls that only feed what the user sees skip their work then.
bool inputDesktopIsUsers();

} // namespace WinShell
