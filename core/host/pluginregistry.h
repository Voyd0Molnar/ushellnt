// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "manifest.h"

#include <QHash>
#include <QSet>
#include <QList>

// Every plugin folder found, valid or not. Lifecycle steps 1-2 of
// ARCHITECTURE.md: discover and validate. Plugins that fail are kept with
// the reason, so Settings can show them.
class PluginRegistry
{
public:
    struct Rejected
    {
        QString folder;
        QString reason;
        QString id; // when its manifest could be read
    };

    // The user's plugin folder (PluginInstall::userPluginDir()), before
    // discover(): a plugin there may not take an id in ushellnt.* - it
    // would stand in for the official one of that id (earlier roots win)
    // and be shown as official. Such a plugin is rejected with why.
    void setUserRoot(const QString &root) { m_userRoot = root; }
    QString userRoot() const { return m_userRoot; }

    // Scans each root: every subfolder with a plugin.json is a plugin; a
    // root with a plugin.json of its own is that one plugin (`ushellnt dev`).
    // Earlier roots win when two plugins have the same id. In safe mode
    // only official plugins (ushellnt.*) are taken.
    void discover(const QStringList &roots, bool officialOnly = false);

    // Where a plugin folder came from, for people: "user" (the user's
    // plugin folder: installed by them), "official" (an id in ushellnt.*
    // from any other folder: comes with the shell) or "other" (a folder
    // given for development, USHELLNT_PLUGIN_PATH or --plugins).
    QString source(const QString &folder, const QString &id) const;
    // Takes these plugins out (the administrator's policy, the user's
    // choice in the plugin index), with why.
    void disable(const QStringList &ids, const QString &reason);
    // Taken out by disable(): a bar keeps such a plugin's widgets as empty
    // tiles that take no room (WidgetSlot) instead of an error tile for
    // each, and they load in place when it is turned on again.
    bool turnedOff(const QString &id) const { return m_off.contains(id); }
    // The manifest of a plugin disable() took out, or nullptr: what its
    // empty tiles need to load it once it is turned on (Surface::setWidgets).
    const Manifest *findTurnedOff(const QString &id) const;

    const Manifest *find(const QString &id) const;
    QList<const Manifest *> ofKind(const QString &kind) const;
    const QList<Manifest> &plugins() const { return m_plugins; }
    const QList<Rejected> &rejected() const { return m_rejected; }

private:
    QList<Manifest> m_plugins;
    QHash<QString, qsizetype> m_byId;
    QList<Rejected> m_rejected;
    QString m_userRoot;
    QSet<QString> m_off;
    QHash<QString, Manifest> m_offManifests; // by id: disable()'s, for findTurnedOff()
};
