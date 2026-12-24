// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The GitHub edition's own parts, whichever edition this build is:
// - the edition gate answers for both builds (Edition::allowsIn): what is
//   GitHub-only is refused in the Store's, everything else allowed in both;
// - the start-at-sign-in value of a folder that moved is told apart from
//   this copy's and from another copy's (Autostart::runEntry);
// - the zip's scripts hand paths to PowerShell through the environment,
//   never inside its command text.
// Portable mode (a "portable" file moves the state folder) is
// tst_deployment's portable().

#include "autostart.h"
#include "edition.h"

#include <QFile>
#include <QSet>
#include <QTest>

#include <iterator>

class TestGitHubEdition : public QObject
{
    Q_OBJECT

private slots:
    void gateRefusesGitHubOnlyInTheStoreBuild()
    {
        // The list docs/store-compliance.md gives (check-sources holds the two
        // to each other); the 1.0 cuts took the Nerd Fonts download and the
        // cursor themes out of the shell, not into the Store's build.
        const QSet<QString> expected{"explorer-taskband", "fonts-install", "kiosk-policies"};
        QSet<QString> listed;
        for (QLatin1StringView feature : Edition::githubOnly)
            listed.insert(QString(feature));
        QCOMPARE(listed, expected);
        QCOMPARE(int(std::size(Edition::githubOnly)), int(expected.size()));
        for (QLatin1StringView feature : Edition::githubOnly) {
            QVERIFY2(Edition::isGitHubOnly(feature), feature.data());
            QVERIFY2(!Edition::allowsIn(false, feature), feature.data());
            QVERIFY2(Edition::allowsIn(true, feature), feature.data());
            // This build answers as its own column.
            QCOMPARE(Edition::allows(feature), Edition::kGitHub);
        }
        // Everything else is in both editions.
        for (const char *feature : {"bars", "notifications", "blur", ""}) {
            QVERIFY(!Edition::isGitHubOnly(QLatin1StringView(feature)));
            QVERIFY(Edition::allowsIn(false, QLatin1StringView(feature)));
            QVERIFY(Edition::allowsIn(true, QLatin1StringView(feature)));
        }
        QVERIFY(!Edition::allowsIn(false, QLatin1StringView("fonts-install")));
        QVERIFY(!Edition::allows(QString("kiosk-policies")) || Edition::kGitHub);
        QCOMPARE(Edition::name(), Edition::kGitHub ? QString("github") : QString("store"));
    }

    void programOfACommandLine()
    {
        QCOMPARE(Autostart::programOf("\"C:\\Tools\\uShellNT 1.0\\bin\\ushellnt-guard.exe\" --plugins x"),
                 QString("C:\\Tools\\uShellNT 1.0\\bin\\ushellnt-guard.exe"));
        QCOMPARE(Autostart::programOf("C:\\u\\bin\\ushellnt-guard.exe --safe"), QString("C:\\u\\bin\\ushellnt-guard.exe"));
        QCOMPARE(Autostart::programOf("  C:\\u\\bin\\ushellnt-guard.exe  "), QString("C:\\u\\bin\\ushellnt-guard.exe"));
        QCOMPARE(Autostart::programOf("\"C:\\unclosed\\guard.exe"), QString("C:\\unclosed\\guard.exe"));
        QCOMPARE(Autostart::programOf(""), QString());
    }

    void staleStartAtSignInIsTold()
    {
        const QString ours = "\"D:\\Portable\\uShellNT-1.0.0-x64\\bin\\ushellnt-guard.exe\"";
        QSet<QString> present{"C:\\Other\\uShellNT\\bin\\ushellnt-guard.exe"};
        const auto exists = [&present](const QString &path) { return present.contains(path); };

        // This copy: as Windows compares paths, case and slashes aside.
        QCOMPARE(Autostart::runEntry(ours, ours, exists), Autostart::RunEntry::Ours);
        QCOMPARE(Autostart::runEntry("\"d:/portable/USHELLNT-1.0.0-X64/bin/ushellnt-guard.exe\" --x", ours, exists),
                 Autostart::RunEntry::Ours);
        // The folder moved: the old program is gone - pointed here.
        QCOMPARE(Autostart::runEntry("\"C:\\Downloads\\uShellNT-1.0.0-x64\\bin\\ushellnt-guard.exe\"", ours, exists),
                 Autostart::RunEntry::Moved);
        // An empty value starts nothing either.
        QCOMPARE(Autostart::runEntry("", ours, exists), Autostart::RunEntry::Moved);
        // Another copy that is still there: left alone, only told.
        QCOMPARE(Autostart::runEntry("\"C:\\Other\\uShellNT\\bin\\ushellnt-guard.exe\"", ours, exists),
                 Autostart::RunEntry::Elsewhere);
    }

    // Restore-taskbar.cmd and Uninstall.cmd run PowerShell for what cmd
    // cannot do; a path inside its command text ('%LOCALAPPDATA%...') ends
    // the string at a user name with an apostrophe. They pass paths as
    // USHELLNT_* variables instead.
    void zipScriptsPassPathsThroughTheEnvironment()
    {
        for (const char *name : {"Restore-taskbar.cmd", "Uninstall.cmd"}) {
            QFile file(QString(TEST_SOURCE "/packaging/github/") + name);
            QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text), name);
            int commands = 0;
            const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
            for (const QString &line : lines) {
                if (!line.trimmed().startsWith("powershell"))
                    continue;
                ++commands;
                const int start = line.indexOf("-Command");
                QVERIFY2(start > 0, qPrintable(line));
                QVERIFY2(!line.mid(start).contains('%'), qPrintable(QString(name) + ": " + line.left(80)));
            }
            QVERIFY2(commands > 0, name);
        }
        // Both scripts are in the zip, beside bin\ (tools/package-windows.cmd).
        QFile package(TEST_SOURCE "/tools/package-windows.cmd");
        QVERIFY(package.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString text = QString::fromUtf8(package.readAll());
        QVERIFY(text.contains("packaging\\github\\Restore-taskbar.cmd"));
        QVERIFY(text.contains("packaging\\github\\Uninstall.cmd"));
        QVERIFY(text.contains("third-party-notices.ps1"));
        QVERIFY(text.contains("zip-deterministic.ps1"));
    }
};

QTEST_GUILESS_MAIN(TestGitHubEdition)
#include "tst_githubedition.moc"
