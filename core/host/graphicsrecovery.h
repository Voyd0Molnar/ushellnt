// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QString>

class QGuiApplication;
class QQuickWindow;

// When the graphics fail. Qt Quick reports a scene graph that cannot start
// (no device: a remote session without a GPU, a driver being updated, a
// device that could not be made again) with QQuickWindow::sceneGraphError -
// and when nobody listens it shows a message box and ends the program, which
// for a bar means a dialog nobody asked for and a desktop with no taskbar.
// Here every Qt Quick window of the shell is listened to: the failure is
// logged and kept in the state folder (graphics-failures.json), and the
// shell asks the guard to start it again (exit code 75, no crash counted).
// That start, with a failure in the last kWindowMs, draws in software:
// slower, but it draws. The next start after a quiet kWindowMs tries the GPU
// again; a first frame drawn on the GPU forgets the failures. Failing in
// software too counts as a crash (exit code 1), so the guard's crash rules
// apply rather than a loop of restarts.
//
// A device lost while drawing (a driver reset) Qt Quick recovers from on
// its own, making the device again; only when that fails does it come here.
namespace GraphicsRecovery {

inline constexpr qint64 kWindowMs = 10 * 60 * 1000;

// Whether the next start should draw in software: a failure at most
// kWindowMs before `now` (ms since the epoch). One "later" than now (the
// clock set back) counts too: better slow than a second failure.
bool softwareDue(const QList<qint64> &failures, qint64 now);

// The failures kept in the state folder, oldest first (at most ten).
QList<qint64> failures();
void recordFailure(qint64 now);
void forget();

// In main, before the first window: software drawing when a failure is
// recent, or USHELLNT_GRAPHICS=software asks for it. True when software was
// chosen here. Leaves a choice made already (--grab) alone.
bool chooseBackend();

// Whether this process draws in software, as chosen through setSoftware()
// (chooseBackend(), --grab). Kept here: Qt 6.8's QQuickWindow::graphicsApi()
// reports only the GPU backend underneath, never Software, so a failure in
// software would look like one on the GPU (a restart, not the end), and a
// first frame in software would forget the failures.
bool inSoftware();
// Software from now on (QQuickWindow::setGraphicsApi, before the first
// window), or - off - what Qt says counts again (tests).
void setSoftware(bool on);

// Every Qt Quick window the application shows from now on is listened to
// (an application-wide event filter: the bars, panels, popups and windows
// made by plugins' QML alike).
void watch(QGuiApplication *app);
// One window, at once (watch() does this for each as its native window is made).
void watch(QQuickWindow *window);

// A window reported `message`: what the shell does about it. Returns the
// exit code it ends with (75 restart, 1 crash). With `exit` false nothing
// ends (tests).
int failed(const QString &message, bool exit = true);

// A first frame drawn: on the GPU, the failures are forgotten.
void firstFrameDrawn();

} // namespace GraphicsRecovery
