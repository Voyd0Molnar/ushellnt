// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The shell's start, phase by phase (docs/lightness.md, "Cold start"):
// from the process's creation (Windows' own record of it, or Linux's) to
// the bars' first frame and to every service the bars asked for answering.
// Logged in one line at the first frame and once more when the services
// answer; `ushellnt msg startup` gives the same as JSON for a problem
// report.
//
// A phase is marked once: a reload, a rebuild of the bars or a provider
// started again later does not move it. A second host in the same process
// (tests) begins a new timeline (hostStarting()).
namespace StartupTimeline {

// The phases in the order they are expected; mark() takes any of these.
inline constexpr const char *kMain = "main";                 // main() entered
inline constexpr const char *kApplication = "application";   // QGuiApplication made
inline constexpr const char *kHost = "host";                 // Host::start began
inline constexpr const char *kPlugins = "plugins";           // plugins found and read
inline constexpr const char *kLayout = "layout";             // the layout read
inline constexpr const char *kTheme = "theme";               // theme, fonts, colours, icons
inline constexpr const char *kEngine = "engine";             // the QML engine made
inline constexpr const char *kBars = "bars";                 // every bar made and shown
inline constexpr const char *kFirstFrame = "first frame";    // the first bar's first frame
inline constexpr const char *kProvidersStarted = "providers started"; // every provider asked for so far started
inline constexpr const char *kServices = "services answer";  // every service in use answers

QStringList phases();

// The clock starts (main(), before anything else). Called again it does
// nothing; never called, the first mark starts it.
void begin();
// A host starts: a timeline already through (a host before it in this
// process, as in the tests) is cleared and begins again here.
void hostStarting();
// `phase` reached now, if not marked yet.
void mark(const char *phase);

// Milliseconds from begin() to `phase`; -1 when not reached.
qint64 at(const char *phase);
// Milliseconds the process ran before begin() (loading the program and
// Qt's libraries); -1 when the system does not say.
qint64 beforeMainMs();
// Every phase reached (through "services answer").
bool complete();

// {"beforeMainMs": n, "complete": bool, "phases": [{"phase", "ms", "step"}]}:
// reached phases in order, "ms" from begin(), "step" since the one before.
QJsonObject json();
// "startup: before main 210 ms; main 0, application +35, ..., first frame +80 = 640 ms"
QString line();

} // namespace StartupTimeline
