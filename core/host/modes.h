// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>

class Host;

// Modes that give everything back (ROADMAP 0.5): one switch changes several
// things for what the user is doing and, when it ends, puts back exactly what was
// there.
//
//   cinema  the docks hidden and their edges given back, the computer and
//           the screen kept awake
//   game    the shell's animations off, the power plan for performance
//           (Windows' "High performance" plan, power-profiles-daemon's
//           "performance" on Linux), the computer kept awake, and quiet():
//           the widgets and providers that poll slow down or wait (the
//           registry adds "quiet" to the interest it sends; widgets read
//           Shell.quiet) and catch up when it ends
//   presentation  (ROADMAP 0.6) Windows' own presentation settings on
//           (PresentationSettings.exe: notifications and the screen saver
//           off) where the PC has them - Windows gives them to laptops only
//           - and unless the user turned them on already; the computer and
//           the screen kept awake (which keeps the screen saver away too),
//           a pill with a timer (a click starts it again)
//   dnd     do not disturb, the shell's own: its notifications (and the
//           apps' through it) are kept in the centre, not shown; nothing
//           else changes, the computer may sleep as usual
//
// A mode can be given an end (set(mode, until): "for an hour", "until
// tomorrow"): it then ends by itself at that time, checked at least once a
// minute so sleep or a changed clock cannot make it overstay.
//
// Every change is recorded first (what it was, what the mode made it). On
// the way out a setting the user changed meanwhile is left as the user
// made it; the others go back. System settings outside the shell (the
// power plan) are also written to <state>/mode.json, so a shell that
// crashed in a mode puts them back on its next start.
//
// Not done, and said so in changes(): Windows' do not disturb / Focus and
// night light. Windows has no documented way for another app to set either
// (the CloudStore and WNF bits some tools poke are undocumented and change
// between builds), so the shell does not pretend: it reads what Windows
// says about notifications (windowsFocus(), SHQueryUserNotificationState)
// and offers Windows' own settings page (openSettings()). The shell's own
// notifications are quiet in every mode (Notices) and kept in the history.
//
// USHELLNT_MODES_DRYRUN=<file> (tests): system settings are not touched;
// what would be done is appended to the file, and the power plan is read
// from <file>.power ("balanced" if missing); <file>.nobattery there: a PC
// without a battery.
// USHELLNT_FOCUS_FAKE=<state> (tests): what windowsFocus() reports.
class Modes : public QObject
{
    Q_OBJECT

public:
    explicit Modes(Host *host);
    ~Modes() override;

    static Modes *instance();
    static QStringList names(); // "cinema", "game", "presentation", "dnd"

    QString active() const { return m_active; }
    // Starts `mode` (ending the one before), or ends the active one with
    // an empty name. False for an unknown mode.
    bool set(const QString &mode);
    // The same, ending by itself at `until` (local time; invalid: no end).
    // The active mode given again only gets the new end. False for an
    // unknown mode or an end that is not in the future.
    bool set(const QString &mode, const QDateTime &until);
    // When the active mode ends by itself; invalid when it does not.
    QDateTime until() const { return m_until; }
    // What the active mode changed, for people: "Power plan: balanced → performance".
    QStringList changes() const;
    // When the active mode started, or its timer was started again (the
    // presentation's timer).
    QDateTime since() const { return m_since; }
    void restartTimer();
    // The time jumped (back from sleep, the clock set): a mode whose end
    // passed meanwhile ends now, not at its next minute's check.
    void timeJumped() { checkUntil(); }
    // Game: polling slowed down or paused until the mode ends.
    bool quiet() const { return m_quiet; }

    // What Windows says about showing notifications now, read when asked:
    //   { state, text, holds, canHold }  state: "open", "busy" (an app full
    //   screen), "game" (a full-screen Direct3D app), "presentation",
    //   "quiet" (the first hour after setup), "locked" (locked, screen
    //   saver, away), "app" (an app in its own full screen), "unknown";
    //   holds: Windows keeps its notifications back now; canHold: the
    //   presentation mode can make it (presentationSettings()).
    // Windows' do not disturb itself is not reported to other apps: the
    // text says so where it matters.
    static QVariantMap windowsFocus();
    // Opens Windows' own settings page: "focus" (do not disturb / Focus),
    // "nightlight". False for anything else.
    static bool openSettings(const QString &which);

signals:
    void changed();

private:
    struct Change
    {
        QString what;                 // "Power plan"
        QString before, during;       // for changes()
        std::function<bool()> stillOurs; // nobody changed it meanwhile
        std::function<void()> restore;
    };
    void start(const QString &mode);
    void end();
    void keepAwake(bool on);
    QString powerPlan() const;
    bool setPowerPlan(const QString &plan);
    static QString presentationSettings();
    void runPresentationSettings(bool on);
    void writeState(const QJsonObject &state);
    void restoreAfterCrash();
    void dryRun(const QString &line) const;
    void checkUntil();

    Host *m_host;
    QString m_active;
    QList<Change> m_changes;
    QStringList m_notDone;
    QDateTime m_since;
    QDateTime m_until;
    QTimer m_untilTimer;
    QElapsedTimer m_presentationStopped; // Windows' settings turned off by us, since then
    bool m_quiet = false;
    QProcess *m_inhibitor = nullptr; // Linux: systemd-inhibit while awake
};
