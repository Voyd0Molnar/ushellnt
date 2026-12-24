// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>

class GlobalHotkey;
class HookThread;
class QQmlEngine;
class QQuickView;

// Kiosk mode (ROADMAP 0.6): for shops, receptions, schools and production
// lines - also on Windows Pro, where Microsoft's Shell Launcher is not
// there. The layout's
//
//   "kiosk": { "apps": ["<appId>", ...], "code": "<the code's hash, hash()>",
//              "resetAt": "03:00", "resetAfterIdle": 600,
//              "policies": false }   // the GitHub edition only
//
// turns it on (with "locked": true): no edit mode, no bar menus, no panels
// or palette, no scratchpads; only the allowed apps in the apps widget; an
// allowed app that closes is started again; the Windows taskbar hidden
// and the Windows key swallowed; a reset (every window closed, the allowed
// apps started again) at a set hour or after idle time (Windows). Leaving
// needs the administrator's code: Ctrl+Alt+Shift+K asks for it on screen,
// `ushellnt msg kiosk off <code>` from a script.
//
// It says what it cannot do (limits()): the shell is not a security
// boundary by itself - an administrator account, Task Manager, the Run
// box, Control Panel. The Store's build does not set Windows' policies
// itself - its package cannot: IT sets DisableTaskMgr, NoRun and
// NoControlPanel with Group Policy or Intune (tools/deploy); it only reads
// and reports them, and the account type. The GitHub edition
// (core/common/edition.h, "kiosk-policies") can also set them for this
// account with "policies": true, keeping each value as it was and putting
// it back when kiosk mode ends (or at the next start after a crash).
class Kiosk : public QObject
{
    Q_OBJECT

public:
    // windows: the windows/1 service as the registry gives it, or null.
    using Service = std::function<QObject *()>;
    Kiosk(QQmlEngine *engine, Service windows, QObject *parent = nullptr);
    ~Kiosk() override;
    static Kiosk *instance();

    // The layout's "kiosk" (empty: off).
    void setConfig(const QJsonObject &config);
    bool active() const { return !m_config.isEmpty(); }
    QStringList apps() const { return m_apps; }
    // What kiosk mode cannot enforce here, and what it did, for people.
    QStringList limits() const;

    // Turns kiosk mode on in the layout (locking it) with these apps and
    // this code; off again with the code. False with why.
    static bool turnOn(const QStringList &apps, const QString &code, const QJsonObject &options, QString *error);
    static bool turnOff(const QString &code, QString *error);
    // The code as the layout keeps it:
    //   "pbkdf2-sha256$<iterations>$<salt, base64>$<key, base64>"
    // PBKDF2-HMAC-SHA256 over the code's UTF-8 with a random 16-byte salt
    // and a 32-byte key. Codes are short (four characters and up), so the
    // hash has to be slow to try: kIterations takes roughly 50-100 ms on a
    // slow machine (measure it there before changing it); a check runs only
    // when someone types a code. USHELLNT_KIOSK_ITERATIONS lowers it for
    // tests (never below 1000).
    static QString hash(const QString &code);
    // Whether `code` is the one `stored` keeps, compared in constant time.
    // Also takes the older form - bare lowercase SHA-256 hex of
    // "ushellnt-kiosk:<code>", from layouts and policies written before -
    // which the next turnOn() replaces.
    static bool matches(const QString &code, const QString &stored);
    static bool isLegacyHash(const QString &stored);
    // Milliseconds since the last input. Both are Windows' 32-bit tick
    // counts, which start again from 0 every 49.7 days: the difference in
    // 32 bits stays right across that, a 64-bit one never again after it.
    static constexpr quint32 idleMs(quint32 nowTick, quint32 lastInputTick) { return nowTick - lastInputTick; }
    static QString legacyHash(const QString &code);
    static constexpr int kIterations = 200000;
    // Milliseconds until a code may be tried again (0: now). Five wrong
    // codes in a row: 30 s, then twice as long each time (up to 16 min),
    // for the prompt and `ushellnt msg kiosk off` alike.
    int lockedOutMs() const;
    // The per-user policies set by kiosk mode and not put back yet (the
    // GitHub edition's "policies").
    static bool policiesSet();
    // A wrong code a few times in a row: wait (lockedOutMs()).
    bool checkCode(const QString &code);

    // Every window closed, the allowed apps started again.
    void reset();
    // The Windows-key hook set again if kiosk mode holds it (Windows may
    // have removed it - hookthread.h). The host calls it after sleep,
    // unlock and a reconnected session.
    void rehook();
    // The code prompt on screen (Ctrl+Alt+Shift+K).
    void askForCode();
    void hidePrompt();

signals:
    void changed();

private:
    void tick();
    void ensureApps();
    // One pass of a reset: every window the replica knows the id of closed.
    // Returns how many rows did not answer an id yet.
    int closeWindows();
    void startHooks();
    void stopHooks();
    void applyPolicies(bool on);
    QObject *replica() const;

    QQmlEngine *m_engine;
    Service m_windows;
    QJsonObject m_config;
    QStringList m_apps;
    QTimer m_timer;
    QHash<QString, QElapsedTimer> m_launched; // appId → since its last start
    QString m_lastResetDay;
    QElapsedTimer m_resetting; // valid while a reset closes windows (no starts)
    int m_resetMs = 0;
    QSet<quint64> m_resetClosed; // asked to close in this reset (once each)
    GlobalHotkey *m_exitKey = nullptr;
    QQuickView *m_prompt = nullptr;
    int m_wrong = 0;
    int m_lockOuts = 0;   // lock-outs in a row, for the doubling wait
    int m_lockOutMs = 0;  // how long the current one lasts
    QElapsedTimer m_lockedOut;
    bool m_warnedLegacy = false;
    std::unique_ptr<HookThread> m_keyHook; // the Windows key swallowed, on its own thread
};
