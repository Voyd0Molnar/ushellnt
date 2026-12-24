// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "qmlprewarm.h"

#include "pluginregistry.h"

#include <QFileInfo>
#include <QLoggingCategory>
#include <QQmlComponent>
#include <QQmlEngine>

#include <algorithm>

Q_LOGGING_CATEGORY(lcPrewarm, "ushellnt.prewarm")

static int kindOrder(const QString &kind)
{
    if (kind == QLatin1String("panel"))
        return 0;
    if (kind == QLatin1String("widget"))
        return 1;
    if (kind == QLatin1String("surface"))
        return 2;
    return -1; // providers, themes, commands, languages: no QML of their own to make
}

QList<QUrl> QmlPrewarm::plan(const PluginRegistry &registry, const QSet<QString> &inUse, const QString &platform)
{
    struct Item
    {
        int order;
        QString id;
        QUrl url;
    };
    QList<Item> items;
    for (const Manifest &m : registry.plugins()) {
        const int order = kindOrder(m.kind);
        if (order < 0 || inUse.contains(m.id) || registry.turnedOff(m.id) || !m.runsOn(platform))
            continue;
        if (registry.source(m.folder, m.id) != QLatin1String("official"))
            continue; // the user's own and development folders: compiled when used
        const QUrl url = m.qmlUrl();
        if (url.isEmpty() || !url.isLocalFile() || !QFileInfo::exists(url.toLocalFile()))
            continue;
        items.append({order, m.id, url});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        return a.order != b.order ? a.order < b.order : a.id < b.id;
    });
    QList<QUrl> urls;
    for (const Item &i : std::as_const(items))
        if (!urls.contains(i.url))
            urls.append(i.url);
    return urls;
}

bool QmlPrewarm::wantedByDefault()
{
    const QByteArray env = qgetenv("USHELLNT_QML_PREWARM");
    if (env == "0")
        return false;
    if (env == "1")
        return true;
#ifdef USHELLNT_QML_PREWARM
    return true;
#else
    return false;
#endif
}

QmlPrewarm::QmlPrewarm(QQmlEngine *engine, const QList<QUrl> &urls, QObject *parent)
    : QObject(parent), m_engine(engine), m_urls(urls)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &QmlPrewarm::next);
}

QmlPrewarm::~QmlPrewarm()
{
    stop();
}

void QmlPrewarm::start(int delayMs, int gapMs)
{
    if (m_stopped || m_done || m_timer.isActive() || m_current)
        return;
    m_gapMs = qMax(0, gapMs);
    qCInfo(lcPrewarm).noquote() << "compiling" << m_urls.size() << "official plugin file(s) ahead, in"
                                << delayMs << "ms";
    m_timer.start(qMax(0, delayMs));
}

void QmlPrewarm::stop()
{
    if (m_stopped)
        return;
    m_stopped = true;
    m_timer.stop();
    if (m_current) {
        // Let go: an asynchronous load still running finishes inside Qt and
        // is dropped with the component.
        m_current->disconnect(this);
        m_current->deleteLater();
        m_current = nullptr;
    }
    if (!m_done) {
        m_done = true;
        qCInfo(lcPrewarm).noquote() << "stopped after" << m_compiled.size() << "of" << m_urls.size();
        emit done();
    }
}

void QmlPrewarm::next()
{
    if (m_stopped || m_done)
        return;
    if (!m_engine || m_index >= m_urls.size()) {
        m_done = true;
        qCInfo(lcPrewarm).noquote() << "compiled ahead:" << m_compiled.size() << "file(s)," << m_failed.size()
                                    << "would not compile";
        emit done();
        return;
    }
    const QUrl url = m_urls.at(m_index++);
    // Asynchronous: Qt reads and compiles the file (and the files it uses
    // from its folder) on its loader thread where it can, and writes the
    // result to its disk cache. Nothing is made: no object, no binding, no
    // code of the plugin runs - only compiled.
    auto *component = new QQmlComponent(m_engine, url, QQmlComponent::Asynchronous, this);
    m_current = component;
    if (component->isLoading()) {
        connect(component, &QQmlComponent::statusChanged, this, [this, component](QQmlComponent::Status s) {
            if (s != QQmlComponent::Loading)
                settle(component);
        });
    } else {
        settle(component); // already compiled in this session: Ready at once
    }
}

void QmlPrewarm::settle(QQmlComponent *component)
{
    if (component != m_current)
        return;
    m_current = nullptr;
    const QUrl url = component->url();
    if (component->isReady()) {
        m_compiled.append(url);
        qCDebug(lcPrewarm).noquote() << "compiled" << url.toString();
    } else {
        m_failed.append(url);
        // Said once, quietly: the same error shows when the plugin is used.
        qCInfo(lcPrewarm).noquote() << "would not compile:" << url.toString() << "-" << component->errorString().trimmed();
    }
    component->disconnect(this);
    component->deleteLater();
    if (!m_stopped)
        m_timer.start(m_gapMs);
}
