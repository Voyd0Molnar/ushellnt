// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

class PluginRegistry;
namespace PluginInstall { struct Offer; }

// "The plugins changed" (found anew: installed, removed, turned off or on)
// for whoever lists them - PluginIndex, ControlCenter. Not for QML.
class PluginEvents : public QObject
{
    Q_OBJECT
public:
    static PluginEvents *instance();
signals:
    void changed();
};

// The installed plugins for QML: what each one is, whether it is loaded
// (or why not) and what it is allowed to do; turning them off and on,
// adding one from a folder or archive the user picked and removing the
// user's own (PluginInstall). For the plugin index panel; the words for
// the permissions are the panel's.
//
// Changes count at once, without a restart: the host looks for plugins
// again (Host::rescanRegistry) and applies what it finds in place
// (Host::applyPluginSwitch) - a widget turned off leaves every bar (its
// tiles empty, its popovers and cards close), one turned on loads into the
// same places, a panel turned off closes, the palette drops or adds a
// command plugin's entries, and a provider (a program of its own) that no
// plugin that is on needs any more ends, while one needed again starts
// (ServiceRegistry::pluginsChanged).
class PluginIndex : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PluginIndex(QObject *parent = nullptr);

    ~PluginIndex() override;

    // The host's registry; set while a host runs (Shell::setRegistry).
    static void setRegistry(const PluginRegistry *registry);
    // What looks for plugins again (Host::rescanPlugins); set while a host
    // runs. Called after an install, a removal and a put-back.
    static void setRescan(std::function<QString()> rescan);

    // The reason a plugin the user turned off is not loaded.
    static constexpr const char *kTurnedOffByUser = "turned off by you";
    // The reason a plugin the administrator's policy turned off is not
    // loaded (DisablePlugins, or not on AllowPlugins): Host::disableByPolicy.
    static constexpr const char *kTurnedOffByPolicy = "turned off by the administrator's policy";
    // The layout's "disabledPlugins" that may really be left out: not a bar
    // the layout uses, not the theme in use, not this index's own panel.
    static QStringList userTurnedOff(const QJsonObject &layout);

    // Every plugin folder found, loaded ones first, then by name. Each:
    //   id, name, description, kind, version, folder   QString
    //   official     bool         comes with the shell (an id in ushellnt.*,
    //                             never from the user's plugin folder)
    //   source       QString      "official", "user" (the user's plugin
    //                             folder: installed by them) or "other" (a
    //                             folder given for development)
    //   removable    bool         the user's own, and not a bar the layout
    //                             uses nor the theme in use: remove() may
    //   platforms    QStringList  empty: every platform
    //   loaded       bool
    //   reason       QString      why not loaded ("not for linux", ...), or ""
    //   provides     QStringList  "media/1.1", ...
    //   requires     QStringList  "media ^1", ...
    //   permissions  QVariantList {kind, detail}: kind is "network" (detail:
    //                the host), "secrets", "launch", "processes" or "files"
    //                (detail: home, documents, ...); one entry per host or
    //                folder, none when it asks for nothing
    //   refused      QVariantList {kind, count}: what it tried this session
    //                without asking for it in its manifest (launch,
    //                processes, secrets - core/host/caller.h)
    //   off          bool         the user wants it off (the layout's list),
    //                             or the administrator's policy keeps it off
    //   canSwitch    bool         it may be turned off or on from the index now
    //   fixed        QString      why it may not be turned off: "policy" (the
    //                             administrator's), "surface" (a bar the layout
    //                             uses), "theme" (the theme in use), "self"
    //                             (this index), or ""
    //   live         bool         switches without a restart: always true
    //                             now (a provider's too), kept for panels
    //                             that ask
    //   restart      bool         a service turned on that was off since the
    //                             start, whose interfaces were asked for
    //                             meanwhile with nobody to answer: those get
    //                             it at the next start (the rest works now)
    Q_INVOKABLE QVariantList plugins() const;

    // Turns a plugin off or on: the layout's "disabledPlugins", one undo
    // step (its undo goes the same way). It counts at once, a provider's
    // too: the host looks for plugins again and applies it in place.
    // Returns "" or why not: "locked" (the layout is locked), "readonly"
    // (safe mode, nowhere to save), "unknown", or a "fixed" reason above.
    Q_INVOKABLE QString setTurnedOff(const QString &id, bool off);

    // Adding and removing (PluginInstall); only while the layout may change.
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    bool canInstall() const;
    // What the folder or archive (a path or a file: URL) would add, kept
    // for install(). The map: ok (bool), id, name, kind, version,
    // description, asks (what it asks to do, in words), permissions (as in
    // plugins()), problems, warnings (QStringList), replaces (bool: one of
    // the user's of that id goes), live (bool: shown at once, not a
    // provider), official (false).
    Q_INVOKABLE QVariantMap inspect(const QString &pathOrUrl);
    // inspect() on InstallJob's thread, for an archive that takes a while
    // to unpack: "" when it started, else why not ("busy": something else
    // is being installed, "locked", "readonly"). inspected(map) follows on
    // the GUI thread, the map as inspect()'s plus "cancelled" (bool); the
    // offer is kept for install() as with inspect(). While it runs:
    // inspecting, and inspectProgress(done, total) - files unpacked and in
    // the archive (total 0 while it is still being listed).
    Q_INVOKABLE QString inspectLater(const QString &pathOrUrl);
    // Stops inspectLater()'s unpacking; its folder is removed and
    // inspected() comes with "cancelled".
    Q_INVOKABLE void cancelInspect();
    Q_PROPERTY(bool inspecting READ inspecting NOTIFY inspectingChanged)
    bool inspecting() const { return m_inspecting; }
    // Adds what inspect() read last, once the user said yes. "" or why not:
    // "nothing" (no ok offer), "locked", "readonly", or the error.
    Q_INVOKABLE QString install();
    // Forgets what inspect() read (the user said no).
    Q_INVOKABLE void dismiss();
    // Moves the user's plugin out of the way (kept to put back). "" or why
    // not: "official" (comes with the shell: it may be turned off), "other"
    // (a development folder), "surface", "theme", "locked", "readonly",
    // "unknown", or the error.
    Q_INVOKABLE QString remove(const QString &id);
    // A removed plugin back. "" or why not.
    Q_INVOKABLE QString putBack(const QString &id);
    // The ids removed and kept to put back.
    Q_INVOKABLE QStringList removedIds() const;

signals:
    // The layout or the plugins changed: any of the above may have.
    void changed();
    void inspected(const QVariantMap &offer);
    void inspectProgress(qint64 done, qint64 total);
    void inspectingChanged();

private:
    QString blocked() const; // "locked", "readonly" or ""
    // The map inspect() and inspected() give for `offer`, kept when ok.
    QVariantMap take(std::unique_ptr<PluginInstall::Offer> offer);
    std::unique_ptr<PluginInstall::Offer> m_offer;
    bool m_inspecting = false;
    bool m_jobConnected = false;
};
