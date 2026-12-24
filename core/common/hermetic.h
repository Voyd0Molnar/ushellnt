// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>

// A test run that must leave the machine alone (docs/test-matrix.md,
// "Hermetic by default"). Every CTest gets USHELLNT_HERMETIC=1
// (cmake/UShellNTTests.cmake); the user's shell never has it.
//
// The product's own test switches (USHELLNT_MODES_DRYRUN, USHELLNT_FONTS_DRYRUN
// ...) name a file or folder a test reads back. A test sets one for a case and
// unsets it after - so the next case would reach the real machine again. With
// USHELLNT_HERMETIC every such path falls back to a stand-in in the test's
// own state folder instead: the volume, the power plan, fonts,
// autostart, the taskbar, the tray, programs and browsers, the network
// outside the test's own servers - none of it is touched.
namespace Hermetic {

// USHELLNT_HERMETIC=1, read once (a test cannot turn it off half-way).
//
// Not a security boundary, and not meant to be one: whoever sets a
// process's environment can already load code into it (QT_PLUGIN_PATH,
// QML_IMPORT_PATH, PATH) - so the switch stays in every build, the Store's
// too, where the CTests of a packaging check need it. What it must never be
// is silent: a shell started with it says so once, as a warning, at the
// first question (guard.log, a problem report's log).
bool on();

// What on() makes of the variable's value: "1" only - "0", "true", empty,
// anything else is the real machine.
bool meansOn(const QByteArray &value);

// The value of `variable` when it is set and not empty; else, in a hermetic run,
// <state folder>/hermetic/<name> (its folder made); else empty - the real
// machine.
QString file(const char *variable, const QString &name);

// In a hermetic run <state folder>/hermetic/<name> (its folder made), else
// empty.
QString path(const QString &name);

// `variable` is set, or the run is hermetic.
bool set(const char *variable);

} // namespace Hermetic
