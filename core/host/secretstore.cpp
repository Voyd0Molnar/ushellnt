// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "secretstore.h"

#include "caller.h"

#include "kiosk.h"
#include "manifest.h"
#include "pluginregistry.h"
#include "secrets.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>

#include <algorithm>

Q_LOGGING_CATEGORY(lcSecrets, "ushellnt.secrets")

namespace {

const PluginRegistry *g_registry = nullptr;

QString localized(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    const QJsonObject texts = v.toObject();
    const QString lang = QLocale().name().section(QLatin1Char('_'), 0, 0);
    return texts.value(lang).toString(texts.value(QStringLiteral("en")).toString());
}

// The plugin, when it may keep secrets at all.
const Manifest *keeper(const QString &pluginId)
{
    const Manifest *m = g_registry ? g_registry->find(pluginId) : nullptr;
    if (!m || !Secrets::validName(pluginId)
        || !m->json.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("secrets")).toBool())
        return nullptr;
    return m;
}

// The "secret" settings of a plugin: key -> its schema, in the manifest's
// order (a JSON object forgets it: where each key first appears after
// "settings" in the file).
QList<QPair<QString, QJsonObject>> secretSettings(const Manifest &m)
{
    const QJsonObject schema = m.json.value(QStringLiteral("settings")).toObject();
    QFile file(QDir(m.folder).filePath(QStringLiteral("plugin.json")));
    const QString text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    const qsizetype from = qMax<qsizetype>(0, text.indexOf(QLatin1String("\"settings\"")));
    QStringList keys = schema.keys();
    std::stable_sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        auto at = [&](const QString &k) {
            const qsizetype i = text.indexOf(QLatin1Char('"') + k + QLatin1Char('"'), from);
            return i < 0 ? text.size() : i;
        };
        return at(a) < at(b);
    });
    QList<QPair<QString, QJsonObject>> out;
    for (const QString &key : std::as_const(keys)) {
        const QJsonObject s = schema.value(key).toObject();
        if (s.value(QStringLiteral("type")).toString() == QLatin1String("secret") && Secrets::validName(key))
            out.append({key, s});
    }
    return out;
}

bool isSecretSetting(const Manifest &m, const QString &key)
{
    const auto settings = secretSettings(m);
    return std::any_of(settings.begin(), settings.end(), [&key](const auto &s) { return s.first == key; });
}

// A plugin and the providers of the services it names (requires and
// optional): whose secrets its settings offer - the AI usage widget, the
// aiusage provider's API keys.
QStringList relatedIds(const QString &pluginId)
{
    const Manifest *widget = g_registry ? g_registry->find(pluginId) : nullptr;
    if (!widget)
        return {};
    QStringList ids{pluginId};
    const QStringList services = widget->json.value(QStringLiteral("requires")).toObject().keys()
                                 + widget->json.value(QStringLiteral("optional")).toObject().keys();
    for (const Manifest &m : g_registry->plugins()) {
        if (ids.contains(m.id))
            continue;
        for (const QJsonValue &p : m.json.value(QStringLiteral("provides")).toArray())
            if (services.contains(p.toObject().value(QStringLiteral("service")).toString())) {
                ids << m.id;
                break;
            }
    }
    return ids;
}

// Whether the code calling may act for `pluginId`'s secrets: the core and
// the official plugins' code (the welcome's "What is missing" asks for a
// required key there) for any; any other plugin for its own and its
// services' providers' (Caller). Nobody reads one back either way.
bool mayTouch(const QString &pluginId)
{
    return Caller::trusted() || Caller::allowOwn(pluginId, QStringLiteral("secrets"), nullptr, nullptr,
                            [&pluginId](const QString &caller) { return relatedIds(caller).contains(pluginId); });
}

bool kioskOn()
{
    return Kiosk::instance() && Kiosk::instance()->active();
}

} // namespace

SecretStore::SecretStore(QObject *parent)
    : QObject(parent)
{
}

void SecretStore::setRegistry(const PluginRegistry *registry)
{
    g_registry = registry;
}

QString SecretStore::where() const
{
    return Secrets::where();
}

QVariantList SecretStore::fields(const QString &pluginId) const
{
    QVariantList out;
    const Manifest *m = keeper(pluginId);
    if (!m || !mayTouch(pluginId))
        return out;
    for (const auto &[key, s] : secretSettings(*m)) {
        QString value = Secrets::read(pluginId, key);
        out.append(QVariantMap{{QStringLiteral("key"), key},
                               {QStringLiteral("title"), localized(s.value(QStringLiteral("title")))},
                               {QStringLiteral("description"), localized(s.value(QStringLiteral("description")))},
                               {QStringLiteral("set"), !value.isEmpty()},
                               {QStringLiteral("hint"), Secrets::hint(value)}});
        value.fill(QChar(0)); // not left behind in this process's memory longer than needed
    }
    return out;
}

bool SecretStore::set(const QString &pluginId, const QString &key, const QString &value)
{
    const Manifest *m = keeper(pluginId);
    const QString v = value.trimmed();
    if (!m || kioskOn() || !isSecretSetting(*m, key) || v.isEmpty())
        return false;
    if (!mayTouch(pluginId))
        return false; // another plugin's: logged by Caller
    if (!Secrets::write(pluginId, key, v)) {
        qCWarning(lcSecrets).noquote() << "the store refused" << key << "of" << pluginId;
        return false;
    }
    qCInfo(lcSecrets).noquote() << key << "of" << pluginId << "set"; // never the value
    emit changed(pluginId);
    return true;
}

QVariantList SecretStore::keepersFor(const QString &pluginId) const
{
    QVariantList out;
    for (const QString &id : relatedIds(pluginId)) {
        const Manifest *m = keeper(id);
        if (m && !secretSettings(*m).isEmpty())
            out.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), m->name()}});
    }
    return out;
}

bool SecretStore::forget(const QString &pluginId, const QString &key)
{
    const Manifest *m = keeper(pluginId);
    if (!m || kioskOn() || !isSecretSetting(*m, key))
        return false;
    if (!mayTouch(pluginId))
        return false;
    if (!Secrets::remove(pluginId, key))
        return false;
    qCInfo(lcSecrets).noquote() << key << "of" << pluginId << "taken out";
    emit changed(pluginId);
    return true;
}
