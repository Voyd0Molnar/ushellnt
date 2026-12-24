// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "sessionend.h"

#include "leftovers.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace SessionEnd {

namespace {
std::atomic<bool> g_ending{false};
std::atomic<bool> g_done{false};
} // namespace

bool ending()
{
    if (g_ending.load())
        return true;
    if (qEnvironmentVariableIsSet("USHELLNT_SESSION_ENDING"))
        return true;
#ifdef Q_OS_WIN
    if (GetSystemMetrics(SM_SHUTTINGDOWN))
        return true;
#endif
    return false;
}

void setEnding()
{
    g_ending.store(true);
}

bool query(const Steps &steps)
{
    setEnding();
    if (steps.flushLayout)
        steps.flushLayout();
    return true;
}

QStringList end(const Steps &steps, int budgetMs)
{
    setEnding();
    if (g_done.exchange(true))
        return {};
    QStringList done;
    if (steps.flushLayout) {
        steps.flushLayout();
        done << QStringLiteral("layout");
    }
    if (steps.stopRehiding)
        steps.stopRehiding();
    const std::function<QStringList()> giveBack = steps.giveBack ? steps.giveBack : [] { return Leftovers::giveBack(); };
    // On a thread of its own, waited for a bounded time: the taskbar's
    // setting goes through Explorer (SHAppBarMessage sends it a message and
    // waits), and Explorer may be busy ending itself. Should it not come
    // back in time, the thread is left to the process exit, which Windows
    // does a moment later anyway - the records then stay for the next start.
    auto result = std::make_shared<std::promise<QStringList>>();
    std::future<QStringList> given = result->get_future();
    std::thread worker([giveBack, result] {
        try {
            result->set_value(giveBack());
        } catch (...) {
            result->set_value({});
        }
    });
    if (given.wait_for(std::chrono::milliseconds(budgetMs)) == std::future_status::ready) {
        worker.join();
        done << given.get();
    } else {
        worker.detach(); // see above: the process ends in a moment
        done << QStringLiteral("(gave up waiting)");
    }
    return done;
}

void cancelled()
{
    g_ending.store(false);
    g_done.store(false);
}

bool done()
{
    return g_done.load();
}

void resetForTest()
{
    g_ending.store(false);
    g_done.store(false);
}

} // namespace SessionEnd
