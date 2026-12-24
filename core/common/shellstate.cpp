// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "shellstate.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <windows.h>
#include <appmodel.h>
#endif

namespace ShellState {

QString dir()
{
    QString path = qEnvironmentVariable("USHELLNT_STATE_DIR");
    if (path.isEmpty())
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                   .absoluteFilePath(QStringLiteral("uShellNT"));
    QDir().mkpath(path);
    return path;
}

QString configDir()
{
    const QString path = qEnvironmentVariable("USHELLNT_CONFIG_DIR");
    return path.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) : path;
}

namespace {
QString g_portableDir;
}

bool usePortable(const QString &programDir)
{
    QString dir = programDir;
    if (dir.isEmpty() && QCoreApplication::instance())
        dir = QCoreApplication::applicationDirPath();
    if (dir.isEmpty() || !QFile::exists(QDir(dir).absoluteFilePath(QStringLiteral("portable"))))
        return false;
    if (packaged()) {
        // The Store package's folder is read-only and its data lives in the
        // package's own folders, so a "portable" file there means nothing.
        qInfo("ushellnt: the \"portable\" file next to the program is left out - the Store package keeps its own data");
        return false;
    }
    g_portableDir = QDir(dir).absoluteFilePath(QStringLiteral("data"));
    if (qEnvironmentVariableIsEmpty("USHELLNT_CONFIG_DIR"))
        qputenv("USHELLNT_CONFIG_DIR", QDir(g_portableDir).absoluteFilePath(QStringLiteral("config")).toUtf8());
    if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
        qputenv("USHELLNT_STATE_DIR", QDir(g_portableDir).absoluteFilePath(QStringLiteral("state")).toUtf8());
    QDir().mkpath(QDir(g_portableDir).absoluteFilePath(QStringLiteral("config")));
    return true;
}

bool portable()
{
    return !g_portableDir.isEmpty();
}

QString portableDir()
{
    return g_portableDir;
}

bool packaged()
{
    const QByteArray pretend = qgetenv("USHELLNT_PACKAGED");
    if (!pretend.isEmpty())
        return pretend == "1";
#ifdef Q_OS_WIN
    // APPMODEL_ERROR_NO_PACKAGE when the process has no package identity;
    // ERROR_INSUFFICIENT_BUFFER (asked for the length only) when it has one.
    static const bool inPackage = [] {
        UINT32 length = 0;
        return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    }();
    return inPackage;
#else
    return false;
#endif
}

static QString activityFile()
{
    return QDir(dir()).absoluteFilePath(QStringLiteral("activity.txt"));
}

void setActivity(const QString &pluginId)
{
    static QString last;
    if (pluginId == last)
        return;
    last = pluginId;
    if (pluginId.isEmpty()) {
        QFile::remove(activityFile());
        return;
    }
    // Written at once: the next thing may be a crash. A plain write, not a
    // QSaveFile: once WriteFile returned, the bytes are the system's and
    // outlive our process (only the system's own crash loses them - and the
    // guard asks after ours); QSaveFile's commit also flushed the disk's cache
    // (FlushFileBuffers) and renamed a temporary file, once per widget before
    // the bars' first frame - tens of milliseconds each on a slow disk. Its
    // readers never meet a write half done: the guard reads it once the host
    // ended, the watchdog while the interface's thread is stuck elsewhere.
    QFile file(activityFile());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(pluginId.toUtf8());
}

QString activity()
{
    QFile file(activityFile());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

} // namespace ShellState
