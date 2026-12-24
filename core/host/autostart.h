// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QString>

#include <functional>

// "Start µShellNT when you sign in": only ever on the user's word (the
// welcome's Start page), never on its own.
//
// - From the Store's package: the manifest's startup task
//   (windows.startupTask "uShellNTAtSignIn", Enabled="false"), through
//   Windows.ApplicationModel.StartupTask on a worker thread (C++/WinRT's
//   get() must not block the UI thread). Its states as Windows names them;
//   once the user turned it off in Settings - Apps - Startup (or Task
//   Manager), only they can turn it on again there: the API cannot.
// - Not packaged (the GitHub edition, a build of one's own): a value
//   "uShellNT" under HKCU's ...\CurrentVersion\Run starting ushellnt-guard
//   with the host's own arguments; Task Manager's switch
//   (StartupApproved\Run) is read as disabled-by-user. The GitHub edition
//   is a folder that may be moved or unpacked again elsewhere: a value
//   whose program is gone (the folder moved) is pointed at this copy when
//   the shell starts - the user asked for it to start, and it could not -
//   and one that starts another copy that still exists is left alone and
//   told (elsewhere(), `msg autostart`); "autostart on" moves it here.
// - Elsewhere: unavailable (the desktop session starts programs).
//
// USHELLNT_AUTOSTART_FAKE=<state> stands in for all of it in tests: request()
// turns disabled into enabled, disable() enabled into disabled; the user's
// and the policy's states stay as they are. Nothing is written then.
class Autostart : public QObject
{
    Q_OBJECT
    // enabled, disabled, disabled-by-user, disabled-by-policy,
    // enabled-by-policy, unavailable, or "" until known.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // How it is done: "task" (the package's startup task), "run" (the Run
    // key), "fake" or "".
    Q_PROPERTY(QString way READ way CONSTANT)
    // The last failure in words ("" if none).
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    static Autostart *instance();

    QString state() const { return m_state; }
    bool busy() const { return m_busy; }
    QString way() const;
    QString error() const { return m_error; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void request();
    Q_INVOKABLE void disable();

    // The command line the Run key would get (tests, `msg`).
    static QString runCommand();

    // The Run value against this copy's command: it starts this copy, a
    // program that is gone (the folder moved or was deleted), or another
    // copy that still exists. Paths compare as Windows does (case, "/").
    enum class RunEntry { Ours, Moved, Elsewhere };
    static RunEntry runEntry(const QString &stored, const QString &ours,
                             const std::function<bool(const QString &)> &exists);
    // The program a command line starts: the quoted first part, or up to
    // the first space.
    static QString programOf(const QString &command);
    // The program the Run value starts when it is another copy's ("").
    QString elsewhere() const { return m_elsewhere; }

signals:
    void changed();

private:
    explicit Autostart(QObject *parent = nullptr);
    enum class Op { Read, Enable, Disable };
    void start(Op op);
    void finish(const QString &state, const QString &error, const QString &elsewhere = QString());

    QString m_state;
    QString m_error;
    QString m_elsewhere;
    bool m_busy = false;
    // Asked while busy: done after the running one (a click during the
    // panel's own read is not lost). An enable or disable outranks a read.
    bool m_queued = false;
    Op m_next = Op::Read;
};
