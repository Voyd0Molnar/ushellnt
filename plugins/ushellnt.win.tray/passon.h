// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// How the tray provider's Shell_TrayWnd passes a message on to Explorer's:
// the way it came. Explorer posts itself messages through the first
// Shell_TrayWnd it finds - ours - while it starts. Sent on from here, it
// handled them inside another process's call, where COM may call nobody,
// and ended itself: up to ten times before it stayed (Windows 11,
// 2026-12-23; the same with a bare window that sends them on, never with
// one that posts them). Header only, for tests/tst_traypasson.cpp.

#pragma once

#include <windows.h>

namespace TrayPassOn {

inline LRESULT passOn(HWND to, UINT message, WPARAM w, LPARAM l)
{
    // WM_COPYDATA can only be sent: its data lives as long as the call.
    if (message != WM_COPYDATA) {
        const DWORD how = InSendMessageEx(nullptr);
        if (how == ISMEX_NOSEND) {
            PostMessageW(to, message, w, l);
            return 0;
        }
        if (how & ISMEX_NOTIFY) { // nobody waits for an answer
            SendNotifyMessageW(to, message, w, l);
            return 0;
        }
    }
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(to, message, w, l, SMTO_ABORTIFHUNG, 3000, &result) ? LRESULT(result) : 0;
}

} // namespace TrayPassOn
