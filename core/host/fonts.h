// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QStringList>

// Fonts for the fonts panel (ROADMAP 0.3, "Fonts") and the ones that come
// with the shell.
//
// The Store's build does not install fonts into Windows: a package from
// the Store cannot (its writes to the user's font folder and HKCU stay
// inside the package); the GitHub edition can, on request
// (installBundled()). Inter and Symbols Nerd Font come with it
// (assets/fonts, staged in bin/fonts): the shell loads them itself, for
// its own windows only, so a build folder works the same. (Partner Center
// refuses a package that shares fonts with other apps,
// windows.sharedFonts.) Any other font the user installs in Windows can be
// picked in the panel as before.
namespace Fonts {

// Installed and bundled families, by name; only fixed-pitch ones with
// `monoOnly`.
QStringList families(bool monoOnly);

// Loads the fonts in <program>/fonts (once per process) and makes Symbols
// Nerd Font the fallback for icon glyphs (Qt 6.8+); their families.
QStringList loadBundled();
// The families loadBundled() added ("Inter", "Symbols Nerd Font").
QStringList bundled();

// The GitHub edition only (core/common/edition.h, "fonts-install"): the
// bundled fonts installed into Windows for this user, as Windows' own
// "Install" does (%LOCALAPPDATA%\Microsoft\Windows\Fonts, the HKCU Fonts
// key, WM_FONTCHANGE), so terminals and editors keep them after the shell
// is gone; what was done is kept in <state>/fonts-installed.json and
// uninstallBundled() puts back exactly that (a file that was there before
// stays, a registry value that was there before comes back). Their
// families, or empty / false with why - always in the Store's edition.
// USHELLNT_FONTS_DRYRUN names a folder standing for Windows (tests).
QStringList installBundled(QString *error);
bool uninstallBundled(QString *error);
bool bundledInstalled();

// The same for any font files (installBundled() uses it): `files` maps
// each file to its families; what was done is kept in <state>/<record>,
// which uninstallFiles() reads to put it back. The GitHub edition only, as
// above.
QStringList installFiles(const QHash<QString, QStringList> &files, const QString &record, QString *error);
bool uninstallFiles(const QString &record, QString *error);
bool installedFiles(const QString &record);

} // namespace Fonts
