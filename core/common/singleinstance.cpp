// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "singleinstance.h"

#ifdef Q_OS_WIN
#  include <windows.h>

#  include <string>
#else
#  include <QDir>
#  include <QLockFile>

#  include <unistd.h>
#endif

struct SingleInstance::Native
{
#ifdef Q_OS_WIN
    HANDLE mutex = nullptr;
#else
    std::unique_ptr<QLockFile> lock;
#endif
};

QString SingleInstance::nameFor(const QString &role, quint32 session, const QString &key)
{
    QString name = QStringLiteral("uShellNT-%1-%2").arg(role).arg(session);
    if (!key.isEmpty()) {
        QString clean = key;
        for (QChar &c : clean) {
            const bool keep = (c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
                              || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('.')
                              || c == QLatin1Char('_') || c == QLatin1Char('-');
            if (!keep)
                c = QLatin1Char('_');
        }
        name += QLatin1Char('-') + clean.left(120);
    }
    return name;
}

QString SingleInstance::keyFromEnvironment()
{
    const QString key = qEnvironmentVariable("USHELLNT_INSTANCE");
    return key.isEmpty() ? qEnvironmentVariable("USHELLNT_CONTROL") : key;
}

bool SingleInstance::needed(const QStringList &args)
{
    for (const QString &a : args) {
        if (a == QLatin1String("--grab") || a.startsWith(QLatin1String("--grab=")) || a == QLatin1String("--list-plugins")
            || a == QLatin1String("--help") || a == QLatin1String("-h") || a == QLatin1String("--help-all")
            || a == QLatin1String("--version") || a == QLatin1String("-v"))
            return false;
    }
    return true;
}

SingleInstance::SingleInstance(const QString &role) : m_native(std::make_unique<Native>())
{
#ifdef Q_OS_WIN
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    m_name = nameFor(role, session, keyFromEnvironment());
    const std::wstring name = (QStringLiteral("Local\\") + m_name).toStdWString();
    // Its existence is what counts, not who owns it: the handle closes with
    // the process, however it ends (a crash, the watchdog, taskkill /f).
    m_native->mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    const DWORD error = GetLastError();
    if (m_native->mutex && error == ERROR_ALREADY_EXISTS) {
        CloseHandle(m_native->mutex);
        m_native->mutex = nullptr;
        m_first = false;
    } else if (!m_native->mutex) {
        // Access denied: it exists, made by a process we may not open (an
        // elevated shell of this session). Anything else: no mutex at all -
        // better a shell than none.
        m_first = error != ERROR_ACCESS_DENIED;
    }
#else
    m_name = nameFor(role, quint32(getuid()), keyFromEnvironment());
    QString folder = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (folder.isEmpty())
        folder = QDir::tempPath();
    m_native->lock = std::make_unique<QLockFile>(QDir(folder).absoluteFilePath(m_name + QStringLiteral(".lock")));
    // Never "stale" while its process lives, however long that is (Qt's
    // default takes a lock older than 30 s for one left behind).
    m_native->lock->setStaleLockTime(0);
    // Held by another process: not first. No permission, an unknown
    // error: better a shell than none.
    m_first = m_native->lock->tryLock(0) || m_native->lock->error() != QLockFile::LockFailedError;
#endif
}

SingleInstance::~SingleInstance()
{
#ifdef Q_OS_WIN
    if (m_native->mutex)
        CloseHandle(m_native->mutex);
#endif
    // QLockFile unlocks in its destructor.
}
