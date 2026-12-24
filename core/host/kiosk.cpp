// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "kiosk.h"
#include "hookthread.h"
#include "windowlook.h"

#include "edition.h"
#include "hermetic.h"
#include "hotkey.h"
#include "shortcuts.h"
#include "layouteditor.h"
#include "noexplorer.h"
#include "panels.h"
#include "shellstate.h"
#include "sounds.h"
#include "taskbar.h"

#include <QAbstractItemModel>
#include <QCryptographicHash>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QQuickView>
#include <QRemoteObjectReplica>
#include <QScreen>

#ifdef Q_OS_WIN
#  include "registrykey.h"
#  include <QSettings>
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcKiosk, "ushellnt.kiosk")

namespace {

Kiosk *g_instance = nullptr;
constexpr int kWrongTries = 5;
constexpr int kFirstLockOutMs = 30000;
constexpr int kMaxLockOutDoublings = 5; // 30 s .. 16 min
constexpr int kMinIterations = 1000;
constexpr int kMaxIterations = 10000000; // a stored count above this is refused, not run
const QLatin1StringView kPbkdf2Prefix("pbkdf2-sha256$");

int iterationsToWrite()
{
    bool ok = false;
    const int env = qEnvironmentVariableIntValue("USHELLNT_KIOSK_ITERATIONS", &ok);
    return ok ? qBound(kMinIterations, env, kMaxIterations) : Kiosk::kIterations;
}

// Equal bytes, in time that does not depend on where they differ.
bool sameBytes(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

int tickMs()
{
    const int env = qEnvironmentVariableIntValue("USHELLNT_KIOSK_TICK_MS"); // tests
    return env > 0 ? env : 3000;
}

// Tests: no keyboard hook, no taskbar - nothing of the
// machine's own changes.
[[maybe_unused]] bool dryRun()
{
    return Hermetic::set("USHELLNT_KIOSK_DRYRUN");
}

// An app that was just started gets time to show a window.
int relaunchWaitMs()
{
    return qEnvironmentVariableIsSet("USHELLNT_KIOSK_TICK_MS") ? tickMs() * 2 : 20000;
}

#ifdef Q_OS_WIN
bool resetThisIdle = false; // one reset per idle stretch

// The Windows key: swallowed, so Start and Win+anything stay closed. Runs
// on the hook's own thread (hookthread.h): touches nothing but the key.
LRESULT CALLBACK swallowWindowsKey(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION) {
        const auto *k = reinterpret_cast<KBDLLHOOKSTRUCT *>(lParam);
        if (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN)
            return 1;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool isAdministrator()
{
    BOOL member = FALSE;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    PSID admins = nullptr;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins)) {
        CheckTokenMembership(nullptr, admins, &member);
        FreeSid(admins);
    }
    return member;
}

// Where Group Policy's user part puts DisableTaskMgr (read only, except in
// the GitHub edition's "policies" below).
const QString kSystemPolicies = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System");
#endif

// The GitHub edition's "policies" (Edition "kiosk-policies"): kiosk mode
// writes the per-user policies itself - no Task Manager, no Run box, no
// Control Panel or Settings - and puts back what was there when it ends.
// What each value was before is kept in <state>/kiosk-policies.json, so a
// crash or a power cut still ends in the user's own values at the next
// start with kiosk mode off. USHELLNT_KIOSK_POLICIES_DRYRUN names a JSON
// file standing for the values ({ "System/DisableTaskMgr": 1, ... }) in
// tests; with USHELLNT_KIOSK_DRYRUN and no such file nothing is touched.
struct Policy
{
    const char *key; // under HKCU\Software\Microsoft\Windows\CurrentVersion\Policies
    const char *name;
};
constexpr Policy kPolicies[] = {{"System", "DisableTaskMgr"}, {"Explorer", "NoRun"}, {"Explorer", "NoControlPanel"}};

QString policiesDryRun()
{
    // No stand-in of its own in a hermetic run: dryRun() keeps the registry out.
    return qEnvironmentVariable("USHELLNT_KIOSK_POLICIES_DRYRUN");
}

QString policiesRecord()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("kiosk-policies.json"));
}

QJsonObject readJsonFile(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

bool writeJsonFile(const QString &file, const QJsonObject &o)
{
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

QString policyId(const Policy &p)
{
    return QLatin1String(p.key) + QLatin1Char('/') + QLatin1String(p.name);
}

// A policy value: null when it is not there.
QJsonValue readPolicy(const Policy &p)
{
    if (!policiesDryRun().isEmpty()) {
        const QJsonObject values = readJsonFile(policiesDryRun());
        return values.contains(policyId(p)) ? values.value(policyId(p)) : QJsonValue(QJsonValue::Null);
    }
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    const RegistryKey key(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\") + QLatin1String(p.key));
    const QVariant value = key.value(QLatin1String(p.name));
    return value.isValid() ? QJsonValue(value.toInt()) : QJsonValue(QJsonValue::Null);
#else
    Q_UNUSED(p)
    return QJsonValue(QJsonValue::Null);
#endif
}

// Sets a policy value (a DWORD), or removes it for null. The registry part
// is compiled into the GitHub edition only.
void writePolicy(const Policy &p, const QJsonValue &value)
{
    if (!policiesDryRun().isEmpty()) {
        QJsonObject values = readJsonFile(policiesDryRun());
        if (value.isNull())
            values.remove(policyId(p));
        else
            values.insert(policyId(p), value.toInt());
        writeJsonFile(policiesDryRun(), values);
        return;
    }
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    QSettings key(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\") + QLatin1String(p.key),
                  QSettings::NativeFormat);
    if (value.isNull())
        key.remove(QLatin1String(p.name));
    else
        key.setValue(QLatin1String(p.name), value.toInt());
    key.sync();
#else
    Q_UNUSED(p)
    Q_UNUSED(value)
#endif
}

} // namespace

bool Kiosk::policiesSet()
{
    return QFile::exists(policiesRecord());
}

// On: each value as it is now kept, then set to 1; off: each put back as
// it was (removed when it was not there). Only what kiosk mode set, once.
void Kiosk::applyPolicies(bool on)
{
    if (dryRun() && policiesDryRun().isEmpty())
        return; // tests without a stand-in: never the real registry
    // Only where the values can really be written (or a stand-in is given):
    // a Store build leaves a GitHub build's record alone - it could not put
    // the values back, and the record is the only way back.
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    constexpr bool canWrite = true;
#else
    constexpr bool canWrite = false;
#endif
    if (!canWrite && policiesDryRun().isEmpty())
        return;
    if (on) {
        if (policiesSet() || !Edition::allows(QLatin1StringView("kiosk-policies")))
            return;
        QJsonObject before;
        for (const Policy &p : kPolicies)
            before.insert(policyId(p), readPolicy(p));
        if (!writeJsonFile(policiesRecord(), before)) {
            qCWarning(lcKiosk) << "could not keep the policies as they are - not set";
            return;
        }
        for (const Policy &p : kPolicies)
            writePolicy(p, 1);
        qCInfo(lcKiosk) << "per-user policies set: no Task Manager, Run box or Control Panel";
        return;
    }
    if (!policiesSet())
        return;
    const QJsonObject before = readJsonFile(policiesRecord());
    for (const Policy &p : kPolicies) {
        const QJsonValue was = before.value(policyId(p));
        writePolicy(p, was.isUndefined() ? QJsonValue(QJsonValue::Null) : was);
    }
    QFile::remove(policiesRecord());
    qCInfo(lcKiosk) << "per-user policies put back as they were";
}

Kiosk::Kiosk(QQmlEngine *engine, Service windows, QObject *parent)
    : QObject(parent), m_engine(engine), m_windows(std::move(windows))
{
    g_instance = this;
    m_timer.setInterval(tickMs());
    connect(&m_timer, &QTimer::timeout, this, &Kiosk::tick);
}

Kiosk::~Kiosk()
{
    stopHooks();
    delete m_prompt;
    if (g_instance == this)
        g_instance = nullptr;
}

Kiosk *Kiosk::instance()
{
    return g_instance;
}

QString Kiosk::hash(const QString &code)
{
    QByteArray salt(16, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(salt.data()), salt.size() / int(sizeof(quint32)));
    const int iterations = iterationsToWrite();
    const QByteArray key = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, code.toUtf8(), salt, iterations, 32);
    return QString(kPbkdf2Prefix) + QString::number(iterations) + QLatin1Char('$') + QString::fromLatin1(salt.toBase64())
           + QLatin1Char('$') + QString::fromLatin1(key.toBase64());
}

QString Kiosk::legacyHash(const QString &code)
{
    return QString::fromLatin1(QCryptographicHash::hash(("ushellnt-kiosk:" + code).toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool Kiosk::isLegacyHash(const QString &stored)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
    return hex.match(stored).hasMatch();
}

bool Kiosk::matches(const QString &code, const QString &stored)
{
    if (code.isEmpty() || stored.isEmpty())
        return false;
    if (isLegacyHash(stored))
        return sameBytes(legacyHash(code).toLatin1(), stored.toLower().toLatin1());
    if (!stored.startsWith(kPbkdf2Prefix))
        return false;
    const QStringList parts = stored.mid(kPbkdf2Prefix.size()).split(QLatin1Char('$'));
    if (parts.size() != 3)
        return false;
    bool ok = false;
    const int iterations = parts.at(0).toInt(&ok);
    if (!ok || iterations < kMinIterations || iterations > kMaxIterations)
        return false;
    const auto salt = QByteArray::fromBase64Encoding(parts.at(1).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const auto key = QByteArray::fromBase64Encoding(parts.at(2).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!salt || !key || salt.decoded.size() < 8 || key.decoded.size() < 16)
        return false;
    const QByteArray mine = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, code.toUtf8(), salt.decoded,
                                                               iterations, quint64(key.decoded.size()));
    return sameBytes(mine, key.decoded);
}

void Kiosk::setConfig(const QJsonObject &config)
{
    // The GitHub edition's per-user policies follow the layout every time -
    // also at the first call, so values a crash left behind are put back
    // when the shell starts with kiosk mode off.
    applyPolicies(!config.isEmpty() && config.value(QStringLiteral("policies")).toBool());
    if (config == m_config)
        return;
    const bool was = active();
    m_config = config;
    m_apps.clear();
    for (const QJsonValue &v : config.value(QStringLiteral("apps")).toArray())
        m_apps << v.toString();
    if (active() && !m_warnedLegacy && isLegacyHash(config.value(QStringLiteral("code")).toString())) {
        m_warnedLegacy = true;
        qCWarning(lcKiosk) << "the code is kept as an unsalted SHA-256 (an older layout or policy) - still"
                              " accepted; turning kiosk mode on again keeps it salted";
    }
    if (active() && !was) {
        qCInfo(lcKiosk).noquote() << "kiosk mode on:" << m_apps.join(QStringLiteral(", "));
        if (Panels::instance())
            Panels::instance()->closeAll(); // the kiosk set-up too
        startHooks();
        m_timer.start();
        QTimer::singleShot(0, this, &Kiosk::ensureApps);
    } else if (!active() && was) {
        qCInfo(lcKiosk) << "kiosk mode off";
        m_timer.stop();
        stopHooks();
        m_launched.clear();
    }
    emit changed();
}

void Kiosk::startHooks()
{
#ifdef Q_OS_WIN
    if (!dryRun()) {
        // Not on this thread: a hook here waited for every busy moment of
        // the bars, and Windows removes a hook that answers late - the
        // Windows key would work again in the kiosk.
        if (!m_keyHook)
            m_keyHook = std::make_unique<HookThread>(swallowWindowsKey, "kiosk Windows key");
        if (!m_keyHook->start())
            qCWarning(lcKiosk) << "the Windows key could not be swallowed";
        Taskbar::hide();
    }
#endif
    if (!m_exitKey) {
        m_exitKey = new GlobalHotkey(QString::fromUtf8(Shortcuts::find(QStringLiteral("kioskExit"))->keys), this);
        connect(m_exitKey, &GlobalHotkey::pressed, this, &Kiosk::askForCode);
    }
}

void Kiosk::stopHooks()
{
#ifdef Q_OS_WIN
    if (m_keyHook)
        m_keyHook->stop();
    // The taskbar back - unless the layout replaces it anyway.
    LayoutEditor *editor = LayoutEditor::instance();
    if (!dryRun() && (!editor || !editor->json().value(QStringLiteral("replaceTaskbar")).toBool()))
        Taskbar::restore();
#endif
    delete m_exitKey;
    m_exitKey = nullptr;
    if (m_prompt)
        m_prompt->hide();
}

void Kiosk::rehook()
{
    if (m_keyHook)
        m_keyHook->rehook();
}

QStringList Kiosk::limits() const
{
    QStringList out;
    out << tr("The shell is not a security boundary by itself: give the kiosk its own standard account and Windows' own restrictions.");
#ifdef Q_OS_WIN
    out << (isAdministrator() ? tr("This account is an administrator - use a standard account for a kiosk (not changed: that needs an administrator).")
                              : tr("This account is a standard account."));
    if (policiesSet()) {
        // The GitHub edition's "policies": set by kiosk mode itself.
        out << tr("Task Manager, the Run box and Control Panel are switched off for this account by kiosk mode (per-user policies, put back as they were when it ends; Explorer may need a sign-out to follow).");
    } else {
        // Only read: IT sets these with Group Policy or Intune (tools/deploy).
        const RegistryKey system(kSystemPolicies);
        out << (system.value(QStringLiteral("DisableTaskMgr")).toInt() == 1
                    ? tr("Task Manager is switched off by a policy.")
                    : tr("Task Manager is still there (Ctrl+Shift+Esc): IT can switch it off, with the Run box and Control Panel, by Group Policy or Intune (DisableTaskMgr, NoRun, NoControlPanel; see tools/deploy)."));
    }
    // The desktop behind the apps: "Hide and disable all items on the
    // desktop" and "Remove File Explorer's default context menu".
    const auto explorerPolicy = [](const QString &name) {
        for (const char *root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"})
            if (RegistryKey(QLatin1String(root) + QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer"))
                    .value(name).toInt() == 1)
                return true;
        return false;
    };
    if (!explorerPolicy(QStringLiteral("NoDesktop")) || !explorerPolicy(QStringLiteral("NoViewContextMenu")))
        out << tr("The desktop behind the apps stays Windows' own: its icons and its right-click menu still open things. IT can switch both off by Group Policy or Intune (NoDesktop, NoViewContextMenu; see tools/deploy).");
    out << tr("Ctrl+Alt+Del's screen stays Windows' own: limit it with Group Policy if needed.");
#else
    out << tr("Linux: run it in a session of its own for a dedicated user; the Windows key and the taskbar are the desktop's.");
#endif
    if (active() && !m_config.contains(QStringLiteral("code")))
        out << tr("No code is set: kiosk mode can only be left from a script.");
    if (active() && isLegacyHash(m_config.value(QStringLiteral("code")).toString()))
        out << tr("The code is kept in an older, weaker form: turn kiosk mode on again (or make a new hash for the policy) to keep it the safer way.");
    return out;
}

int Kiosk::lockedOutMs() const
{
    if (!m_lockedOut.isValid())
        return 0;
    return int(qMax<qint64>(0, m_lockOutMs - m_lockedOut.elapsed()));
}

bool Kiosk::checkCode(const QString &code)
{
    if (lockedOutMs() > 0)
        return false;
    if (matches(code, m_config.value(QStringLiteral("code")).toString())) {
        m_wrong = 0;
        m_lockOuts = 0;
        m_lockedOut.invalidate();
        return true;
    }
    if (Sounds::instance())
        Sounds::instance()->play(QStringLiteral("dialog-error"));
    if (++m_wrong >= kWrongTries) {
        m_lockOutMs = kFirstLockOutMs << qMin(m_lockOuts, kMaxLockOutDoublings);
        ++m_lockOuts;
        m_lockedOut.start();
        m_wrong = 0;
        qCWarning(lcKiosk) << "wrong code" << kWrongTries << "times - no tries for" << m_lockOutMs / 1000 << "s";
    }
    return false;
}

bool Kiosk::turnOn(const QStringList &apps, const QString &code, const QJsonObject &options, QString *error)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty()) {
        if (error)
            *error = QStringLiteral("the layout cannot be changed (safe mode?)");
        return false;
    }
    if (apps.isEmpty() || code.size() < 4) {
        if (error)
            *error = QStringLiteral("kiosk mode needs at least one app and a code of 4 or more characters");
        return false;
    }
    const QString at = options.value(QStringLiteral("resetAt")).toString();
    if (!at.isEmpty() && !QTime::fromString(at, QStringLiteral("HH:mm")).isValid()) {
        if (error)
            *error = QStringLiteral("the reset time is not a time of day (HH:mm, e.g. 03:00)");
        return false;
    }
    QJsonObject kiosk;
    if (!at.isEmpty())
        kiosk.insert(QStringLiteral("resetAt"), at);
    if (const int idle = options.value(QStringLiteral("resetAfterIdle")).toInt(); idle > 0)
        kiosk.insert(QStringLiteral("resetAfterIdle"), idle);
    // The GitHub edition only: kiosk mode sets the per-user policies itself.
    if (options.value(QStringLiteral("policies")).toBool() && Edition::allows(QLatin1StringView("kiosk-policies")))
        kiosk.insert(QStringLiteral("policies"), true);
    kiosk.insert(QStringLiteral("apps"), QJsonArray::fromStringList(apps));
    kiosk.insert(QStringLiteral("code"), hash(code));
    editor->setValues(QJsonObject{{QStringLiteral("kiosk"), kiosk}, {QStringLiteral("locked"), true}});
    return true;
}

bool Kiosk::turnOff(const QString &code, QString *error)
{
    LayoutEditor *editor = LayoutEditor::instance();
    Kiosk *k = instance();
    if (!editor || !k || !k->active()) {
        if (error)
            *error = QStringLiteral("kiosk mode is not on");
        return false;
    }
    if (editor->forced().contains(QStringLiteral("kiosk"))) {
        if (error)
            *error = QStringLiteral("kiosk mode is set by the administrator's policy");
        return false;
    }
    if (!k->checkCode(code)) {
        if (error) {
            const int wait = k->lockedOutMs();
            *error = wait > 0 ? QStringLiteral("too many wrong codes - wait %1 s").arg((wait + 999) / 1000)
                              : QStringLiteral("wrong code");
        }
        return false;
    }
    editor->setValues(QJsonObject{{QStringLiteral("kiosk"), QJsonValue(QJsonValue::Null)},
                                  {QStringLiteral("locked"), QJsonValue(QJsonValue::Null)}});
    return true;
}

QObject *Kiosk::replica() const
{
    QObject *proxy = m_windows ? m_windows() : nullptr;
    QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    auto *rep = qobject_cast<QRemoteObjectReplica *>(r);
    return rep && rep->isReplicaValid() ? r : nullptr;
}

// Every allowed app without a window is started (again).
void Kiosk::ensureApps()
{
    QObject *r = replica();
    if (!r || m_apps.isEmpty() || m_resetting.isValid())
        return;
    QSet<QString> running;
    if (auto *model = r->property("windows").value<QAbstractItemModel *>()) {
        const int appRole = model->roleNames().key("appId", -1);
        const int idRole = model->roleNames().key("windowId", -1);
        bool filling = false;
        for (int i = 0; i < model->rowCount(); ++i) {
            const QModelIndex index = model->index(i, 0);
            // No id: a row the replica fills in a moment later (every real
            // window has one; an app id may be empty for good).
            filling = filling || model->data(index, idRole).toULongLong() == 0;
            running.insert(model->data(index, appRole).toString());
        }
        // That row may be the allowed app's window: asked again shortly
        // rather than started a second time.
        if (filling) {
            QTimer::singleShot(200, this, &Kiosk::ensureApps);
            return;
        }
    }
    for (const QString &app : std::as_const(m_apps)) {
        if (running.contains(app))
            continue;
        QElapsedTimer &since = m_launched[app];
        if (since.isValid() && since.elapsed() < relaunchWaitMs())
            continue;
        qCInfo(lcKiosk).noquote() << "starting" << app;
        if (QObject *proxy = m_windows())
            if (QObject *gate = proxy->property("gate").value<QObject *>())
                QMetaObject::invokeMethod(gate, "allow");
        if (!NoExplorer::instance() || !NoExplorer::instance()->holdBack(app))
            QMetaObject::invokeMethod(r, "launch", Q_ARG(QString, app));
        since.start();
    }
}

void Kiosk::reset()
{
    if (!replica())
        return;
    qCInfo(lcKiosk) << "reset: every window closed, the allowed apps started again";
    m_launched.clear();
    // The apps go first; then they start again. A model replica answers a
    // row it has not fetched yet with no id (it asks the provider and fills
    // it in later), and a window may still be on its way: the closing is
    // done again until the apps start, and nothing starts meanwhile (VM
    // run 12: a window was left open on a slower machine).
    m_resetMs = qMin(2000, tickMs());
    m_resetting.start();
    m_resetClosed.clear();
    const int unknown = closeWindows();
    if (unknown)
        qCInfo(lcKiosk) << unknown << "window(s) not known yet - closing again shortly";
    for (int at = 200; at < m_resetMs; at += 200)
        QTimer::singleShot(at, this, [this] {
            if (m_resetting.isValid())
                closeWindows();
        });
    QTimer::singleShot(m_resetMs, this, [this] {
        m_resetting.invalidate();
        ensureApps();
    });
}

int Kiosk::closeWindows()
{
    QObject *r = replica();
    auto *model = r ? r->property("windows").value<QAbstractItemModel *>() : nullptr;
    if (!model)
        return 0;
    const int idRole = model->roleNames().key("windowId", -1);
    QList<quint64> ids;
    int unknown = 0;
    for (int i = 0; i < model->rowCount(); ++i) {
        const quint64 id = model->data(model->index(i, 0), idRole).toULongLong();
        if (!id)
            ++unknown;
        else if (!m_resetClosed.contains(id)) // once each: an app asking to save asks once
            ids << id;
    }
    for (quint64 id : std::as_const(ids))
        m_resetClosed.insert(id);
    for (quint64 id : std::as_const(ids))
        QMetaObject::invokeMethod(r, "close", Q_ARG(quint64, id));
    return unknown;
}

void Kiosk::tick()
{
    ensureApps();
#ifdef Q_OS_WIN
    if (!dryRun())
        Taskbar::keepHidden();
    // Idle: no input for "resetAfterIdle" seconds (once per idle stretch).
    const int idleLimit = m_config.value(QStringLiteral("resetAfterIdle")).toInt();
    if (idleLimit > 0) {
        LASTINPUTINFO info{sizeof info, 0};
        if (GetLastInputInfo(&info)) {
            const quint64 idle = idleMs(GetTickCount(), info.dwTime);
            if (idle > quint64(idleLimit) * 1000 && !resetThisIdle) {
                resetThisIdle = true;
                reset();
            } else if (idle < quint64(idleLimit) * 1000) {
                resetThisIdle = false;
            }
        }
    }
#endif
    // At a set hour, once a day.
    const QString at = m_config.value(QStringLiteral("resetAt")).toString();
    if (!at.isEmpty()) {
        const QDateTime now = QDateTime::currentDateTime();
        const QString today = now.date().toString(Qt::ISODate);
        if (now.time().toString(QStringLiteral("HH:mm")) == at && m_lastResetDay != today) {
            m_lastResetDay = today;
            reset();
        }
    }
}

void Kiosk::askForCode()
{
    if (!active())
        return;
    if (!m_prompt) {
        m_prompt = new QQuickView(m_engine, nullptr);
        m_prompt->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        WindowLook::prepare(m_prompt, false);
        m_prompt->setResizeMode(QQuickView::SizeViewToRootObject);
        m_prompt->setSource(QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/KioskExit.qml")));
    }
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        m_prompt->setScreen(screen);
        const QRect area = screen->availableGeometry();
        m_prompt->setPosition(area.center() - QPoint(m_prompt->width() / 2, m_prompt->height() / 2));
    }
    m_prompt->show();
    m_prompt->requestActivate();
}

void Kiosk::hidePrompt()
{
    if (m_prompt)
        m_prompt->hide();
}
