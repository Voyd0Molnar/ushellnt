// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <functional>

// A Store update while the shell runs all day (the Store edition from its
// package only; docs/store-compliance.md). The Store downloads an update
// and stages it, but cannot install it while a process of the package runs
// - and a shell runs until sign-out. So:
//
// 1. Windows says the update is staged (PackageCatalog.OpenForCurrentPackage
//    ().PackageStaging, complete): a quiet offer, once per version - "An
//    update is ready" with Restart now / Later. Never a forced close.
// 2. Restart now - or, with the layout's "updateWhenLocked" (on unless
//    false; never in kiosk mode), once the session has been locked for two
//    minutes: the version is noted (update.json in the state folder), the
//    providers are ended and the shell exits with ShellState::kExitUpdate.
//    The guard then asks the Store to install (core/guard/storeupdate.h);
//    Windows ends the guard and starts it again from the new version
//    (RegisterApplicationRestart). The user's apps stay open throughout:
//    only the shell's own processes end.
// 3. The next start compares the running version with the last one noted
//    (version.json): once after a change, "Updated to X.Y.Z" (with the
//    Store's page for what is new, when the Store id is known); if the
//    update was asked for and the version did not change, a notice says it
//    will be installed after the next sign-out (Windows installs a staged
//    update when nothing of the package runs).
//
// Unpackaged, in the GitHub edition and elsewhere nothing listens
// (windowsSource() is null) and the GitHub edition compiles none of the
// Store calls; the version note works everywhere but only the Store
// edition's host makes one. Tests give a Source of their own and the hooks.
// Where "an update is staged" comes from (moc cannot have it nested).
class PackageUpdateSource : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
signals:
    // `version` as Windows gives it ("1.2.3.0").
    void staged(const QString &version);
};

class PackageUpdate : public QObject
{
    Q_OBJECT

public:
    using Source = PackageUpdateSource;
    // Windows' PackageCatalog for the running package; null when there is
    // none to listen to (not packaged, the GitHub edition, not Windows).
    // USHELLNT_UPDATE_FAKE_STAGED=<version> pretends one is staged two
    // seconds after the start (a manual check without the Store).
    static Source *windowsSource(QObject *parent);

    struct Hooks
    {
        // Notices::offer and Notices::post.
        std::function<bool(const QString &title, const QString &body, const QVariantList &actions,
                           const std::function<void(const QString &)> &onAnswer)>
            offer;
        std::function<void(const QString &title, const QString &body, const QString &kind)> post;
        // End the providers and the shell with ShellState::kExitUpdate.
        std::function<void()> leave;
        // The layout's "updateWhenLocked" and not kiosk mode.
        std::function<bool()> mayRestartWhenLocked;
        // The Store's page for what is new ("" when the Store id is not known).
        std::function<QString()> whatsNewUrl;
        // Open it.
        std::function<void(const QString &url)> open;
    };

    PackageUpdate(Source *source, const Hooks &hooks, const QString &stateDir, QObject *parent = nullptr);

    // The staged version waiting for a restart ("" none).
    QString pending() const { return m_pending; }
    // The session's lock (SystemEvents Locked / Unlocked).
    void setLocked(bool locked);
    // Restart for the pending update now; false when none is pending.
    bool restartNow(const QString &why = QStringLiteral("asked"));
    // How long the session stays locked before the restart.
    int lockedDelay() const { return m_locked.interval(); }

    static constexpr int kLockedMs = 2 * 60 * 1000; // USHELLNT_UPDATE_LOCKED_MS overrides it

    // After a start: the running version against the one the last run noted
    // (and an update asked for), said once through `hooks`, then noted.
    enum class Start {
        First,        // nothing noted before: noted, nothing said
        Same,         // the same version as last time
        Updated,      // a different version: "Updated to"
        NotInstalled, // an update was asked for, the version did not change
    };
    static Start noteStart(const QString &stateDir, const QString &current, const Hooks &hooks);

    // "1.2.3.0" -> "1.2.3"; "1.2" stays.
    static QString shortVersion(const QString &version);

signals:
    void pendingChanged();

private:
    void onStaged(const QString &version);
    void offer();

    Hooks m_hooks;
    QString m_stateDir;
    QString m_pending;
    QString m_offered; // the version offered already
    QTimer m_locked;
    bool m_isLocked = false; // the session, as setLocked() was last told
};
