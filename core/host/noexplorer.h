// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QRect>
#include <QString>
#include <QTimer>

class QWinEventNotifier;

// The desktop without Explorer: ended by the user, crashed and not back, or
// never started because another shell is set. µShellNT needs no Explorer to
// run, but much of what people take for Windows is Explorer's - and goes
// with it. This notices it and gives back what documented calls can:
//
// - the bars' room (AppBar::strips: AppBars are Explorer's);
// - the wallpaper, which Explorer paints (core/host/wallpaper.h);
// - minimised windows out of sight, instead of small title bars in the
//   corner: moved where Windows itself keeps them (-32000, -32000). Not a
//   window running as administrator, unless the shell does too;
// - Explorer's keys, free now: keyPressed() with "files" (Win+E), "run"
//   (Win+R), "desktop" (Win+D, Win+M), "search" (Win+S, Win+Q), "snip"
//   (Win+Shift+S) by RegisterHotKey; "left", "right", "up", "down"
//   (Win+arrows) and "start" (the Windows key alone), which Windows
//   registers for nobody, by the keyboard hook the bars' Win+1...0 use
//   already (WinNumbers). Not in kiosk mode (setKeys);
// - apps from the Store that come with a command of their own (Notepad:
//   notepad.exe), started by it.
//
// What it cannot give back: Windows starts every other app from the Store,
// its own Settings among them, only while Explorer runs. needsExplorer()
// says so for one that was asked for; the host offers to start Explorer.
// Nor desktop icons, Win+Tab, Win+V and Win+X.
//
// Nothing here ends Explorer, and nothing sets another shell in Windows.
// With Explorer running none of this is on; it costs one wait on Explorer's
// process, no timer. Found out by trying, in Windows 11: docs/system-changes.md.
class NoExplorer : public QObject
{
    Q_OBJECT

public:
    explicit NoExplorer(QObject *parent = nullptr);
    ~NoExplorer() override;
    static NoExplorer *instance();

    // No Explorer for a few seconds now (one that restarts itself after a
    // crash is back by then).
    bool active() const { return m_active; }
    static constexpr int kSettleMs = 3000;
    // While it is away: how often its return is looked for, beside Explorer's
    // own "TaskbarCreated".
    static constexpr int kLookMs = 5000;

    // Explorer's keys taken or not while it is away.
    void setKeys(bool on);

    // An app from the Store or a page of Windows' Settings ("ms-settings:")
    // cannot start as usual now: started by its own command, or told with
    // needsExplorer(); true either way. False: go on. With files to open its
    // command is not tried: it would start without them.
    bool holdBack(const QString &target, bool withFiles = false);
    static bool needsExplorerFor(const QString &target);
    // The command an app in a package's AppxManifest.xml comes with
    // ("notepad.exe"); empty when it has none.
    static QString commandIn(const QByteArray &manifest, const QString &application);

    // Starts Explorer; it takes the desktop again, its taskbar as the layout
    // says. False when it could not be started.
    bool startExplorer();

    // What Win+arrow does to a window: `rect` for "place".
    struct Move
    {
        QString what; // "place", "maximize", "restore", "minimize" or empty
        QRect rect;
    };
    // The part of that window's monitor windows have, physical pixels.
    static QRect workAreaOf(quint64 window);
    // Whether that window is minimised now: Windows is asked, the list may
    // be a moment behind. `said` for one Windows does not know.
    static bool minimised(quint64 window, bool said);
    static Move moveFor(const QString &direction, bool maximised, const QRect &workArea);

    // A key as if pressed (Shell::showDesktop() asks for "desktop").
    void press(const QString &what);

    // Tests: as if Explorer went or came back, at once.
    void setGoneForTest(bool gone);

signals:
    void activeChanged(bool active);
    void keyPressed(const QString &what);
    void needsExplorer(const QString &target);

private:
    void look();
    void setActive(bool active);
    void takeKeys();
    void giveKeys();
    void tuckMinimised(bool on);
    bool startByCommand(const QString &appId);

    bool m_active = false;
    bool m_keys = true;
    bool m_test = false;
    QTimer m_settle; // gone: really?
    QTimer m_look;   // away: back?
    QWinEventNotifier *m_ended = nullptr; // Explorer's process
    void *m_process = nullptr;
    void *m_window = nullptr; // hears the keys, only while it is away
    void *m_minimising = nullptr; // HWINEVENTHOOK
};
