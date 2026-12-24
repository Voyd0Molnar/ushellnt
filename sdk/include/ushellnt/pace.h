// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// A provider's polling at the pace of the machine (docs/power.md): a shell
// runs all day, often on a battery, so a look every second or two must cost
// as little as it can.
//
//   UShellNT::pace(m_timer, 2000, [this] { read(); });
//   m_timer.start();
//
// Each time the timer fires:
//   - on battery or with battery saver / energy saver on, its interval is
//     doubled (4000 ms here), back to the base on mains;
//   - while nobody can see the session (locked, another user's desktop, the
//     lock screen) the work is skipped and the timer looks less often (up
//     to four times the base, never more than 5 s unless the base is
//     longer); the first look after unlocking does the work again.
// Event-driven reading stays the better way where Windows offers it: this
// is for what has no event.

#include <QObject>
#include <QTimer>

#include <functional>
#include <utility>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace UShellNT {

struct Pace
{
    // On battery, or battery saver / energy saver on. In hermetic test runs
    // (USHELLNT_HERMETIC=1) never, unless USHELLNT_TEST_POWER_SAVING=1: a
    // laptop on battery must not change what the tests see.
    static bool saving()
    {
        if (qEnvironmentVariableIntValue("USHELLNT_HERMETIC") == 1)
            return qEnvironmentVariableIntValue("USHELLNT_TEST_POWER_SAVING") == 1;
#ifdef Q_OS_WIN
        SYSTEM_POWER_STATUS status{};
        if (!GetSystemPowerStatus(&status))
            return false;
        // ACLineStatus: 0 battery, 1 mains, 255 unknown (a desktop PC).
        // SystemStatusFlag: 1 while battery saver (energy saver) is on.
        return status.ACLineStatus == 0 || (status.SystemStatusFlag & 1) != 0;
#else
        return false;
#endif
    }

    // Nobody sees this session: the input desktop is not the user's (the
    // lock screen, a UAC prompt, a switched user). In hermetic test runs
    // never, unless USHELLNT_TEST_AWAY=1.
    static bool away()
    {
        if (qEnvironmentVariableIntValue("USHELLNT_HERMETIC") == 1)
            return qEnvironmentVariableIntValue("USHELLNT_TEST_AWAY") == 1;
#ifdef Q_OS_WIN
        HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (!desk)
            return true;
        CloseDesktop(desk);
#endif
        return false;
    }

    // The interval for `baseMs`: doubled while saving; while away four
    // times the base, at most 5 s (a base above that stays as it is).
    static int interval(int baseMs, bool saving, bool away = false)
    {
        if (away)
            return qMax(baseMs, qMin(baseMs * 4, 5000));
        return saving ? baseMs * 2 : baseMs;
    }
};

enum class PaceFlag {
    SkipWhenAway, // the work is for the eye: none while nobody sees it
    Always,       // the work matters unseen too (it records, it guards)
};

// Sets `timer` up to run `work` every `baseMs` at the machine's pace (see
// above). The caller starts and stops the timer as before; the interval it
// had is replaced.
inline void pace(QTimer &timer, int baseMs, std::function<void()> work, PaceFlag flag = PaceFlag::SkipWhenAway)
{
    timer.setSingleShot(false);
    timer.setInterval(Pace::interval(baseMs, Pace::saving()));
    QObject::connect(&timer, &QTimer::timeout, &timer, [&timer, baseMs, work = std::move(work), flag] {
        const bool away = flag == PaceFlag::SkipWhenAway && Pace::away();
        const int want = Pace::interval(baseMs, Pace::saving(), away);
        if (timer.interval() != want)
            timer.setInterval(want); // takes effect from this tick on
        if (!away)
            work();
    });
}

} // namespace UShellNT
