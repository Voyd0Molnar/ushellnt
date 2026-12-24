// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "stoppedplugins.h"

#include "shellstate.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace StoppedPlugins {

namespace {

bool g_read = false;
QJsonObject g_stopped; // id -> { "version": ..., "reason": ... }

QString path()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("stopped-plugins.json"));
}

void read()
{
    if (g_read)
        return;
    g_read = true;
    QFile f(path());
    if (f.open(QIODevice::ReadOnly) && f.size() < 256 * 1024)
        g_stopped = QJsonDocument::fromJson(f.readAll()).object();
}

void write()
{
    QDir().mkpath(ShellState::dir());
    QSaveFile f(path());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(g_stopped).toJson(QJsonDocument::Indented));
    f.commit();
}

} // namespace

QString reason(const QString &pluginId, const QString &version)
{
    read();
    const QJsonObject entry = g_stopped.value(pluginId).toObject();
    if (entry.isEmpty())
        return QString();
    if (!version.isEmpty() && entry.value(QStringLiteral("version")).toString() != version) {
        // Updated since: the new version gets its chance.
        g_stopped.remove(pluginId);
        write();
        return QString();
    }
    const QString why = entry.value(QStringLiteral("reason")).toString();
    return why.isEmpty() ? QStringLiteral("stopped") : why;
}

void stop(const QString &pluginId, const QString &version, const QString &reason)
{
    if (pluginId.isEmpty())
        return;
    read();
    g_stopped.insert(pluginId, QJsonObject{{QStringLiteral("version"), version}, {QStringLiteral("reason"), reason}});
    write();
}

bool clear(const QString &pluginId)
{
    read();
    if (!g_stopped.contains(pluginId))
        return false;
    g_stopped.remove(pluginId);
    write();
    return true;
}

QStringList all()
{
    read();
    return g_stopped.keys();
}

void reload()
{
    g_read = false;
    g_stopped = QJsonObject();
}

} // namespace StoppedPlugins
