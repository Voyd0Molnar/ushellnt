// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <functional>

// QML type WinNumbers of the UShellNT module: Win+1 … Win+9, Win+0 for a
// widget, like the Windows taskbar's shortcuts to its buttons.
//
//   WinNumbers {
//       screen: root.screen
//       onPressed: (number, shift) => ...   // 1…10 (Win+0 = 10)
//   }
//
// Only one object hears a press: the one on the monitor of the active window,
// else the one on the primary monitor, else the first. While any object is
// enabled the core takes the keys from Explorer (Windows: a low-level
// keyboard hook on its own thread; Explorer has them registered, so
// RegisterHotKey fails - see prototypes/win32/hotkey-probe.cpp). Win+Shift+n
// arrives with shift = true; Win+Ctrl/Alt+n stay with Explorer. Elsewhere
// nothing is taken and nothing arrives.
//
// Letters too (Win+T: the apps, Win+B: the tray - keyboard into the bar):
// an object answers the letters in `letters` with letterPressed(letter),
// chosen by the same monitor rule among those answering that letter. They
// are taken from the system only while `takeLetters` is set (Explorer's
// own taskbar has them otherwise: set it only when the shell replaces the
// taskbar); `ushellnt msg focus apps|tray` sends them anyway (pressLetter),
// for any key a hotkey tool binds. An object with `numbers: false` gets no
// digits and takes none.
//
// Ctrl+Win+arrows (the workspace grid, ROADMAP "Experimental"): an object
// with `takeArrows` set gets them as arrowPressed("left" | "right" | "up" |
// "down"), by the same monitor rule. Explorer moves between its virtual
// desktops in a line with Ctrl+Win+Left/Right, so they are taken only while
// an object asks (set it only when the shell replaces the taskbar and the
// user turned the grid's keys on). Presses the shell sends itself
// (SendInput, flagged injected) always go on to Explorer: that is how the
// workspaces provider switches desktops.
class WinNumbers : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // The monitor of the widget (screen ids as in windows/1).
    Q_PROPERTY(QString screen READ screen WRITE setScreen NOTIFY screenChanged)
    Q_PROPERTY(bool numbers READ numbers WRITE setNumbers NOTIFY numbersChanged)
    Q_PROPERTY(QString letters READ letters WRITE setLetters NOTIFY lettersChanged)
    Q_PROPERTY(bool takeLetters READ takeLetters WRITE setTakeLetters NOTIFY lettersChanged)
    Q_PROPERTY(bool takeArrows READ takeArrows WRITE setTakeArrows NOTIFY takeArrowsChanged)

public:
    explicit WinNumbers(QObject *parent = nullptr);
    ~WinNumbers() override;

    // Win+L (lock), Win+R (the Run box: `ushellnt restore-taskbar` is typed
    // there when nothing else is left) and Win+X (the menu with Task
    // Manager and sign-out) are never taken from Windows, whatever an
    // object's `letters` say: the ways out of a broken shell stay open.
    static constexpr const char *kNeverTaken = "LRX";
    static quint32 neverTakenMask()
    {
        quint32 bits = 0;
        for (const char *c = kNeverTaken; *c; ++c)
            bits |= 1u << (*c - 'A');
        return bits;
    }

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    QString screen() const { return m_screen; }
    void setScreen(const QString &screen);
    bool numbers() const { return m_numbers; }
    void setNumbers(bool numbers);
    QString letters() const { return m_letters; }
    void setLetters(const QString &letters);
    bool takeLetters() const { return m_takeLetters; }
    void setTakeLetters(bool take);
    bool takeArrows() const { return m_takeArrows; }
    void setTakeArrows(bool take);

    // A press as the keyboard hook reports it, with the active window on
    // `foregroundScreen`. For tests, and for platforms without the hook.
    static void press(int number, bool shift, const QString &foregroundScreen);
    // Win+<letter> as the hook reports it (one of A-Z); an empty
    // `foregroundScreen` means the monitor of the active window (Windows),
    // else the one under the pointer. False when nothing answers it.
    static bool pressLetter(const QString &letter, const QString &foregroundScreen = QString());
    // Ctrl+Win+<arrow> as the hook reports it ("left", "right", "up",
    // "down"); the monitor as for pressLetter. False when nothing answers.
    static bool pressArrow(const QString &direction, const QString &foregroundScreen = QString());
    // While there is no Explorer to answer them (noexplorer.h): the Windows
    // key alone ("start") and Win+<arrow> ("left", "right", "up", "down") go
    // to `heard`, in the interface's thread; null gives them back.
    static void takeDesktopKeys(const std::function<void(const QString &)> &heard);
    // Such a key as the hook reports it (tests). False when nobody hears it.
    static bool pressDesktopKey(const QString &what);
    // Whether the keys are taken from the system right now.
    static bool keysTaken();
    // Sets the keyboard hook again if it runs (hookthread.h: Windows may
    // have removed it). The host calls it after sleep, unlock, reconnect.
    static void rehookKeys();
    // Made by the core or an official plugin: only those take keys or get
    // presses (a plugin's WinNumbers stays silent).
    bool mine() const;

signals:
    void enabledChanged();
    void screenChanged();
    void numbersChanged();
    void lettersChanged();
    void takeArrowsChanged();
    void pressed(int number, bool shift);
    void letterPressed(const QString &letter);
    void arrowPressed(const QString &direction);

private:
    bool m_enabled = true;
    mutable int m_mine = -1; // unknown, no, yes
    bool m_numbers = true;
    bool m_takeLetters = false;
    bool m_takeArrows = false;
    QString m_screen;
    QString m_letters;
};
