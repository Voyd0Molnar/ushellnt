// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "archive.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace Archive {

namespace {

bool fail(QString *error, const QString &archive, const QString &why)
{
    if (error)
        *error = QStringLiteral("could not unpack %1: %2").arg(QFileInfo(archive).fileName(), why);
    return false;
}

// The size of the files under `dir` so far (links not followed), and
// their number in `files`.
qint64 sizeOf(const QString &dir, qint64 *files = nullptr)
{
    qint64 total = 0, count = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++count;
        if (!it.fileInfo().isSymLink())
            total += it.fileInfo().size();
    }
    if (files)
        *files = count;
    return total;
}

void stop(QProcess &p)
{
    p.kill();
    p.waitForFinished(5000);
}

// Runs `tar <args>` and collects what it prints, in half-second steps so a
// cancel is seen while a big archive is listed (the output goes to a pipe
// tar may fill: read as it comes). "" in `why` when it worked.
QByteArray runTar(const QString &tar, const QStringList &args, const Limits &limits, Progress *progress,
                  QString *why, bool *cancelledOut)
{
    QProcess list;
    list.start(tar, args);
    QByteArray out;
    QElapsedTimer clock;
    clock.start();
    bool done = false;
    while (!done) {
        done = list.waitForFinished(500) || list.state() == QProcess::NotRunning;
        out += list.readAllStandardOutput();
        if (done)
            break;
        if (progress && progress->cancelled()) {
            stop(list);
            *cancelledOut = true;
            return {};
        }
        if (clock.elapsed() > limits.timeoutMs) {
            stop(list);
            *why = QStringLiteral("it took longer than %1 s to list").arg(limits.timeoutMs / 1000);
            return {};
        }
    }
    out += list.readAllStandardOutput();
    if (list.exitStatus() != QProcess::NormalExit || list.exitCode() != 0) {
        *why = QString::fromLocal8Bit(list.readAllStandardError()).trimmed();
        if (why->isEmpty())
            *why = QStringLiteral("tar could not read it");
    }
    return out;
}

#ifdef Q_OS_WIN
// A path Windows' wide calls take beyond MAX_PATH (deeply nested archives).
std::wstring longPath(const QString &path)
{
    QString p = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    if (p.startsWith(QLatin1String("\\\\?\\")))
        return p.toStdWString();
    if (p.startsWith(QLatin1String("\\\\")))
        p = QStringLiteral("\\\\?\\UNC\\") + p.mid(2);
    else
        p = QStringLiteral("\\\\?\\") + p;
    return p.toStdWString();
}

// Removes the entry `p` (a long path) without following it: a reparse point
// (symbolic link, junction, mount point) goes as the link it is.
bool removeEntry(const std::wstring &p, DWORD attributes)
{
    if (attributes & FILE_ATTRIBUTE_READONLY)
        SetFileAttributesW(p.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        // A link to a folder is removed as a folder (its own, empty entry),
        // a link to a file as a file: neither touches the target.
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(p.c_str()) : DeleteFileW(p.c_str());
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
        return DeleteFileW(p.c_str());
    bool ok = true;
    WIN32_FIND_DATAW data;
    const std::wstring pattern = p + L"\\*";
    HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..")
                continue;
            // The attributes the listing gives are the entry's own (a
            // reparse point is reported as one, not as its target).
            ok = removeEntry(p + L"\\" + name, data.dwFileAttributes) && ok;
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    return RemoveDirectoryW(p.c_str()) && ok;
}
#else
bool removeEntry(const QString &p)
{
    const QFileInfo fi(p);
    // lstat: a link (to a folder or a file, dangling or not) is removed as
    // the link; only a real folder is walked into.
    if (fi.isSymLink() || !fi.isDir())
        return QFile::remove(p);
    bool ok = true;
    for (const QString &name : QDir(p).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        ok = removeEntry(p + QLatin1Char('/') + name) && ok;
    return QDir().rmdir(p) && ok;
}
#endif

} // namespace

QString cancelledText()
{
    return QStringLiteral("cancelled");
}

QString tarProgram()
{
#ifdef Q_OS_WIN
    // Windows' own bsdtar (Windows 10 1803 and later), not one an app put
    // first on the PATH.
    const QString system = QDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")))
                               .absoluteFilePath(QStringLiteral("System32/tar.exe"));
    if (QFile::exists(system))
        return system;
#endif
    return QStandardPaths::findExecutable(QStringLiteral("tar"));
}

QString badEntry(const QString &name)
{
    QString n = name;
    n.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (n.startsWith(QLatin1Char('/')))
        return QStringLiteral("an absolute path");
    if (n.size() >= 2 && n.at(1) == QLatin1Char(':'))
        return QStringLiteral("a drive");
    for (const QString &part : n.split(QLatin1Char('/')))
        if (part == QLatin1String(".."))
            return QStringLiteral("a \"..\" in it");
    return QString();
}

QString badType(const QByteArray &verboseLine, bool allowSymlinks)
{
    const QByteArray line = verboseLine.trimmed();
    if (line.isEmpty())
        return QString();
    switch (line.at(0)) {
    case 'h':
        return QStringLiteral("a hard link");
    case 'l':
        return allowSymlinks ? QString() : QStringLiteral("a link");
    default:
        return QString();
    }
}

bool removeTree(const QString &path)
{
    if (path.isEmpty())
        return true;
#ifdef Q_OS_WIN
    const std::wstring p = longPath(path);
    const DWORD attributes = GetFileAttributesW(p.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return true; // nothing there
    return removeEntry(p, attributes);
#else
    const QFileInfo fi(path);
    if (!fi.exists() && !fi.isSymLink())
        return true;
    return removeEntry(QDir::cleanPath(fi.absoluteFilePath()));
#endif
}

bool unpack(const QString &archive, const QString &into, const Limits &limits, QString *error, Progress *progress)
{
    const auto cancelled = [progress] { return progress && progress->cancelled(); };
    const auto wasCancelled = [error] {
        if (error)
            *error = cancelledText();
        return false;
    };
    if (cancelled())
        return wasCancelled();
    const QString tar = tarProgram();
    if (tar.isEmpty()) {
        if (error)
            *error = QStringLiteral("no tar program to unpack it with");
        return false;
    }
    const QString file = QDir::toNativeSeparators(QFileInfo(archive).absoluteFilePath());

    // What is in it, before anything is written: the names (absolute
    // paths, drives, ".."), then the types (links) from the long listing -
    // two passes, as the long listing's columns differ between tars and a
    // name can hold spaces.
    QString why;
    bool stopped = false;
    const QByteArray listing = runTar(tar, {QStringLiteral("-tf"), file}, limits, progress, &why, &stopped);
    if (stopped)
        return wasCancelled();
    if (!why.isEmpty())
        return fail(error, archive, why);
    int entries = 0;
    for (const QByteArray &raw : listing.split('\n')) {
        const QString name = QString::fromLocal8Bit(raw).trimmed();
        if (name.isEmpty())
            continue;
        if (++entries > limits.maxEntries)
            return fail(error, archive, QStringLiteral("more than %1 files in it").arg(limits.maxEntries));
        const QString outside = badEntry(name);
        if (!outside.isEmpty())
            return fail(error, archive, QStringLiteral("%1 points outside the archive (%2)").arg(name, outside));
    }
    const QByteArray verbose = runTar(tar, {QStringLiteral("-tvf"), file}, limits, progress, &why, &stopped);
    if (stopped)
        return wasCancelled();
    if (!why.isEmpty())
        return fail(error, archive, why);
    {
        const QList<QByteArray> names = listing.split('\n');
        const QList<QByteArray> lines = verbose.split('\n');
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const QString what = badType(lines.at(i), limits.allowSymlinks);
            if (what.isEmpty())
                continue;
            // The same entry's name from the short listing (same order),
            // for the message; the long line itself when they don't match.
            const QString name = i < names.size() ? QString::fromLocal8Bit(names.at(i)).trimmed()
                                                  : QString::fromLocal8Bit(lines.at(i)).trimmed();
            return fail(error, archive, QStringLiteral("%1 is %2 - not unpacked").arg(name, what));
        }
    }
    if (progress)
        progress->total = entries;

    QProcess p;
    p.start(tar, {QStringLiteral("-xf"), file, QStringLiteral("-C"), QDir::toNativeSeparators(into)});
    if (!p.waitForStarted(10000))
        return fail(error, archive, p.errorString());
    QElapsedTimer clock;
    clock.start();
    qint64 lastLook = 0;
    while (!p.waitForFinished(500)) {
        if (p.state() == QProcess::NotRunning)
            break;
        if (cancelled()) {
            stop(p);
            return wasCancelled();
        }
        if (clock.elapsed() > limits.timeoutMs) {
            stop(p);
            return fail(error, archive, QStringLiteral("it took longer than %1 s").arg(limits.timeoutMs / 1000));
        }
        // A small archive that unpacks to more than any pack needs (a
        // "zip bomb") is stopped while it grows; the same walk counts the
        // files for the progress row (every second when one is shown).
        if (clock.elapsed() - lastLook >= (progress ? 1000 : 2000)) {
            lastLook = clock.elapsed();
            qint64 files = 0;
            const qint64 bytes = sizeOf(into, &files);
            if (progress)
                progress->done = files;
            if (bytes > limits.maxBytes) {
                stop(p);
                return fail(error, archive, QStringLiteral("it unpacks to more than %1 MB").arg(limits.maxBytes / (1024 * 1024)));
            }
        }
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        return cancelled() ? wasCancelled() : fail(error, archive, QString::fromLocal8Bit(p.readAllStandardError()).trimmed());
    if (progress)
        progress->done = progress->total.load();
    if (sizeOf(into) > limits.maxBytes)
        return fail(error, archive, QStringLiteral("it unpacks to more than %1 MB").arg(limits.maxBytes / (1024 * 1024)));
    return true;
}

} // namespace Archive
