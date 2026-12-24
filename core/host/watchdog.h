// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

class QJSEngine;

// Watches the GUI thread from a thread of its own. Every widget, bar and
// panel runs its JavaScript there, so one endless loop (`while (true)` in a
// plugin's timer) would freeze the whole shell, the taskbar included.
//
// Every tick (half the limit) it posts a small event to the GUI
// thread; while one is unanswered:
// - after `limitMs` (10 s), if a script runs (Windows reads that from
//   the GUI thread's frames; elsewhere it is assumed), the QML engine is
//   interrupted - again after each further `limitMs`: the running
//   script ends, the GUI thread is free again, and stopped() names the
//   files of the script that ran, innermost first (Windows: read from the
//   GUI thread's script frames while it is held still; elsewhere: the file
//   of the first error the engine reports after), so the host turns that
//   plugin's tiles into error tiles before it hangs again a moment later;
// - after six times that (a minute: stuck outside JavaScript, a deadlock)
//   it writes a hang report (crash.txt: the GUI thread's stack) and ends
//   the process with ShellState::kExitHung; the guard counts that as a
//   crash, starts the shell again, and goes to safe mode when it repeats.
// Armed once the event loop runs (not while the shell starts). Never with
// a debugger attached (a breakpoint is not a hang). A gap in its
// own ticks (the computer slept) starts the count again. Answering costs
// the GUI thread one event per tick and nothing else.
class Watchdog : public QObject
{
    Q_OBJECT

public:
    static constexpr int kDefaultLimitMs = 10000;

    // Held around work on the GUI thread that may take long on purpose and
    // runs no script meanwhile (unpacking an archive the user chose): the
    // watchdog waits until it is over, then counts from there. All inline:
    // ushellnt-msg shares that code and has no watchdog (nothing counts).
    struct Busy
    {
        Busy() { ++count(); }
        ~Busy() { --count(); }
        Busy(const Busy &) = delete;
        Busy &operator=(const Busy &) = delete;
        static std::atomic<int> &count()
        {
            static std::atomic<int> held{0};
            return held;
        }
    };

    // `limitMs` 0: kDefaultLimitMs, or USHELLNT_WATCHDOG_MS (tests).
    explicit Watchdog(QJSEngine *engine, int limitMs = 0, QObject *parent = nullptr);
    ~Watchdog() override;

    int limitMs() const { return m_limitMs; }
    // Times the engine was interrupted since start (tests).
    int interruptions() const { return m_interruptions.load(); }

    // Back from sleep, unlocked, the displays lit again (SystemEvents): for
    // `ms` the shell may be slow without being stuck - memory paged back in
    // after hibernation, every bar placed and drawn again, providers
    // restarting. Nothing is interrupted or ended meanwhile; the limit
    // counts from the end of it. A gap the watchdog's own thread slept
    // through is already forgiven in run().
    void graceFor(int ms);
    bool inGrace() const;

    // The engine's warnings (the host forwards QQmlEngine::warnings): the
    // first one after an interruption ends it at once (the script it
    // stopped has unwound; nothing else should fail for it), and its file
    // names the script where the frames could not be read.
    void noteError(const QUrl &url, const QString &description);

signals:
    // In the GUI thread, once it answers again after an interruption.
    // `urls`: the stopped script's files, innermost first; may be empty.
    void stopped(const QStringList &urls);

private:
    void run();
    void answered();
    // The watchdog's thread, the GUI thread held still: its script frames.
    // How many (0: no script runs), or -1 when they cannot be read (not
    // Windows, or the thread could not be held).
    int readFrames();
    void backstop();

    QJSEngine *m_engine;
    int m_limitMs;
    std::atomic<int> m_interruptions{0};
    QStringList m_errorUrls;     // GUI thread only
    std::mutex m_framesMutex;
    QStringList m_frameUrls;     // readFrames(), for answered()
    bool m_framesRead = false;   // ... and whether it could read them
    void *m_guiThread = nullptr; // a Windows HANDLE: frames, hang report

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    std::atomic<qint64> m_answeredAt{0}; // ms, steady clock
    std::atomic<qint64> m_graceUntil{0}; // ms, steady clock: graceFor()
    std::atomic<bool> m_pending{false};
    std::atomic<bool> m_interrupted{false};
    qint64 m_interruptedAt = 0; // the watchdog's thread only
    bool m_toldNative = false;  // ... and this

    // Ending the shell: backstop() makes sure it ends.
    std::thread m_backstop;
    std::mutex m_endMutex;
    std::condition_variable m_endWake;
    bool m_ending = false;
    bool m_endStop = false;
};
