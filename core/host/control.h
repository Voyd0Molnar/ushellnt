// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QLocalServer>
#include <QObject>
#include <QStringList>
#include <functional>

class QLocalSocket;

// `ushellnt msg …` (ROADMAP 0.3, "Commands and IPC"): scripts, hotkey tools
// and Stream Decks talk to the running shell. The host listens on a local
// socket (a named pipe on Windows) only the same user can open; a client
// sends one JSON line {"args": [...]} and gets one back {"ok", "output"}.
//
// The name: USHELLNT_CONTROL if set (tests), else
// "ushellnt-control-<user>-<session>" (Windows) or
// $XDG_RUNTIME_DIR/ushellnt-control. On Windows a client talks only to a
// pipe whose server runs as the same user (connectToShell), and the shell
// answers only a client of the same user in the same session, local, not
// sandboxed (peerAllowed) - the pipe's own access list says the same.
//
// Limits: a request is at most kMaxRequest bytes, a client that says
// nothing for kIdleMs is dropped, at most kMaxClients at once.
class Control : public QObject
{
    Q_OBJECT

public:
    using Handler = std::function<QString(const QStringList &args, bool *ok)>;
    Control(Handler handler, QObject *parent = nullptr);
    ~Control() override;
    bool listening() const;

    static constexpr qint64 kMaxRequest = 64 * 1024;
    static constexpr int kIdleMs = 10000;
    static constexpr int kMaxClients = 16;

    static QString serverName();
    // How the server's socket is made: this user only.
    static QLocalServer::SocketOptions socketOptions();
    // `args` as the log may show them: a kiosk code never, long ones cut.
    static QString forLog(const QStringList &args);
    // Server side: may this connected client talk to the shell? (Windows:
    // the same user and session, a local process, not in an app container
    // or below medium integrity; Linux: the same uid.)
    static bool peerAllowed(QLocalSocket &socket, QString *why = nullptr);
    int clients() const { return m_clients; }
    // Connects `socket` to the running shell; false (and why) when none
    // answers, or (Windows) when the pipe's server is another user's.
    static bool connectToShell(QLocalSocket &socket, int ms, QString *why = nullptr);
    // The client side: sends `args`, prints the answer; the exit code is
    // 0 done, 1 the command failed, 2 no shell is running.
    static int send(const QStringList &args);
    // What ask() found.
    enum class Answer { Done, Failed, NotRunning, NoAnswer };
    // The same without printing: the shell's output (or why there is none)
    // in `output`. NoAnswer: connected, but nothing came back within
    // `answerMs` - a shell that hangs (`ushellnt restore-taskbar` then acts
    // on its own, core/host/rescue.h).
    static Answer ask(const QStringList &args, QString *output, int connectMs = 2000, int answerMs = 10000);

private:
    Handler m_handler;
    QLocalServer *m_server = nullptr;
    int m_clients = 0;
};
