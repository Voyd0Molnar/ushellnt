// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

class PluginRegistry;
struct Manifest;
struct InterfaceVersion;
class QProcess;
class QQmlEngine;
class QRemoteObjectNode;
class QRemoteObjectReplica;
class QTimer;

// Maps a service interface ("sysstats", major 1) to the provider chosen for
// it and hands out one replica handle per interface (ARCHITECTURE.md,
// "Services"):
//
// - the provider with the highest priority for the interface wins (the
//   user's choice in Settings comes later);
// - QML gets the generated static replica of the highest minor version both
//   the core and the provider know, behind a small QML proxy built from the
//   replica's metaobject: the same properties, methods and signals, plus
//   `available` (a replica cannot be subclassed - see sdk/interfaces);
// - a native provider runs in its own ushellnt-provider process, started on
//   the first request (nobody asks, nothing runs), restarted with back-off
//   1, 2, 4 ... 60 s, and disabled after 5 crashes in 10 minutes;
// - with no provider at all the handle still exists, with the interface's
//   defaults and `available` false, so widgets need no special case.
// Given to each service's QML proxy: right before a widget calls a method
// (a user action), the host lets the provider's process bring a window to
// the front - Windows allows that only to the process that got the input
// (prototypes/win32: foreground-probe).
class ForegroundGate : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    qint64 pid = 0;
    Q_INVOKABLE void allow() const;
    // Before a call that starts something (an app, a file, a remote
    // session) or acts on another app's window: whoever calls holds
    // `permission` (Caller::allow - logged and counted when refused).
    // "internal": only the core; "notKiosk": refused while kiosk mode is
    // on, whoever calls (the table in serviceregistry.cpp).
    Q_INVOKABLE bool permit(const QString &permission) const;
    // Before windows.launch(): in kiosk mode only the kiosk's own apps.
    Q_INVOKABLE bool permitLaunch(const QString &appId, bool withFiles = false) const;
};

class ServiceRegistry : public QObject
{
    Q_OBJECT

public:
    ServiceRegistry(const PluginRegistry &plugins, QObject *parent = nullptr);
    ~ServiceRegistry() override;

    static ServiceRegistry *instance();

    // Ends every provider process now and starts none again (the shell is
    // leaving for a Store update: no process of the package may stay, or
    // the Store cannot install). Waits up to a second for each. How many
    // were running.
    int endAll();
    // How many provider processes run (for tests).
    int running() const;

    // The handle for interface `name`, major version `major`; null if this
    // core does not know the interface. `interest` is passed on to
    // providers that ask for it (setInterest), e.g. {"cpu", "memory"}: the
    // union of everything asked for. With an `owner` that interest ends when
    // the owner is destroyed (a panel closing); without one it lasts.
    // `fromQml`: asked by QML (Services.get) - the plugins whose code asks
    // are noted (Caller), see pluginsChanged(); from C++ it is the core's.
    QObject *get(QQmlEngine *engine, const QString &name, int major, const QStringList &interest = {},
                 QObject *owner = nullptr, bool fromQml = false);

    // True when every handle given out so far that has a provider is
    // connected (for tests).
    bool allAvailable() const;
    // Why allAvailable() is false, for a test's failure message: each service
    // not answering yet, its provider and the replica's state, first.
    QString notAvailable() const;
    // One line per provider and per interface handed out, for a bug report:
    // running or not, restarts, crashes in the last ten minutes, disabled.
    QStringList status() const;
    // Has someone asked for interface `name`, major `major`, yet? The OSD
    // listens only to services the shell already uses: it never starts a
    // provider of its own.
    bool inUse(const QString &name, int major) const;

    // Back from sleep (SystemEvents): a provider waiting out its restart
    // pause, or disabled after crashing in a row - the crashes may have been
    // the sleep itself (a device gone, a pipe broken) - starts again now
    // with a clean count. Returns how many were started.
    int wake();
    // A provider stopped for good after crashes (tests, status).
    bool providerDisabled(const QString &pluginId) const;
    // A provider ended and not started again because it did not prove it
    // knows its launch's secret (docs/plugin-api.md, "Provider
    // authentication"); also providerDisabled().
    bool providerRefused(const QString &pluginId) const;

    // Game mode (Modes::quiet): every provider that takes setInterest gets
    // the group "quiet" next to what it was asked for, and loses it again
    // after - it may sample less often meanwhile (sysstats: every 5 s
    // instead of every second) and catches up at once. A provider that
    // does not know the word ignores it; no interface changed for it.
    void setQuiet(bool quiet);
    // Nobody can see the screen (the session locked or disconnected): every
    // provider that takes setInterest is told nobody looks, so it stops
    // sampling (sysstats, processes); told again what was asked when the
    // user is back. Lightness at rest: a locked PC should cost nothing.
    void setAway(bool away);
    bool away() const { return m_away; }
    // On battery or with energy saver on (Shell.powerSaving): like quiet,
    // the group "saving" next to a real interest; the providers that know
    // it look half as often (sysstats every 2 s, processes every 4 s) and
    // catch up at once when it ends (docs/power.md).
    void setSaving(bool saving);
    bool saving() const { return m_saving; }
    // What the provider of `name`/`major` was told last (tests).
    QStringList interestSent(const QString &name, int major) const;

    // The start (Host::start, docs/lightness.md "Cold start"): providers
    // asked for from now on are not started yet, only noted in the order
    // they were asked for - their handles exist at once, "not available",
    // as for any provider not answering yet.
    void holdStarts();
    // ... and now started: the first at once, each next `gapMs` later
    // (USHELLNT_PROVIDER_START_GAP_MS overrides it), so their processes do
    // not load at the same moment. Asked for from now on: started at once,
    // as always.
    void releaseStarts(int gapMs = 100);
    bool holdingStarts() const { return m_holding; }
    // Providers asked for and not started yet (holdStarts, or waiting their
    // turn after releaseStarts).
    QStringList pendingStarts() const;

    // The plugins were read anew (Host::rescanRegistry: one turned off or on
    // in the plugin index, installed, removed, kept out by the
    // administrator's policy). A provider no loaded plugin needs any more -
    // turned off itself, or every plugin that asked for one of its services
    // turned off - ends now and stays stopped: not restarted, no crash
    // counted, not started by releaseStarts() or wake(); its services read
    // "not available" meanwhile. One needed again (it, or a plugin that
    // asked for it, turned on) starts again - after the held starts, if they
    // still wait. Who asked is noted with each get() (Caller): the core's
    // own asks (Kiosk, Scratchpads, the core's QML ...) and code from no
    // plugin known always count, so a provider the core uses never stops.
    // `stopped`, `started`: the provider ids, for the log.
    void pluginsChanged(QStringList *stopped = nullptr, QStringList *started = nullptr);
    // Stopped by pluginsChanged() and not started again since (tests, status).
    bool providerParked(const QString &pluginId) const;
    // A provider `m` that never ran this session, one of whose interfaces
    // was asked for while no provider of it was loaded (turned off since
    // the start): that handle answers "not available" until the shell
    // starts again - its replica cannot move to another node (the plugin
    // index says so on the provider's card).
    bool waitsForRestart(const Manifest &m) const;
    // Who asked for interface `name`, major `major` so far (tests): plugin
    // ids, sorted, and "core" for the core's own asks.
    QStringList askedBy(const QString &name, int major) const;

    // A switch from the layout for the providers whose interface has the
    // slot `slot(bool)` (windows/1.5 setProgressNextToExplorer): called on
    // every such replica now, and again after each (re)connect. Interfaces
    // without it are left alone; an older provider never hears of it.
    void setProviderSwitch(const QByteArray &slot, bool on);

signals:
    // A handle was given out for the first time.
    void handedOut(const QString &name, int major);

private:
    struct Provider;
    struct Handle;

    Provider *providerFor(const QString &name, int major, int *minor);
    void startProvider(Provider *p);
    // Whether a loaded plugin (or the core) still needs `p` (pluginsChanged).
    bool needed(const Provider *p) const;
    // Ends `p` for pluginsChanged(), and starts it again.
    void park(Provider *p);
    void unpark(Provider *p);
    void startNextPending();
    void onProviderFinished(Provider *p, int exitCode);
    void onProviderHung(Provider *p);
    void onProviderUnsettled(Provider *p);
    void challengeProvider(Provider *p);
    void refuseProvider(Provider *p, const QString &why);
    void sendInterest(Handle *h, bool force = false);
    void sendSwitches(Handle *h);
    QObject *createProxy(QQmlEngine *engine, Handle *h);
    QString libraryPath(const Manifest &m) const;

    const PluginRegistry &m_plugins;
    QHash<QString, Provider *> m_providers; // by plugin id
    QHash<QString, Handle *> m_handles;     // by "name/major"
    QRemoteObjectNode *m_nowhere = nullptr; // for interfaces nobody provides
    ForegroundGate *m_noGate = nullptr;     // ... and their proxies
    bool m_quitting = false;
    bool m_quiet = false;
    bool m_away = false;
    bool m_saving = false;
    QHash<QByteArray, bool> m_switches; // setProviderSwitch, by slot name
    QElapsedTimer m_clock;     // from the registry's making (in the host's start-up)
    bool m_holding = false;          // holdStarts() until releaseStarts()
    QList<Provider *> m_pending;     // asked for, not started yet, in order
    QTimer *m_pendingTimer = nullptr; // the gap between two of them
    bool m_allAnswered = false; // "every service in use answers" logged once
};
