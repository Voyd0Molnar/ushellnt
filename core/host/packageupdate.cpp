// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "packageupdate.h"

#include "shellstate.h"
#include "statefile.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QPointer>
#include <QVariantMap>

#if defined(Q_OS_WIN) && !defined(USHELLNT_EDITION_GITHUB)
#  define USHELLNT_PACKAGE_CATALOG 1
#  include <windows.h>
#  include <winrt/Windows.ApplicationModel.h>
#  include <winrt/Windows.Foundation.h>
#endif

Q_LOGGING_CATEGORY(lcPackageUpdate, "ushellnt.update")

namespace {

QString updatePath(const QString &stateDir)
{
    return QDir(stateDir).absoluteFilePath(QStringLiteral("update.json"));
}

QString versionPath(const QString &stateDir)
{
    return QDir(stateDir).absoluteFilePath(QStringLiteral("version.json"));
}

#ifdef USHELLNT_PACKAGE_CATALOG
// PackageStaging (IsComplete: the update is staged) comes on a thread of Windows' pool: the version goes to the
// source's own thread. The handler is revoked before the source goes.
class CatalogSource : public PackageUpdateSource
{
public:
    explicit CatalogSource(QObject *parent) : PackageUpdateSource(parent)
    {
        using namespace winrt::Windows::ApplicationModel;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Initialised already on this thread.
        }
        try {
            m_catalog = PackageCatalog::OpenForCurrentPackage();
            m_token = m_catalog.PackageStaging([this](const PackageCatalog &, const PackageStagingEventArgs &args) {
                if (!args.IsComplete() || args.ErrorCode() < 0)
                    return;
                const auto v = args.Package().Id().Version();
                const QString version = QStringLiteral("%1.%2.%3.%4").arg(v.Major).arg(v.Minor).arg(v.Build).arg(v.Revision);
                QMetaObject::invokeMethod(this, [this, version] { emit staged(version); }, Qt::QueuedConnection);
            });
            qCInfo(lcPackageUpdate) << "listening for Store updates of the package";
        } catch (const winrt::hresult_error &e) {
            m_catalog = nullptr;
            qCWarning(lcPackageUpdate).noquote() << "cannot listen for Store updates:" << QString::fromWCharArray(e.message().c_str());
        }
    }
    ~CatalogSource() override
    {
        if (!m_catalog)
            return;
        try {
            m_catalog.PackageStaging(m_token);
        } catch (const winrt::hresult_error &) {
        }
    }

private:
    winrt::Windows::ApplicationModel::PackageCatalog m_catalog{nullptr};
    winrt::event_token m_token{};
};
#endif

} // namespace

PackageUpdateSource *PackageUpdate::windowsSource(QObject *parent)
{
#ifndef USHELLNT_EDITION_GITHUB
    const QString fake = qEnvironmentVariable("USHELLNT_UPDATE_FAKE_STAGED");
    if (!fake.isEmpty()) {
        auto *source = new PackageUpdateSource(parent);
        QTimer::singleShot(2000, source, [source, fake] { emit source->staged(fake); });
        return source;
    }
#endif
#ifdef USHELLNT_PACKAGE_CATALOG
    if (ShellState::packaged())
        return new CatalogSource(parent);
#endif
    Q_UNUSED(parent)
    return nullptr;
}

PackageUpdate::PackageUpdate(Source *source, const Hooks &hooks, const QString &stateDir, QObject *parent)
    : QObject(parent), m_hooks(hooks), m_stateDir(stateDir)
{
    m_locked.setSingleShot(true);
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_UPDATE_LOCKED_MS", &ok);
    m_locked.setInterval(ok && ms >= 0 ? ms : kLockedMs);
    connect(&m_locked, &QTimer::timeout, this, [this] { restartNow(QStringLiteral("the session stayed locked")); });
    if (source)
        connect(source, &PackageUpdateSource::staged, this, &PackageUpdate::onStaged);
}

QString PackageUpdate::shortVersion(const QString &version)
{
    QStringList parts = version.trimmed().split(QLatin1Char('.'));
    if (parts.size() == 4 && parts.last() == QLatin1String("0"))
        parts.removeLast();
    return parts.join(QLatin1Char('.'));
}

void PackageUpdate::onStaged(const QString &version)
{
    const QString v = shortVersion(version);
    if (v.isEmpty())
        return;
    // The running version staged again (a repair): nothing to restart for.
    if (v == shortVersion(QCoreApplication::applicationVersion()))
        return;
    qCInfo(lcPackageUpdate).noquote() << "the Store staged version" << v;
    if (m_pending != v) {
        m_pending = v;
        emit pendingChanged();
    }
    offer();
    // Staged while the session is locked already: the wait starts now.
    if (m_isLocked && !m_locked.isActive())
        setLocked(true);
}

void PackageUpdate::offer()
{
    if (m_offered == m_pending || !m_hooks.offer)
        return;
    m_offered = m_pending;
    const bool whenLocked = m_hooks.mayRestartWhenLocked && m_hooks.mayRestartWhenLocked();
    const QString title = tr("An update is ready");
    QString body = tr("Version %1 is downloaded. Restarting the shell takes a few seconds; your apps stay open.").arg(m_pending);
    if (whenLocked)
        body += QLatin1Char(' ') + tr("Otherwise the shell restarts for it the next time the screen is locked.");
    const QVariantList actions = {
        QVariantMap{{QStringLiteral("id"), QStringLiteral("restart")}, {QStringLiteral("label"), tr("Restart now")}},
        QVariantMap{{QStringLiteral("id"), QStringLiteral("later")}, {QStringLiteral("label"), tr("Later")}},
    };
    QPointer<PackageUpdate> self(this);
    const bool shown = m_hooks.offer(title, body, actions, [self](const QString &id) {
        if (self && id == QLatin1String("restart"))
            self->restartNow();
    });
    // A mode that wants quiet: kept in the history at least.
    if (!shown && m_hooks.post)
        m_hooks.post(title, body, QStringLiteral("info"));
}

void PackageUpdate::setLocked(bool locked)
{
    m_isLocked = locked;
    if (!locked) {
        m_locked.stop();
        return;
    }
    if (m_pending.isEmpty() || !m_hooks.mayRestartWhenLocked || !m_hooks.mayRestartWhenLocked())
        return;
    m_locked.start();
}

bool PackageUpdate::restartNow(const QString &why)
{
    if (m_pending.isEmpty())
        return false;
    m_locked.stop();
    qCInfo(lcPackageUpdate).noquote() << QStringLiteral("restarting for version %1 (%2)").arg(m_pending, why);
    QJsonObject note{
        {QStringLiteral("version"), m_pending},
        {QStringLiteral("from"), shortVersion(QCoreApplication::applicationVersion())},
        {QStringLiteral("asked"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
    };
    StateFile::saveJson(updatePath(m_stateDir), note);
    if (m_hooks.leave)
        m_hooks.leave();
    return true;
}

PackageUpdate::Start PackageUpdate::noteStart(const QString &stateDir, const QString &current, const Hooks &hooks)
{
    const QString now = shortVersion(current);
    const QString last = StateFile::loadJson(versionPath(stateDir)).json.value(QStringLiteral("version")).toString();
    const QString asked = StateFile::loadJson(updatePath(stateDir)).json.value(QStringLiteral("version")).toString();
    QFile::remove(updatePath(stateDir));
    StateFile::saveJson(versionPath(stateDir), QJsonObject{{QStringLiteral("version"), now}});

    auto say = [&hooks](const QString &title, const QString &body, const QString &kind, const QString &url) {
        if (!url.isEmpty() && hooks.offer && hooks.open) {
            const QVariantList actions = {
                QVariantMap{{QStringLiteral("id"), QStringLiteral("whatsnew")}, {QStringLiteral("label"), tr("What's new")}},
            };
            const auto open = hooks.open;
            if (hooks.offer(title, body, actions, [open, url](const QString &id) {
                    if (id == QLatin1String("whatsnew"))
                        open(url);
                }))
                return;
        }
        if (hooks.post)
            hooks.post(title, body, kind);
    };

    if (last.isEmpty()) {
        qCInfo(lcPackageUpdate).noquote() << "first start of version" << now;
        return Start::First;
    }
    if (last != now) {
        qCInfo(lcPackageUpdate).noquote() << QStringLiteral("updated from %1 to %2").arg(last, now);
        say(tr("Updated to %1").arg(now), tr("The shell now runs version %1 (it was %2).").arg(now, last),
            QStringLiteral("done"), hooks.whatsNewUrl ? hooks.whatsNewUrl() : QString());
        return Start::Updated;
    }
    if (!asked.isEmpty() && asked != now) {
        qCWarning(lcPackageUpdate).noquote() << "the update to" << asked << "was not installed; still" << now;
        say(tr("The update was not installed"),
            tr("Version %1 could not be installed now. Windows installs it after you sign out.").arg(asked),
            QStringLiteral("warning"), QString());
        return Start::NotInstalled;
    }
    return Start::Same;
}
