// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: the guard.
//
// Starts a child, waits for it, and when it dies with a non-zero exit code
// gives the Windows taskbar back, logs what the work areas look like right
// after the crash and a second later (does Explorer drop a dead AppBar's
// reservation by itself?), and restarts the child. Three crashes within 30 s
// of their start in a row end it: the real guard would start safe mode there.
//
//   guard -- appbar-probe.exe --hide-taskbar --crash-after 5

#include "common.h"

using namespace proto;

extern "C" int wmain(int, wchar_t **)
{
    noCrashDialogs(); // inherited by the child
    logOpen(L"guard");
    // Ctrl+C reaches the child too; the guard waits for its exit code instead.
    SetConsoleCtrlHandler(nullptr, TRUE);

    const wchar_t *sep = wcsstr(GetCommandLineW(), L" -- ");
    if (!sep) {
        log(L"usage: guard -- <program> [arguments]");
        return 2;
    }
    wchar_t command[4096];
    lstrcpynW(command, sep + 4, 4096);

    int quickCrashes = 0;
    for (;;) {
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        wchar_t buffer[4096]; // CreateProcessW may write into it
        lstrcpynW(buffer, command, 4096);
        if (!CreateProcessW(nullptr, buffer, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            log(L"cannot start \"%ls\": error %lu", command, GetLastError());
            return 1;
        }
        const ULONGLONG started = GetTickCount64();
        log(L"started pid %lu: %ls", pi.dwProcessId, command);

        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        const ULONGLONG lived = GetTickCount64() - started;

        if (code == 0) {
            log(L"clean exit after %llu ms", lived);
            taskbarRestore(); // harmless when the child already did it
            return 0;
        }

        log(L"the child died with exit code 0x%08lX after %llu ms", code, lived);
        logMonitors(L"right after the crash");
        taskbarRestore();
        log(L"taskbar shown again");
        Sleep(1000);
        logMonitors(L"1 s after the crash");

        quickCrashes = lived < 30000 ? quickCrashes + 1 : 1;
        if (quickCrashes >= 3) {
            log(L"3 quick crashes in a row: the real guard would start SAFE MODE now. Stopping.");
            return 3;
        }
        log(L"restarting (quick crash %d of 3)", quickCrashes);
    }
}
