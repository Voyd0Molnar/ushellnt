// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QProcess;

// QML type Command of the UShellNT module: runs programs for a plugin and
// hands it their output line by line (ARCHITECTURE.md: "running a program
// and reading its output goes through the core and needs the `processes`
// permission").
//
//   Command {
//       id: cmd
//       onOutput: (id, line) => log.append(line)
//       onFinished: (id, exitCode) => ...
//   }
//   const id = cmd.run("powershell", ["-NoProfile", "-Command", "Get-Service"])
//   cmd.run("sc.exe", ["stop", "Spooler"], { elevated: true })
//
// Output is stdout and stderr together, decoded as UTF-8. `elevated` asks
// the system first: Windows shows the UAC prompt (the program runs hidden
// and its output is collected from a file when it ends); Linux runs it
// through pkexec. Every run is logged (category ushellnt.command), so what
// a panel did can always be read back in guard.log.
//
// The plugin needs "processes" in its manifest (core/host/caller.h): without
// it run() and runScript() return 0 and `refused` says why.
class Command : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int running READ running NOTIFY runningChanged)

public:
    explicit Command(QObject *parent = nullptr);
    ~Command() override;

    // Returns the run's id (> 0), used by the signals; 0 if it cannot start.
    Q_INVOKABLE int run(const QString &program, const QStringList &arguments = {},
                        const QVariantMap &options = {});
    // Runs a script in the platform's shell: Windows PowerShell (passed as
    // -EncodedCommand, so quotes survive; output set to UTF-8, no progress
    // bars), elsewhere sh -c. `started` reports the script itself.
    Q_INVOKABLE int runScript(const QString &script, const QVariantMap &options = {});
    // Ends a run that is still going (not an elevated one: it belongs to
    // another user's process).
    Q_INVOKABLE void stop(int id);
    // The command line as a user would type it, for logs.
    Q_INVOKABLE static QString display(const QString &program, const QStringList &arguments);

    int running() const { return int(m_runs.size()); }

signals:
    void started(int id, const QString &commandLine);
    void output(int id, const QString &line);
    void finished(int id, int exitCode);
    void runningChanged();
    // run() or runScript() was turned away (the plugin's manifest does not
    // ask for "processes"); in words a panel can show.
    void refused(const QString &reason);

private:
    struct Run;
    void emitLines(int id, QByteArray *buffer, bool flush);
    void end(int id, int exitCode);
    int start(const QString &program, const QStringList &arguments, const QVariantMap &options,
              const QString &shown);
    bool startElevated(int id, Run *run, const QString &program, const QStringList &arguments);

    QHash<int, Run *> m_runs;
    int m_lastId = 0;
};
