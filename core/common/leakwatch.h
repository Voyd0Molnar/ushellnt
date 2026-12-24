// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <functional>

// What a process holds, once an hour (docs/power.md's USHELLNT_DEBUG=1, next
// to Wakeups): a shell runs for weeks, and a leak shows as a number that
// only goes up. Logged under "ushellnt.leakwatch":
//
//   shell resources: gdi 412 (peak 430) user 220 (peak 236) handles 611 qobjects 9120
//     surfaces: ushellnt.dock@left 2140 objects; ushellnt.menubar@left 880 objects
//
// - the GDI and USER objects of the process (GetGuiResources, now and its
//   peak) and its kernel handles (GetProcessHandleCount) - Windows only;
// - every QObject of the application's object tree (from the
//   application object down; a top-level window has no parent, so it is
//   not in it) and, in the shell, the QML items hanging below them
//   (setBelow);
// - each probe added, a line of its own: the host's counts the objects
//   under each bar (the window and its QML root).
//
// Off (USHELLNT_DEBUG unset) it costs nothing: install() returns null, no
// timer runs. Tests force it and call report() themselves.
class LeakWatch : public QObject
{
    Q_OBJECT

public:
    struct Numbers
    {
        int gdi = -1, gdiPeak = -1;   // -1: not on this system
        int user = -1, userPeak = -1;
        int handles = -1;
        int appObjects = 0;           // under QCoreApplication
        QList<QPair<QString, QString>> probes;
    };

    // The watch for this process when USHELLNT_DEBUG=1 (or `force`), else
    // null. `process` names it in the log ("shell", "provider ushellnt.audio").
    static LeakWatch *install(const QString &process, bool force = false);
    // The one installed, or null.
    static LeakWatch *instance();
    ~LeakWatch() override;

    // A line of its own in each report: `probe` says what it counts
    // ("2140 objects"). Gone with `context`.
    void addProbe(const QString &name, QObject *context, std::function<QString()> probe);

    // What the report would say now (tests).
    Numbers numbers() const;
    // Logs the numbers (every hour by itself).
    void report();

    // Every QObject under `root`, itself included, each once: its QObject
    // children and, once a part that links Qt Quick set it (setBelow), what
    // hangs below an object without being its QObject child.
    static int countObjects(const QObject *root);

    // What lies below `o` that is not among o->children(), appended to
    // `out`. On Qt 6.8.3 (the Windows build and the release) a Repeater's,
    // ListView's or Instantiator's delegates are child items of their
    // parent item but not QObject children of it, and a window's content
    // item and a popup's content are not either: counting QObject children
    // alone misses whatever grows in a list. This library does not link
    // Qt Quick (the provider host shares it), so the host sets the walk
    // (Host's constructor); unset, countObjects counts QObject children only.
    using Below = void (*)(const QObject *o, QList<QObject *> &out);
    static void setBelow(Below below);

private:
    explicit LeakWatch(const QString &process, QObject *parent);

    struct Probe
    {
        QString name;
        QPointer<QObject> context;
        std::function<QString()> probe;
    };

    QString m_process;
    QTimer m_report;
    QList<Probe> m_probes;
};
