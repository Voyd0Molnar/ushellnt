// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QString>
#include <QStringList>

// GlobalHotkey::reporter(): `taken(keys)` for every key another program
// holds already (moc reads no Q_OBJECT in a nested class).
class GlobalHotkeyReporter : public QObject
{
    Q_OBJECT
signals:
    void taken(const QString &keys);
};

// A system-wide key combination for the shell (Windows: RegisterHotKey;
// the process that gets it may bring its own window to the front, so the
// command palette has the keyboard at once). Elsewhere it does nothing: on
// Linux the desktop's own shortcut settings run `ushellnt msg palette`.
//
//   GlobalHotkey key(QStringLiteral("Ctrl+Alt+Shift+Space"));
//   connect(&key, &GlobalHotkey::pressed, ...);
//
// Keys are read as Shortcuts::normalise() reads them (core/host/shortcuts.h).
// A key another program holds already is not ours: state() says Taken, and
// GlobalHotkey::reporter() tells the host once per key (it says so to the
// user in one notice for all of them, with the way to pick others).
class GlobalHotkey : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    enum class State {
        Off,       // not listened for here: not Windows, offscreen, a hermetic test run
        Listening, // ours
        Taken,     // another program has it (RegisterHotKey failed)
        Invalid,   // not one key RegisterHotKey takes
    };

    explicit GlobalHotkey(const QString &keys, QObject *parent = nullptr);
    ~GlobalHotkey() override;
    bool registered() const { return m_state == State::Listening; }
    State state() const { return m_state; }
    QString keys() const { return m_keys; }

    // Tells of every key found taken, from any GlobalHotkey.
    static GlobalHotkeyReporter *reporter();

    // Tests (offscreen, hermetic): these keys behave as if another program
    // held them - state() Taken, reported - though nothing is registered.
    static void setTakenForTest(const QStringList &keys);

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

signals:
    void pressed();

private:
    int m_id = 0;
    State m_state = State::Off;
    QString m_keys;
};
