// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QByteArray>
#include <QLatin1StringView>
#include <QString>

// Which build this is (docs/store-compliance.md): the Microsoft Store's
// MSIX - "store", the main one, kept to the Store's policies - or the zip
// on the project's GitHub Releases - "github", which also carries what the
// Store would refuse. CMake's USHELLNT_EDITION (store by default) defines
// USHELLNT_EDITION_GITHUB for the latter.
//
// What only the GitHub edition does is one table here, by name, so a
// feature moves from one column to the other in one line once Microsoft
// answers (docs/store-compliance.md, "Questions for Microsoft"). C++ asks
// Edition::allows("name"); QML asks Shell.editionAllows("name").
namespace Edition {

#ifdef USHELLNT_EDITION_GITHUB
inline constexpr bool kGitHub = true;
#else
inline constexpr bool kGitHub = false;
#endif

inline QString name()
{
    return kGitHub ? QStringLiteral("github") : QStringLiteral("store");
}

// The features only the GitHub edition has:
//   "explorer-taskband"  writing the "TaskbandHWND" property on Explorer's
//                        own taskbar window, and passing the apps' taskbar
//                        calls (progress, badges, thumbnail buttons) on to
//                        Explorer's taskband with its private messages - an
//                        undocumented use of another program's window
//                        (policy 10.2.8); with it the layout's
//                        "progressNextToExplorer". The Store edition still
//                        receives those calls on the tray provider's own
//                        window while Explorer's taskbar is hidden.
//   "fonts-install"      the bundled fonts installed into Windows for this
//                        user (%LOCALAPPDATA%\Microsoft\Windows\Fonts and
//                        their HKCU entry), so terminals and editors can use
//                        them after the shell is gone; removed again on
//                        request. In the Store's package they are the shell's
//                        own only (Partner Center refuses sharedFonts).
//   "kiosk-policies"     kiosk mode writing the per-user policies itself
//                        (DisableTaskMgr, NoRun, NoControlPanel under HKCU
//                        Policies) and putting back what was there when it
//                        ends - an alternative to Group Policy for a single
//                        PC. In the Store's build IT sets them (tools/deploy).
//
// tools/check-sources.py holds this list to docs/store-compliance.md (the
// names there and here are the same) and to the code: every name is asked
// for somewhere, and nothing asks for a name missing here - such a typo
// would answer "yes" in the Store's build.
inline constexpr QLatin1StringView githubOnly[] = {
    QLatin1StringView("explorer-taskband"),
    QLatin1StringView("fonts-install"),
    QLatin1StringView("kiosk-policies"),
};

inline bool isGitHubOnly(QLatin1StringView feature)
{
    for (QLatin1StringView f : githubOnly)
        if (f == feature)
            return true;
    return false;
}

// What either edition answers, whichever this build is - the tests ask
// both; the program asks allows().
inline bool allowsIn(bool github, QLatin1StringView feature)
{
    return github || !isGitHubOnly(feature); // everything else is in both editions
}

inline bool allows(QLatin1StringView feature)
{
    return allowsIn(kGitHub, feature);
}

inline bool allows(const QString &feature)
{
    const QByteArray latin = feature.toLatin1();
    return allows(QLatin1StringView(latin));
}

} // namespace Edition
