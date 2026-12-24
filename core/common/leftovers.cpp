// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "leftovers.h"

#include "hermetic.h"
#include "shellstate.h"
#include "taskbar.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QUuid>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <powrprof.h>
#endif

namespace Leftovers {

namespace {

bool dryRun()
{
    return Hermetic::set("USHELLNT_LEFTOVERS_DRYRUN");
}

QString stateFile(const char *name)
{
    return QDir(ShellState::dir()).absoluteFilePath(QLatin1String(name));
}

qint64 bootTimeMs()
{
#ifdef Q_OS_WIN
    return QDateTime::currentMSecsSinceEpoch() - qint64(GetTickCount64());
#else
    return 0; // nothing hides windows elsewhere
#endif
}

} // namespace

ModeUndo modeUndo(const QByteArray &record, const QString &planNow)
{
    ModeUndo undo;
    const QJsonObject o = QJsonDocument::fromJson(record).object();
    const QString before = o.value(QStringLiteral("powerBefore")).toString();
    const QString during = o.value(QStringLiteral("powerDuring")).toString();
    if (!before.isEmpty() && !during.isEmpty() && planNow.compare(during, Qt::CaseInsensitive) == 0)
        undo.plan = before;
    undo.presentationOff = o.value(QStringLiteral("presentationSettings")).toBool();
    return undo;
}

QString hiddenWindowsFile()
{
    return stateFile("hidden-windows.txt");
}

QByteArray hiddenWindowLine(quint64 handle, quint32 pid)
{
    return QByteArray::number(handle) + ' ' + QByteArray::number(pid);
}

QList<quint64> hiddenWindowsToShow(const QByteArray &record, qint64 recordWrittenMs, qint64 bootMs,
                                   const std::function<bool(quint64, quint32)> &stillThat)
{
    QList<quint64> out;
    // Written before Windows started: the handles are an earlier boot's.
    // A minute's slack for clocks that moved.
    if (bootMs > 0 && recordWrittenMs < bootMs - 60 * 1000)
        return out;
    for (const QByteArray &raw : record.split('\n')) {
        const QList<QByteArray> parts = raw.simplified().split(' ');
        bool ok = false;
        const quint64 handle = parts.value(0).toULongLong(&ok);
        if (!ok || !handle)
            continue;
        // A line without a process id (an older provider's) is taken on the
        // handle alone, as before.
        bool pidOk = false;
        const quint32 pid = parts.size() > 1 ? parts.at(1).toUInt(&pidOk) : 0;
        if (parts.size() > 1 && !pidOk)
            continue;
        if (stillThat(handle, pid))
            out << handle;
    }
    return out;
}

int showHiddenWindows()
{
    QFile f(hiddenWindowsFile());
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray record = f.readAll();
    f.close();
    const qint64 written = QFileInfo(hiddenWindowsFile()).lastModified().toMSecsSinceEpoch();
    const QList<quint64> handles = hiddenWindowsToShow(record, written, dryRun() ? 0 : bootTimeMs(),
                                                       [](quint64 handle, quint32 pid) {
#ifdef Q_OS_WIN
        if (dryRun())
            return true;
        const HWND h = HWND(handle);
        if (!IsWindow(h))
            return false;
        DWORD owner = 0;
        GetWindowThreadProcessId(h, &owner);
        return pid == 0 || owner == pid;
#else
        Q_UNUSED(handle)
        Q_UNUSED(pid)
        return dryRun();
#endif
    });
#ifdef Q_OS_WIN
    if (!dryRun())
        for (quint64 handle : handles)
            ShowWindowAsync(HWND(handle), SW_SHOWNA);
#endif
    QFile::remove(hiddenWindowsFile());
    return int(handles.size());
}

void noteWorkArea(bool ours)
{
    const QString file = stateFile("work-area.txt");
    if (!ours) {
        QFile::remove(file);
    } else if (!QFile::exists(file)) {
        QFile f(file);
        if (f.open(QIODevice::WriteOnly))
            f.write("1");
    }
}

// Without Explorer nobody else would: every monitor's work area is all of it.
static void freeWorkAreas()
{
#ifdef Q_OS_WIN
    if (dryRun() || GetShellWindow())
        return;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM) -> BOOL {
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(monitor, &mi) && !EqualRect(&mi.rcMonitor, &mi.rcWork))
            SystemParametersInfoW(SPI_SETWORKAREA, 0, &mi.rcMonitor, 0);
        return TRUE;
    }, 0);
    SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
#endif
}

QStringList giveBack()
{
    QStringList given;
    if (Taskbar::hiddenByUs()) {
        if (dryRun())
            QFile::remove(stateFile("taskbar.txt"));
        else
            Taskbar::restore();
        given << QStringLiteral("taskbar");
    }
    QFile mode(stateFile("mode.json"));
    if (mode.open(QIODevice::ReadOnly)) {
        const QByteArray record = mode.readAll();
        mode.close();
        QString planNow;
#ifdef Q_OS_WIN
        GUID *active = nullptr;
        if (!dryRun() && PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active) {
            planNow = QUuid(*active).toString(QUuid::WithoutBraces);
            LocalFree(active);
        }
#endif
        if (dryRun())
            planNow = qEnvironmentVariable("USHELLNT_LEFTOVERS_DRYRUN_POWER");
        const ModeUndo undo = modeUndo(record, planNow);
        if (!undo.plan.isEmpty()) {
#ifdef Q_OS_WIN
            const GUID guid = QUuid(undo.plan);
            if (!dryRun())
                PowerSetActiveScheme(nullptr, &guid);
#endif
            given << QStringLiteral("power plan");
        }
        if (undo.presentationOff) {
#ifdef Q_OS_WIN
            wchar_t dir[MAX_PATH] = {};
            if (!dryRun() && GetSystemDirectoryW(dir, MAX_PATH)) {
                const QString exe = QDir(QString::fromWCharArray(dir)).absoluteFilePath(QStringLiteral("PresentationSettings.exe"));
                if (QFile::exists(exe))
                    QProcess::startDetached(exe, {QStringLiteral("/stop")});
            }
#endif
            given << QStringLiteral("presentation settings");
        }
        QFile::remove(stateFile("mode.json"));
    }
    if (showHiddenWindows() > 0)
        given << QStringLiteral("windows");
    if (QFile::exists(stateFile("work-area.txt"))) {
        freeWorkAreas();
        noteWorkArea(false);
        given << QStringLiteral("work area");
    }
    return given;
}

} // namespace Leftovers
