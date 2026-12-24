// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "jobs.h"

#include "command.h"
#include "notices.h"

#include <QLoggingCategory>
#include <QTimer>

#include <algorithm>

Q_LOGGING_CATEGORY(lcJobs, "ushellnt.jobs")

namespace {
Jobs *g_instance = nullptr;
constexpr int kTail = 3;
}

Jobs::Jobs(QObject *parent) : QObject(parent), m_command(new Command(this))
{
    g_instance = this;
    connect(m_command, &Command::output, this, [this](int id, const QString &line) {
        auto it = m_jobs.find(id);
        if (it == m_jobs.end() || line.trimmed().isEmpty())
            return;
        it->tail << line.trimmed();
        while (it->tail.size() > kTail)
            it->tail.removeFirst();
    });
    connect(m_command, &Command::finished, this, [this](int id, int exitCode) {
        if (!m_jobs.contains(id))
            return;
        const Job job = m_jobs.take(id);
        const QString last = job.tail.value(job.tail.size() - 1);
        qCInfo(lcJobs).noquote() << QStringLiteral("#%1").arg(id) << job.title << "ended with" << exitCode;
        emit finished(id, job.title, exitCode, last);
        emit changed();
        Notices *notices = Notices::instance();
        if (!notices)
            return;
        if (job.stopped)
            notices->post(job.title, tr("Stopped"), QStringLiteral("info"));
        else if (exitCode == 0)
            notices->post(job.title, last.isEmpty() ? tr("Done") : last, QStringLiteral("done"));
        else
            notices->post(job.title,
                          last.isEmpty() ? tr("Failed (exit code %1)").arg(exitCode)
                                         : tr("Failed (exit code %1): %2").arg(exitCode).arg(last),
                          QStringLiteral("failed"));
    });
}

Jobs::~Jobs()
{
    if (g_instance == this)
        g_instance = nullptr;
    m_command->disconnect(this); // its runs are ended with it, without notices
}

Jobs *Jobs::instance()
{
    return g_instance;
}

int Jobs::start(const QString &title, const QVariantMap &job, QString *why)
{
    auto refuse = [why](const QString &reason) {
        if (why)
            *why = reason;
        qCWarning(lcJobs).noquote() << "not started:" << reason;
        return 0;
    };
    if (job.contains(QStringLiteral("timer"))) {
        const int seconds = job.value(QStringLiteral("timer")).toInt();
        if (seconds < 1 || seconds > kLongestTimer)
            return refuse(QStringLiteral("a timer takes 1 to %1 seconds").arg(kLongestTimer));
        if (timers() >= kMaxTimers)
            return refuse(QStringLiteral("%1 timers are running already").arg(kMaxTimers));
        return startTimer(title.trimmed().isEmpty() ? tr("Timer") : title.trimmed(), seconds);
    }
    if (m_jobs.size() - timers() >= kMaxRunning)
        return refuse(QStringLiteral("%1 jobs are running already").arg(kMaxRunning));
    const QString program = job.value(QStringLiteral("program")).toString();
    const QString script = job.value(QStringLiteral("script")).toString();
    QVariantMap options;
    if (job.value(QStringLiteral("elevated")).toBool())
        options.insert(QStringLiteral("elevated"), true);
    int id = 0;
    if (!program.isEmpty())
        id = m_command->run(program, job.value(QStringLiteral("arguments")).toStringList(), options);
    else if (!script.isEmpty())
        id = m_command->runScript(script, options);
    else
        return refuse(QStringLiteral("a job needs a program or a script"));
    if (id <= 0)
        return refuse(QStringLiteral("cannot start"));
    const QString name = title.trimmed().isEmpty() ? (program.isEmpty() ? tr("A script") : program) : title.trimmed();
    Job started;
    started.title = name;
    started.since = QDateTime::currentDateTime();
    m_jobs.insert(id, started);
    qCInfo(lcJobs).noquote() << QStringLiteral("#%1").arg(id) << name << "started";
    emit changed();
    return id;
}

int Jobs::timers() const
{
    return int(std::count_if(m_jobs.begin(), m_jobs.end(), [](const Job &j) { return j.timer; }));
}

void Jobs::afterSleep(const QDateTime &now)
{
    for (const Job &job : std::as_const(m_jobs))
        if (job.timer)
            job.timer->start(int(std::clamp<qint64>(now.msecsTo(job.until), 0, qint64(kLongestTimer) * 1000)));
}

int Jobs::startTimer(const QString &title, int seconds)
{
    const int id = m_nextTimer++;
    Job job;
    job.title = title;
    job.since = QDateTime::currentDateTime();
    job.until = job.since.addSecs(seconds);
    job.timer = new QTimer(this);
    job.timer->setSingleShot(true);
    job.timer->setTimerType(Qt::PreciseTimer); // a coarse one may be half a minute off in ten
    connect(job.timer, &QTimer::timeout, this, [this, id] {
        const Job done = m_jobs.take(id);
        done.timer->deleteLater();
        qCInfo(lcJobs).noquote() << QStringLiteral("#%1").arg(id) << "a timer is up";
        emit finished(id, done.title, 0, QString());
        emit changed();
        if (Notices *notices = Notices::instance())
            notices->post(done.title, tr("Time is up"), QStringLiteral("done"));
    });
    job.timer->start(seconds * 1000);
    m_jobs.insert(id, job);
    // Not what it is called: that is the user's own words.
    qCInfo(lcJobs).noquote() << QStringLiteral("#%1").arg(id) << "a timer for" << seconds << "s started";
    emit changed();
    return id;
}

void Jobs::stop(int id)
{
    auto it = m_jobs.find(id);
    if (it == m_jobs.end())
        return;
    if (it->timer) { // the user's own doing: no notice
        delete it->timer;
        m_jobs.erase(it);
        qCInfo(lcJobs).noquote() << QStringLiteral("#%1").arg(id) << "a timer stopped";
        emit changed();
        return;
    }
    it->stopped = true;
    m_command->stop(id);
}

QVariantList Jobs::running() const
{
    QVariantList out;
    for (auto it = m_jobs.begin(); it != m_jobs.end(); ++it) {
        QVariantMap job{{QStringLiteral("id"), it.key()},
                        {QStringLiteral("title"), it->title},
                        {QStringLiteral("since"), it->since}};
        if (it->timer)
            job.insert(QStringLiteral("until"), it->until);
        out << job;
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("id")).toInt() < b.toMap().value(QStringLiteral("id")).toInt();
    });
    return out;
}
