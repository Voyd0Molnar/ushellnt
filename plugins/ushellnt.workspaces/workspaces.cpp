// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of workspaces/1.0. Who keeps the workspaces is looked for in
// order - a tiling manager first, as it owns them when it runs:
//   Windows: GlazeWM, komorebi, then the system's virtual desktops;
//   Linux:   Hyprland, sway / i3, then KDE Plasma's virtual desktops.
// A tiling manager started later is noticed (looked for every 15 s while a
// later choice is in use); one that quits hands over to the next.
// USHELLNT_WORKSPACES_FAKE names a JSON file to report instead (fake.cpp);
// USHELLNT_WORKSPACES_BACKEND=glazewm|komorebi|hyprland|i3 tries only that
// one (tests).

#include <ushellnt/provider.h>

#include "backend.h"
#include "rep_workspaces_1_0_source.h"

#include <QPointer>
#include <QRemoteObjectHostBase>
#include <QTimer>

#include <functional>

#ifdef Q_OS_WIN
#  include <objbase.h>
#  include <windows.h>
#endif

bool sessionShown()
{
#ifdef Q_OS_WIN
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desk)
        return false;
    CloseDesktop(desk);
#endif
    return true;
}

namespace {

using Factory = std::function<Backend *(QObject *)>;

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): only a backend the test names
// (USHELLNT_WORKSPACES_BACKEND, USHELLNT_WORKSPACES_FAKE) - never the
// machine's own virtual desktops or window manager.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}


QList<Factory> candidates()
{
    const QList<QPair<QString, Factory>> all = {
#ifdef Q_OS_WIN
        {QStringLiteral("glazewm"), makeGlazeWm},
        {QStringLiteral("komorebi"), makeKomorebi},
        {QStringLiteral("windows"), makeWinDesktops},
#else
        {QStringLiteral("hyprland"), makeHyprland},
        {QStringLiteral("i3"), makeI3},
#  ifndef Q_OS_MACOS
        {QStringLiteral("kde"), makeKde},
#  endif
        // Windows' tiling managers: only when a test asks for them by name.
        {QStringLiteral("glazewm"), makeGlazeWm},
        {QStringLiteral("komorebi"), makeKomorebi},
#endif
    };
    const QString only = qEnvironmentVariable("USHELLNT_WORKSPACES_BACKEND");
    if (only.isEmpty() && hermetic())
        return {};
    QList<Factory> list;
    for (const auto &[name, make] : all) {
#ifndef Q_OS_WIN
        if (only.isEmpty() && (name == QLatin1String("glazewm") || name == QLatin1String("komorebi")))
            continue;
#endif
        if (only.isEmpty() || name == only)
            list << make;
    }
    return list;
}

class Workspaces : public WorkspacesV1_0SimpleSource
{
public:
    Workspaces()
    {
        const QString fake = qEnvironmentVariable("USHELLNT_WORKSPACES_FAKE");
        if (!fake.isEmpty()) {
            adopt(makeFake(fake, this), 0);
            return;
        }
        m_candidates = candidates();
        m_retry.setInterval(15000);
        QObject::connect(&m_retry, &QTimer::timeout, this, [this] { probe(0); });
        m_retry.start();
        pick(0);
    }

    void switchTo(QString id) override
    {
        if (m_backend)
            m_backend->switchTo(id);
    }
    void create() override
    {
        if (m_backend)
            m_backend->create();
    }
    void moveActiveWindow(QString id) override
    {
        if (m_backend)
            m_backend->moveActiveWindow(id);
    }
    void rename(QString id, QString name) override
    {
        if (m_backend && !name.trimmed().isEmpty())
            m_backend->rename(id, name);
    }

    void step(int delta) override
    {
        if (!m_backend || delta == 0)
            return;
        const QVariantList all = m_backend->rows();
        QVariantMap here;
        for (const QVariant &v : all)
            if (v.toMap().value(QStringLiteral("focused")).toBool())
                here = v.toMap();
        if (here.isEmpty())
            for (const QVariant &v : all)
                if (v.toMap().value(QStringLiteral("shown")).toBool()) {
                    here = v.toMap();
                    break;
                }
        // Among the workspaces of the same monitor.
        QStringList ids;
        for (const QVariant &v : all)
            if (v.toMap().value(QStringLiteral("monitor")) == here.value(QStringLiteral("monitor")))
                ids << v.toMap().value(QStringLiteral("id")).toString();
        if (ids.size() < 2)
            return;
        const int at = int(ids.indexOf(here.value(QStringLiteral("id")).toString()));
        const int n = int(ids.size());
        m_backend->switchTo(ids[((at + (delta > 0 ? 1 : -1)) % n + n) % n]);
    }

private:
    // The first that is here from `from` on.
    void pick(int from)
    {
        for (int i = from; i < m_candidates.size(); ++i) {
            if (Backend *b = m_candidates[i](this)) {
                adopt(b, i);
                return;
            }
        }
        adopt(nullptr, int(m_candidates.size()));
    }

    void adopt(Backend *b, int index)
    {
        if (m_backend && m_backend != b)
            m_backend->deleteLater();
        m_backend = b;
        m_index = index;
        if (!b) {
            setBackend(QString());
            setFeatures({});
            setWorkspaces({});
            return;
        }
        QObject::connect(b, &Backend::rowsChanged, this, [this, b] {
            if (b == m_backend)
                publish();
        });
        QObject::connect(b, &Backend::gone, this, [this, b] {
            if (b == m_backend)
                QTimer::singleShot(0, this, [this, index = m_index] { pick(index + 1); });
        });
        publish();
    }

    void publish()
    {
        setBackend(m_backend->name());
        setFeatures(m_backend->features());
        setWorkspaces(m_backend->rows());
    }

    // Is an earlier choice here now? It takes over once it reports workspaces.
    void probe(int i)
    {
        if (m_probe || i >= m_index)
            return;
        Backend *b = m_candidates[i](this);
        if (!b) {
            probe(i + 1);
            return;
        }
        m_probe = b;
        QObject::connect(b, &Backend::rowsChanged, this, [this, b, i] {
            if (b != m_probe || b->rows().isEmpty())
                return;
            m_probe = nullptr;
            adopt(b, i);
        });
        QObject::connect(b, &Backend::gone, this, [this, b, i] {
            if (b != m_probe)
                return;
            m_probe = nullptr;
            b->deleteLater();
            probe(i + 1);
        });
    }

    QList<Factory> m_candidates;
    QPointer<Backend> m_backend, m_probe;
    int m_index = 0;
    QTimer m_retry;
};

} // namespace

class WorkspacesPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif
        m_workspaces = new Workspaces;
        return host->enableRemoting<WorkspacesV1_0SourceAPI>(m_workspaces);
    }

private:
    Workspaces *m_workspaces = nullptr;
};

#include "workspaces.moc"
