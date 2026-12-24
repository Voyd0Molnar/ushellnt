// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-provider: runs one native provider plugin in its own process, so
// a crash takes down only that provider's services (ARCHITECTURE.md).
//
//   ushellnt-provider --library <file> --manifest <plugin.json>
//                     --address <local:name> --parent <host pid>
//
// The host starts it, restarts it with back-off, and this process ends by
// itself when the host is gone. The host also writes a secret for this
// launch to its standard input (one line of hex, then closed); the plugin
// is started only after the host proved it knows it, and the host trusts
// the services only after this process proved the same
// (ushellnt/providerauth.h, docs/plugin-api.md "Provider authentication").

#include "crashlog.h"
#include "leakwatch.h"
#include "wakeups.h"

#include <ushellnt/provider.h>
#include <ushellnt/providerauth.h>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QFileDevice>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLoggingCategory>
#include <QPluginLoader>
#include <QRemoteObjectHost>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <QWinEventNotifier>
#  include <windows.h>
#else
#  include <cerrno>
#  include <csignal>
#endif

Q_LOGGING_CATEGORY(lcProvider, "ushellnt.provider")

namespace {

bool processAlive(qint64 pid)
{
#ifdef Q_OS_WIN
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
    if (!h)
        return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
#else
    return kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
}

} // namespace

int main(int argc, char *argv[])
{
    installCrashLog();
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("uShellNT provider"));

    QCommandLineParser parser;
    const QCommandLineOption libraryOpt(QStringLiteral("library"), QStringLiteral("Provider library."),
                                        QStringLiteral("file"));
    const QCommandLineOption manifestOpt(QStringLiteral("manifest"), QStringLiteral("Its plugin.json."),
                                         QStringLiteral("file"));
    const QCommandLineOption addressOpt(QStringLiteral("address"),
                                        QStringLiteral("Where to publish, e.g. local:ushellnt-123-x."),
                                        QStringLiteral("url"));
    const QCommandLineOption parentOpt(QStringLiteral("parent"), QStringLiteral("Host process id."),
                                       QStringLiteral("pid"));
    parser.addOptions({libraryOpt, manifestOpt, addressOpt, parentOpt});
    parser.addHelpOption();
    parser.process(app);

    QJsonObject manifest;
    QFile file(parser.value(manifestOpt));
    if (file.open(QIODevice::ReadOnly))
        manifest = QJsonDocument::fromJson(file.readAll()).object();
    const QString id = manifest.value(QStringLiteral("id")).toString(QStringLiteral("?"));
    // USHELLNT_DEBUG=1: what wakes this provider up, once a minute
    // (docs/power.md).
    Wakeups::install(QStringLiteral("provider ") + id);
    LeakWatch::install(QStringLiteral("provider ") + id); // what it holds, hourly

    // The secret first: the host writes it right after starting this
    // process and closes the pipe, so this read does not wait long. Not on
    // the command line or in the environment, where other processes of the
    // user could read it.
    QByteArray secret;
    {
        QFile in;
        if (in.open(stdin, QIODevice::ReadOnly, QFileDevice::DontCloseHandle))
            secret = UShellNT::AuthProof::readSecret(in);
    }
    if (secret.isEmpty()) {
        qCCritical(lcProvider).noquote() << id << "- no secret on standard input: only the shell starts providers";
        return 5;
    }
    // Tests only (tst_providerauth): a provider that does not know the
    // secret, as one started by someone else would be.
    if (qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1")
        && qEnvironmentVariable("USHELLNT_TEST_PROVIDER_AUTH") == QLatin1String("wrong-secret"))
        secret[0] = char(secret.at(0) ^ 0x5a);

    QPluginLoader loader(parser.value(libraryOpt));
    auto *plugin = qobject_cast<UShellNT::ProviderPlugin *>(loader.instance());
    if (!plugin) {
        qCCritical(lcProvider).noquote() << id << "- cannot load" << parser.value(libraryOpt) << ":"
                                         << loader.errorString();
        return 2;
    }

    // The pipe (socket) only this user may open: no other user, no app
    // container or low-integrity process reads or calls the provider.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    QRemoteObjectHost::setLocalServerOptions(QLocalServer::UserAccessOption);
#endif
    QRemoteObjectHost host(QUrl(parser.value(addressOpt)));
    if (host.lastError() != QRemoteObjectNode::NoError) {
        qCCritical(lcProvider).noquote() << id << "- cannot listen on" << parser.value(addressOpt);
        return 3;
    }
    // Only the handshake until the host proved itself; then the plugin
    // publishes its services on the same host.
    UShellNT::ProviderAuth auth(secret);
    const QString address = parser.value(addressOpt);
    if (!auth.listen(&host, [&] {
            if (!plugin->start(&host, manifest)) {
                qCCritical(lcProvider).noquote() << id << "- the provider refused to start";
                app.exit(4);
                return;
            }
            qCInfo(lcProvider).noquote() << id << "- publishing on" << address;
        })) {
        qCCritical(lcProvider).noquote() << id << "- cannot publish the handshake on" << address;
        return 3;
    }

    // End with the host: a provider without its host is useless. On Windows
    // the host's process handle is waited on (no wake-up until it ends; a
    // look every second in each provider cost one wake-up a second each);
    // elsewhere a look every 5 s.
    const qint64 parent = parser.value(parentOpt).toLongLong();
    QTimer parentWatch;
#ifdef Q_OS_WIN
    HANDLE parentHandle = parent > 0 ? OpenProcess(SYNCHRONIZE, FALSE, DWORD(parent)) : nullptr;
    QWinEventNotifier parentEnded;
    if (parentHandle) {
        parentEnded.setHandle(parentHandle);
        QObject::connect(&parentEnded, &QWinEventNotifier::activated, &app, [&] { app.quit(); });
        parentEnded.setEnabled(true);
    } else
#endif
    if (parent > 0) {
        if (!processAlive(parent))
            return 0;
        QObject::connect(&parentWatch, &QTimer::timeout, &app, [&] {
            if (!processAlive(parent))
                app.quit();
        });
        parentWatch.start(5000);
    }
    const int code = app.exec();
#ifdef Q_OS_WIN
    if (parentHandle) {
        parentEnded.setEnabled(false);
        CloseHandle(parentHandle);
    }
#endif
    return code;
}
