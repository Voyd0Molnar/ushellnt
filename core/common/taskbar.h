// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The Windows taskbar, for "replace the taskbar" mode. What the prototypes
// showed (prototypes/win32/README.md): hiding Shell_TrayWnd alone keeps its
// space reserved, so the taskbar is switched to auto-hide first; Explorer
// frees a dead bar's space by itself, so restoring means showing the
// taskbars and putting the auto-hide setting back.
//
// The original setting is saved in the state folder before anything is
// changed, so the guard can restore it after the host crashed. Everything
// does nothing on other platforms.
namespace Taskbar {

// Saves the setting (once), switches to auto-hide, hides every taskbar.
void hide();
// Hides the taskbars again if Windows showed them (Explorer restarted, the
// Start menu opened); call it now and then while hidden.
void keepHidden();
// True while hide() is in effect (the saved setting exists).
bool hiddenByUs();
// Shows every taskbar and restores the saved setting. Harmless when
// nothing was hidden.
void restore();
// Explorer's own top-level window of this class (an HWND; null: none, or
// no Explorer). Never FindWindow for "Shell_TrayWnd": while our tray
// provider runs, the first one is the provider's (plugins/ushellnt.win.tray),
// and it outlives a crashed or leaving shell by a moment - restore() then
// showed that window and Explorer's taskbar stayed hidden.
void *explorersWindow(const wchar_t *windowClass);

} // namespace Taskbar
