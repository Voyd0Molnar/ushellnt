// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QTimer>

// What wakes a process up when nothing changes (docs/power.md): with
// USHELLNT_DEBUG=1 the shell and every provider count their timer events
// per source, and the frames each Qt Quick window draws, and once a minute
// log the busiest ("wakeups/min"). Off, it costs nothing: install() returns
// null and no filter is set.
//
// A source is the timer's owner: a QTimer counts under its parent's class
// and object name and its interval ("Host/QTimer 1000ms"), any other object
// under its class (Qt's animation driver is QUnifiedTimer or
// QAnimationTimer: it runs while a QML Timer or an animation does).
class Wakeups : public QObject
{
    Q_OBJECT

public:
    // The counter for this process when USHELLNT_DEBUG=1 (or `force`, for
    // tests), else null. `process` names it in the log ("shell",
    // "provider ushellnt.sysstats").
    static Wakeups *install(const QString &process, bool force = false);
    ~Wakeups() override;

    // Counts since the last report (tests).
    QHash<QString, int> counts() const;
    // Logs the counts and starts again (every minute by itself).
    void report();
    // Starts counting the frames of a window (a QQuickWindow, through its
    // frameSwapped() signal); done by itself when one is shown.
    void watchFrames(QObject *window);

    // The key an event on `receiver` counts under (tests).
    static QString sourceOf(QObject *receiver);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void frame();

private:
    explicit Wakeups(const QString &process, QObject *parent);
    void count(const QString &key);

    QString m_process;
    QTimer m_report;
    mutable QMutex m_lock; // frames may come from the render thread
    QHash<QString, int> m_counts;
    QSet<QObject *> m_windows;
};
