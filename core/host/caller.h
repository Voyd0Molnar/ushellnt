// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

#include <functional>

class PluginRegistry;
class QQmlAbstractUrlInterceptor;
class QQmlEngine;

// At the top of a core call that is not for plugins (docs/plugin-api.md,
// "internal"): third-party code gets `fallback` (nothing for void).
#define USHELLNT_INTERNAL_ONLY(...) \
    do { \
        if (!Caller::internal(QString::fromLatin1(__func__))) \
            return __VA_ARGS__; \
    } while (false)

// Who is asking (ARCHITECTURE.md, "Trust and permissions"): when QML calls
// the core, the plugins whose code is on the JavaScript stack at that
// moment. The stack is the engine's own record of the files the running
// functions were loaded from - a plugin cannot name itself someone else by
// passing a string. A file in a plugin's folder is that plugin's code; the
// core's own QML (compiled in, qrc:) and code run from C++ ask for nothing.
//
// What a call needs is the manifest's "permissions": every plugin on the
// stack must hold it (a plugin calling another plugin's function, or a
// core component it made, cannot borrow the other's rights). Code from
// anywhere else - a string run as code (eval, new Function), a file from
// the network - is refused. A QML object a plugin made (a Command) counts
// its maker too, so a signal wired from C++ straight to it still knows
// whose it is.
//
// Where code came from is read from its address, and only an address that
// is real counts: a qrc: file compiled into the shell is the core's, a file
// that exists in a plugin's folder is that plugin's. Anything else - a
// made-up qrc: or file: address given to Qt.createQmlObject(), a file
// outside every plugin, "inline" code, data: or the network - is no one's
// and refused. The core's own made-up addresses (the services' QML
// proxies) are neutral: they add no one, and code that is only theirs is
// no one's.
//
// Not a sandbox (QML is not one): code given the address of a real file
// (a plugin's own, or one compiled into the shell) still counts as that
// file's, and off Windows links with a scheme the shell does not watch go
// straight to the system. What it is: an honest account of what each plugin does,
// enforced for the ways the core offers.
namespace Caller {

// The host's engine and registry, while a host runs (nullptr when it ends).
// Without an engine every call counts as the core's (tools, unit tests).
void setEngine(QQmlEngine *engine);
void setRegistry(const PluginRegistry *registry); // also after a rescan

struct Who
{
    QStringList plugins; // plugins whose code is calling, innermost first
    QStringList unknown; // code from nowhere known ("eval code", a URL)
    bool core() const { return plugins.isEmpty() && unknown.isEmpty(); }
};

// Who is calling now. `owner`: a QML object the call is made on (its maker
// counts too).
Who current(const QObject *owner = nullptr);

// Whether `pluginId`'s manifest asks for `permission` ("launch",
// "processes", "windows", "secrets"; "files" with a folder in `detail`: home,
// documents, ...).
bool declares(const QString &pluginId, const QString &permission, const QString &detail = QString());

// The check before a call goes ahead: everyone calling holds `permission`,
// and so does `actingFor` when the call names a plugin it runs for (a job
// the palette starts for a command plugin). A refusal is logged once per
// plugin and permission, counted for the plugin index, and said in
// `refusal` ("org.example.x may not start programs: its manifest does not
// ask for \"processes\"").
bool allow(const QString &permission, const QObject *owner = nullptr, QString *refusal = nullptr,
           const QString &actingFor = QString());

// For a plugin's own things (its secrets): the core may act for any plugin;
// a plugin only for itself, or for those `related` says it may (a widget
// for the provider of a service it names).
bool allowOwn(const QString &pluginId, const QString &what, const QObject *owner = nullptr,
              QString *refusal = nullptr,
              const std::function<bool(const QString &caller)> &related = {});

// Whether the caller may (no log): Shell.may(), for a plugin to ask first.
bool may(const QString &permission, const QString &detail = QString());

// Whether `pluginId` comes with the shell (an id in ushellnt.* outside the
// user's plugin folder: PluginRegistry::source() "official").
bool official(const QString &pluginId);

// The core's own and the official plugins' code only (no log): what
// docs/plugin-api.md calls internal - the layout's editing, presets,
// kiosk, the plugin index ... - is theirs.
bool trusted(const QObject *owner = nullptr);

// The check at the top of an internal call: trusted() or a refusal, logged
// once per plugin and counted for the plugin index (kind "internal").
// `what`: the call, for the log.
bool internal(const QString &what, const QObject *owner = nullptr, QString *refusal = nullptr);

// A refusal of `kind` for whoever calls, said in `why` (what it tried) - for
// a check the core makes itself (Shell.command()'s list: kind "shell").
void refuseCurrent(const QString &kind, const QString &why, QString *refusal = nullptr);

// An address the core makes up for code of its own (a service's QML proxy,
// built from text): neutral, see above.
void addNeutralSource(const QUrl &url);

// The URL interceptor for the host's engine: QML, JavaScript and qmldir
// files load only from the core (qrc:), the engine's import paths (Qt's
// modules) and the plugins' folders. Anything else - a file elsewhere on
// the disk, a share, the network - fails to load and is logged once.
QQmlAbstractUrlInterceptor *urlGate();
// The import paths the gate lets through (QQmlEngine::importPathList()).
void setImportPaths(const QStringList &paths);
// Would the gate load `url` as code? (Also what the tests check.)
bool loadAllowed(const QUrl &url);

// One spelling of a path for comparing where code is from: "/" separators,
// no "." or "..", no trailing "/"; on Windows also no "\\?\" prefix, long
// names for 8.3 short ones (C:/Users/ADMINI~1 -> C:/Users/Administrator,
// when it exists) and lower case - Windows' paths ignore case, and the
// engine, Qt's file dialogs and %TEMP% do not agree on the drive letter's.
QString pathKey(const QString &path);
// The local file a code address names ("file:///C:/x/a.qml", "file:C:/x",
// a plain path), or "" for anything else (qrc:, data:, the network).
QString localPath(const QString &source);
// Whether `path` lies inside `folder`, both pathKey()s: "a/b/c.qml" is in
// "a/b", "a/bc/c.qml" is not, nor is "a/b" itself.
bool inFolder(const QString &path, const QString &folder);

// What `pluginId` was refused this session, for the plugin index:
// [{ kind, count }].
QVariantList refusedFor(const QString &pluginId);

// Qt.openUrlExternally() and QDesktopServices::openUrl() go through here
// for the schemes the shell watches (web, mail, files, calls, meetings,
// Settings): a plugin needs "launch", except for the Settings pages the
// shell itself may open. USHELLNT_LAUNCH_FAKE (any value) only records what
// would open (launched()): the tests never start anything.
// In kiosk mode nothing opens, for the core neither.
// Some links no plugin opens at all (refusedLink()); on Windows every URL
// protocol the system knows is watched too (read once, on a thread).
void watchLinks();
void unwatchLinks();
QStringList launched();

// Why no plugin may open `url`, or empty: schemes that run code, install
// packages or search the disk (ms-msdt:, search-ms:, ms-officecmd:,
// javascript:, data: ...), a file on another computer (file://host/...,
// which would send the user's sign-in there), or a program or script
// (.exe, .bat, .ps1, .lnk, .msi ...) that a click would run.
QString refusedLink(const QUrl &url);

} // namespace Caller

// The receiver QDesktopServices calls for the watched schemes.
class LinkGate : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
public slots:
    void open(const QUrl &url);
};
