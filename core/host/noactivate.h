// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

class QWindow;

// Windows of the shell's that show themselves - the bars, the volume and
// brightness OSD, notices, the mode pill, the edit toolbar - never take
// the keyboard or the front from the window that has it: a volume key in
// a full-screen game, a notice arriving while the user types. Only what
// the user opens (a panel, the palette, a popover, a prompt) is activated.
//
// apply(w) marks the window and sets Qt::WindowDoesNotAcceptFocus; on
// Windows also WS_EX_NOACTIVATE (a click on it never activates it either,
// and nothing - Alt+Tab, the taskbar - brings it to the front) and Qt's
// show-without-activating (SW_SHOWNOACTIVATE). Applied again whenever the
// native window is made, and by sync() after the flags changed: Qt writes
// the extended style afresh on every flag change.
//
// BarFocus lifts the flag for a bar the user takes the keyboard into
// (Win+T, Win+B); sync() then drops WS_EX_NOACTIVATE with it, and puts it
// back when the keyboard is given back.
//
// A platform that activates every window it shows anyway (Qt's offscreen
// one, the tests'): the window that had the keyboard is given it back,
// when it can take it (a bar the keyboard was taken into, a panel).
namespace NoActivate {

// Marks `w` as never activating and sets the flag (and the native style).
void apply(QWindow *w);

// The native style back in step with the flag (after setFlag/setFlags).
void sync(QWindow *w);

// True for a marked window whose flag is up now: it must not have the
// keyboard. A bar with the keyboard taken into it (flag lifted) is false.
bool refuses(const QWindow *w);

// Once per process (the host's start): watches the keyboard going to a
// refusing window and hands it back. Harmless to call again.
void install();

} // namespace NoActivate
