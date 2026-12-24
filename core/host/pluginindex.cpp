// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "pluginindex.h"

#include "caller.h"
#include "installjob.h"

#include "layouteditor.h"
#include "layoutio.h"
#include "manifest.h"
#include "plugininstall.h"
#include "policy.h"
#include "serviceregistry.h"
#include "pluginregistry.h"
#include "translations.h"

#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QJsonArray>
#include <algorithm>

namespace {

const PluginRegistry *g_index = nullptr;
std::function<QString()> g_rescan;

QString described(const QJsonValue &v)
{
    // A string, or {"en": ..., "pl": ...}: in the shell's language.
    return Translations::text(v);
}

QStringList strings(const QJsonValue &v)
{
    QStringList list;
    for (const QJsonValue &s : v.toArray())
        list << s.toString();
    return list;
}

QVariantList permissions(const QJsonObject &p)
{
    QVariantList list;
    auto add = [&list](const char *kind, const QString &detail = QString()) {
        list.append(QVariantMap{{QStringLiteral("kind"), QString::fromLatin1(kind)}, {QStringLiteral("detail"), detail}});
    };
    for (const QString &host : strings(p.value(QStringLiteral("network"))))
        add("network", host);
    if (p.value(QStringLiteral("secrets")).toBool())
        add("secrets");
    if (p.value(QStringLiteral("launch")).toBool())
        add("launch");
    if (p.value(QStringLiteral("processes")).toBool())
        add("processes");
    if (p.value(QStringLiteral("windows")).toBool())
        add("windows");
    for (const QString &folder : strings(p.value(QStringLiteral("files"))))
        add("files", folder);
    for (const QString &setting : strings(p.value(QStringLiteral("system"))))
        add("system", setting);
    return list;
}

const QString kSelf = QStringLiteral("ushellnt.panel.plugins");
const QString kPolicyReason = QString::fromLatin1(PluginIndex::kTurnedOffByPolicy);

QStringList listed(const QJsonObject &layout)
{
    return strings(layout.value(QStringLiteral("disabledPlugins")));
}

// Why a plugin may not be turned off from the index, or "".
QString fixedReason(const QString &id, const QString &reason, const QJsonObject &layout)
{
    if (reason == kPolicyReason)
        return QStringLiteral("policy");
    if (id == kSelf)
        return QStringLiteral("self");
    if (id == layout.value(QStringLiteral("theme")).toString())
        return QStringLiteral("theme");
    for (const QJsonValue &s : layout.value(QStringLiteral("surfaces")).toArray())
        if (s.toObject().value(QStringLiteral("plugin")).toString() == id)
            return QStringLiteral("surface");
    return QString();
}

QVariantMap entry(const Manifest &m, const QString &reason, const QString &source)
{
    QStringList provides, needs;
    for (const QJsonValue &v : m.json.value(QStringLiteral("provides")).toArray()) {
        const QJsonObject o = v.toObject();
        provides << o.value(QStringLiteral("service")).toString() + QLatin1Char('/') + o.value(QStringLiteral("version")).toString();
    }
    const QJsonObject req = m.json.value(QStringLiteral("requires")).toObject();
    for (auto it = req.begin(); it != req.end(); ++it)
        needs << it.key() + QLatin1Char(' ') + it.value().toString();
    return {
        {QStringLiteral("id"), m.id},
        {QStringLiteral("name"), m.name().isEmpty() ? m.id : m.name()},
        {QStringLiteral("description"), described(m.json.value(QStringLiteral("description")))},
        {QStringLiteral("kind"), m.kind},
        {QStringLiteral("version"), m.version},
        {QStringLiteral("folder"), m.folder},
        {QStringLiteral("official"), source == QLatin1String("official")},
        {QStringLiteral("source"), source},
        {QStringLiteral("platforms"), strings(m.json.value(QStringLiteral("platforms")))},
        {QStringLiteral("loaded"), reason.isEmpty()},
        {QStringLiteral("reason"), reason},
        {QStringLiteral("provides"), provides},
        {QStringLiteral("requires"), needs},
        {QStringLiteral("permissions"), permissions(m.json.value(QStringLiteral("permissions")).toObject())},
        {QStringLiteral("refused"), Caller::refusedFor(m.id)},
    };
}

} // namespace

PluginEvents *PluginEvents::instance()
{
    static PluginEvents events;
    return &events;
}

PluginIndex::PluginIndex(QObject *parent)
    : QObject(parent)
{
    if (LayoutEditor *editor = LayoutEditor::instance())
        connect(editor, &LayoutEditor::changed, this, &PluginIndex::changed);
    connect(PluginEvents::instance(), &PluginEvents::changed, this, &PluginIndex::changed);
}

PluginIndex::~PluginIndex() = default;

void PluginIndex::setRescan(std::function<QString()> rescan)
{
    g_rescan = std::move(rescan);
}

QStringList PluginIndex::userTurnedOff(const QJsonObject &layout)
{
    QStringList ids;
    for (const QString &id : listed(layout))
        if (fixedReason(id, QString(), layout).isEmpty())
            ids << id;
    return ids;
}

QString PluginIndex::setTurnedOff(const QString &id, bool off)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    LayoutEditor *editor = LayoutEditor::instance();
    if (!g_index || !editor || editor->savePath().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked())
        return QStringLiteral("locked");
    QVariantMap plugin;
    for (const QVariant &v : plugins())
        if (v.toMap().value(QStringLiteral("id")).toString() == id)
            plugin = v.toMap();
    if (plugin.isEmpty())
        return QStringLiteral("unknown");
    const QString fixed = plugin.value(QStringLiteral("fixed")).toString();
    if (fixed == QLatin1String("policy") || (off && !fixed.isEmpty()))
        return fixed; // turning a bar or the theme on again is fine
    const QJsonObject layout = editor->json();
    QStringList ids = listed(layout);
    if (off == ids.contains(id))
        return QString(); // so already
    if (off)
        ids << id;
    else
        ids.removeAll(id);
    ids.sort();
    editor->setValue(QStringLiteral("disabledPlugins"), ids.isEmpty() ? QJsonValue() : QJsonValue(QJsonArray::fromStringList(ids)));
    return QString();
}

void PluginIndex::setRegistry(const PluginRegistry *registry)
{
    g_index = registry;
}

QVariantList PluginIndex::plugins() const
{
    QVariantList list;
    if (!g_index)
        return list;
    const LayoutEditor *editor = LayoutEditor::instance();
    const QJsonObject layout = editor ? editor->json() : QJsonObject();
    const QStringList off = listed(layout);
    const bool editable = editor && !editor->savePath().isEmpty() && !LayoutIO::locked();
    auto withSwitch = [&](QVariantMap e) {
        const QString id = e.value(QStringLiteral("id")).toString();
        const QString reason = e.value(QStringLiteral("reason")).toString();
        const QString fixed = fixedReason(id, reason, layout);
        const bool wantsOff = off.contains(id);
        const bool policy = reason == kPolicyReason;
        e.insert(QStringLiteral("off"), policy || wantsOff);
        e.insert(QStringLiteral("fixed"), fixed);
        // A bar or theme listed by hand may still be taken off the list.
        e.insert(QStringLiteral("canSwitch"), editable && !policy && (fixed.isEmpty() || wantsOff));
        // Every switch counts at once, a service's too: the registry is read
        // anew after each change and applied in place (Host::applyPluginSwitch,
        // ServiceRegistry::pluginsChanged) - nothing waits for a restart...
        e.insert(QStringLiteral("live"), true);
        e.insert(QStringLiteral("restart"), false);
        e.insert(QStringLiteral("removable"), e.value(QStringLiteral("source")).toString() == QLatin1String("user") && editable
                                                  && fixed != QLatin1String("surface") && fixed != QLatin1String("theme"));
        return e;
    };
    const ServiceRegistry *services = ServiceRegistry::instance();
    for (const Manifest &m : g_index->plugins()) {
        QVariantMap e = withSwitch(entry(m, QString(), g_index->source(m.folder, m.id)));
        // ... but for a service turned on that was off since the start,
        // whose interfaces were asked for meanwhile with no one to give
        // them: those asks were answered "not available", and they get it
        // at the next start (ServiceRegistry::waitsForRestart).
        if (services && m.kind == QLatin1String("provider") && services->waitsForRestart(m))
            e.insert(QStringLiteral("restart"), true);
        list.append(e);
    }
    for (const PluginRegistry::Rejected &r : g_index->rejected()) {
        Manifest m;
        QString error;
        if (!Manifest::read(r.folder, &m, &error)) { // not even its manifest: the folder stands in
            m = Manifest();
            m.folder = r.folder;
            m.id = QFileInfo(r.folder).fileName();
        }
        list.append(withSwitch(entry(m, r.reason, g_index->source(m.folder, m.id))));
    }
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        if (x.value(QStringLiteral("loaded")).toBool() != y.value(QStringLiteral("loaded")).toBool())
            return x.value(QStringLiteral("loaded")).toBool();
        return x.value(QStringLiteral("name")).toString().localeAwareCompare(y.value(QStringLiteral("name")).toString()) < 0;
    });
    return list;
}

QString PluginIndex::blocked() const
{
    // Safe mode has nowhere to save the layout: nothing is added there either.
    const LayoutEditor *editor = LayoutEditor::instance();
    if (!g_index || !editor || editor->savePath().isEmpty() || g_index->userRoot().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked())
        return QStringLiteral("locked");
    return QString();
}

bool PluginIndex::canInstall() const
{
    // DisablePluginInstall: the buttons go (PluginInstall::inspect refuses
    // it as well); removing stays possible.
    return blocked().isEmpty() && !Policy::current().pluginInstallOff;
}

QVariantMap PluginIndex::inspect(const QString &pathOrUrl)
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("problems"), QStringList{QStringLiteral("not for plugins")}}});
    m_offer.reset();
    if (!g_index)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("problems"), QStringList{QStringLiteral("µShellNT is not running")}}};
    return take(std::make_unique<PluginInstall::Offer>(PluginInstall::inspect(pathOrUrl, g_index->userRoot())));
}

QVariantMap PluginIndex::take(std::unique_ptr<PluginInstall::Offer> offer)
{
    const QString why = blocked();
    if (why == QLatin1String("locked"))
        offer->problems << QStringLiteral("the layout is locked");
    else if (!why.isEmpty())
        offer->problems << QStringLiteral("nothing can be added now (safe mode, or no plugin folder)");
    const QVariantMap map{
        {QStringLiteral("ok"), offer->ok()},
        {QStringLiteral("id"), offer->id},
        {QStringLiteral("name"), offer->name},
        {QStringLiteral("kind"), offer->kind},
        {QStringLiteral("version"), offer->version},
        {QStringLiteral("description"), offer->description},
        {QStringLiteral("asks"), offer->asks},
        {QStringLiteral("permissions"), permissions(offer->permissions)},
        {QStringLiteral("problems"), offer->problems},
        {QStringLiteral("warnings"), offer->warnings},
        {QStringLiteral("replaces"), !offer->replaces.isEmpty()},
        {QStringLiteral("live"), offer->kind != QLatin1String("provider")},
        {QStringLiteral("official"), false},
    };
    if (offer->ok())
        m_offer = std::move(offer);
    return map;
}

QString PluginIndex::inspectLater(const QString &pathOrUrl)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    m_offer.reset();
    InstallJob *job = InstallJob::instance();
    if (!g_index || !job) {
        // No running shell (a test of the index alone): as inspect(), the
        // answer still comes as inspected(), after this returns.
        const QVariantMap map = inspect(pathOrUrl);
        QTimer::singleShot(0, this, [this, map] { emit inspected(map); });
        return QString();
    }
    const QString why = blocked();
    if (!why.isEmpty())
        return why;
    if (!m_jobConnected) {
        m_jobConnected = true;
        connect(job, &InstallJob::progress, this, [this, job](qint64 done, qint64 total) {
            if (m_inspecting && job->kind() == QLatin1String("plugin"))
                emit inspectProgress(done, total);
        });
    }
    // The offer travels from the worker to the GUI thread in this holder:
    // written by the work, read by `done` after the worker has finished.
    auto holder = std::make_shared<std::unique_ptr<PluginInstall::Offer>>();
    const QString userRoot = g_index->userRoot();
    QPointer<PluginIndex> self(this);
    QString busy;
    const bool started = job->start(
        QStringLiteral("plugin"), QUrl(pathOrUrl).isLocalFile() ? QUrl(pathOrUrl).toLocalFile() : pathOrUrl,
        [holder, pathOrUrl, userRoot](Archive::Progress &progress) {
            *holder = std::make_unique<PluginInstall::Offer>(PluginInstall::inspect(pathOrUrl, userRoot, &progress));
            return QVariantMap{{QStringLiteral("ok"), (*holder)->ok()}};
        },
        [self, holder](const QVariantMap &result) {
            if (!self)
                return; // the panel went; the offer's temp folder goes with the holder
            self->m_inspecting = false;
            emit self->inspectingChanged();
            QVariantMap map;
            if (result.value(QStringLiteral("cancelled")).toBool() || !*holder) {
                map = {{QStringLiteral("ok"), false}, {QStringLiteral("cancelled"), true}, {QStringLiteral("problems"), QStringList()}};
            } else {
                map = self->take(std::move(*holder));
                map.insert(QStringLiteral("cancelled"), false);
            }
            emit self->inspected(map);
        },
        &busy);
    if (!started)
        return busy;
    m_inspecting = true;
    emit inspectingChanged();
    emit inspectProgress(0, 0);
    return QString();
}

void PluginIndex::cancelInspect()
{
    USHELLNT_INTERNAL_ONLY();
    InstallJob *job = InstallJob::instance();
    if (m_inspecting && job && job->kind() == QLatin1String("plugin"))
        job->cancel();
}

QString PluginIndex::install()
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    if (!m_offer || !m_offer->ok())
        return QStringLiteral("nothing");
    const QString why = blocked();
    if (!why.isEmpty())
        return why;
    const std::unique_ptr<PluginInstall::Offer> offer = std::move(m_offer);
    QString error;
    if (!PluginInstall::install(*offer, g_index->userRoot(), &error))
        return error;
    if (g_rescan)
        g_rescan();
    return QString();
}

void PluginIndex::dismiss()
{
    USHELLNT_INTERNAL_ONLY();
    m_offer.reset();
}

QString PluginIndex::remove(const QString &id)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    const QString why = blocked();
    if (!why.isEmpty())
        return why;
    QVariantMap plugin;
    for (const QVariant &v : plugins())
        if (v.toMap().value(QStringLiteral("id")).toString() == id)
            plugin = v.toMap();
    if (plugin.isEmpty())
        return QStringLiteral("unknown");
    const QString source = plugin.value(QStringLiteral("source")).toString();
    if (source != QLatin1String("user"))
        return source; // "official" or "other"
    const QString fixed = plugin.value(QStringLiteral("fixed")).toString();
    if (fixed == QLatin1String("surface") || fixed == QLatin1String("theme"))
        return fixed;
    QString error;
    if (!PluginInstall::remove(id, g_index->userRoot(), &error))
        return error;
    if (g_rescan)
        g_rescan();
    return QString();
}

QString PluginIndex::putBack(const QString &id)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    const QString why = blocked();
    if (!why.isEmpty())
        return why;
    QString error;
    if (!PluginInstall::restore(id, g_index->userRoot(), &error))
        return error;
    if (g_rescan)
        g_rescan();
    return QString();
}

QStringList PluginIndex::removedIds() const
{
    return g_index && !g_index->userRoot().isEmpty() ? PluginInstall::removed(g_index->userRoot()) : QStringList();
}
