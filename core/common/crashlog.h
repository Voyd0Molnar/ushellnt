// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// On a crash, writes the exception and the call stack (with function names
// and lines when the .pdb is next to the program) to stderr and to
// <temp>/ushellnt-crash.txt, then lets Windows end the process as usual.
// The same for the ends that raise no exception and exit with 0xC0000409:
// abort() (qFatal), std::terminate (an exception no one caught: its type
// and text), a C runtime function given a bad argument, a pure virtual
// call. Not for what Windows ends at once (Control Flow Guard, a stack
// cookie): a Windows Error Reporting dump is the only trace of those.
// Does nothing on other platforms yet.
void installCrashLog();

// The same report for a thread that stopped answering (the GUI thread, seen
// by the host's watchdog): `thread` is its Windows HANDLE, suspended for the
// walk. "uShellNT stopped answering", what was loading, then its stack.
void writeHangReport(void *thread, const char *activity);

// A last step after the report, before the process ends: the host gives
// Explorer's taskbar back when no guard is watching it (core/common/
// guardwatch.h). Also on abort() - qFatal, std::terminate - which never
// reaches the exception filter, and from the watchdog before it ends a
// frozen shell. Best effort: the process is in a bad way, so the hook does
// as little as it can. Runs at most once; nullptr takes it away.
void setCrashHook(void (*hook)());
void runCrashHook();
