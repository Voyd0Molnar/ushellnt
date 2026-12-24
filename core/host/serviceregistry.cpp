// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "serviceregistry.h"

#include "caller.h"
#include "interfaces.h"
#include "kiosk.h"
#include "noexplorer.h"
#include "pluginregistry.h"
#include "startuptimeline.h"
#include "rep_providerauth_1_0_replica.h"

#include <ushellnt/authproof.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QProcess>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QRandomGenerator>
#include <QRemoteObjectNode>
#include <QRemoteObjectPendingCall>
#include <QRemoteObjectReplica>
#include <QSet>
#include <QTimer>

#include <utility>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcServices, "ushellnt.services")

namespace {

ServiceRegistry *g_instance = nullptr;

// The core asks each provider node whether it still answers this often. A
// process that ends is noticed at once (its pipe breaks, QProcess says so);
// the heartbeat is only for one alive but stuck, and that one gets kHungMs
// anyway - so not 300 ms, which woke every provider and the core three times a
// second each, at rest, all day (docs/power.md). USHELLNT_PROVIDER_HEARTBEAT_MS
// shortens it (tests).
constexpr int kHeartbeatMs = 3000;
constexpr int kFirstBackoffMs = 1000;
constexpr int kMaxBackoffMs = 60000;   // a run this long also resets the back-off
constexpr int kMaxCrashes = 5;         // ... in
constexpr qint64 kCrashWindowMs = 10 * 60 * 1000;
// A provider that is alive but stops answering (its replicas go "suspect":
// the heartbeat gets no reply) is ended and started again like a crash.
// Longer than the longest call a provider may block on (starting a stopped
// VM or container: 30 s), so slow but honest work is never cut short.
// USHELLNT_PROVIDER_HUNG_MS shortens it (tests).
constexpr int kHungMs = 45000;

// A provider process proves within this that it knows its launch's secret
// (counted from the handshake's question, not from the process's start, so
// a slow start is not a failure; one late is started again, not refused).
// USHELLNT_PROVIDER_AUTH_MS changes it (tests).
constexpr int kAuthMs = 2000;

// A provider process that runs but whose services never come: its
// handshake never began (the core's connection to it stalled), or it proved
// itself and still offers nothing the bars asked for. Nothing else ends that
// - the heartbeat watches only a connection that was made - so the bars
// would wait for it until the shell restarts. Ended and started again the
// crash way. Counted from the process's start for the handshake (a cold
// start on a busy machine is slow) and from its proof for the services
// (longer than USHELLNT_MOCK_START_DELAY_MS, at most 10 s, which tests use
// for a slow provider). USHELLNT_PROVIDER_SETTLE_MS changes the second; the
// first is twice it.
constexpr int kSettleMs = 20000;

int authMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_PROVIDER_AUTH_MS", &ok);
    return ok && ms > 0 ? ms : kAuthMs;
}

// Not a service: the handshake's own interface, never handed to QML.
const QLatin1String kAuthInterface("providerauth");

int heartbeatMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_PROVIDER_HEARTBEAT_MS", &ok);
    return ok && ms > 0 ? ms : kHeartbeatMs;
}

int hungMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_PROVIDER_HUNG_MS", &ok);
    return ok && ms > 0 ? ms : kHungMs;
}

int settleMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_PROVIDER_SETTLE_MS", &ok);
    return ok && ms > 0 ? ms : kSettleMs;
}

const char *stateName(QRemoteObjectReplica::State s)
{
    switch (s) {
    case QRemoteObjectReplica::Uninitialized: return "uninitialized";
    case QRemoteObjectReplica::Default: return "default";
    case QRemoteObjectReplica::Valid: return "available";
    case QRemoteObjectReplica::Suspect: return "suspect";
    case QRemoteObjectReplica::SignatureMismatch: return "signature mismatch";
    }
    return "?";
}

// QML source of a proxy for one replica class: every property, method and
// signal the interface declares, forwarded, plus `available`. Built from the
// metaobject, so it follows every .rep file without generated code.
// The calls of an interface that need a permission (Caller), and which.
// Those that start something on the computer - an app, a file with its
// app, a jump list's task, a remote host's session - need "launch"
// (settings pages need none, as with links). Those that act on other apps'
// windows - close, hide, move or minimise one, press its thumbnail buttons
// - need "windows"; reading the list, bringing a window to the front and
// going through an app's windows (what a click on a taskbar button does)
// need nothing. Ending a window's process needs "processes" as well. The
// calls only the core makes, through its own replica and never a proxy,
// are "internal": a plugin may not flip Explorer's progress, ask Windows
// for access to its notifications or take one out of Windows' list.
QStringList permissionsFor(const QString &interfaceName, const QByteArray &method)
{
    static const QHash<QString, QList<QByteArray>> launching = {
        {QStringLiteral("windows"), {"launch", "launchElevated", "launchWithFiles"}},
        {QStringLiteral("recent"), {"open", "runTask"}},
        {QStringLiteral("remotes"), {"open"}},
        {QStringLiteral("files"), {"open", "reveal"}},
    };
    static const QHash<QString, QList<QByteArray>> managing = {
        {QStringLiteral("windows"),
         {"minimize", "restore", "maximize", "close", "terminate", "place", "setHidden", "slideIn", "slideAway",
          "clickThumbButton"}},
    };
    static const QHash<QString, QList<QByteArray>> ending = {
        {QStringLiteral("windows"), {"terminate"}},
    };
    static const QHash<QString, QList<QByteArray>> internal = {
        {QStringLiteral("windows"), {"setProgressNextToExplorer"}},
        {QStringLiteral("notifications"), {"requestAccess", "remove"}},
    };
    if (internal.value(interfaceName).contains(method))
        return {QStringLiteral("internal")};
    // Never in kiosk mode, whoever asks: what starts something else than
    // the kiosk's apps (as administrator, with files, a recent file, a
    // remote session, whatever a tray icon or its menu opens, a page of
    // Settings), and what changes the computer for the next visitor (its
    // network, other programs). windows.launch() is asked about its app
    // (permitLaunch).
    static const QHash<QString, QList<QByteArray>> notKiosk = {
        {QStringLiteral("windows"), {"launchElevated", "launchWithFiles", "terminate"}},
        {QStringLiteral("recent"), {"open", "runTask"}},
        {QStringLiteral("remotes"), {"open"}},
        {QStringLiteral("files"), {"search", "describe", "open", "reveal"}},
        {QStringLiteral("tray"), {"activate", "doubleClick", "middleClick", "contextMenu"}},
        {QStringLiteral("network"), {"connectWifi", "disconnectWifi", "setRadio"}},
        {QStringLiteral("office"), {"connectVpn", "disconnectVpn", "reconnectDrive", "cancelJob", "openSettings"}},
        {QStringLiteral("security"), {"openSettings"}},
        {QStringLiteral("processes"), {"end", "kill", "setPriority", "reveal"}},
        {QStringLiteral("keyboard"), {"changePassword"}},
        {QStringLiteral("apps"), {"pin", "unpin"}},
    };
    QStringList needs;
    if (notKiosk.value(interfaceName).contains(method))
        needs << QStringLiteral("notKiosk");
    if (launching.value(interfaceName).contains(method))
        needs << QStringLiteral("launch");
    if (managing.value(interfaceName).contains(method))
        needs << QStringLiteral("windows");
    if (ending.value(interfaceName).contains(method))
        needs << QStringLiteral("processes");
    return needs;
}

// The proxy reaches its replica and gate through its own context (set in
// createProxy), not through properties: a plugin holding the proxy cannot
// take the replica and call it past the checks. C++ finds both as dynamic
// properties ("replica", "gate"), which QML does not see.
QString proxySource(const QMetaObject *mo, const QString &interfaceName)
{
    const QMetaObject &base = QRemoteObjectReplica::staticMetaObject;
    QString qml = QStringLiteral("import QtQml\n\nQtObject {\n"
                                 "    id: proxy\n"
                                 "    readonly property bool available: replica.state === %1\n")
                      .arg(int(QRemoteObjectReplica::Valid));
    QSet<QByteArray> notifySignals, done;
    for (int i = base.propertyCount(); i < mo->propertyCount(); ++i) {
        const QMetaProperty p = mo->property(i);
        qml += QStringLiteral("    readonly property var %1: replica.%1\n").arg(QLatin1String(p.name()));
        if (p.hasNotifySignal())
            notifySignals.insert(p.notifySignal().name());
    }
    QString handlers;
    for (int i = base.methodCount(); i < mo->methodCount(); ++i) {
        const QMetaMethod m = mo->method(i);
        const QByteArray name = m.name();
        if (m.access() != QMetaMethod::Public || done.contains(name))
            continue;
        done.insert(name);
        if (m.methodType() == QMetaMethod::Signal) {
            if (notifySignals.contains(name))
                continue;
            QStringList params;
            for (int a = 0; a < m.parameterCount(); ++a)
                params << QStringLiteral("var p%1").arg(a);
            qml += QStringLiteral("    signal %1(%2)\n").arg(QLatin1String(name), params.join(QStringLiteral(", ")));
            // Signal to signal, wired once: no Connections object in a
            // property that would hand out its target (the replica).
            handlers += QStringLiteral("        replica.%1.connect(proxy.%1)\n").arg(QLatin1String(name));
        } else if (const QStringList permissions = permissionsFor(interfaceName, name); !permissions.isEmpty()) {
            // Refused (the plugin's manifest lacks one of them): nothing
            // happens. Checked in order, so a refusal names the first missing.
            QStringList checks;
            for (const QString &permission : permissions)
                checks << QStringLiteral("!gate.permit(\"%1\")").arg(permission);
            if (interfaceName == QLatin1String("windows") && name == "launch")
                checks << QStringLiteral("!gate.permitLaunch(String(args[0]))");
            else if (interfaceName == QLatin1String("windows") && name == "launchWithFiles")
                checks << QStringLiteral("!gate.permitLaunch(String(args[0]), true)");
            qml += QStringLiteral("    function %1(...args) { if (%2) return undefined; "
                                  "gate.allow(); return replica.%1(...args) }\n")
                       .arg(QLatin1String(name), checks.join(QStringLiteral(" || ")));
        } else {
            qml += QStringLiteral("    function %1(...args) { gate.allow(); return replica.%1(...args) }\n")
                       .arg(QLatin1String(name));
        }
    }
    if (!handlers.isEmpty())
        qml += QStringLiteral("    Component.onCompleted: {\n%1    }\n").arg(handlers);
    return qml + QStringLiteral("}\n");
}

} // namespace

void ForegroundGate::allow() const
{
#ifdef Q_OS_WIN
    if (pid > 0)
        AllowSetForegroundWindow(DWORD(pid));
#endif
}

bool ForegroundGate::permit(const QString &permission) const
{
    if (permission == QLatin1String("internal"))
        return Caller::internal(QStringLiteral("a provider call the shell keeps for itself"));
    if (permission == QLatin1String("notKiosk")) {
        if (Kiosk *kiosk = Kiosk::instance(); kiosk && kiosk->active()) {
            qCInfo(lcServices) << "refused in kiosk mode: a service's call that leads out of the kiosk's apps";
            return false;
        }
        return true;
    }
    return Caller::allow(permission);
}

bool ForegroundGate::permitLaunch(const QString &appId, bool withFiles) const
{
    const Kiosk *kiosk = Kiosk::instance();
    // Without Explorer an app from the Store cannot start: said, not tried.
    if (!kiosk || !kiosk->active() || kiosk->apps().contains(appId))
        return !NoExplorer::instance() || !NoExplorer::instance()->holdBack(appId, withFiles);
    qCInfo(lcServices).noquote() << "refused in kiosk mode: starting" << appId;
    return false;
}

struct ServiceRegistry::Provider
{
    Manifest manifest; // a copy: the registry may be read anew (PluginIndex) while it runs
    QString address;
    QProcess *process = nullptr;
    QRemoteObjectNode *node = nullptr;
    ForegroundGate *gate = nullptr;
    QTimer *restartTimer = nullptr;
    QTimer *hungTimer = nullptr; // runs while a replica of it is "suspect"
    QTimer *settleTimer = nullptr; // from its start, then its proof, until its services answer
    int backoffMs = kFirstBackoffMs;
    qint64 startedAt = 0;
    QList<qint64> crashes;
    bool disabled = false;
    // The handshake (docs/plugin-api.md, "Provider authentication"): a new
    // secret per launch, written to the process's standard input; the
    // services count only once the process proved it knows it.
    QByteArray secret;
    quint64 launch = 0;          // which launch a late answer belongs to
    ProviderAuthV1_0Replica *auth = nullptr;
    QTimer *authTimer = nullptr; // runs while the answer is awaited
    QElapsedTimer authAsked;     // ... since this
    bool authExtended = false;   // the core itself was busy: one more wait given
    bool verified = false;       // this launch proved itself
    bool refused = false;        // ended for failing it: not started again
    // Ended because no plugin that is on needs it (pluginsChanged): not a
    // crash, never restarted, until a plugin needs it again.
    bool parked = false;
};

struct ServiceRegistry::Handle
{
    QString key;      // "sysstats/1"
    QString version;  // "sysstats/1.0"
    QString provider; // plugin id, empty if none
    QRemoteObjectReplica *replica = nullptr;
    QObject *proxy = nullptr; // what QML gets
    QSet<QString> lasting;                  // asked for without an owner
    QHash<QObject *, QStringList> owned;    // ... and by owners still alive
    QStringList sent;                       // what the provider was told last
    ForegroundGate *gate = nullptr;
    // Who asked for it (Caller::current at get()): plugin ids, and whether
    // the core did (or code of no known plugin) - then it is always needed.
    QSet<QString> askedBy;
    bool askedByCore = false;

    QStringList interest() const
    {
        QSet<QString> all = lasting;
        for (const QStringList &groups : owned)
            for (const QString &g : groups)
                all.insert(g);
        QStringList list(all.begin(), all.end());
        list.sort();
        return list;
    }
};

ServiceRegistry::ServiceRegistry(const PluginRegistry &plugins, QObject *parent)
    : QObject(parent), m_plugins(plugins)
{
    g_instance = this;
    m_clock.start();
    m_nowhere = new QRemoteObjectNode(this);
    m_noGate = new ForegroundGate(this);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { m_quitting = true; });
}

ServiceRegistry::~ServiceRegistry()
{
    m_quitting = true;
    // The QML proxies before the replicas their bindings read.
    for (Handle *h : std::as_const(m_handles))
        delete h->proxy;
    endAll();
    for (Provider *p : std::as_const(m_providers))
        delete p;
    qDeleteAll(m_handles);
    if (g_instance == this)
        g_instance = nullptr;
}

void ServiceRegistry::holdStarts()
{
    m_holding = true;
}

void ServiceRegistry::releaseStarts(int gapMs)
{
    // Not held (Host::Options::startProvidersAtOnce): nothing waits, and
    // the timeline still learns that every provider asked for started.
    m_holding = false;
    bool ok = false;
    const int fromEnv = qEnvironmentVariableIntValue("USHELLNT_PROVIDER_START_GAP_MS", &ok);
    if (ok && fromEnv >= 0)
        gapMs = fromEnv;
    if (!m_pendingTimer) {
        m_pendingTimer = new QTimer(this);
        m_pendingTimer->setSingleShot(true);
        connect(m_pendingTimer, &QTimer::timeout, this, &ServiceRegistry::startNextPending);
    }
    if (m_pendingTimer->isActive())
        return; // released already, the rest under way
    m_pendingTimer->setInterval(qMax(0, gapMs));
    if (!m_pending.isEmpty())
        qCInfo(lcServices).noquote() << m_pending.size() << "provider(s) asked for by the bars start now," << gapMs
                                     << "ms apart";
    startNextPending();
}

void ServiceRegistry::startNextPending()
{
    if (m_quitting) {
        m_pending.clear();
        return;
    }
    while (!m_pending.isEmpty()) {
        Provider *p = m_pending.takeFirst();
        // Started meanwhile some other way (wake()): not twice. Stopped
        // since (pluginsChanged): no plugin that is on needs it.
        if (p->process || p->parked)
            continue;
        startProvider(p);
        break;
    }
    if (!m_pending.isEmpty()) {
        m_pendingTimer->start();
        return;
    }
    StartupTimeline::mark(StartupTimeline::kProvidersStarted);
    // Nothing the bars asked for has a provider (a clock and nothing
    // else): every service in use "answers" already.
    if (!m_allAnswered && allAvailable()) {
        m_allAnswered = true;
        StartupTimeline::mark(StartupTimeline::kServices);
    }
}

QStringList ServiceRegistry::pendingStarts() const
{
    QStringList ids;
    for (const Provider *p : m_pending)
        ids << p->manifest.id;
    return ids;
}

int ServiceRegistry::endAll()
{
    m_quitting = true;
    m_pending.clear();
    if (m_pendingTimer)
        m_pendingTimer->stop();
    int ended = 0;
    for (Provider *p : std::as_const(m_providers)) {
        if (p->process && p->process->state() != QProcess::NotRunning) {
            // Providers keep no user data, and on Windows terminate() only
            // posts WM_CLOSE, which windowless providers never see: end
            // them at once instead of waiting.
            p->process->disconnect(this);
            p->process->kill();
            p->process->waitForFinished(1000);
            ++ended;
        }
    }
    return ended;
}

int ServiceRegistry::running() const
{
    int n = 0;
    for (const Provider *p : std::as_const(m_providers))
        if (p->process && p->process->state() != QProcess::NotRunning)
            ++n;
    return n;
}

ServiceRegistry *ServiceRegistry::instance()
{
    return g_instance;
}

ServiceRegistry::Provider *ServiceRegistry::providerFor(const QString &name, int major, int *minor)
{
    const Manifest *best = nullptr;
    int bestPriority = 0, bestMinor = 0;
    for (const Manifest *m : m_plugins.ofKind(QStringLiteral("provider"))) {
        for (const QJsonValue &v : m->json.value(QStringLiteral("provides")).toArray()) {
            const QJsonObject p = v.toObject();
            const QStringList version = p.value(QStringLiteral("version")).toString().split(QLatin1Char('.'));
            if (p.value(QStringLiteral("service")).toString() != name || version.value(0).toInt() != major)
                continue;
            const int priority = p.value(QStringLiteral("priority")).toInt();
            if (!best || priority > bestPriority) {
                best = m;
                bestPriority = priority;
                bestMinor = version.value(1).toInt();
            }
        }
    }
    if (!best)
        return nullptr;
    *minor = bestMinor;
    if (Provider *existing = m_providers.value(best->id))
        return existing;

    auto *p = new Provider;
    p->manifest = *best;
    // Unique per host process, so two hosts (tests) never meet; and not
    // to be guessed: a process of another user that made a pipe (a socket
    // in /tmp) of this name first would be the provider the host believes.
    // The name goes to the provider on its command line only.
    p->address = QStringLiteral("local:ushellnt-%1-%2-%3")
                     .arg(QCoreApplication::applicationPid())
                     .arg(best->id)
                     .arg(QRandomGenerator::system()->generate64(), 16, 16, QLatin1Char('0'));
    p->gate = new ForegroundGate(this);
    p->node = new QRemoteObjectNode(this);
    p->node->setHeartbeatInterval(heartbeatMs());
    p->restartTimer = new QTimer(this);
    p->restartTimer->setSingleShot(true);
    connect(p->restartTimer, &QTimer::timeout, this, [this, p] { startProvider(p); });
    p->hungTimer = new QTimer(this);
    p->hungTimer->setSingleShot(true);
    p->hungTimer->setInterval(hungMs());
    connect(p->hungTimer, &QTimer::timeout, this, [this, p] { onProviderHung(p); });
    p->settleTimer = new QTimer(this);
    p->settleTimer->setSingleShot(true);
    connect(p->settleTimer, &QTimer::timeout, this, [this, p] { onProviderUnsettled(p); });
    p->authTimer = new QTimer(this);
    p->authTimer->setSingleShot(true);
    p->authTimer->setInterval(authMs());
    connect(p->authTimer, &QTimer::timeout, this, [this, p] {
        // Fired well after its time: this thread was busy (QML compiled at
        // start-up, a slow machine), and the answer may be waiting unread.
        // That is the core's lateness, not the provider's: once, wait again.
        if (!p->authExtended && p->authAsked.elapsed() > p->authTimer->interval() + 250) {
            p->authExtended = true;
            p->authTimer->start();
            return;
        }
        // Silence is not a wrong answer: a process too slow to answer (a
        // cold start on a busy laptop, many providers starting at once)
        // knows nothing an impostor would not. Ended and started again the
        // crash way (the back-off, at most kMaxCrashes); only a wrong answer
        // or services offered early end it for good.
        qCWarning(lcServices).noquote() << "provider" << p->manifest.id << "did not answer the handshake within"
                                        << p->authTimer->interval() << "ms - ending it to start it again";
        if (p->process && p->process->state() != QProcess::NotRunning)
            p->process->kill(); // finished() follows: onProviderFinished
    });
    // The handshake's replica: valid again with every launch (the node
    // reconnects to the same address), and each time asked anew.
    p->auth = new ProviderAuthV1_0Replica;
    p->auth->setParent(this);
    p->auth->setNode(p->node);
    connect(p->auth, &QRemoteObjectReplica::stateChanged, this,
            [this, p](QRemoteObjectReplica::State state, QRemoteObjectReplica::State) {
                if (state == QRemoteObjectReplica::Valid)
                    challengeProvider(p);
            });
    m_providers.insert(best->id, p);
    if (m_holding || !m_pending.isEmpty()) {
        // The bars are being made (holdStarts), or others asked before it
        // still wait their turn: after them.
        m_pending.append(p);
        qCInfo(lcServices).noquote() << "provider" << best->id << "starts once the bars drew";
    } else {
        startProvider(p);
    }
    p->node->connectToNode(QUrl(p->address)); // retries until the provider listens
    return p;
}

QString ServiceRegistry::libraryPath(const Manifest &m) const
{
    const QString base = m.entry.value(QStringLiteral("library")).toString();
#ifdef Q_OS_WIN
    const QString file = base + QStringLiteral(".dll");
#elif defined(Q_OS_MACOS)
    const QString file = QStringLiteral("lib") + base + QStringLiteral(".dylib");
#else
    const QString file = QStringLiteral("lib") + base + QStringLiteral(".so");
#endif
    // Next to its manifest (installed plugins), else next to the program
    // (official plugins and development builds).
    for (const QString &dir : {m.folder, QCoreApplication::applicationDirPath()}) {
        const QString path = QDir(dir).absoluteFilePath(file);
        if (QFileInfo::exists(path))
            return path;
    }
    return QString();
}

void ServiceRegistry::startProvider(Provider *p)
{
    // Not after crashes, not while the shell leaves, and not when no plugin
    // that is on needs it (its restart timer, wake(), the held starts).
    if (p->disabled || p->parked || m_quitting)
        return;
    const Manifest &m = p->manifest;
    const QString library = libraryPath(m);
    if (m.entry.value(QStringLiteral("library")).toString().isEmpty() || library.isEmpty()) {
        qCWarning(lcServices).noquote() << m.id << "has no library to run (QML providers come later)";
        p->disabled = true;
        return;
    }
#ifdef Q_OS_WIN
    const QString exe = QStringLiteral("ushellnt-provider.exe");
#else
    const QString exe = QStringLiteral("ushellnt-provider");
#endif
    if (p->process)
        p->process->deleteLater(); // may still be inside one of its signals
    p->process = new QProcess(this);
    p->process->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(p->process, &QProcess::finished, this,
            [this, p](int exitCode, QProcess::ExitStatus) { onProviderFinished(p, exitCode); });
    // A process that cannot be started never emits finished().
    connect(p->process, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        qCWarning(lcServices).noquote() << "cannot start" << p->process->program() << ":" << p->process->errorString();
        onProviderFinished(p, -1);
    });
    p->startedAt = QDateTime::currentMSecsSinceEpoch();
    // A new secret, and nothing it sends counts before it proves it.
    p->secret = UShellNT::AuthProof::random(UShellNT::AuthProof::kSecretBytes);
    ++p->launch;
    p->verified = false;
    if (p->authTimer)
        p->authTimer->stop();
    // A new process gets its own time to answer: the old one's replicas
    // may have turned "suspect" only after it ended.
    if (p->hungTimer)
        p->hungTimer->stop();
    // Connected before start(): on Windows started() comes from inside it.
    connect(p->process, &QProcess::started, this, [p] { p->gate->pid = p->process->processId(); });
    p->process->start(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(exe),
                      {QStringLiteral("--library"), library,
                       QStringLiteral("--manifest"), QDir(m.folder).absoluteFilePath(QStringLiteral("plugin.json")),
                       QStringLiteral("--address"), p->address,
                       QStringLiteral("--parent"), QString::number(QCoreApplication::applicationPid())});
    // The secret on its standard input, then closed: never on the command
    // line or in the environment, which other processes may read. Written
    // before it runs, it waits in the pipe (QProcess's own pattern).
    p->process->write(UShellNT::AuthProof::secretLine(p->secret));
    p->process->closeWriteChannel();
    qCInfo(lcServices).noquote() << "started provider" << m.id;
    p->settleTimer->start(2 * settleMs()); // until its handshake: a cold start may be slow
}

// The provider's handshake object answers (a new launch, or the first
// connection): it sent its nonce with it. One round trip: this side's proof
// over that nonce and a nonce of its own go out together; the provider
// publishes its services only if this proof is right, and they count here
// only if its answer is (docs/plugin-api.md, "Provider authentication").
void ServiceRegistry::challengeProvider(Provider *p)
{
    using namespace UShellNT;
    if (m_quitting || p->verified || p->refused || !p->process || p->process->state() == QProcess::NotRunning
        || p->authTimer->isActive())
        return;
    const QByteArray providerNonce = p->auth->providerNonce();
    if (providerNonce.size() != AuthProof::kNonceBytes) {
        refuseProvider(p, QStringLiteral("sent no nonce"));
        return;
    }
    const QByteArray hostNonce = AuthProof::random(AuthProof::kNonceBytes);
    const QByteArray expected = AuthProof::proof(p->secret, AuthProof::kProviderLabel, hostNonce);
    const quint64 launch = p->launch;
    QRemoteObjectPendingReply<QByteArray> reply =
        p->auth->challenge(hostNonce, AuthProof::proof(p->secret, AuthProof::kHostLabel, providerNonce));
    auto *watcher = new QRemoteObjectPendingCallWatcher(reply, this);
    p->authAsked.start();
    p->authExtended = false;
    p->authTimer->start();
    connect(watcher, &QRemoteObjectPendingCallWatcher::finished, this,
            [this, p, launch, expected](QRemoteObjectPendingCallWatcher *w) {
                w->deleteLater();
                if (m_quitting || launch != p->launch || p->refused)
                    return; // an answer from a process gone since
                p->authTimer->stop();
                const QByteArray answer = w->error() == QRemoteObjectPendingCall::NoError
                                              ? w->returnValue().toByteArray()
                                              : QByteArray();
                if (!AuthProof::same(answer, expected)) {
                    refuseProvider(p, answer.isEmpty() ? QStringLiteral("refused the handshake")
                                                       : QStringLiteral("answered the handshake wrongly"));
                    return;
                }
                p->verified = true;
                qCInfo(lcServices).noquote() << "provider" << p->manifest.id << "proved itself";
                p->settleTimer->start(settleMs()); // now its services
            });
}

// Failed the handshake: not the process this core started (or not one that
// knows this launch's secret). Ended, said, and not started again - unlike a
// crash, a restart would change nothing.
void ServiceRegistry::refuseProvider(Provider *p, const QString &why)
{
    if (p->refused || m_quitting)
        return;
    p->refused = true;
    p->disabled = true;
    p->verified = false;
    p->authTimer->stop();
    p->restartTimer->stop();
    p->hungTimer->stop();
    p->settleTimer->stop();
    qCWarning(lcServices).noquote() << "provider" << p->manifest.id << "failed authentication:" << why
                                    << "- ended, not started again";
    if (p->process && p->process->state() != QProcess::NotRunning)
        p->process->kill(); // finished() follows: onProviderFinished
}

// A replica of this provider stayed "suspect" for hungMs(): the process runs
// but its heartbeat gets no answer (a deadlock, an endless loop, a call into
// the system that never returns). Ended here, it goes the crash way: the
// widgets show their calm "not available" meanwhile, and it starts again
// with the usual back-off - or is turned off after too many.
void ServiceRegistry::onProviderHung(Provider *p)
{
    if (m_quitting || !p->process || p->process->state() != QProcess::Running)
        return;
    bool suspect = false;
    for (const Handle *h : std::as_const(m_handles)) {
        if (h->provider != p->manifest.id || !h->replica)
            continue;
        if (h->replica->state() == QRemoteObjectReplica::Valid)
            return; // answered again in the meantime
        suspect = suspect || h->replica->state() == QRemoteObjectReplica::Suspect;
    }
    if (!suspect)
        return; // never connected yet (still starting): not a hang
    // Started again since the timer began (a "suspect" left over from the
    // process before): this process gets its full time from its start.
    const qint64 running = QDateTime::currentMSecsSinceEpoch() - p->startedAt;
    if (running < p->hungTimer->interval()) {
        p->hungTimer->start();
        return;
    }
    qCWarning(lcServices).noquote() << "provider" << p->manifest.id << "has not answered for"
                                    << p->hungTimer->interval() << "ms - ending it to start it again";
    p->process->kill(); // finished() follows: onProviderFinished
}

// The provider runs, but what the bars asked of it does not come
// (settleMs(), see kSettleMs): no handshake yet, or proved and still no
// service. Said with what is missing, then ended and started again: a new
// process makes the core's node connect anew.
void ServiceRegistry::onProviderUnsettled(Provider *p)
{
    if (m_quitting || p->parked || p->refused || !p->process || p->process->state() != QProcess::Running)
        return;
    QStringList missing;
    if (!p->verified) {
        if (p->authTimer->isActive())
            return; // asked and waiting: the handshake's own time decides
        missing << QStringLiteral("the handshake (%1)").arg(QLatin1String(stateName(p->auth->state())));
    } else {
        // Only replicas on its node: one made while it was turned off (on
        // no node) waits for no process, and ending this one would not help.
        for (const Handle *h : std::as_const(m_handles))
            if (h->provider == p->manifest.id && h->replica && h->replica->node() == p->node
                && (h->replica->state() == QRemoteObjectReplica::Default
                    || h->replica->state() == QRemoteObjectReplica::Uninitialized))
                missing << QStringLiteral("%1 (%2)").arg(h->version, QLatin1String(stateName(h->replica->state())));
        if (missing.isEmpty())
            return; // every service answers (or a "suspect" one: the heartbeat's own wait decides)
    }
    qCWarning(lcServices).noquote() << "provider" << p->manifest.id << "runs, but" << missing.join(QStringLiteral(", "))
                                    << (p->verified ? "did not come within" : "did not begin within")
                                    << p->settleTimer->interval() << "ms - ending it to start it again";
    p->process->kill(); // finished() follows: onProviderFinished
}

void ServiceRegistry::onProviderFinished(Provider *p, int exitCode)
{
    if (m_quitting)
        return;
    if (p->hungTimer)
        p->hungTimer->stop();
    if (p->authTimer)
        p->authTimer->stop();
    if (p->settleTimer)
        p->settleTimer->stop();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    p->gate->pid = 0;
    p->verified = false;
    if (p->refused)
        return; // ended for failing the handshake: said in refuseProvider()
    if (now - p->startedAt > kMaxBackoffMs)
        p->backoffMs = kFirstBackoffMs;
    p->crashes.append(now);
    p->crashes.removeIf([now](qint64 t) { return now - t > kCrashWindowMs; });
    if (p->crashes.size() >= kMaxCrashes) {
        p->disabled = true;
        qCWarning(lcServices).noquote() << "provider" << p->manifest.id << "stopped" << p->crashes.size()
                                        << "times in 10 minutes - disabled";
        return;
    }
    qCWarning(lcServices).noquote() << QStringLiteral("provider %1 stopped (exit code %2) - restarting in %3 s")
                                           .arg(p->manifest.id).arg(exitCode).arg(p->backoffMs / 1000);
    p->restartTimer->start(p->backoffMs);
    p->backoffMs = qMin(p->backoffMs * 2, kMaxBackoffMs);
}

int ServiceRegistry::wake()
{
    if (m_quitting)
        return 0;
    int started = 0;
    for (Provider *p : std::as_const(m_providers)) {
        if (p->parked)
            continue; // stopped on purpose (pluginsChanged), not by the sleep
        const bool waiting = p->restartTimer && p->restartTimer->isActive();
        // Disabled with no crash counted: it cannot run here at all (no
        // library), and waking does not change that.
        const bool crashedOut = p->disabled && !p->crashes.isEmpty() && !p->refused;
        if (!crashedOut && !waiting)
            continue; // running: it reconnects on its own
        qCInfo(lcServices).noquote() << "provider" << p->manifest.id << (p->disabled ? "disabled" : "waiting")
                                     << "- started again after waking";
        p->restartTimer->stop();
        p->disabled = false;
        p->crashes.clear();
        p->backoffMs = kFirstBackoffMs;
        startProvider(p);
        ++started;
    }
    return started;
}

bool ServiceRegistry::providerDisabled(const QString &pluginId) const
{
    const Provider *p = m_providers.value(pluginId);
    return p && p->disabled;
}

bool ServiceRegistry::providerRefused(const QString &pluginId) const
{
    const Provider *p = m_providers.value(pluginId);
    return p && p->refused;
}

bool ServiceRegistry::providerParked(const QString &pluginId) const
{
    const Provider *p = m_providers.value(pluginId);
    return p && p->parked;
}

bool ServiceRegistry::waitsForRestart(const Manifest &m) const
{
    if (m_providers.contains(m.id))
        return false; // it ran: it answers what it was asked for
    for (const QJsonValue &v : m.json.value(QStringLiteral("provides")).toArray()) {
        const QJsonObject p = v.toObject();
        const int major = p.value(QStringLiteral("version")).toString().section(QLatin1Char('.'), 0, 0).toInt();
        const Handle *h = m_handles.value(QStringLiteral("%1/%2").arg(p.value(QStringLiteral("service")).toString()).arg(major));
        if (h && h->provider.isEmpty())
            return true;
    }
    return false;
}

QStringList ServiceRegistry::askedBy(const QString &name, int major) const
{
    const Handle *h = m_handles.value(QStringLiteral("%1/%2").arg(name).arg(major));
    if (!h)
        return {};
    QStringList ids(h->askedBy.begin(), h->askedBy.end());
    ids.sort();
    if (h->askedByCore)
        ids.prepend(QStringLiteral("core"));
    return ids;
}

bool ServiceRegistry::needed(const Provider *p) const
{
    const QString &id = p->manifest.id;
    if (!m_plugins.find(id))
        return false; // turned off (or removed) itself
    for (const Handle *h : m_handles) {
        if (h->provider != id)
            continue;
        if (h->askedByCore)
            return true;
        for (const QString &plugin : h->askedBy)
            if (m_plugins.find(plugin))
                return true;
    }
    return false;
}

void ServiceRegistry::park(Provider *p)
{
    p->parked = true;
    m_pending.removeAll(p); // asked for during the start, not started yet: never now
    p->restartTimer->stop();
    p->hungTimer->stop();
    p->authTimer->stop();
    p->settleTimer->stop();
    p->gate->pid = 0;
    p->verified = false;
    // Ended as endAll() does (providers keep no user data; on Windows
    // terminate() only posts WM_CLOSE, which they never see), but without
    // waiting, and cut off first: its end is no crash - no restart, no back-off.
    if (QProcess *process = std::exchange(p->process, nullptr)) {
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
            connect(process, &QProcess::finished, process, &QObject::deleteLater);
            process->kill();
        } else {
            process->deleteLater();
        }
    }
    qCInfo(lcServices).noquote() << "provider" << p->manifest.id
                                 << (m_plugins.find(p->manifest.id) ? "stopped: no plugin that is on needs it"
                                                                    : "stopped: turned off");
}

void ServiceRegistry::unpark(Provider *p)
{
    p->parked = false;
    // The registry was read anew: its manifest may have moved (put back).
    if (const Manifest *m = m_plugins.find(p->manifest.id))
        p->manifest = *m;
    // Turned on again is a new chance, as after waking: crashes before it
    // do not count (a refusal for its handshake still does).
    if (p->disabled && !p->crashes.isEmpty() && !p->refused)
        p->disabled = false;
    p->crashes.clear();
    p->backoffMs = kFirstBackoffMs;
    qCInfo(lcServices).noquote() << "provider" << p->manifest.id << "needed again";
    if (m_holding || !m_pending.isEmpty())
        m_pending.append(p); // the start's held providers first
    else
        startProvider(p);
}

void ServiceRegistry::pluginsChanged(QStringList *stopped, QStringList *started)
{
    if (m_quitting)
        return;
    for (Provider *p : std::as_const(m_providers)) {
        const bool need = needed(p);
        if (!need && !p->parked) {
            park(p);
            if (stopped)
                *stopped << p->manifest.id;
        } else if (need && p->parked) {
            unpark(p);
            if (started)
                *started << p->manifest.id;
        }
    }
    if (stopped)
        stopped->sort();
    if (started)
        started->sort();
}

QObject *ServiceRegistry::get(QQmlEngine *engine, const QString &name, int major, const QStringList &interest,
                             QObject *owner, bool fromQml)
{
    if (name == kAuthInterface) {
        qCWarning(lcServices).noquote() << "the interface" << name << "is the providers' handshake, not a service";
        return nullptr;
    }
    // The names of the user's files: the whole service only for a plugin
    // that asks to read the home folder. Its answers are signals, which
    // everyone holding the handle hears, so it is refused here and not call
    // by call.
    if (fromQml && name == QLatin1String("files")) {
        if (!Caller::allow(QStringLiteral("files")))
            return nullptr;
        if (!Caller::may(QStringLiteral("files"), QStringLiteral("home"))) {
            Caller::refuseCurrent(QStringLiteral("files"), QStringLiteral("its manifest does not ask for the folder \"home\""));
            return nullptr;
        }
    }
    const QString key = QStringLiteral("%1/%2").arg(name).arg(major);
    Handle *h = m_handles.value(key);
    if (!h) {
        int providerMinor = -1;
        Provider *provider = providerFor(name, major, &providerMinor);

        // The highest version both sides know; without a provider, the
        // highest the core knows (it only supplies the defaults).
        const InterfaceVersion *chosen = nullptr;
        for (int i = 0; i < kInterfaceVersionCount; ++i) {
            const InterfaceVersion &v = kInterfaceVersions[i];
            if (name != QLatin1String(v.name) || v.major != major)
                continue;
            if (provider && v.minor > providerMinor)
                continue;
            if (!chosen || v.minor > chosen->minor)
                chosen = &v;
        }
        if (!chosen) {
            qCWarning(lcServices).noquote() << "unknown interface" << key;
            return nullptr;
        }

        h = new Handle;
        h->key = key;
        h->version = QStringLiteral("%1/%2.%3").arg(name).arg(chosen->major).arg(chosen->minor);
        h->provider = provider ? provider->manifest.id : QString();
        h->gate = provider ? provider->gate : nullptr;
        h->replica = chosen->create(provider && !provider->disabled ? provider->node : m_nowhere);
        h->replica->setParent(this);
        QQmlEngine::setObjectOwnership(h->replica, QQmlEngine::CppOwnership);
        h->proxy = createProxy(engine, h);
        connect(h->replica, &QRemoteObjectReplica::stateChanged, this,
                [this, h](QRemoteObjectReplica::State state, QRemoteObjectReplica::State) {
                    // Services before the handshake: not the provider's own
                    // order (it publishes them only after it), so not the
                    // process this core started.
                    if (Provider *p = m_providers.value(h->provider);
                        p && state == QRemoteObjectReplica::Valid && !p->verified) {
                        refuseProvider(p, QStringLiteral("offered %1 before the handshake").arg(h->version));
                        return;
                    }
                    qCInfo(lcServices).noquote() << "service" << h->version << "from"
                                                 << (h->provider.isEmpty() ? QStringLiteral("(none)") : h->provider)
                                                 << stateName(state);
                    if (state == QRemoteObjectReplica::Valid && !h->interest().isEmpty())
                        sendInterest(h, true); // again after every reconnect
                    if (state == QRemoteObjectReplica::Valid)
                        sendSwitches(h);
                    // The start-up's end, as far as the services go: every
                    // one the bars asked for answers (docs/lightness.md).
                    if (state == QRemoteObjectReplica::Valid && !m_allAnswered && m_pending.isEmpty() && !m_holding
                        && allAvailable()) {
                        m_allAnswered = true;
                        qCInfo(lcServices).noquote() << "every service in use answers:" << m_handles.size()
                                                     << "service(s)," << m_clock.elapsed() << "ms after the registry began";
                        StartupTimeline::mark(StartupTimeline::kServices);
                        qCInfo(lcServices).noquote() << StartupTimeline::line();
                    }
                    // Alive but not answering: give it hungMs(), then restart it.
                    if (Provider *p = m_providers.value(h->provider); p && p->hungTimer && !p->parked) {
                        if (state == QRemoteObjectReplica::Suspect && !p->hungTimer->isActive())
                            p->hungTimer->start();
                        else if (state == QRemoteObjectReplica::Valid)
                            p->hungTimer->stop();
                    }
                });
        m_handles.insert(key, h);
        // Asked of a provider that already proved itself: it has its time to
        // offer this one too.
        if (provider && provider->verified && provider->settleTimer && !provider->settleTimer->isActive())
            provider->settleTimer->start(settleMs());
        if (!provider)
            qCWarning(lcServices).noquote() << "no provider for" << h->version;
        emit handedOut(name, major);
    }
    // Who asks (pluginsChanged: a provider only plugins turned off asked for
    // stops). The core's C++, and code of no known plugin, count as the
    // core: never stopped for them.
    {
        const Caller::Who who = fromQml ? Caller::current(owner) : Caller::Who();
        if (who.plugins.isEmpty() || !who.unknown.isEmpty())
            h->askedByCore = true;
        for (const QString &plugin : who.plugins)
            h->askedBy.insert(plugin);
        // Stopped while no plugin that is on needed it: needed now.
        if (Provider *p = m_providers.value(h->provider); p && p->parked && needed(p))
            unpark(p);
    }
    if (owner && !interest.isEmpty()) {
        if (!h->owned.contains(owner))
            connect(owner, &QObject::destroyed, this, [this, h, owner] {
                h->owned.remove(owner);
                if (!m_quitting)
                    sendInterest(h);
            });
        QStringList &groups = h->owned[owner];
        for (const QString &group : interest)
            if (!groups.contains(group))
                groups.append(group);
    } else {
        for (const QString &group : interest)
            h->lasting.insert(group);
    }
    sendInterest(h);
    return h->proxy;
}

QObject *ServiceRegistry::createProxy(QQmlEngine *engine, Handle *h)
{
    if (!engine)
        return nullptr;
    // A local file URL (the file does not exist): with any other scheme the
    // engine treats the component as remote and loads it asynchronously.
    const QString interfaceName = h->version.section(QLatin1Char('/'), 0, 0);
    const QString source = proxySource(h->replica->metaObject(), interfaceName);
    const QUrl url = QUrl::fromLocalFile(QStringLiteral("/ushellnt/services/%1_%2.qml")
                                             .arg(interfaceName, h->version.section(QLatin1Char('/'), 1)));
    // The core's own made-up address: the proxy's code adds no one to a
    // caller (Caller) - the plugin calling it is still on the stack.
    Caller::addNeutralSource(url);
    QObject *gate = h->gate ? h->gate : m_noGate;
    // The replica and the gate only in the proxy's own context, where no
    // plugin reaches them (proxySource()).
    auto *context = new QQmlContext(engine->rootContext());
    context->setContextProperty(QStringLiteral("replica"), h->replica);
    context->setContextProperty(QStringLiteral("gate"), gate);
    QQmlComponent component(engine);
    component.setData(source.toUtf8(), url);
    QObject *proxy = component.create(context);
    if (!proxy) {
        qCWarning(lcServices).noquote() << "cannot build the QML object for" << h->version << ":"
                                        << component.errorString() << "\n" << source;
        delete context;
        return nullptr;
    }
    // For the core's C++ (Kiosk, Scratchpads, Notices, tests):
    // dynamic properties, which QML does not see.
    proxy->setProperty("replica", QVariant::fromValue<QObject *>(h->replica));
    proxy->setProperty("gate", QVariant::fromValue<QObject *>(gate));
    context->setParent(proxy); // goes with it (Qt's own pattern for a context per object)
    proxy->setParent(this);
    QQmlEngine::setObjectOwnership(proxy, QQmlEngine::CppOwnership);
    return proxy;
}

void ServiceRegistry::setQuiet(bool quiet)
{
    if (quiet == m_quiet)
        return;
    m_quiet = quiet;
    for (Handle *h : std::as_const(m_handles))
        sendInterest(h);
}

void ServiceRegistry::setAway(bool away)
{
    if (away == m_away)
        return;
    m_away = away;
    for (Handle *h : std::as_const(m_handles))
        sendInterest(h);
}

void ServiceRegistry::setSaving(bool saving)
{
    if (saving == m_saving)
        return;
    m_saving = saving;
    for (Handle *h : std::as_const(m_handles))
        sendInterest(h);
}

void ServiceRegistry::setProviderSwitch(const QByteArray &slot, bool on)
{
    const auto it = m_switches.constFind(slot);
    if (it != m_switches.cend() && it.value() == on)
        return;
    m_switches.insert(slot, on);
    for (Handle *h : std::as_const(m_handles))
        sendSwitches(h);
}

void ServiceRegistry::sendSwitches(Handle *h)
{
    if (!h->replica || h->replica->state() != QRemoteObjectReplica::Valid)
        return;
    for (auto it = m_switches.cbegin(); it != m_switches.cend(); ++it) {
        if (h->replica->metaObject()->indexOfMethod((it.key() + "(bool)").constData()) < 0)
            continue;
        QMetaObject::invokeMethod(h->replica, it.key().constData(), Q_ARG(bool, it.value()));
    }
}

QStringList ServiceRegistry::interestSent(const QString &name, int major) const
{
    const Handle *h = m_handles.value(QStringLiteral("%1/%2").arg(name).arg(major));
    return h ? h->sent : QStringList();
}

void ServiceRegistry::sendInterest(Handle *h, bool force)
{
    QStringList groups = m_away ? QStringList() : h->interest();
    // Only next to a real interest: alone it would wake a provider nobody
    // asked for.
    if (m_quiet && !groups.isEmpty())
        groups.append(QStringLiteral("quiet"));
    if (m_saving && !groups.isEmpty())
        groups.append(QStringLiteral("saving"));
    if ((groups == h->sent && !force) || h->replica->state() != QRemoteObjectReplica::Valid)
        return;
    // Only interfaces with setInterest(QString, QStringList) take it.
    if (h->replica->metaObject()->indexOfMethod("setInterest(QString,QStringList)") < 0)
        return;
    h->sent = groups;
    QMetaObject::invokeMethod(h->replica, "setInterest", Q_ARG(QString, QStringLiteral("host")),
                              Q_ARG(QStringList, groups));
}

bool ServiceRegistry::allAvailable() const
{
    for (const Handle *h : m_handles) {
        if (h->provider.isEmpty() || h->replica->state() == QRemoteObjectReplica::Valid)
            continue;
        // Stopped because no plugin that is on needs it: not expected to answer.
        if (const Provider *p = m_providers.value(h->provider); p && p->parked)
            continue;
        return false;
    }
    return true;
}

QString ServiceRegistry::notAvailable() const
{
    QStringList lines;
    for (auto it = m_handles.begin(); it != m_handles.end(); ++it) {
        const Handle *h = it.value();
        if (h->provider.isEmpty() || h->replica->state() == QRemoteObjectReplica::Valid)
            continue;
        const Provider *p = m_providers.value(h->provider);
        if (p && p->parked)
            continue;
        const bool running = p && p->process && p->process->state() == QProcess::Running;
        lines << QStringLiteral("%1 from %2: %3, provider %4").arg(it.key(), h->provider,
                                                                     QLatin1String(stateName(h->replica->state())),
                                                                     running ? QStringLiteral("running")
                                                                     : p && m_pending.contains(p)
                                                                         ? QStringLiteral("waiting to start")
                                                                         : QStringLiteral("not running"));
    }
    return lines.isEmpty() ? QStringLiteral("every service answers")
                           : QStringLiteral("not answering: ") + lines.join(QStringLiteral("; "));
}

bool ServiceRegistry::inUse(const QString &name, int major) const
{
    return m_handles.contains(QStringLiteral("%1/%2").arg(name).arg(major));
}

QStringList ServiceRegistry::status() const
{
    QStringList lines;
    for (auto it = m_providers.begin(); it != m_providers.end(); ++it) {
        const Provider *p = it.value();
        const bool running = p->process && p->process->state() == QProcess::Running;
        lines << QStringLiteral("provider %1 %2: %3, %4 crash(es) recently%5")
                     .arg(it.key(), p->manifest.version,
                          running                  ? QStringLiteral("running")
                          : m_pending.contains(p) ? QStringLiteral("waiting to start")
                                                   : QStringLiteral("not running"))
                     .arg(p->crashes.size())
                     .arg(p->refused    ? QStringLiteral(", REFUSED (failed authentication)")
                          : p->disabled ? QStringLiteral(", DISABLED")
                          : p->parked   ? QStringLiteral(", stopped: no plugin that is on needs it")
                                        : QString());
    }
    for (auto it = m_handles.begin(); it != m_handles.end(); ++it) {
        const Handle *h = it.value();
        const bool available = h->replica && h->replica->isReplicaValid();
        // Its provider was started and still has time to answer (or waits
        // for its turn): not missing, only not here yet.
        const Provider *p = m_providers.value(h->provider);
        const bool starting = p && !p->disabled && !p->refused
                              && (m_pending.contains(p) || (p->settleTimer && p->settleTimer->isActive()));
        lines << QStringLiteral("service %1 from %2: %3")
                     .arg(h->version, h->provider.isEmpty() ? QStringLiteral("(nobody)") : h->provider,
                          available  ? QStringLiteral("available")
                          : starting ? QStringLiteral("starting")
                                     : QStringLiteral("not available"));
    }
    lines.sort();
    return lines;
}
