// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// komorebi: `komorebic state` (JSON: monitors, each with its workspaces,
// "focused" indices) read every second while komorebi answers, and
// komorebic's commands - focus-monitor-workspace, move-to-monitor-workspace,
// ensure-workspaces, workspace-name. A workspace's id is "monitor:index".
// USHELLNT_KOMOREBIC names another komorebic (tests).

#include "backend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

namespace {

QString komorebic()
{
    const QString fake = qEnvironmentVariable("USHELLNT_KOMOREBIC");
    return fake.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("komorebic")) : fake;
}

// The lists in komorebi's state are {"elements": [...], "focused": n}.
QJsonArray elements(const QJsonValue &ring)
{
    return ring.isArray() ? ring.toArray() : ring.toObject().value(QStringLiteral("elements")).toArray();
}

int windowsIn(const QJsonObject &ws)
{
    int n = 0;
    for (const QJsonValue &c : elements(ws.value(QStringLiteral("containers"))))
        n += int(elements(c.toObject().value(QStringLiteral("windows"))).size());
    n += int(elements(ws.value(QStringLiteral("floating_windows"))).size());
    const QJsonObject monocle = ws.value(QStringLiteral("monocle_container")).toObject();
    n += int(elements(monocle.value(QStringLiteral("windows"))).size());
    if (ws.value(QStringLiteral("maximized_window")).isObject())
        ++n;
    return n;
}

class Komorebi : public Backend
{
public:
    Komorebi(const QString &program, QObject *parent) : Backend(parent), m_program(program)
    {
        m_timer.setInterval(1000);
        // A komorebic process a second: none while locked (a test's fake
        // komorebic is asked anyway, whatever desktop the test runs on).
        connect(&m_timer, &QTimer::timeout, this, [this] {
            if (sessionShown() || qEnvironmentVariableIsSet("USHELLNT_KOMOREBIC"))
                poll();
        });
        m_timer.start();
        poll();
    }
    QString name() const override { return QStringLiteral("komorebi"); }
    QStringList features() const override
    {
        return {QStringLiteral("create"), QStringLiteral("moveWindow"), QStringLiteral("rename")};
    }
    void switchTo(const QString &id) override { run({QStringLiteral("focus-monitor-workspace"), id.section(':', 0, 0), id.section(':', 1)}); }
    void moveActiveWindow(const QString &id) override
    {
        run({QStringLiteral("move-to-monitor-workspace"), id.section(':', 0, 0), id.section(':', 1)});
    }
    void rename(const QString &id, const QString &name) override
    {
        run({QStringLiteral("workspace-name"), id.section(':', 0, 0), id.section(':', 1), name.simplified()});
    }
    void create() override
    {
        // On the focused monitor: one more, then show it.
        int count = 0;
        QString monitor = QStringLiteral("0");
        for (const QVariant &v : rows()) {
            const QVariantMap r = v.toMap();
            if (r.value(QStringLiteral("focused")).toBool())
                monitor = r.value(QStringLiteral("id")).toString().section(':', 0, 0);
        }
        for (const QVariant &v : rows())
            if (v.toMap().value(QStringLiteral("id")).toString().section(':', 0, 0) == monitor)
                ++count;
        run({QStringLiteral("ensure-workspaces"), monitor, QString::number(count + 1)});
        run({QStringLiteral("focus-monitor-workspace"), monitor, QString::number(count)});
    }

private:
    void run(const QStringList &args)
    {
        // In order: each waits for the one before.
        m_queue << args;
        if (m_queue.size() == 1)
            next();
    }
    void next()
    {
        if (m_queue.isEmpty())
            return;
        auto *p = new QProcess(this);
        connect(p, &QProcess::finished, this, [this, p] {
            p->deleteLater();
            m_queue.removeFirst();
            next();
            poll();
        });
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                p->deleteLater();
                m_queue.removeFirst();
                next();
            }
        });
        p->start(m_program, m_queue.first());
    }

    void poll()
    {
        if (m_reading)
            return;
        m_reading = new QProcess(this);
        QPointer<QProcess> p = m_reading;
        connect(p, &QProcess::finished, this, [this, p](int code) {
            const QByteArray out = p->readAllStandardOutput();
            p->deleteLater();
            const QJsonDocument doc = QJsonDocument::fromJson(out);
            if (code != 0 || !doc.isObject()) {
                if (++m_failures >= 2)
                    emit gone();
                return;
            }
            m_failures = 0;
            build(doc.object());
        });
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                p->deleteLater();
                emit gone();
            }
        });
        p->start(m_program, {QStringLiteral("state")});
    }

    void build(const QJsonObject &state)
    {
        const QJsonObject monitorsRing = state.value(QStringLiteral("monitors")).toObject();
        const int focusedMonitor = monitorsRing.value(QStringLiteral("focused")).toInt();
        const QJsonArray monitors = elements(monitorsRing);
        QVariantList rows;
        for (int m = 0; m < monitors.size(); ++m) {
            const QJsonObject monitor = monitors[m].toObject();
            QString screen = monitor.value(QStringLiteral("name")).toString();
            if (screen.startsWith(QLatin1String("DISPLAY")))
                screen.prepend(QLatin1String("\\\\.\\"));
            const QJsonObject wsRing = monitor.value(QStringLiteral("workspaces")).toObject();
            const int shownIndex = wsRing.value(QStringLiteral("focused")).toInt();
            const QJsonArray workspaces = elements(wsRing);
            for (int w = 0; w < workspaces.size(); ++w) {
                const QJsonObject ws = workspaces[w].toObject();
                rows << workspaceRow(QStringLiteral("%1:%2").arg(m).arg(w), ws.value(QStringLiteral("name")).toString(), w + 1, screen,
                                     w == shownIndex, w == shownIndex && m == focusedMonitor, windowsIn(ws));
            }
        }
        setRows(rows);
    }

    QString m_program;
    QTimer m_timer;
    QPointer<QProcess> m_reading;
    int m_failures = 0;
    QList<QStringList> m_queue;
};

} // namespace

Backend *makeKomorebi(QObject *parent)
{
    const QString program = komorebic();
    return program.isEmpty() ? nullptr : new Komorebi(program, parent);
}
