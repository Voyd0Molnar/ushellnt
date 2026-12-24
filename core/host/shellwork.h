// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

class InstallJob;
class Jobs;

// The shell's own long work, shown the way an app's progress is: on the
// apps widget's Start button (or, without one, a button of its own that
// shows only while there is work), so a palette job, an unpacking or a
// download is seen without opening anything. Apps' progress comes from
// their ITaskbarList3 calls (windows/1.1); this is the shell's own.
//
// Sources: the host's Jobs (the palette's background jobs: running, no
// "how far"), its InstallJob (unpacking: done of total) and any other
// work that reports itself here (begin / progress / end). work() puts
// them together:
//
//   { busy, count, title, progress: { state, value } | null }
//
// - busy: anything runs; count: how many;
// - title: what runs ("Unpacking <name>", a job's title), the first one
//   that can say how far before the others;
// - progress: "normal" with 0..1 when one can say how far (the furthest
//   from done wins, so the bar never jumps forward because another one
//   finished), else "indeterminate"; null when nothing runs.
//
// One per process, made on first use; the host hands it its Jobs and
// InstallJob (watch) once they exist.
class ShellWork : public QObject
{
    Q_OBJECT

public:
    static ShellWork *instance();

    // The host's: changes of either are passed on as changed().
    void watch(Jobs *jobs, InstallJob *install);

    // Other work of the shell's (a download): its id (> 0). progress()
    // with total 0 or less says it cannot tell how far. end() forgets it.
    int begin(const QString &title);
    void progress(int id, qint64 done, qint64 total);
    void end(int id);

    QVariantMap work() const;

signals:
    void changed();

private:
    explicit ShellWork(QObject *parent = nullptr);

    struct Task
    {
        int id = 0;
        QString title;
        qint64 done = 0;
        qint64 total = 0;
    };
    QPointer<Jobs> m_jobs;
    QPointer<InstallJob> m_install;
    QList<Task> m_tasks;
    int m_next = 1;
};
