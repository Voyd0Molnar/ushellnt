// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "pluginregistry.h"

#include "plugininstall.h"

#include <QDir>
#include <QFileInfo>

void PluginRegistry::discover(const QStringList &roots, bool officialOnly)
{
    const QString platform = currentPlatform();
    for (const QString &root : roots) {
        const QDir dir(root);
        // A root with a plugin.json of its own is that one plugin (`ushellnt
        // dev <folder>`), else the folder that holds plugin folders.
        const bool single = QFileInfo::exists(dir.absoluteFilePath(QStringLiteral("plugin.json")));
        const QStringList folders = single ? QStringList{QDir::cleanPath(dir.absolutePath())}
                                           : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &name : folders) {
            const QString folder = single ? name : dir.absoluteFilePath(name);
            if (!QFileInfo::exists(QDir(folder).absoluteFilePath(QStringLiteral("plugin.json"))))
                continue;
            Manifest m;
            QString error;
            if (!Manifest::read(folder, &m, &error)) {
                m_rejected.append({folder, error});
            } else if (!m_userRoot.isEmpty() && PluginInstall::reserved(m.id) && source(folder, m.id) == QLatin1String("user")) {
                m_rejected.append({folder, PluginInstall::reservedReason(), m.id});
            } else if (officialOnly && !m.id.startsWith(QLatin1String("ushellnt."))) {
                m_rejected.append({folder, QStringLiteral("safe mode: only official plugins"), m.id});
            } else if (!m.runsOn(platform)) {
                m_rejected.append({folder, QStringLiteral("not for %1").arg(platform), m.id});
            } else if (m_byId.contains(m.id)) {
                m_rejected.append({folder, QStringLiteral("same id as %1").arg(m_plugins[m_byId[m.id]].folder), m.id});
            } else {
                m_byId.insert(m.id, m_plugins.size());
                m_plugins.append(m);
            }
        }
    }
}

void PluginRegistry::disable(const QStringList &ids, const QString &reason)
{
    QList<Manifest> kept;
    for (const Manifest &m : std::as_const(m_plugins)) {
        if (ids.contains(m.id)) {
            m_rejected.append({m.folder, reason, m.id});
            m_off.insert(m.id);
            m_offManifests.insert(m.id, m);
        } else {
            kept.append(m);
        }
    }
    if (kept.size() == m_plugins.size())
        return;
    m_plugins = kept;
    m_byId.clear();
    for (qsizetype i = 0; i < m_plugins.size(); ++i)
        m_byId.insert(m_plugins[i].id, i);
}

const Manifest *PluginRegistry::findTurnedOff(const QString &id) const
{
    const auto it = m_offManifests.constFind(id);
    return it == m_offManifests.constEnd() ? nullptr : &it.value();
}

const Manifest *PluginRegistry::find(const QString &id) const
{
    const auto it = m_byId.constFind(id);
    return it == m_byId.constEnd() ? nullptr : &m_plugins[*it];
}

QList<const Manifest *> PluginRegistry::ofKind(const QString &kind) const
{
    QList<const Manifest *> result;
    for (const Manifest &m : m_plugins)
        if (m.kind == kind)
            result.append(&m);
    return result;
}

QString PluginRegistry::source(const QString &folder, const QString &id) const
{
    if (!m_userRoot.isEmpty()) {
        const Qt::CaseSensitivity cs =
#ifdef Q_OS_WIN
            Qt::CaseInsensitive;
#else
            Qt::CaseSensitive;
#endif
        const QString parent = QDir::cleanPath(QFileInfo(folder).absolutePath());
        if (parent.compare(QDir::cleanPath(QFileInfo(m_userRoot).absoluteFilePath()), cs) == 0)
            return QStringLiteral("user");
    }
    return PluginInstall::reserved(id) ? QStringLiteral("official") : QStringLiteral("other");
}
