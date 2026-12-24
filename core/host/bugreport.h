// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

class Host;

// "Report a problem": one action saves what a bug report needs into a
// folder of its own - nothing is sent anywhere, the user looks and decides
// (ROADMAP 0.5, "Bug report bundle"). <Documents>/uShellNT reports/<time>/:
//   README.txt     what is inside and what to do with it
//   summary.txt    the fields the issue template asks for, in its order
//                  (summaryText; .github/ISSUE_TEMPLATE/bug.yml)
//   system.txt     versions, the OS, screens and their scales, the system's
//                  wishes (transparency, contrast, animations), theme, colours
//   plugins.txt    every plugin with its version, and the ones not loaded with why
//   services.txt   every provider: running, restarts, crashes, disabled
//   layout.json    the layout, with secrets, addresses, monitor serials and
//                  network names removed (Redact)
//   log.txt        the shell's last 2000 log lines (no debug lines)
// Every text file is cleaned (LogRedact): the home folder, the user's and
// the machine's names, secrets, e-mail and IP addresses, the rest of web
// addresses. The folder is what the user would share - they look first.
//   guard.log, crash.txt, activity.txt   the state folder's logs, when there
//   screen-*.png, bar-*.png              the screens and each bar
namespace BugReport {

// Keeps the last log lines in memory for log.txt (the previous message
// handler still runs). The program calls it once, early.
void installLogBuffer();
QStringList recentLog();

// The host the report describes; the host sets itself.
void setHost(Host *host);

// Writes a report into a new folder under `base` (empty: the user's
// Documents folder, or USHELLNT_REPORT_DIR); returns the folder, or empty.
QString create(const QString &base = QString());

// summary.txt: one "Name: value" line per field, in exactly this order
// (summaryFields()), the screens one more line each under "Screens":
//   Version        uShellNT's version
//   Edition        store or github
//   Windows build  the kernel version and the system's name
//   Safe mode      no, or yes (with the plugin that was loading)
//   Plain look     no, or why (core/host/plainlook.h)
//   GPU            the adapter, its API, whether it draws in software
//   Screens        how many; then each one's size in pixels, scale, refresh
//   Touch          the digitizers Windows reports (GetSystemMetrics(SM_DIGITIZER))
//   Power          mains, or the battery and its charge
struct Summary
{
    QString version;
    QString edition;
    QString windowsBuild;
    bool safeMode = false;
    QString blamedPlugin;
    QString plainLook;
    QString gpu;
    QStringList screens; // "<name> (primary): 2880x1800, scale 150%, 60 Hz"
    QString touch;
    QString power;
};
QStringList summaryFields();
QString summaryText(const Summary &summary);
// The running shell's.
Summary currentSummary();
// SM_DIGITIZER's flags and SM_MAXIMUMTOUCHES in words: "none", or e.g.
// "integrated touch screen (10 touch points), integrated pen, ready".
QString touchText(int digitizer, int maxTouches);
// GetSystemPowerStatus's ACLineStatus (0 battery, 1 mains, 255 unknown),
// BatteryFlag (128: no battery, 255: unknown) and BatteryLifePercent (255:
// unknown) in words: "mains, no battery", "battery, 54%", "mains, battery 80%".
QString powerText(int acLine, int batteryFlag, int percent);

// A copy with every value under a key that looks like a secret ("key",
// "token", "secret", "password", "apikey", "auth"), every address (a
// calendar's secret .ics link), a monitor's serial and a network's name
// replaced by "<removed>" (Redact).
QJsonObject redacted(const QJsonObject &object);

} // namespace BugReport
