// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "permissions.h"

#include "netgate.h"
#include "pluginindex.h"
#include "pluginregistry.h"
#include "secrets.h"
#include "shellstate.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QSettings>
#include <QUrl>

#include <algorithm>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <appmodel.h>
#endif

namespace Permissions {

namespace {

const QStringList kKinds = {QStringLiteral("location"), QStringLiteral("microphone"), QStringLiteral("camera"),
                            QStringLiteral("notifications")};

// USHELLNT_PERMISSIONS_FAKE: "kind=state,kind=state".
QHash<QString, QString> fake()
{
    QHash<QString, QString> states;
    for (const QString &pair : qEnvironmentVariable("USHELLNT_PERMISSIONS_FAKE").split(QLatin1Char(','), Qt::SkipEmptyParts))
        states.insert(pair.section(QLatin1Char('='), 0, 0).trimmed(), pair.section(QLatin1Char('='), 1).trimmed());
    return states;
}

#ifdef Q_OS_WIN
QString packageFamily()
{
    UINT32 length = 0;
    if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER || length == 0)
        return QString();
    std::wstring name(length, L'\0');
    if (GetCurrentPackageFamilyName(&length, name.data()) != ERROR_SUCCESS)
        return QString();
    return QString::fromWCharArray(name.c_str());
}

// The switch's "Value" ("Allow" / "Deny") under ConsentStore\<store>[\sub].
QString consent(const char *root, const QString &store, const QString &sub = QString())
{
    QString key = QString::fromLatin1(root)
                  + QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + store;
    if (!sub.isEmpty())
        key += QLatin1Char('\\') + sub;
    return QSettings(key, QSettings::Registry64Format).value(QStringLiteral("Value")).toString();
}
#endif

QString windowsState(const QString &kind)
{
#ifdef Q_OS_WIN
    const QString store = kind == QLatin1String("camera")          ? QStringLiteral("webcam")
                          : kind == QLatin1String("notifications") ? QStringLiteral("userNotificationListener")
                                                                    : kind;
    const bool packaged = ShellState::packaged();
    if (kind == QLatin1String("notifications") && !packaged)
        return QStringLiteral("store-only");
    if (consent("HKEY_LOCAL_MACHINE", store) == QLatin1String("Deny"))
        return QStringLiteral("off-device");
    if (consent("HKEY_CURRENT_USER", store) == QLatin1String("Deny"))
        return QStringLiteral("off-user");
    if (!packaged)
        return consent("HKEY_CURRENT_USER", store, QStringLiteral("NonPackaged")) == QLatin1String("Deny")
                   ? QStringLiteral("off-desktop-apps")
                   : QStringLiteral("allowed");
    const QString family = packageFamily();
    if (family.isEmpty())
        return QStringLiteral("unknown");
    const QString own = consent("HKEY_CURRENT_USER", store, family);
    if (own == QLatin1String("Allow"))
        return QStringLiteral("allowed");
    if (own == QLatin1String("Deny"))
        return QStringLiteral("off-app");
    return QStringLiteral("not-asked");
#else
    Q_UNUSED(kind)
    return QStringLiteral("unknown"); // Windows' switches; elsewhere nothing to read
#endif
}

QString stateOf(const QString &kind)
{
    if (qEnvironmentVariableIsSet("USHELLNT_PERMISSIONS_FAKE"))
        return fake().value(kind, QStringLiteral("allowed"));
    return windowsState(kind);
}

// A manifest's text in the UI language ("name", a setting's "title").
QString localized(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    const QJsonObject texts = v.toObject();
    const QString lang = QLocale().name().section(QLatin1Char('_'), 0, 0);
    return texts.value(lang).toString(texts.value(QStringLiteral("en")).toString());
}

QString nameOf(const Manifest *m, const QString &id)
{
    const QString name = m ? localized(m->json.value(QStringLiteral("name"))) : QString();
    return name.isEmpty() ? id : name;
}

// A loaded plugin, or one disable() took out (its manifest is kept).
const Manifest *anyManifest(const PluginRegistry &registry, const QString &id)
{
    const Manifest *m = registry.find(id);
    return m ? m : registry.findTurnedOff(id);
}

void addPlugin(Need &need, const PluginRegistry &registry, const QString &id)
{
    if (need.plugins.contains(id))
        return;
    need.plugins.append(id);
    need.names.append(nameOf(anyManifest(registry, id), id));
}

} // namespace

bool namesHost(const QJsonObject &manifest, const QString &host)
{
    const QString h = host.toLower();
    for (const QJsonValue &v : manifest.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("network")).toArray()) {
        const QString allowed = (v.isObject() ? v.toObject().value(QStringLiteral("host")).toString() : v.toString()).toLower();
        if (allowed.isEmpty())
            continue;
        if (allowed.startsWith(QLatin1String("*."))) {
            if (h.endsWith(allowed.mid(1)) && h.size() > allowed.size() - 1)
                return true;
        } else if (h == allowed) {
            return true;
        }
    }
    return false;
}

QList<Need> needs(const PluginRegistry &registry)
{
    QList<Need> list;
    for (const QString &kind : kKinds) {
        Need need;
        need.kind = kind;
        for (const Manifest &m : registry.plugins())
            for (const QJsonValue &v : m.json.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("system")).toArray())
                if (v.toString() == kind)
                    addPlugin(need, registry, m.id);
        if (need.plugins.isEmpty())
            continue;
        need.state = stateOf(kind);
        // Unknown (not Windows): nothing to ask the user for.
        need.ok = need.state == QLatin1String("allowed") || need.state == QLatin1String("unknown");
        // The Store package is not something Settings can give.
        need.settings = need.state == QLatin1String("store-only") ? QString() : settingsPage(kind);
        list.append(need);
    }

    // Required secrets: only a plugin that may keep secrets has any (as
    // SecretStore::fields); the value is looked at for being there, never
    // kept.
    for (const Manifest &m : registry.plugins()) {
        if (!m.json.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("secrets")).toBool()
            || !Secrets::validName(m.id))
            continue;
        const QJsonObject settings = m.json.value(QStringLiteral("settings")).toObject();
        QStringList keys = settings.keys();
        std::sort(keys.begin(), keys.end());
        for (const QString &key : std::as_const(keys)) {
            const QJsonObject s = settings.value(key).toObject();
            if (s.value(QStringLiteral("type")).toString() != QLatin1String("secret")
                || !s.value(QStringLiteral("required")).toBool() || !Secrets::validName(key))
                continue;
            Need need;
            need.kind = QStringLiteral("secret");
            need.detail = key;
            need.title = localized(s.value(QStringLiteral("title")));
            if (need.title.isEmpty())
                need.title = key;
            addPlugin(need, registry, m.id);
            QString value = Secrets::read(m.id, key);
            need.ok = !value.isEmpty();
            value.fill(QChar(0));
            need.state = need.ok ? QStringLiteral("set") : QStringLiteral("not-set");
            need.open = QStringLiteral("secrets:") + m.id;
            list.append(need);
        }
    }

    // Who is turned off, and by whom: a refused host only such a plugin
    // names is theirs, not "no plugin's".
    const QString byUser = QString::fromLatin1(PluginIndex::kTurnedOffByUser);
    const QString byPolicy = QString::fromLatin1(PluginIndex::kTurnedOffByPolicy);
    for (const QString &refused : NetGate::refused()) {
        Need need;
        need.kind = QStringLiteral("network");
        need.detail = QUrl(refused).host().isEmpty() ? refused : QUrl(refused).host();
        need.state = QStringLiteral("blocked");
        bool policy = false;
        bool user = false;
        for (const PluginRegistry::Rejected &r : registry.rejected()) {
            if (r.id.isEmpty() || (r.reason != byUser && r.reason != byPolicy))
                continue;
            const Manifest *m = registry.findTurnedOff(r.id);
            if (!m || !namesHost(m->json, need.detail))
                continue;
            addPlugin(need, registry, r.id);
            (r.reason == byPolicy ? policy : user) = true;
        }
        // One the user turned off they can turn on again; the
        // administrator's only they can.
        if (user) {
            need.state = QStringLiteral("plugin-off");
            need.open = QStringLiteral("panel:ushellnt.panel.plugins");
        } else if (policy) {
            need.state = QStringLiteral("off-policy");
        }
        list.append(need);
    }

    QStringList seen;
    for (const PluginRegistry::Rejected &r : registry.rejected()) {
        if (r.id.isEmpty() || r.reason != byPolicy || seen.contains(r.id))
            continue;
        seen << r.id;
        Need need;
        need.kind = QStringLiteral("policy");
        need.detail = r.id;
        addPlugin(need, registry, r.id);
        need.state = QStringLiteral("off-policy");
        list.append(need);
    }
    return list;
}

QString settingsPage(const QString &kind)
{
    if (kind == QLatin1String("location"))
        return QStringLiteral("ms-settings:privacy-location");
    if (kind == QLatin1String("microphone"))
        return QStringLiteral("ms-settings:privacy-microphone");
    if (kind == QLatin1String("camera"))
        return QStringLiteral("ms-settings:privacy-webcam");
    if (kind == QLatin1String("notifications"))
        return QStringLiteral("ms-settings:privacy-notifications");
    if (kind == QLatin1String("startup"))
        return QStringLiteral("ms-settings:startupapps");
    return QString();
}

bool isSettingsPage(const QString &uri)
{
    for (const QString &kind : kKinds + QStringList{QStringLiteral("startup")})
        if (uri == settingsPage(kind))
            return true;
    return false;
}

QString describe(const Need &need)
{
    static const QHash<QString, QString> what = {
        {QStringLiteral("location"), QStringLiteral("location")},
        {QStringLiteral("microphone"), QStringLiteral("the microphone")},
        {QStringLiteral("camera"), QStringLiteral("the camera")},
        {QStringLiteral("notifications"), QStringLiteral("reading Windows' notifications")},
    };
    static const QHash<QString, QString> why = {
        {QStringLiteral("off-device"), QStringLiteral("off for this whole computer")},
        {QStringLiteral("off-user"), QStringLiteral("off for you")},
        {QStringLiteral("off-desktop-apps"), QStringLiteral("off for desktop apps")},
        {QStringLiteral("off-app"), QStringLiteral("off for µShellNT")},
        {QStringLiteral("not-asked"), QStringLiteral("not allowed yet")},
        {QStringLiteral("store-only"), QStringLiteral("only in the Store version")},
    };
    if (need.kind == QLatin1String("network")) {
        if (need.state == QLatin1String("plugin-off"))
            return QStringLiteral("network: %1 was refused - only %2 connects to it, and it is turned off (the plugin index turns it on)")
                .arg(need.detail, need.plugins.join(QStringLiteral(", ")));
        if (need.state == QLatin1String("off-policy"))
            return QStringLiteral("network: %1 was refused - only %2 connects to it, turned off by the administrator's policy")
                .arg(need.detail, need.plugins.join(QStringLiteral(", ")));
        return QStringLiteral("network: %1 was refused - no plugin's manifest names it").arg(need.detail);
    }
    if (need.kind == QLatin1String("secret"))
        return QStringLiteral("secret: %1 needs \"%2\" (%3), which is %4").arg(need.plugins.join(QStringLiteral(", ")), need.title, need.detail,
                                                                          need.ok ? QStringLiteral("set") : QStringLiteral("not set"));
    if (need.kind == QLatin1String("policy"))
        return QStringLiteral("policy: %1 is turned off by the administrator's policy").arg(need.detail);
    QString line = QStringLiteral("permission: %1 for %2 is %3").arg(what.value(need.kind, need.kind), need.plugins.join(QStringLiteral(", ")),
                                                                   why.value(need.state, need.state));
    if (!need.settings.isEmpty())
        line += QStringLiteral(" (Settings: %1)").arg(need.settings);
    return line;
}

} // namespace Permissions
