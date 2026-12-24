// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "watchdog.h"

#include "crashlog.h"
#include "shellstate.h"

#include <QJSEngine>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QTimer>

#include <chrono>
#include <cstdlib>
#include <utility>

#ifdef Q_OS_WIN
#  include <private/qv4engine_p.h>
#  include <private/qv4function_p.h>
#  include <private/qv4stackframe_p.h>
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcWatchdog, "ushellnt.watchdog")

namespace {

qint64 nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool debuggerAttached()
{
#ifdef Q_OS_WIN
    return IsDebuggerPresent();
#else
    return false;
#endif
}

constexpr int kMaxFrames = 16;

// Ends the process at once. Not exit()/_Exit(): on Windows those take the
// loader lock (DLL detach notices), which the frozen GUI thread may hold;
// TerminateProcess takes no lock at all.
[[noreturn]] void hardExit(int code)
{
#ifdef Q_OS_WIN
    TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
    std::_Exit(code);
}

} // namespace

Watchdog::Watchdog(QJSEngine *engine, int limitMs, QObject *parent)
    : QObject(parent), m_engine(engine)
{
    if (limitMs <= 0) {
        bool ok = false;
        const int fromEnv = qEnvironmentVariableIntValue("USHELLNT_WATCHDOG_MS", &ok);
        limitMs = ok && fromEnv > 0 ? fromEnv : kDefaultLimitMs;
    }
    m_limitMs = limitMs;
#ifdef Q_OS_WIN
    // A real handle (GetCurrentThread() means "this thread" to whoever uses
    // it): the watchdog's thread holds this one still to read it.
    HANDLE real = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &real,
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0))
        m_guiThread = real;
#endif
    // Armed once the event loop runs: starting (the bars, every widget's
    // first compile) may take long on a slow machine, and nothing there
    // should be stopped for it.
    QTimer::singleShot(0, this, [this] {
        m_answeredAt = nowMs();
        // Made now, not when it is needed: making a thread takes the loader
        // lock, which a frozen GUI thread may hold.
        m_backstop = std::thread([this] { backstop(); });
        m_thread = std::thread([this] { run(); });
    });
}

Watchdog::~Watchdog()
{
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    {
        std::lock_guard lock(m_endMutex);
        m_endStop = true;
    }
    m_endWake.notify_all();
    if (m_backstop.joinable())
        m_backstop.join();
    if (m_interrupted.exchange(false))
        m_engine->setInterrupted(false);
#ifdef Q_OS_WIN
    if (m_guiThread)
        CloseHandle(static_cast<HANDLE>(m_guiThread));
#endif
}

void Watchdog::noteError(const QUrl &url, const QString &description)
{
    Q_UNUSED(description)
    if (!m_interrupted.load() || !m_errorUrls.isEmpty())
        return;
    // The stopped script has unwound by now: scripts may run again, before
    // the next event; anything later would fail for nothing.
    m_engine->setInterrupted(false);
    m_errorUrls.append(url.isValid() ? url.toString() : QString());
}

void Watchdog::graceFor(int ms)
{
    const qint64 until = nowMs() + qMax(0, ms);
    if (until > m_graceUntil.load())
        m_graceUntil = until;
}

bool Watchdog::inGrace() const
{
    return nowMs() < m_graceUntil.load();
}

// The GUI thread: it got to the tick's event.
void Watchdog::answered()
{
    m_answeredAt = nowMs();
    m_pending = false;
    if (!m_interrupted.exchange(false)) {
        // Frames read for a stall outside any script: nothing to name.
        std::lock_guard lock(m_framesMutex);
        m_frameUrls.clear();
        m_framesRead = false;
        return;
    }
    m_engine->setInterrupted(false); // scripts run again
    QStringList urls;
    bool framesRead = false;
    {
        std::lock_guard lock(m_framesMutex);
        urls = std::exchange(m_frameUrls, {});
        framesRead = std::exchange(m_framesRead, false);
    }
    // Frames read and empty: stuck outside any script. The first error
    // after it then came from an innocent script, run once it was over.
    if (!framesRead)
        urls = m_errorUrls;
    m_errorUrls.clear();
    urls.removeAll(QString());
    qCWarning(lcWatchdog).noquote() << "the shell answers again; the script stopped:"
                                    << (urls.isEmpty() ? QStringLiteral("(not a script, or not known)") : urls.first());
    emit stopped(urls);
}

int Watchdog::readFrames()
{
#ifdef Q_OS_WIN
    // Held still, the GUI thread may own the heap's lock or the loader
    // lock: nothing here allocates or calls into a DLL. Only inline reads:
    // a frame's function, its compilation unit's file name (a QString copy
    // only shares its data). The list is filled after it runs again.
    HANDLE thread = static_cast<HANDLE>(m_guiThread);
    if (!thread || SuspendThread(thread) == DWORD(-1))
        return -1;
    // SuspendThread only asks; the thread has stopped for sure once its
    // registers can be read.
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(thread, &context)) {
        ResumeThread(thread);
        return -1;
    }
    QString files[kMaxFrames];
    int n = 0;
    if (QV4::ExecutionEngine *v4 = m_engine->handle()) {
        for (QV4::CppStackFrame *f = v4->currentStackFrame; f && n < kMaxFrames; f = f->parentFrame()) {
            if (const QV4::Function *function = f->v4Function)
                files[n] = function->sourceFile();
            ++n;
        }
    }
    ResumeThread(thread);
    QStringList urls;
    for (int i = 0; i < n; ++i)
        if (!files[i].isEmpty() && !urls.contains(files[i]))
            urls.append(files[i]);
    std::lock_guard lock(m_framesMutex);
    m_frameUrls = urls;
    m_framesRead = true;
    return n;
#else
    return -1;
#endif
}

// Its own thread: once the watchdog decided to end the shell, ends it
// 10 s later even if the log or the hang report cannot finish (a lock the
// frozen thread holds).
void Watchdog::backstop()
{
    std::unique_lock lock(m_endMutex);
    m_endWake.wait(lock, [this] { return m_endStop || m_ending; });
    if (m_endStop)
        return;
    if (!m_endWake.wait_for(lock, std::chrono::seconds(10), [this] { return m_endStop; }))
        hardExit(ShellState::kExitHung);
}

// The watchdog's own thread.
void Watchdog::run()
{
    const int tick = qMax(50, m_limitMs / 2); // idle: one event every 5 s
    qint64 lastTick = nowMs();
    std::unique_lock lock(m_mutex);
    while (!m_stop) {
        m_wake.wait_for(lock, std::chrono::milliseconds(tick));
        if (m_stop)
            break;
        const qint64 now = nowMs();
        // Far later than asked: the whole computer slept (or this thread
        // was starved); the GUI thread had no chance to answer either.
        if (now - lastTick > tick + qMax(2000, m_limitMs)) {
            m_answeredAt = now;
            lastTick = now;
            continue;
        }
        lastTick = now;
        if (!m_pending.exchange(true)) {
            QMetaObject::invokeMethod(this, &Watchdog::answered, Qt::QueuedConnection);
            continue;
        }
        if (Busy::count().load() > 0 || now < m_graceUntil.load()) {
            m_answeredAt = now; // counted from when it is over
            continue;
        }
        if (debuggerAttached())
            continue;
        const qint64 stuck = now - m_answeredAt.load();
        if (stuck < qint64(m_limitMs))
            m_toldNative = false;
        // Again after each further limit while the shell does not answer:
        // the script it stopped may have been followed by another one
        // before the shell got to the watchdog's event.
        if (stuck >= qint64(m_limitMs)
            && (!m_interrupted.load() || now - m_interruptedAt >= qint64(m_limitMs))) {
            const int frames = readFrames(); // before the script ends: which one it is
            if (frames == 0) {
                // Read, and no script runs: stuck in native code (a call
                // into the system, a deadlock). Interrupting would only
                // stop the next, innocent script; the minute below decides.
                if (!m_toldNative)
                    qCCritical(lcWatchdog).noquote() << "the shell has not answered for" << stuck
                                                     << "ms, outside any script (loading:" << ShellState::activity() << ")";
                m_toldNative = true;
            } else {
                ++m_interruptions;
                m_interruptedAt = now;
                m_interrupted = true;
                // Thread-safe: the running script ends at its next step.
                m_engine->setInterrupted(true);
                // A loop sees it at its next turn. Until it is lifted, every
                // script aborts: lifted after a moment from here, not only
                // once the GUI thread gets to an error or to the event (the
                // innocent scripts in between, the bars repainting, would
                // all fail). Still stuck: interrupted again a limit later.
                m_wake.wait_for(lock, std::chrono::milliseconds(100));
                m_engine->setInterrupted(false);
                qCCritical(lcWatchdog).noquote() << "the shell has not answered for" << stuck << "ms - stopping the running script"
                                                 << "(loading:" << ShellState::activity() << ")";
            }
        }
        if (stuck >= qint64(m_limitMs) * 6) {
            // Ends it even if the log or the report below cannot finish (a
            // lock the frozen thread holds): backstop().
            {
                std::lock_guard endLock(m_endMutex);
                m_ending = true;
            }
            m_endWake.notify_all();
            // The report first: the log's lock is more likely the frozen
            // thread's than the symbol functions' are.
            writeHangReport(m_guiThread, ShellState::activity().toUtf8().constData());
            qCCritical(lcWatchdog).noquote() << "the shell has not answered for" << stuck / 1000
                                             << "s - ending it (the guard starts it again)";
            // With no guard watching, the taskbar back (core/common/
            // guardwatch.h). Not in backstop(): that one must end the
            // process whatever a lock held by the frozen thread does.
            runCrashHook();
            hardExit(ShellState::kExitHung);
        }
    }
}
