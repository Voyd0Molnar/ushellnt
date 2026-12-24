// SPDX-License-Identifier: MPL-2.0
// Not shipped. tools/package-windows.cmd points windeployqt (and
// tools/check-staged.ps1) at this folder too, for QML modules that no QML
// file names but the shell loads at run time: the Controls style set by
// core/host/main.cpp (QT_QUICK_CONTROLS_STYLE=FluentWinUI3) and the Basic
// style it falls back on.
import QtQuick
import QtQuick.Controls.FluentWinUI3
import QtQuick.Controls.Basic

Item {}
