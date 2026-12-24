// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "taskbar.h"

#include "hermetic.h"
#include "sessionend.h"
#include "shellstate.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace Taskbar {

static QString stateFile()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("taskbar.txt"));
}

#ifdef Q_OS_WIN

// Tests (USHELLNT_TASKBAR_DRYRUN, or any hermetic run): the record is kept
// as for real - hiddenByUs() answers the same - but Explorer's taskbar and
// its auto-hide setting are never touched.
static bool dryRun()
{
    return Hermetic::set("USHELLNT_TASKBAR_DRYRUN");
}

void *explorersWindow(const wchar_t *windowClass)
{
    DWORD explorer = 0;
    if (HWND desktop = GetShellWindow())
        GetWindowThreadProcessId(desktop, &explorer);
    HWND h = nullptr;
    while (explorer && (h = FindWindowExW(nullptr, h, windowClass, nullptr))) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == explorer)
            return h;
    }
    return nullptr;
}

static HWND explorersTaskbar()
{
    return HWND(explorersWindow(L"Shell_TrayWnd"));
}

static void showAll(bool show)
{
    // Shown without waiting for Explorer (ShowWindowAsync): restoring runs
    // at sign-out too, when Explorer may be busy ending or hung. Hiding
    // stays synchronous - keepHidden() checks the result right after.
    const auto apply = [show](HWND w) {
        if (show)
            ShowWindowAsync(w, SW_SHOWNA);
        else
            ShowWindow(w, SW_HIDE);
    };
    if (HWND main = explorersTaskbar())
        apply(main);
    HWND secondary = nullptr;
    while ((secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr)))
        apply(secondary);
}

static LPARAM getState()
{
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = explorersTaskbar();
    return LPARAM(SHAppBarMessage(ABM_GETSTATE, &a));
}

static bool setState(LPARAM state)
{
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = explorersTaskbar();
    // SHAppBarMessage sends Explorer a message and waits: not to a hung
    // (or, at sign-out, ending) Explorer - the record stays for next time.
    if (!a.hWnd || IsHungAppWindow(a.hWnd))
        return false;
    a.lParam = state;
    SHAppBarMessage(ABM_SETSTATE, &a);
    return true;
}

void hide()
{
    // Not while the session ends: the taskbar is being given back.
    if (SessionEnd::ending())
        return;
    if (dryRun()) {
        if (!QFile::exists(stateFile())) {
            QSaveFile file(stateFile());
            if (file.open(QIODevice::WriteOnly)) {
                file.write("0");
                file.commit();
            }
        }
        return;
    }
    const LPARAM state = getState();
    if (!QFile::exists(stateFile())) {
        QSaveFile file(stateFile());
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QByteArray::number(qlonglong(state)));
            file.commit();
        }
    }
    if (!(state & ABS_AUTOHIDE))
        setState(state | ABS_AUTOHIDE);
    showAll(false);
}

void keepHidden()
{
    if (!hiddenByUs() || dryRun())
        return;
    HWND main = explorersTaskbar();
    if (main && IsWindowVisible(main))
        hide();
}

void restore()
{
    if (dryRun()) {
        QFile::remove(stateFile());
        return;
    }
    QFile file(stateFile());
    if (file.open(QIODevice::ReadOnly)) {
        bool ok = false;
        const qlonglong state = file.readAll().trimmed().toLongLong(&ok);
        file.close();
        // The record goes only once the setting is back: with Explorer
        // gone or hung (sign-out) it stays, and the next start - the
        // guard's or the host's - puts the setting back.
        if (!ok || setState(LPARAM(state)))
            QFile::remove(stateFile());
    }
    showAll(true);
}

#else

void hide() {}
void keepHidden() {}
void *explorersWindow(const wchar_t *)
{
    return nullptr;
}
void restore()
{
    QFile::remove(stateFile());
}

#endif

bool hiddenByUs()
{
    return QFile::exists(stateFile());
}

} // namespace Taskbar
