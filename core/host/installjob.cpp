// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "installjob.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QThread>

#include <utility>

Q_LOGGING_CATEGORY(lcInstallJob, "ushellnt.installjob")

namespace {
InstallJob *g_instance = nullptr;
}

InstallJob::InstallJob(QObject *parent)
    : QObject(parent)
{
    if (!g_instance)
        g_instance = this;
    m_poll.setInterval(250);
    connect(&m_poll, &QTimer::timeout, this, &InstallJob::poll);
    // Quitting with a job running: stop it while the event loop still runs,
    // so its temp folder is removed and tar does not outlive the shell.
    if (QCoreApplication *app = QCoreApplication::instance())
        connect(app, &QCoreApplication::aboutToQuit, this, [this] { shutdown(); });
}

InstallJob::~InstallJob()
{
    shutdown();
    if (g_instance == this)
        g_instance = nullptr;
}

InstallJob *InstallJob::instance()
{
    return g_instance;
}

bool InstallJob::start(const QString &kind, const QString &archive, Work work, Done done, QString *why)
{
    if (m_thread) {
        if (why)
            *why = QStringLiteral("busy");
        return false;
    }
    m_progress = std::make_shared<Archive::Progress>();
    m_result = std::make_shared<QVariantMap>();
    m_onDone = std::move(done);
    m_kind = kind;
    m_gaveUp = false;
    m_archive = QFileInfo(archive).fileName();
    m_done = m_total = 0;

    // The worker gets its own references: it may outlive this object's
    // members for the moment between finishing and collect().
    std::shared_ptr<Archive::Progress> shared = m_progress;
    std::shared_ptr<QVariantMap> result = m_result;
    m_thread = QThread::create([work = std::move(work), shared, result] { *result = work(*shared); });
    m_thread->setObjectName(QStringLiteral("ushellnt-install"));
    // finished() is emitted on the worker thread: queued, collect() runs on
    // the GUI thread, where `done` may touch the registry and the QML side.
    // With this start's number: a worker shutdown() already took away may
    // still have its collect() queued when the next job has started.
    const quint64 generation = ++m_generation;
    connect(m_thread, &QThread::finished, this, [this, generation] { collect(generation); }, Qt::QueuedConnection);
    qCInfo(lcInstallJob).noquote() << "started:" << kind << m_archive;
    m_thread->start(QThread::LowPriority);
    m_poll.start();
    emit runningChanged();
    emit progress(0, 0);
    return true;
}

void InstallJob::cancel()
{
    if (m_progress && m_thread) {
        qCInfo(lcInstallJob).noquote() << "cancel asked:" << m_kind << m_archive;
        m_progress->cancel = true;
    }
}

void InstallJob::poll()
{
    if (!m_progress)
        return;
    const qint64 done = m_progress->done.load(), total = m_progress->total.load();
    if (done == m_done && total == m_total)
        return;
    m_done = done;
    m_total = total;
    emit progress(m_done, m_total);
}

void InstallJob::collect(quint64 generation)
{
    if (!m_thread || generation != m_generation)
        return; // shutdown() collected it already (and maybe another job runs)
    QThread *thread = std::exchange(m_thread, nullptr);
    thread->wait(); // finished() came: returns at once
    thread->deleteLater();
    m_poll.stop();
    poll();
    QVariantMap result = m_result ? *m_result : QVariantMap();
    // A cancel that came after the work had done its job (between the
    // worker's end and this queued call) changes nothing: what was
    // installed is installed, and the user is told so.
    if (m_progress && m_progress->cancelled() && !result.value(QStringLiteral("ok")).toBool())
        result.insert(QStringLiteral("cancelled"), true);
    const QString kind = m_kind;
    const Done onDone = std::exchange(m_onDone, Done());
    m_progress.reset();
    m_result.reset();
    qCInfo(lcInstallJob).noquote() << "finished:" << kind << m_archive
                                   << (result.value(QStringLiteral("cancelled")).toBool() ? "cancelled"
                                       : result.value(QStringLiteral("ok")).toBool()     ? "ok"
                                                                                          : "failed");
    emit runningChanged();
    if (onDone)
        onDone(result);
    emit finished(kind, result);
}

bool InstallJob::shutdown(int waitMs)
{
    if (!m_thread)
        return true;
    if (m_gaveUp)
        return m_thread->isFinished();
    cancel();
    // Archive::unpack looks at the flag every half second and kills tar;
    // copying a theme ends between files. Bounded anyway: a worker that does
    // not end is left to the process's exit (never terminated mid-write).
    if (!m_thread->wait(waitMs)) {
        qCWarning(lcInstallJob).noquote() << "the install job did not stop within" << waitMs << "ms";
        m_gaveUp = true;
        return false;
    }
    QThread *thread = std::exchange(m_thread, nullptr);
    delete thread; // finished; its queued collect() finds nothing to do
    m_poll.stop();
    m_onDone = Done();
    m_progress.reset();
    m_result.reset();
    emit runningChanged();
    return true;
}
