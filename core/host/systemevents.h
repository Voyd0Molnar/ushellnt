// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QTimer>

// What the system went through while the shell was not looking: sleep and
// hibernation, a locked or reconnected session (RDP), the displays changed
// as a whole, the clock set. After each the shell checks itself once the
// system has settled (resync): the bars on the right monitors at the right
// size, their edges reserved again, the clocks read anew
// (docs/test-matrix.md).
//
// On Windows a hidden top-level window of its own hears them, so it does not
// depend on any bar being there: WM_POWERBROADCAST (also for modern standby,
// RegisterSuspendResumeNotification), WM_WTSSESSION_CHANGE
// (WTSRegisterSessionNotification), WM_DISPLAYCHANGE, WM_TIMECHANGE and the
// displays going dark or lit (GUID_CONSOLE_DISPLAY_STATE through
// RegisterPowerSettingNotification). Elsewhere only simulate() and
// fromNative() drive it, as the tests do.
//
// Monitors plugged or unplugged, a DPI change and a full-screen app are not
// here: Qt's screens, the bars' own DPI events and their AppBar tell those.
class SystemEvents : public QObject
{
    Q_OBJECT

public:
    enum Event {
        Suspending,     // going to sleep or hibernation
        Resumed,        // back from sleep or hibernation (any kind)
        Locked,         // the session was locked
        Unlocked,       // ... and unlocked
        Connected,      // the session got a console or a remote connection again
        Disconnected,   // ... lost it (RDP closed, switched user)
        DisplayChanged, // the desktop's size or colour depth changed
        TimeChanged,    // the clock or the time zone was set
        PowerChanged,   // mains or battery (PBT_APMPOWERSTATUSCHANGE); no resync
        DisplayOff,     // the displays went dark (idle timeout, the lid): nobody sees the bars
        DisplayOn,      // ... lit again (dimmed counts as lit); resynced, as monitors
                        // that slept deeply (DisplayPort) may come back re-enumerated
    };
    Q_ENUM(Event)

    explicit SystemEvents(QObject *parent = nullptr);
    ~SystemEvents() override;

    // The same path a real event takes: for tests and `ushellnt msg resync`.
    void simulate(Event event);
    // How long to let the system settle before resync (displays come back
    // a moment after resume). USHELLNT_RESYNC_SETTLE_MS overrides it.
    int settle() const { return m_settle.interval(); }
    void setSettle(int ms) { m_settle.setInterval(ms); }

    bool asleep() const { return m_asleep; }
    bool displayOff() const { return m_displayOff; }
    // Nobody can see the bars: the session locked or disconnected, or the
    // displays dark. Animations and sampling for the eye pause meanwhile.
    bool unseen() const { return m_locked || m_disconnected || m_displayOff; }
    // On battery, or battery saver / energy saver on: read at the start and
    // again on every power event (mains or battery, the saver switched).
    // Polling slows down and endless animations stop meanwhile
    // (Shell.powerSaving, docs/power.md).
    bool powerSaving() const { return m_powerSaving; }
    // Reads the power state again (UShellNT::Pace::saving()); the tests set
    // it with setPowerSaving() instead.
    void readPower();
    void setPowerSaving(bool saving);

    // A Windows message as the hidden window gets it, without Windows: the
    // event it means, or -1 for none. `displayState` is the
    // GUID_CONSOLE_DISPLAY_STATE value of a PBT_POWERSETTINGCHANGE (0 off,
    // 1 on, 2 dimmed; -1 another setting). The numbers are Windows' own, so
    // the tests feed the same ones on every platform.
    static int fromNative(quint32 message, quintptr wParam, int displayState = -1);
    // Handles what fromNative() maps; false when the message means nothing.
    bool simulateNative(quint32 message, quintptr wParam, int displayState = -1);

    static QString name(Event event);

signals:
    // Every event as it comes.
    void happened(SystemEvents::Event event);
    // Once after a burst of events that may have moved things, settled:
    // `reasons` names them ("resumed, unlocked").
    void resync(const QString &reasons);
    // Clocks and anything that counts time should read it again now (not
    // settled: the time is right at once). Once per burst of waking
    // (resumed, unlocked, connected), named after the first; every time
    // the clock or the time zone is set.
    void timeJumped(const QString &reason);
    // unseen() changed.
    void unseenChanged(bool unseen);
    // powerSaving() changed.
    void powerSavingChanged(bool saving);

private:
    void handle(Event event);

    QTimer m_settle;
    QStringList m_reasons;
    bool m_asleep = false;
    bool m_locked = false;
    bool m_disconnected = false;
    bool m_displayOff = false;
    bool m_powerSaving = false;
    // This burst's wake (resumed, unlocked, connected) was told already.
    bool m_woke = false;
    struct Native;
    Native *m_native = nullptr;
};
