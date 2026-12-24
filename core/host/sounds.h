// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QStringList>

// The shell's own sounds, played through Windows' sound scheme (Control
// Panel > Sound > Sounds): a sound name maps to one of Windows' system
// sound events and PlaySoundW plays whatever the user's scheme gives that
// event - nothing when the scheme is "No Sounds" or the event has no sound.
// No sound files of the shell's own, no decoder, no Qt Multimedia.
//
//   name                   Windows' event (alias)      played for
//   message-new-instant    Notification.Default        a notice card (info)
//   complete               Notification.Default        a notice card (done)
//   dialog-warning         SystemExclamation           a notice card (warning)
//   dialog-error           SystemHand                  a notice card (failed), a wrong kiosk code
//   dialog-information     SystemAsterisk              edit mode on
//   window-question        SystemExclamation           a trial's "keep it?"
//   screen-capture         SystemAsterisk              a problem report written
//   audio-volume-change    .Default                    the volume widget's step, as Windows' own flyout
//   bell                   Notification.Reminder       a plugin's reminder (the pomodoro example)
//
// Asynchronous (SND_ASYNC), never the default beep for an event without a
// sound (SND_NODEFAULT), at the system-sounds volume (SND_SYSTEM). The
// layout's "shellSounds": false turns them off (`ushellnt msg sounds off`).
// Elsewhere than Windows nothing plays.
//
// USHELLNT_SOUND_LOG - and every hermetic test run - writes "<name> <alias>"
// lines to a file instead of playing anything.
class Sounds : public QObject
{
    Q_OBJECT

public:
    explicit Sounds(QObject *parent = nullptr);
    ~Sounds() override;
    static Sounds *instance();

    void setEnabled(bool on) { m_enabled = on; }
    bool enabled() const { return m_enabled; }

    // Windows' sound event for a name, or empty: not one of the shell's.
    static QString aliasFor(const QString &name);
    // The names there are, as above.
    static QStringList names();

    // Plays it; false when off, not a known name, or nothing could play.
    bool play(const QString &name);

private:
    bool m_enabled = true;
};
