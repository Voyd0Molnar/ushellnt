// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "policy.h"

#include "statefile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QMutex>
#include <QRegularExpression>
#include <QTimer>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#ifdef Q_OS_WIN
#  include "registrykey.h"
#endif

Q_LOGGING_CATEGORY(lcPolicy, "ushellnt.policy")

namespace Policy {

namespace {

// The JSON names (policy.json, USHELLNT_POLICY_FILE) of the registry values.
constexpr const char *kLockLayout = "lockLayout";
constexpr const char *kDefaultLayout = "defaultLayout";
constexpr const char *kForceLayout = "forceLayout";
constexpr const char *kSettings = "settings";
constexpr const char *kDisablePlugins = "disablePlugins";
constexpr const char *kAllowPlugins = "allowPlugins";
constexpr const char *kDisablePluginInstall = "disablePluginInstall";
constexpr const char *kDisableWelcome = "disableWelcome";
constexpr const char *kUpdateWhenLocked = "updateWhenLocked";

// How long a forced layout on a share may take to read before the last
// good copy is used (an offline share can hold a read for half a minute).
constexpr std::chrono::seconds kShareWait(5);

QJsonObject parse(const QByteArray &text, const QString &what)
{
    if (text.trimmed().isEmpty())
        return {};
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(text, &error);
    if (!doc.isObject()) {
        qCWarning(lcPolicy).noquote() << what << "is not a JSON object:" << error.errorString() << "- left out";
        return {};
    }
    return doc.object();
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    if (v.isArray()) {
        for (const QJsonValue &item : v.toArray())
            out << item.toString().trimmed();
    } else if (v.isString()) { // a REG_SZ where a REG_MULTI_SZ was meant: "a; b, c"
        static const QRegularExpression separators(QStringLiteral("[;,\\n]"));
        out = v.toString().split(separators);
        for (QString &s : out)
            s = s.trimmed();
    }
    out.removeAll(QString());
    out.removeDuplicates();
    return out;
}

QString machineDir()
{
    if (qEnvironmentVariableIsSet("USHELLNT_MACHINE_DIR"))
        return qEnvironmentVariable("USHELLNT_MACHINE_DIR");
#ifdef Q_OS_WIN
    const QString programData = qEnvironmentVariable("ProgramData", QStringLiteral("C:\\ProgramData"));
    return QDir(programData).absoluteFilePath(QStringLiteral("uShellNT"));
#else
    return QStringLiteral("/etc/xdg/ushellnt");
#endif
}

// The policy file read() and the watcher go by off Windows, and in tests.
QString policyFile()
{
    if (qEnvironmentVariableIsSet("USHELLNT_POLICY_FILE"))
        return qEnvironmentVariable("USHELLNT_POLICY_FILE");
#ifdef Q_OS_WIN
    return {};
#else
    return QDir(machineDir()).absoluteFilePath(QStringLiteral("policy.json"));
#endif
}

Rules readFile(const QString &path)
{
    QFile f(path);
    const QJsonObject o = f.open(QIODevice::ReadOnly) ? parse(f.read(StateFile::kMaxBytes), path) : QJsonObject();
    // The two hives in one file (tests): {"machine": {…}, "user": {…}}.
    if (o.contains(QStringLiteral("machine")) || o.contains(QStringLiteral("user")))
        return merge(fromJson(o.value(QStringLiteral("machine")).toObject(), path + QStringLiteral(" (machine)")),
                     fromJson(o.value(QStringLiteral("user")).toObject(), path + QStringLiteral(" (user)")));
    return fromJson(o, path);
}

#ifdef Q_OS_WIN
// One hive's Software\Policies\uShellNT, in the JSON form. Every value the
// shell reads is named here as s.value(QStringLiteral("…")): the ADMX checks
// (tools/check-sources.py, tst_deployment) look for exactly that. Only read:
// no policy leaves no key behind (registrykey.h).
Rules readHive(const QString &key)
{
    const RegistryKey s(key);
    QJsonObject o;
    auto flag = [&](const char *json, const QVariant &v) {
        if (v.isValid())
            o.insert(QLatin1String(json), v.toInt() != 0);
    };
    auto text = [&](const char *json, const QVariant &v) {
        if (v.isValid())
            o.insert(QLatin1String(json), v.toString());
    };
    auto list = [&](const char *json, const QVariant &v) {
        if (v.isValid())
            o.insert(QLatin1String(json), v.typeId() == QMetaType::QStringList
                                              ? QJsonValue(QJsonArray::fromStringList(v.toStringList()))
                                              : QJsonValue(v.toString()));
    };
    flag(kLockLayout, s.value(QStringLiteral("LockLayout")));
    text(kDefaultLayout, s.value(QStringLiteral("DefaultLayout")));
    text(kForceLayout, s.value(QStringLiteral("ForceLayout")));
    const QVariant settings = s.value(QStringLiteral("Settings"));
    if (settings.isValid())
        o.insert(QLatin1String(kSettings), parse(settings.toString().toUtf8(), key + QStringLiteral("\\Settings")));
    list(kDisablePlugins, s.value(QStringLiteral("DisablePlugins")));
    list(kAllowPlugins, s.value(QStringLiteral("AllowPlugins")));
    flag(kDisablePluginInstall, s.value(QStringLiteral("DisablePluginInstall")));
    flag(kDisableWelcome, s.value(QStringLiteral("DisableWelcome")));
    flag(kUpdateWhenLocked, s.value(QStringLiteral("UpdateWhenLocked")));
    return fromJson(o, key);
}
#endif

QMutex g_lock;
Rules g_current;
bool g_read = false;

} // namespace

Rules fromJson(const QJsonObject &o, const QString &source)
{
    Rules r;
    auto has = [&](const char *name) {
        const QJsonValue v = o.value(QLatin1String(name));
        const bool set = !v.isUndefined() && !v.isNull() && !(v.isString() && v.toString().trimmed().isEmpty())
                         && !(v.isObject() && v.toObject().isEmpty()) && !(v.isArray() && v.toArray().isEmpty());
        if (set)
            r.present.insert(QLatin1String(name));
        return set;
    };
    if (has(kLockLayout))
        r.lockLayout = o.value(QLatin1String(kLockLayout)).toBool();
    if (has(kDefaultLayout))
        r.defaultLayout = o.value(QLatin1String(kDefaultLayout)).toString().trimmed();
    if (has(kForceLayout))
        r.forceLayout = o.value(QLatin1String(kForceLayout)).toString().trimmed();
    if (has(kSettings))
        r.settings = o.value(QLatin1String(kSettings)).toObject();
    if (has(kDisablePlugins))
        r.disabledPlugins = strings(o.value(QLatin1String(kDisablePlugins)));
    if (has(kAllowPlugins))
        r.allowedPlugins = strings(o.value(QLatin1String(kAllowPlugins)));
    if (has(kDisablePluginInstall))
        r.pluginInstallOff = o.value(QLatin1String(kDisablePluginInstall)).toBool();
    if (has(kDisableWelcome))
        r.welcomeOff = o.value(QLatin1String(kDisableWelcome)).toBool();
    if (has(kUpdateWhenLocked))
        r.updateWhenLocked = o.value(QLatin1String(kUpdateWhenLocked)).toBool() ? 1 : 0;
    if (r.any())
        r.source = source;
    return r;
}

Rules merge(const Rules &machine, const Rules &user)
{
    Rules out = user;
    auto wins = [&](const char *name) { return machine.present.contains(QLatin1String(name)); };
    if (wins(kLockLayout))
        out.lockLayout = machine.lockLayout;
    if (wins(kDefaultLayout))
        out.defaultLayout = machine.defaultLayout;
    if (wins(kForceLayout))
        out.forceLayout = machine.forceLayout;
    for (auto it = machine.settings.begin(); it != machine.settings.end(); ++it)
        out.settings.insert(it.key(), it.value()); // key by key
    // Turned off in either part: off (the user's part can only add to it).
    for (const QString &id : machine.disabledPlugins)
        if (!out.disabledPlugins.contains(id))
            out.disabledPlugins << id;
    if (wins(kAllowPlugins))
        out.allowedPlugins = machine.allowedPlugins;
    if (wins(kDisablePluginInstall))
        out.pluginInstallOff = machine.pluginInstallOff;
    if (wins(kDisableWelcome))
        out.welcomeOff = machine.welcomeOff;
    if (wins(kUpdateWhenLocked))
        out.updateWhenLocked = machine.updateWhenLocked;
    out.present.unite(machine.present);
    QStringList from;
    if (machine.any())
        from << machine.source;
    if (user.any())
        from << user.source;
    out.source = from.join(QStringLiteral("; "));
    return out;
}

QJsonObject Rules::forced() const
{
    QJsonObject out = settings;
    out.remove(QStringLiteral("surfaces")); // the bars come from the layout; lock them instead
    // A layout given read only: nothing the user changed could be saved.
    if (lockLayout || !forceLayout.isEmpty())
        out.insert(QStringLiteral("locked"), true);
    if (updateWhenLocked >= 0)
        out.insert(QStringLiteral("updateWhenLocked"), updateWhenLocked == 1);
    return out;
}

QString Rules::installRefusal(const QString &id) const
{
    if (pluginInstallOff)
        return QStringLiteral("adding plugins is turned off by the administrator's policy");
    if (disabledPlugins.contains(id))
        return QStringLiteral("%1 is turned off by the administrator's policy").arg(id);
    if (!notAllowed({id}).isEmpty())
        return QStringLiteral("%1 is not on the administrator's list of allowed plugins").arg(id);
    return {};
}

QStringList Rules::notAllowed(const QStringList &ids) const
{
    if (allowedPlugins.isEmpty())
        return {};
    QStringList out;
    for (const QString &id : ids)
        if (!id.startsWith(QLatin1String("ushellnt.")) && !allowedPlugins.contains(id))
            out << id;
    return out;
}

QJsonObject Rules::toJson() const
{
    QJsonObject o;
    if (present.contains(QLatin1String(kLockLayout)))
        o.insert(QLatin1String(kLockLayout), lockLayout);
    if (!defaultLayout.isEmpty())
        o.insert(QLatin1String(kDefaultLayout), defaultLayout);
    if (!forceLayout.isEmpty())
        o.insert(QLatin1String(kForceLayout), forceLayout);
    if (!settings.isEmpty())
        o.insert(QLatin1String(kSettings), settings);
    if (!disabledPlugins.isEmpty())
        o.insert(QLatin1String(kDisablePlugins), QJsonArray::fromStringList(disabledPlugins));
    if (!allowedPlugins.isEmpty())
        o.insert(QLatin1String(kAllowPlugins), QJsonArray::fromStringList(allowedPlugins));
    if (present.contains(QLatin1String(kDisablePluginInstall)))
        o.insert(QLatin1String(kDisablePluginInstall), pluginInstallOff);
    if (present.contains(QLatin1String(kDisableWelcome)))
        o.insert(QLatin1String(kDisableWelcome), welcomeOff);
    if (updateWhenLocked >= 0)
        o.insert(QLatin1String(kUpdateWhenLocked), updateWhenLocked == 1);
    return o;
}

Rules read()
{
    Rules r;
    const QString file = policyFile();
    if (qEnvironmentVariableIsSet("USHELLNT_POLICY_FILE")) {
        r = readFile(file); // never the registry: tests stay off it
    } else {
#ifdef Q_OS_WIN
        r = merge(readHive(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Policies\\uShellNT")),
                  readHive(QStringLiteral("HKEY_CURRENT_USER\\Software\\Policies\\uShellNT")));
#else
        if (QFile::exists(file))
            r = readFile(file);
#endif
    }
    if (r.any())
        qCInfo(lcPolicy).noquote() << "administrator's policy from" << r.source << "-" << describe(r).mid(1).join(QStringLiteral("; "));
    return r;
}

Rules current()
{
    const QMutexLocker locker(&g_lock);
    if (!g_read) {
        g_current = read();
        g_read = true;
    }
    return g_current;
}

void setCurrent(const Rules &rules)
{
    const QMutexLocker locker(&g_lock);
    g_current = rules;
    g_read = true;
}

QString machineLayout(const Rules &rules)
{
    if (!rules.defaultLayout.isEmpty()) {
        if (QFile::exists(rules.defaultLayout))
            return rules.defaultLayout;
        qCWarning(lcPolicy).noquote() << "the policy's default layout" << rules.defaultLayout << "is not there";
    }
    const QString machine = QDir(machineDir()).absoluteFilePath(QStringLiteral("layout.json"));
    return QFile::exists(machine) ? machine : QString();
}

QString forcedLayout(const Rules &rules, const QString &cacheDir, QString *note)
{
    if (rules.forceLayout.isEmpty())
        return {};
    const QString copy = QDir(cacheDir).absoluteFilePath(QStringLiteral("forced-layout.json"));
    // Read on a thread of its own: a share that is offline can hold a read
    // far longer than a start may wait. A thread that does not answer in
    // time is left to finish by itself; it holds nothing but the state
    // shared with it.
    struct Read
    {
        std::mutex lock;
        std::condition_variable done;
        bool finished = false;
        QByteArray bytes;
        QString error;
    };
    auto state = std::make_shared<Read>();
    std::thread([state, path = rules.forceLayout] {
        QFile f(path);
        QByteArray bytes;
        QString error;
        if (!f.open(QIODevice::ReadOnly))
            error = f.errorString();
        else if (f.size() > StateFile::kMaxBytes)
            error = QStringLiteral("it is too big");
        else
            bytes = f.readAll();
        const std::lock_guard<std::mutex> guard(state->lock);
        state->bytes = bytes;
        state->error = error;
        state->finished = true;
        state->done.notify_all();
    }).detach();

    QString why;
    QByteArray bytes;
    {
        std::unique_lock<std::mutex> guard(state->lock);
        if (!state->done.wait_for(guard, kShareWait, [&] { return state->finished; })) {
            why = QStringLiteral("it did not answer in %1 s").arg(kShareWait.count());
        } else {
            why = state->error;
            bytes = state->bytes;
        }
    }
    if (why.isEmpty()) {
        QJsonParseError error;
        if (QJsonDocument::fromJson(bytes, &error).isObject()) {
            QString saveError;
            if (StateFile::save(copy, bytes, false, false, &saveError))
                return copy;
            // No copy (a full disk): the given file itself this time.
            qCWarning(lcPolicy).noquote() << "the administrator's layout could not be copied:" << saveError;
            return rules.forceLayout;
        }
        why = QStringLiteral("it is not a JSON object: %1").arg(error.errorString());
    }
    const QString native = QDir::toNativeSeparators(rules.forceLayout);
    const bool haveCopy = QFile::exists(copy);
    const QString said = haveCopy ? QStringLiteral("the administrator's layout %1 could not be read (%2): the last good copy is used")
                                        .arg(native, why)
                                  : QStringLiteral("the administrator's layout %1 could not be read (%2), and there is no earlier copy")
                                        .arg(native, why);
    qCWarning(lcPolicy).noquote() << said;
    if (note)
        *note = said;
    return haveCopy ? copy : QString();
}

QStringList describe(const Rules &rules)
{
    QStringList out;
    if (!rules.any())
        return {QStringLiteral("no administrator's policy")};
    out << QStringLiteral("from %1").arg(rules.source);
    if (rules.lockLayout)
        out << QStringLiteral("the layout is locked");
    if (!rules.settings.isEmpty())
        out << QStringLiteral("settings set: ") + rules.settings.keys().join(QStringLiteral(", "));
    if (!rules.defaultLayout.isEmpty())
        out << QStringLiteral("default layout: ") + rules.defaultLayout;
    if (!rules.forceLayout.isEmpty())
        out << QStringLiteral("layout given, read only: ") + rules.forceLayout;
    if (!rules.disabledPlugins.isEmpty())
        out << QStringLiteral("plugins turned off: ") + rules.disabledPlugins.join(QStringLiteral(", "));
    if (!rules.allowedPlugins.isEmpty())
        out << QStringLiteral("plugins allowed besides µShellNT's: ") + rules.allowedPlugins.join(QStringLiteral(", "));
    if (rules.pluginInstallOff)
        out << QStringLiteral("adding plugins is turned off");
    if (rules.welcomeOff)
        out << QStringLiteral("the welcome does not open by itself");
    if (rules.updateWhenLocked >= 0)
        out << (rules.updateWhenLocked == 1 ? QStringLiteral("updates restart the shell while the session is locked")
                                            : QStringLiteral("updates wait for the next start"));
    return out;
}

// --- Watcher --------------------------------------------------------------

struct Watcher::Private
{
    QTimer settle; // gpupdate writes many keys: one change, half a second after the last
    QFileSystemWatcher *files = nullptr;
#ifdef Q_OS_WIN
    HANDLE stop = nullptr;
    std::thread thread;
#endif
};

Watcher::Watcher(QObject *parent)
    : QObject(parent)
    , d(new Private)
{
    d->settle.setSingleShot(true);
    d->settle.setInterval(500);
    connect(&d->settle, &QTimer::timeout, this, &Watcher::changed);

    const QString file = policyFile();
    if (!file.isEmpty()) {
        // The file and its folder: a policy file written anew (an editor,
        // a configuration tool) is a new file the old watch does not see.
        d->files = new QFileSystemWatcher(this);
        const QString folder = QFileInfo(file).absolutePath();
        if (QFileInfo::exists(folder))
            d->files->addPath(folder);
        if (QFileInfo::exists(file))
            d->files->addPath(file);
        // The folder tells of every change in it - and on Windows of changes
        // in its subfolders too (their last-write times), such as a state
        // folder next to the file - and Windows often tells of one write
        // twice: only a change to the policy file itself (made, removed,
        // written: its time or size) counts.
        auto signature = [file] {
            const QFileInfo info(file);
            return info.exists() ? QStringLiteral("%1/%2").arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size())
                                 : QString();
        };
        auto seen = std::make_shared<QString>(signature());
        auto again = [this, file, signature, seen] {
            if (QFileInfo::exists(file) && !d->files->files().contains(file))
                d->files->addPath(file);
            const QString now = signature();
            if (now == *seen)
                return;
            *seen = now;
            d->settle.start();
        };
        connect(d->files, &QFileSystemWatcher::fileChanged, this, again);
        connect(d->files, &QFileSystemWatcher::directoryChanged, this, again);
    }
#ifdef Q_OS_WIN
    if (!qEnvironmentVariableIsSet("USHELLNT_POLICY_FILE")) {
        // Software\Policies, not ...\uShellNT: that key is there only once a
        // policy is set, and the first one is a change too.
        d->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (d->stop) {
            d->thread = std::thread([this, stop = d->stop] {
                HKEY keys[2] = {nullptr, nullptr};
                HANDLE events[3] = {stop, nullptr, nullptr};
                DWORD count = 1;
                const struct
                {
                    HKEY hive;
                    const wchar_t *path;
                } watched[] = {
                    {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies"},
                    {HKEY_CURRENT_USER, L"Software\\Policies"},
                };
                constexpr DWORD kWhat = REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET;
                for (const auto &w : watched) {
                    HKEY key = nullptr;
                    if (RegOpenKeyExW(w.hive, w.path, 0, KEY_NOTIFY, &key) != ERROR_SUCCESS)
                        continue;
                    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                    if (!event || RegNotifyChangeKeyValue(key, TRUE, kWhat, event, TRUE) != ERROR_SUCCESS) {
                        if (event)
                            CloseHandle(event);
                        RegCloseKey(key);
                        continue;
                    }
                    keys[count - 1] = key;
                    events[count++] = event;
                }
                for (;;) {
                    const DWORD which = WaitForMultipleObjects(count, events, FALSE, INFINITE);
                    if (which == WAIT_OBJECT_0 || which >= WAIT_OBJECT_0 + count)
                        break; // asked to stop, or the wait failed
                    const DWORD i = which - WAIT_OBJECT_0;
                    // Watched again before saying so: a change meanwhile is not missed.
                    RegNotifyChangeKeyValue(keys[i - 1], TRUE, kWhat, events[i], TRUE);
                    QMetaObject::invokeMethod(this, [this] { d->settle.start(); }, Qt::QueuedConnection);
                }
                for (DWORD i = 1; i < count; ++i) {
                    CloseHandle(events[i]);
                    RegCloseKey(keys[i - 1]);
                }
            });
        }
    }
#endif
}

Watcher::~Watcher()
{
#ifdef Q_OS_WIN
    if (d->stop) {
        SetEvent(d->stop);
        if (d->thread.joinable())
            d->thread.join();
        CloseHandle(d->stop);
    }
#endif
    delete d;
}

void Watcher::poke()
{
    d->settle.start();
}

} // namespace Policy
