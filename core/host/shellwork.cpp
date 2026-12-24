// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "shellwork.h"

#include "installjob.h"
#include "jobs.h"

#include <QCoreApplication>

ShellWork::ShellWork(QObject *parent) : QObject(parent) {}

ShellWork *ShellWork::instance()
{
    // Made on first use, owned by the application (gone with it).
    static QPointer<ShellWork> s;
    if (!s)
        s = new ShellWork(QCoreApplication::instance());
    return s;
}

void ShellWork::watch(Jobs *jobs, InstallJob *install)
{
    if (m_jobs)
        m_jobs->disconnect(this);
    if (m_install)
        m_install->disconnect(this);
    m_jobs = jobs;
    m_install = install;
    if (jobs)
        connect(jobs, &Jobs::changed, this, &ShellWork::changed);
    if (install) {
        connect(install, &InstallJob::runningChanged, this, &ShellWork::changed);
        connect(install, &InstallJob::progress, this, &ShellWork::changed);
    }
    emit changed();
}

int ShellWork::begin(const QString &title)
{
    Task task;
    task.id = m_next++;
    task.title = title;
    m_tasks << task;
    emit changed();
    return task.id;
}

void ShellWork::progress(int id, qint64 done, qint64 total)
{
    for (Task &task : m_tasks) {
        if (task.id != id)
            continue;
        if (task.done == done && task.total == total)
            return;
        task.done = done;
        task.total = total;
        emit changed();
        return;
    }
}

void ShellWork::end(int id)
{
    for (int i = 0; i < m_tasks.size(); ++i) {
        if (m_tasks.at(i).id == id) {
            m_tasks.removeAt(i);
            emit changed();
            return;
        }
    }
}

QVariantMap ShellWork::work() const
{
    struct Part
    {
        QString title;
        double value = -1; // -1: cannot say how far
    };
    QList<Part> parts;
    if (m_install && m_install->running()) {
        const qint64 total = m_install->total();
        parts << Part{tr("Unpacking %1").arg(m_install->archiveName()),
                      total > 0 ? double(m_install->done()) / double(total) : -1.0};
    }
    for (const Task &task : m_tasks)
        parts << Part{task.title, task.total > 0 ? double(task.done) / double(task.total) : -1.0};
    if (m_jobs) {
        for (const QVariant &v : m_jobs->running()) {
            const QVariantMap job = v.toMap();
            if (!job.contains(QStringLiteral("until"))) // a timer is the user's, no work of the shell's
                parts << Part{job.value(QStringLiteral("title")).toString(), -1.0};
        }
    }
    if (parts.isEmpty())
        return {{QStringLiteral("busy"), false},
                {QStringLiteral("count"), 0},
                {QStringLiteral("title"), QString()},
                {QStringLiteral("progress"), QVariant()}};

    // The one that can say how far and is furthest from done leads.
    int lead = -1;
    for (int i = 0; i < parts.size(); ++i) {
        if (parts.at(i).value < 0)
            continue;
        if (lead < 0 || parts.at(i).value < parts.at(lead).value)
            lead = i;
    }
    const Part &shown = parts.at(lead < 0 ? 0 : lead);
    QVariantMap progress{{QStringLiteral("state"), lead < 0 ? QStringLiteral("indeterminate") : QStringLiteral("normal")},
                         {QStringLiteral("value"), lead < 0 ? 0.0 : qBound(0.0, shown.value, 1.0)}};
    QString title = shown.title;
    if (parts.size() > 1)
        title = tr("%1 (and %n more)", nullptr, int(parts.size() - 1)).arg(shown.title);
    return {{QStringLiteral("busy"), true},
            {QStringLiteral("count"), int(parts.size())},
            {QStringLiteral("title"), title},
            {QStringLiteral("progress"), progress}};
}
