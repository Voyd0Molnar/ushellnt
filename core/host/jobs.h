// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class Command;
class QTimer;

// Background jobs (ROADMAP 0.5, the command palette): a program or a
// script started from the palette - by a command plugin or the shell's own
// commands - that runs on while the user does something else, and says how
// it went in one of the shell's own notifications (Notices) when it ends:
// "done" with its last line of output, or "failed" with its exit code and
// last line. Runs go through Command, so each is logged like a panel's.
//
// A job is { program, arguments } or { script } (PowerShell on Windows,
// sh elsewhere), plus { elevated } to ask the system first (UAC, pkexec).
// At most kMaxRunning at once; jobs still running when the shell quits are
// ended with it.
//
// Or { timer: <seconds> }: a timer, which runs nothing and only tells the
// user when the time is up. It is listed and stopped like a job, counts
// apart (kMaxTimers) and is no work of the shell's (ShellWork).
class Jobs : public QObject
{
    Q_OBJECT

public:
    explicit Jobs(QObject *parent = nullptr);
    ~Jobs() override;
    static Jobs *instance();

    static constexpr int kMaxRunning = 8;
    static constexpr int kMaxTimers = 8;
    static constexpr int kLongestTimer = 24 * 60 * 60; // seconds

    // The job's id (> 0), or 0 when it cannot start (*why says why).
    int start(const QString &title, const QVariantMap &job, QString *why = nullptr);
    void stop(int id);
    // The computer slept: a timer ends at the hour it was set for, whatever
    // the system's own clocks counted meanwhile. Called by the host.
    void afterSleep(const QDateTime &now = QDateTime::currentDateTime());
    // The jobs running now: { id, title, since }, a timer with { until } too.
    QVariantList running() const;

signals:
    void changed();
    // A job ended: its result as the notice says it.
    void finished(int id, const QString &title, int exitCode, const QString &lastLine);

private:
    struct Job
    {
        QString title;
        QDateTime since;
        QStringList tail; // the last lines of output
        bool stopped = false;
        QTimer *timer = nullptr; // a timer: nothing else runs
        QDateTime until;
    };
    int startTimer(const QString &title, int seconds);
    int timers() const;
    Command *m_command = nullptr;
    QHash<int, Job> m_jobs;
    int m_nextTimer = 1000000; // apart from Command's own ids
};
