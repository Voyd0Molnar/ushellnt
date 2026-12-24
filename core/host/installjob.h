// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "archive.h"

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <memory>

class QThread;

// Unpacking what the user picked (a plugin archive) away from the GUI
// thread: a big archive takes its time, and the bars, the clock and every
// popup would keep still meanwhile. One job at a time (a second one is
// refused with why, not queued: the user sees the first one's row and can
// cancel it). The work runs on a thread of its own and touches nothing of
// the GUI or the QML engine - only files, QProcess and the Archive::Progress
// it is given; what it found comes back to the GUI thread by a queued
// connection, where `done` (registering the plugin) runs.
//
//   start(kind, archive, work, done)   work(progress) on the worker -> a map
//   progress(done, total)               a few times a second while it runs
//   finished(kind, result)              result: what work returned, plus
//                                       "cancelled": true when it was
//   cancel()                            stops between entries; the partial
//                                       folder goes with the work's temp dir
//
// Quitting while a job runs cancels it and waits (a few seconds at most), so
// the half-unpacked folder is removed and tar is not left running.
class InstallJob : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString kind READ kind NOTIFY runningChanged)
    Q_PROPERTY(QString archive READ archiveName NOTIFY runningChanged)
    Q_PROPERTY(qint64 done READ done NOTIFY progress)
    Q_PROPERTY(qint64 total READ total NOTIFY progress)

public:
    // Runs on the worker thread: files and processes only.
    using Work = std::function<QVariantMap(Archive::Progress &progress)>;
    // Runs on the GUI thread with what Work returned.
    using Done = std::function<void(const QVariantMap &result)>;

    explicit InstallJob(QObject *parent = nullptr);
    ~InstallJob() override;

    // The host's (made with it); nullptr without a running shell.
    static InstallJob *instance();

    bool running() const { return m_thread != nullptr; }
    QString kind() const { return m_kind; }
    QString archiveName() const { return m_archive; }
    qint64 done() const { return m_done; }
    qint64 total() const { return m_total; }

    // False with why ("busy": another job runs) when it cannot start.
    bool start(const QString &kind, const QString &archive, Work work, Done done, QString *why = nullptr);
    // Stops the running job between entries (nothing when none runs).
    Q_INVOKABLE void cancel();
    // Cancels and waits up to `waitMs` for the worker (quitting). True when
    // nothing runs any more.
    bool shutdown(int waitMs = 10000);

signals:
    void progress(qint64 done, qint64 total);
    void finished(const QString &kind, const QVariantMap &result);
    void runningChanged();

private:
    void poll();
    void collect(quint64 generation);

    QThread *m_thread = nullptr;
    std::shared_ptr<Archive::Progress> m_progress;
    std::shared_ptr<QVariantMap> m_result;
    Done m_onDone;
    QString m_kind, m_archive;
    qint64 m_done = 0, m_total = 0;
    // Which start() a queued collect() belongs to: one from a worker that
    // shutdown() already took away must not take the next job's thread.
    quint64 m_generation = 0;
    // shutdown() waited once and the worker did not end: not again (the
    // destructor after aboutToQuit would wait the whole time a second time).
    bool m_gaveUp = false;
    QTimer m_poll;
};
