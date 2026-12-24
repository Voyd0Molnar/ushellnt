// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "control.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QPointer>
#include <QTextStream>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <sys/socket.h>
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcControl, "ushellnt.control")

namespace {
#ifdef Q_OS_WIN
// The user a process runs as, as a SID copied into `out`.
bool processUser(HANDLE process, QByteArray *out)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token))
        return false;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray buffer(int(size), Qt::Uninitialized);
    const bool ok = size && GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
    CloseHandle(token);
    if (!ok)
        return false;
    PSID sid = reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid;
    *out = QByteArray(reinterpret_cast<const char *>(sid), int(GetLengthSid(sid)));
    return true;
}

// Whether a process runs sandboxed: in an app container, or below medium
// integrity (a browser's content process, a low-integrity helper). The
// pipe's access list keeps them out already; this is the second look. A
// token that cannot be read (an elevated client of this user, looked at
// from an unelevated shell) is not called sandboxed: the access list has
// let it in, so it is this user's.
bool processSandboxed(HANDLE process)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token))
        return false;
    bool sandboxed = false;
    DWORD container = 0;
    DWORD size = 0;
    if (GetTokenInformation(token, TokenIsAppContainer, &container, sizeof container, &size) && container)
        sandboxed = true;
    size = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    QByteArray buffer(int(size), Qt::Uninitialized);
    if (size && GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), size, &size)) {
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL *>(buffer.data())->Label.Sid;
        const DWORD rid = *GetSidSubAuthority(sid, DWORD(*GetSidSubAuthorityCount(sid) - 1));
        if (rid < SECURITY_MANDATORY_MEDIUM_RID)
            sandboxed = true;
    }
    CloseHandle(token);
    return sandboxed;
}
#elif defined(Q_OS_LINUX)
// The uid of the process at the other end of a local socket, or -1.
long long peerUid(qintptr fd)
{
    struct ucred cred = {};
    socklen_t length = sizeof cred;
    if (fd < 0 || getsockopt(int(fd), SOL_SOCKET, SO_PEERCRED, &cred, &length) != 0)
        return -1;
    return cred.uid;
}
#endif
} // namespace

QString Control::serverName()
{
    const QString forced = qEnvironmentVariable("USHELLNT_CONTROL");
    if (!forced.isEmpty())
        return forced;
#ifdef Q_OS_WIN
    // Named pipes are one namespace for the whole machine: the session in
    // the name keeps two sign-ins of one user (a second Remote Desktop
    // session) apart. Whose pipe it is, is checked on connecting
    // (connectToShell), as another user could make a pipe of this name first.
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return QStringLiteral("ushellnt-control-%1-%2").arg(qEnvironmentVariable("USERNAME")).arg(session);
#else
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return runtime.isEmpty() ? QStringLiteral("ushellnt-control-") + qEnvironmentVariable("USER")
                             : QDir(runtime).absoluteFilePath(QStringLiteral("ushellnt-control"));
#endif
}

QLocalServer::SocketOptions Control::socketOptions()
{
    // Windows: an access list with this user alone (no other user, no app
    // container, nothing below medium integrity); elsewhere a socket file
    // only this user may open.
    return QLocalServer::UserAccessOption;
}

QString Control::forLog(const QStringList &args)
{
    QStringList shown = args;
    // kiosk on <code> <app>... and kiosk off <code>: the code is a secret,
    // and the log goes into problem reports.
    if (shown.value(0) == QLatin1String("kiosk")
        && (shown.value(1) == QLatin1String("on") || shown.value(1) == QLatin1String("off")) && shown.size() > 2)
        shown[2] = QStringLiteral("<code>");
    QString line = shown.join(QLatin1Char(' '));
    if (line.size() > 300)
        line = line.left(300) + QStringLiteral("...");
    return line;
}

bool Control::peerAllowed(QLocalSocket &socket, QString *why)
{
    auto refuse = [why](const QString &what) {
        if (why)
            *why = what;
        return false;
    };
#ifdef Q_OS_WIN
    const HANDLE pipe = reinterpret_cast<HANDLE>(socket.socketDescriptor());
    // A client on another computer (a pipe can be opened over the network):
    // GetNamedPipeClientComputerName answers only for those.
    wchar_t computer[256] = {};
    if (GetNamedPipeClientComputerNameW(pipe, computer, ULONG(sizeof computer)))
        return refuse(QStringLiteral("a client on another computer"));
    ULONG pid = 0;
    if (!GetNamedPipeClientProcessId(pipe, &pid) || !pid)
        return refuse(QStringLiteral("a client whose process is not known"));
    // The session needs no handle: another sign-in of this user (a second
    // Remote Desktop session) gets no answer from this shell.
    DWORD theirSession = 0;
    DWORD ourSession = 0;
    const bool sameSession = ProcessIdToSessionId(pid, &theirSession)
                             && ProcessIdToSessionId(GetCurrentProcessId(), &ourSession) && theirSession == ourSession;
    // The user and the sandbox: only when the client's process and token
    // can be read (an elevated client's may not be, from an unelevated
    // shell - the pipe's access list, this user alone, let it in already).
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    QByteArray theirs;
    QByteArray ours;
    const bool sameUser = !process || !processUser(process, &theirs) || !processUser(GetCurrentProcess(), &ours)
                          || EqualSid(theirs.data(), ours.data());
    const bool sandboxed = process && processSandboxed(process);
    if (process)
        CloseHandle(process);
    if (!sameUser)
        return refuse(QStringLiteral("a process of another user (%1)").arg(pid));
    if (!sameSession)
        return refuse(QStringLiteral("a process in another session (%1)").arg(pid));
    if (sandboxed)
        return refuse(QStringLiteral("a sandboxed process (%1)").arg(pid));
    return true;
#elif defined(Q_OS_LINUX)
    const long long uid = peerUid(socket.socketDescriptor());
    if (uid != (long long)getuid())
        return refuse(QStringLiteral("a process of another user (uid %1)").arg(uid));
    return true;
#else
    Q_UNUSED(socket);
    Q_UNUSED(refuse);
    return true;
#endif
}

Control::Control(Handler handler, QObject *parent) : QObject(parent), m_handler(std::move(handler))
{
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(socketOptions()); // this user only
    m_server->setMaxPendingConnections(kMaxClients);
    const QString name = serverName();
    if (!m_server->listen(name)) {
        // A socket left behind by a shell that crashed (Unix): take it over -
        // but never one a running shell answers on (a second shell, a test
        // next to the user's own).
        QLocalSocket probe;
        QString held;
        if (connectToShell(probe, 500, &held)) {
            qCWarning(lcControl).noquote() << "another shell listens on" << name << "- no control socket here";
            return;
        }
        if (held.contains(QLatin1String("another user"))) {
            // Someone else made a socket of this name first: clients send
            // nothing to it (connectToShell checks whose it is), but this
            // shell cannot be reached - say so.
            qCWarning(lcControl).noquote() << held << "- `ushellnt msg` cannot reach this shell";
            return;
        }
        QLocalServer::removeServer(name);
        if (!m_server->listen(name)) {
            qCWarning(lcControl).noquote() << "cannot listen on" << name << "-" << m_server->errorString();
            return;
        }
    }
    qCInfo(lcControl).noquote() << "listening on" << m_server->fullServerName();
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            if (m_clients >= kMaxClients) {
                qCWarning(lcControl) << "more than" << kMaxClients << "clients at once - one dropped";
                socket->abort();
                socket->deleteLater();
                continue;
            }
            QString why;
            if (!peerAllowed(*socket, &why)) {
                qCWarning(lcControl).noquote() << "refused:" << why;
                socket->abort();
                socket->deleteLater();
                continue;
            }
            ++m_clients;
            connect(socket, &QObject::destroyed, this, [this] { --m_clients; });
            // Never more than one request held: past kMaxRequest the socket
            // stops reading and the client is dropped below.
            socket->setReadBufferSize(kMaxRequest + 1);
            // A client that says nothing is dropped.
            QTimer::singleShot(kIdleMs, socket, [socket] {
                if (!socket->property("ushellntAnswered").toBool()) {
                    qCWarning(lcControl) << "a client said nothing for" << kIdleMs << "ms - dropped";
                    socket->abort();
                    socket->deleteLater();
                }
            });
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                if (socket->property("ushellntAnswered").toBool())
                    return; // one request per connection
                if (!socket->canReadLine()) {
                    if (socket->bytesAvailable() > kMaxRequest) {
                        qCWarning(lcControl) << "a request longer than" << kMaxRequest << "bytes - not read";
                        socket->abort();
                        socket->deleteLater();
                    }
                    return;
                }
                socket->setProperty("ushellntAnswered", true);
                const QByteArray line = socket->readLine(kMaxRequest + 1);
                QJsonParseError error;
                const QJsonDocument doc = QJsonDocument::fromJson(line, &error);
                const QJsonValue list = doc.object().value(QStringLiteral("args"));
                bool readable = error.error == QJsonParseError::NoError && list.isArray();
                QStringList args;
                for (const QJsonValue &v : list.toArray()) {
                    if (!v.isString())
                        readable = false;
                    args << v.toString();
                }
                bool ok = false;
                QString output;
                if (!readable) {
                    output = QStringLiteral("not a request: one JSON line {\"args\": [\"...\"]}");
                } else {
                    // The handler may take a while (a reload): the client
                    // may be gone when it is done.
                    QPointer<QLocalSocket> alive(socket);
                    output = m_handler(args, &ok);
                    if (!alive)
                        return;
                }
                qCInfo(lcControl).noquote() << "msg" << forLog(args) << "-" << (ok ? "done" : "failed");
                socket->write(QJsonDocument(QJsonObject{{QStringLiteral("ok"), ok}, {QStringLiteral("output"), output}})
                                  .toJson(QJsonDocument::Compact) + '\n');
                socket->flush();
                socket->disconnectFromServer();
            });
        }
    });
}

Control::~Control() = default;

bool Control::listening() const
{
    return m_server && m_server->isListening();
}

bool Control::connectToShell(QLocalSocket &socket, int ms, QString *why)
{
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(ms)) {
        if (why)
            *why = QStringLiteral("µShellNT is not running (%1)").arg(serverName());
        return false;
    }
#ifdef Q_OS_WIN
    // The pipe's server must run as this user: a pipe of this name made
    // first by someone else would read what is sent (a kiosk code too).
    ULONG pid = 0;
    QByteArray theirs, ours;
    HANDLE process = nullptr;
    const bool known = GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &pid)
                       && (process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) != nullptr;
    const bool same = known && processUser(process, &theirs) && processUser(GetCurrentProcess(), &ours)
                      && EqualSid(theirs.data(), ours.data());
    if (process)
        CloseHandle(process);
    if (!same) {
        socket.abort();
        if (why)
            *why = QStringLiteral("%1 is held by a process of another user - not used").arg(serverName());
        return false;
    }
#elif defined(Q_OS_LINUX)
    // The same on Linux: a socket of this name (in /tmp without
    // XDG_RUNTIME_DIR) may be someone else's.
    if (peerUid(socket.socketDescriptor()) != (long long)getuid()) {
        socket.abort();
        if (why)
            *why = QStringLiteral("%1 is held by a process of another user - not used").arg(serverName());
        return false;
    }
#endif
    return true;
}

Control::Answer Control::ask(const QStringList &args, QString *output, int connectMs, int answerMs)
{
    QLocalSocket socket;
    QString why;
    if (!connectToShell(socket, connectMs, &why)) {
        *output = why;
        return Answer::NotRunning;
    }
    QJsonArray list;
    for (const QString &a : args)
        list.append(a);
    socket.write(QJsonDocument(QJsonObject{{QStringLiteral("args"), list}}).toJson(QJsonDocument::Compact) + '\n');
    socket.flush();
    QByteArray line;
    while (!line.endsWith('\n') && (socket.bytesAvailable() > 0 || socket.waitForReadyRead(answerMs)))
        line += socket.readAll();
    const QJsonObject reply = QJsonDocument::fromJson(line).object();
    if (reply.isEmpty()) {
        *output = QStringLiteral("no answer from µShellNT");
        return Answer::NoAnswer;
    }
    *output = reply.value(QStringLiteral("output")).toString();
    return reply.value(QStringLiteral("ok")).toBool() ? Answer::Done : Answer::Failed;
}

int Control::send(const QStringList &args)
{
    QTextStream out(stdout);
    QTextStream err(stderr);
    QString output;
    const Answer answer = ask(args, &output);
    const bool ok = answer == Answer::Done;
    if (!output.isEmpty())
        (ok ? out : err) << output << (output.endsWith(QLatin1Char('\n')) ? "" : "\n");
    switch (answer) {
    case Answer::Done:
        return 0;
    case Answer::NotRunning:
        return 2;
    case Answer::Failed:
    case Answer::NoAnswer:
        return 1;
    }
    return 1;
}
