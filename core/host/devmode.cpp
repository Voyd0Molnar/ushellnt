// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "devmode.h"

#include "edition.h"
#include "manifest.h"
#include "plugininstall.h"
#include "policy.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileSystemWatcher>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace DevMode {

bool windowsDeveloperMode()
{
    const QByteArray fake = qgetenv("USHELLNT_DEVELOPER_MODE");
    if (!fake.isEmpty())
        return fake == "on";
#ifdef Q_OS_WIN
    DWORD value = 0;
    DWORD size = sizeof value;
    const LSTATUS status = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModelUnlock",
                                        L"AllowDevelopmentWithoutDevLicense", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS && value == 1;
#else
    return false;
#endif
}

QString refusal()
{
#ifdef Q_OS_WIN
    if (!Edition::kGitHub && !windowsDeveloperMode())
        return QStringLiteral("trying a plugin from a folder needs Windows' Developer Mode (Settings > System > For "
                              "developers); or add it for good: ushellnt install <folder>");
#endif
    return {};
}

} // namespace DevMode

DevWatch::DevWatch(QObject *parent) : QObject(parent)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        rewatch(); // a new file or folder, or one an editor replaced
        emit changed();
    });
}

namespace {

// What keeps a folder's plugin out: an id of the shell's own, or the
// administrator's policy. Empty when it may be tried.
QString idRefusal(const QString &id)
{
    if (PluginInstall::reserved(id))
        return QStringLiteral("ids in ushellnt.* are for the plugins that come with µShellNT: pick your own");
    return Policy::current().installRefusal(id);
}

} // namespace

QString DevWatch::watch(const QString &folder)
{
    const QString path = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    Manifest m;
    QString error;
    if (!QFileInfo(path).isDir())
        return QStringLiteral("%1 is not a folder").arg(QDir::toNativeSeparators(path));
    if (!Manifest::read(path, &m, &error))
        return error;
    const QString refused = idRefusal(m.id);
    if (!refused.isEmpty())
        return refused;
    stop();
    m_folder = path;
    m_id = m.id;
    m_last.clear();
    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_settle.start(); });
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_settle.start(); });
    rewatch();
    return {};
}

void DevWatch::stop()
{
    m_settle.stop();
    delete m_watcher;
    m_watcher = nullptr;
    m_folder.clear();
    m_id.clear();
}

void DevWatch::rewatch()
{
    if (!m_watcher || m_folder.isEmpty())
        return;
    const QStringList old = m_watcher->files() + m_watcher->directories();
    if (!old.isEmpty())
        m_watcher->removePaths(old);
    // The folder, its subfolders and their files - at most a few thousand
    // (a plugin, not a node_modules: the rest is left unwatched).
    QStringList paths{m_folder};
    QDirIterator it(m_folder, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext() && paths.size() < 2000) {
        const QString p = it.next();
        if (!it.fileName().startsWith(QLatin1Char('.')))
            paths << p;
    }
    m_watcher->addPaths(paths);
}

QString DevWatch::recheck()
{
    if (m_folder.isEmpty())
        return {};
    Manifest m;
    QString error;
    if (!Manifest::read(m_folder, &m, &error))
        return {}; // a broken manifest: the registry says why, and the next save may mend it
    m_id = m.id;
    return idRefusal(m.id);
}
