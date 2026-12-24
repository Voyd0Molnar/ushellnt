// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDeadlineTimer>
#include <QThread>

namespace UShellNT {

// Ending a provider's worker thread when the provider goes (the process
// ends with its host). A QThread destroyed while it still runs aborts the
// process ("Destroyed while thread is still running") - and a driver or a
// network call that does not answer (DDC/CI, a domain controller, a media
// session) can hold a worker for longer than anyone waits at exit.
//
//   if (UShellNT::stopWorker(m_thread, 3000)) {
//       delete m_worker;
//       delete m_thread;
//   } // else: left to the process exit - not destroyed, not touched
//
// stopWorker() asks the thread to end (its event loop quits, a loop of its
// own sees isInterruptionRequested()) and waits up to `ms`. It returns true
// once the thread has ended; false means it is still busy, and nothing it
// uses may be destroyed: keep the worker and the thread on the heap so the
// caller can leave them. A worker that may outlive its owner never
// captures the owner (`this`): it hands its result over by a queued call to
// an object that is still there, or to a shared result the owner reads.
inline bool stopWorker(QThread *thread, int ms)
{
    if (!thread)
        return true;
    if (thread->isFinished() || !thread->isRunning())
        return thread->wait(QDeadlineTimer(ms)); // not started, or already done
    thread->requestInterruption();
    thread->quit();
    return thread->wait(QDeadlineTimer(ms));
}

} // namespace UShellNT
