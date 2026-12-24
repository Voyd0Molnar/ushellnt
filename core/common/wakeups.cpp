// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "wakeups.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLoggingCategory>
#include <QMutexLocker>
#include <QTimerEvent>

#include <algorithm>

Q_LOGGING_CATEGORY(lcWakeups, "ushellnt.wakeups")

namespace {
constexpr int kReportMs = 60 * 1000;
constexpr int kTop = 15;
} // namespace

Wakeups *Wakeups::install(const QString &process, bool force)
{
    if (!force && qEnvironmentVariableIntValue("USHELLNT_DEBUG") != 1)
        return nullptr;
    QCoreApplication *app = QCoreApplication::instance();
    if (!app)
        return nullptr;
    auto *w = new Wakeups(process, app);
    app->installEventFilter(w);
    return w;
}

Wakeups::Wakeups(const QString &process, QObject *parent) : QObject(parent), m_process(process)
{
    m_report.setInterval(kReportMs);
    connect(&m_report, &QTimer::timeout, this, &Wakeups::report);
    m_report.start();
}

Wakeups::~Wakeups()
{
    if (QCoreApplication *app = QCoreApplication::instance())
        app->removeEventFilter(this);
}

QString Wakeups::sourceOf(QObject *receiver)
{
    if (!receiver)
        return QStringLiteral("?");
    if (auto *timer = qobject_cast<QTimer *>(receiver)) {
        QObject *owner = timer->parent();
        QString where = owner ? QString::fromLatin1(owner->metaObject()->className()) : QStringLiteral("-");
        if (owner && !owner->objectName().isEmpty())
            where += QLatin1Char('(') + owner->objectName() + QLatin1Char(')');
        if (!timer->objectName().isEmpty())
            where += QLatin1Char('.') + timer->objectName();
        return QStringLiteral("%1/QTimer %2ms").arg(where).arg(timer->interval());
    }
    QString key = QString::fromLatin1(receiver->metaObject()->className());
    if (!receiver->objectName().isEmpty())
        key += QLatin1Char('(') + receiver->objectName() + QLatin1Char(')');
    return key;
}

bool Wakeups::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Timer:
        if (watched != &m_report)
            count(sourceOf(watched));
        break;
    case QEvent::Show:
    case QEvent::Expose:
        if (watched->inherits("QQuickWindow"))
            watchFrames(watched);
        break;
    default:
        break;
    }
    return false;
}

void Wakeups::watchFrames(QObject *window)
{
    if (!window || m_windows.contains(window))
        return;
    m_windows.insert(window);
    connect(window, &QObject::destroyed, this, [this, window] { m_windows.remove(window); });
    // A string connection: this library does not link Qt Quick. Direct,
    // since the threaded render loop emits it from its own thread.
    connect(window, SIGNAL(frameSwapped()), this, SLOT(frame()), Qt::DirectConnection);
}

void Wakeups::frame()
{
    QObject *window = sender();
    count(QStringLiteral("frames %1").arg(window ? sourceOf(window) : QStringLiteral("?")));
}

void Wakeups::count(const QString &key)
{
    QMutexLocker locker(&m_lock);
    ++m_counts[key];
}

QHash<QString, int> Wakeups::counts() const
{
    QMutexLocker locker(&m_lock);
    return m_counts;
}

void Wakeups::report()
{
    QHash<QString, int> counts;
    {
        QMutexLocker locker(&m_lock);
        counts.swap(m_counts);
    }
    QList<QPair<int, QString>> sorted;
    int total = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        sorted.append({it.value(), it.key()});
        total += it.value();
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    qCDebug(lcWakeups).noquote() << m_process << "wakeups/min:" << total;
    for (int i = 0; i < sorted.size() && i < kTop; ++i)
        qCDebug(lcWakeups).noquote() << "  " << sorted[i].first << sorted[i].second;
}
