// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "command.h"

#include "caller.h"
#include "hermetic.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QProcess>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <QWinEventNotifier>
#  include <windows.h>
#  include <shellapi.h>
#endif

Q_LOGGING_CATEGORY(lcCommand, "ushellnt.command")

struct Command::Run
{
    QProcess *process = nullptr;
    QByteArray buffer;
#ifdef Q_OS_WIN
    HANDLE handle = nullptr; // elevated: the process ShellExecuteEx started
    QWinEventNotifier *notifier = nullptr;
    QString script, outFile;
#endif
};

Command::Command(QObject *parent) : QObject(parent) {}

Command::~Command()
{
    for (auto it = m_runs.begin(); it != m_runs.end(); ++it) {
        Run *r = it.value();
        if (r->process) {
            r->process->disconnect(this);
            r->process->kill();
            r->process->waitForFinished(500);
        }
#ifdef Q_OS_WIN
        if (r->handle)
            CloseHandle(r->handle);
#endif
        delete r;
    }
}

QString Command::display(const QString &program, const QStringList &arguments)
{
    QStringList parts{program};
    for (const QString &a : arguments) {
        if (a.isEmpty() || a.contains(QLatin1Char(' ')) || a.contains(QLatin1Char('"')) || a.contains(QLatin1Char('\'')))
            parts << QLatin1Char('"') + QString(a).replace(QLatin1Char('"'), QLatin1String("\\\"")) + QLatin1Char('"');
        else
            parts << a;
    }
    return parts.join(QLatin1Char(' '));
}

int Command::run(const QString &program, const QStringList &arguments, const QVariantMap &options)
{
    return start(program, arguments, options, display(program, arguments));
}

int Command::runScript(const QString &script, const QVariantMap &options)
{
#ifdef Q_OS_WIN
    // UTF-8 without the byte order mark: [Text.Encoding]::UTF8 carries one,
    // which Windows PowerShell writes before the first line of output.
    const QString full = QStringLiteral("[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); "
                                        "$ProgressPreference = 'SilentlyContinue'; ") + script;
    // -EncodedCommand: base64 of the UTF-16LE text.
    const QByteArray utf16(reinterpret_cast<const char *>(full.utf16()), full.size() * 2);
    return start(QStringLiteral("powershell.exe"),
                 {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"),
                  QStringLiteral("Bypass"), QStringLiteral("-EncodedCommand"), QString::fromLatin1(utf16.toBase64())},
                 options, QStringLiteral("PS> ") + script);
#else
    return start(QStringLiteral("sh"), {QStringLiteral("-c"), script}, options, QStringLiteral("$ ") + script);
#endif
}

int Command::start(const QString &program, const QStringList &arguments, const QVariantMap &options,
                   const QString &shown)
{
    if (program.isEmpty())
        return 0;
    QString why;
    if (!Caller::allow(QStringLiteral("processes"), this, &why)) {
        emit refused(why);
        return 0;
    }
    const int id = ++m_lastId;
    const bool elevated = options.value(QStringLiteral("elevated")).toBool();
    const QString line = shown;
    qCInfo(lcCommand, "#%d %s%s", id, qPrintable(line.left(300)), elevated ? "   (elevated)" : "");

    auto *r = new Run;
    m_runs.insert(id, r);
    emit runningChanged();
    // Signals only after the caller has the id.
    QTimer::singleShot(0, this, [this, id, line] {
        if (m_runs.contains(id))
            emit started(id, line);
    });

#ifdef Q_OS_WIN
    if (elevated) {
        if (!startElevated(id, r, program, arguments)) {
            QTimer::singleShot(0, this, [this, id] {
                emit output(id, tr("not started: the administrator permission was refused"));
                end(id, -1);
            });
        }
        return id;
    }
#endif

    r->process = new QProcess(this);
    r->process->setProcessChannelMode(QProcess::MergedChannels);
    r->process->setStandardInputFile(QProcess::nullDevice());
    connect(r->process, &QProcess::readyRead, this, [this, id, r] {
        r->buffer += r->process->readAll();
        emitLines(id, &r->buffer, false);
    });
    connect(r->process, &QProcess::finished, this, [this, id, r](int code, QProcess::ExitStatus status) {
        r->buffer += r->process->readAll();
        emitLines(id, &r->buffer, true);
        end(id, status == QProcess::CrashExit ? -1 : code);
    });
    connect(r->process, &QProcess::errorOccurred, this, [this, id, r](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        emit output(id, tr("cannot start: %1").arg(r->process->errorString()));
        end(id, -1);
    });
#ifndef Q_OS_WIN
    if (elevated) {
        r->process->start(QStringLiteral("pkexec"), QStringList{program} + arguments);
        return id;
    }
#endif
    r->process->start(program, arguments);
    return id;
}

void Command::stop(int id)
{
    if (Run *r = m_runs.value(id); r && r->process)
        r->process->kill();
}

void Command::emitLines(int id, QByteArray *buffer, bool flush)
{
    qsizetype nl;
    while ((nl = buffer->indexOf('\n')) >= 0) {
        QByteArray line = buffer->left(nl);
        buffer->remove(0, nl + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        emit output(id, QString::fromUtf8(line));
    }
    if (flush && !buffer->isEmpty()) {
        emit output(id, QString::fromUtf8(*buffer));
        buffer->clear();
    }
}

void Command::end(int id, int exitCode)
{
    Run *r = m_runs.take(id);
    if (!r)
        return;
    qCInfo(lcCommand, "#%d exit %d", id, exitCode);
    if (r->process)
        r->process->deleteLater();
#ifdef Q_OS_WIN
    if (r->notifier)
        r->notifier->deleteLater();
    if (r->handle)
        CloseHandle(r->handle);
    if (!r->script.isEmpty())
        QFile::remove(r->script);
    if (!r->outFile.isEmpty())
        QFile::remove(r->outFile);
#endif
    delete r;
    emit runningChanged();
    emit finished(id, exitCode);
}

#ifdef Q_OS_WIN

namespace {
QString psQuote(const QString &s)
{
    return QLatin1Char('\'') + QString(s).replace(QLatin1Char('\''), QLatin1String("''")) + QLatin1Char('\'');
}
} // namespace

// The program runs as administrator in a hidden PowerShell that writes its
// output to a file: an elevated process cannot share our pipes.
bool Command::startElevated(int id, Run *r, const QString &program, const QStringList &arguments)
{
    // A hermetic test run (core/common/hermetic.h): never a UAC prompt or an
    // administrator's process - as if the user said no.
    if (Hermetic::on()) {
        qCInfo(lcCommand, "#%d: not elevated in a hermetic test run", id);
        return false;
    }
    const QString base = QDir::temp().filePath(
        QStringLiteral("ushellnt-cmd-%1-%2").arg(QCoreApplication::applicationPid()).arg(id));
    r->script = base + QStringLiteral(".ps1");
    r->outFile = base + QStringLiteral(".txt");
    QStringList args;
    for (const QString &a : arguments)
        args << psQuote(a);
    const QString text = QStringLiteral(
        "$ErrorActionPreference = 'Continue'\r\n"
        "[Console]::OutputEncoding = [Text.Encoding]::UTF8\r\n"
        "$global:LASTEXITCODE = 0\r\n"
        "& %1 %2 *>&1 | ForEach-Object { \"$_\" } | Out-File -LiteralPath %3 -Encoding utf8\r\n"
        "exit $LASTEXITCODE\r\n").arg(psQuote(program), args.join(QLatin1Char(' ')), psQuote(r->outFile));
    QFile f(r->script);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write("\xEF\xBB\xBF"); // PowerShell 5 reads a BOM-less script as ANSI
    f.write(text.toUtf8());
    f.close();

    const QString params = QStringLiteral("-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden "
                                          "-File \"%1\"").arg(QDir::toNativeSeparators(r->script));
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = L"powershell.exe";
    info.lpParameters = reinterpret_cast<const wchar_t *>(params.utf16());
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        qCInfo(lcCommand, "#%d: elevation refused or failed (%lu)", id, GetLastError());
        return false;
    }
    r->handle = info.hProcess;
    r->notifier = new QWinEventNotifier(r->handle, this);
    connect(r->notifier, &QWinEventNotifier::activated, this, [this, id, r] {
        r->notifier->setEnabled(false);
        DWORD code = DWORD(-1);
        GetExitCodeProcess(r->handle, &code);
        QFile out(r->outFile);
        if (out.open(QIODevice::ReadOnly)) {
            r->buffer = out.readAll();
            if (r->buffer.startsWith("\xEF\xBB\xBF"))
                r->buffer.remove(0, 3);
            emitLines(id, &r->buffer, true);
        }
        end(id, int(code));
    });
    return true;
}

#else

bool Command::startElevated(int, Run *, const QString &, const QStringList &)
{
    return false; // pkexec, see run()
}

#endif
