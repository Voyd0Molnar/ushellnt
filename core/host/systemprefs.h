// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "theme.h"

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QTimer>

class QWinEventNotifier;

// What the system asks of the look (ARCHITECTURE.md, "Visual principles",
// 3): Windows' "Transparency effects", high contrast mode with its colours,
// "Animation effects" and the battery (energy) saver. Read once and again
// whenever Windows says a setting changed (WM_SETTINGCHANGE,
// WM_SYSCOLORCHANGE) or the power status did (WM_POWERBROADCAST); on Linux,
// high contrast from Qt's accessibility hints (Qt 6.10+).
//
// Also the system's accent colour and the wallpaper's file (a changed
// wallpaper is a WM_SETTINGCHANGE too).
//
// USHELLNT_SYSTEM_PREFS overrides it for development and tests: a comma
// list of "no-transparency", "high-contrast", "no-animations",
// "energy-saver";
// USHELLNT_CONTRAST_COLOURS gives a contrast theme's colours with it
// ("window=#000000,windowText=#ffffff,highlight=#1aebff,..." in
// Theme::contrastTokens()'s names; the rest from Windows' "Night sky");
// USHELLNT_WALLPAPER and USHELLNT_SYSTEM_ACCENT set those two;
// USHELLNT_WALLPAPER_POSITION (fill, fit, stretch, tile, center, span),
// USHELLNT_DESKTOP_COLOUR (#rrggbb), USHELLNT_WALLPAPER_SLIDESHOW (1) and
// USHELLNT_SCREEN_WALLPAPERS ("<screen>=<file>;...") how it is shown.
//
// Windows' text size (Accessibility > Text size, the registry's
// HKCU\Software\Microsoft\Accessibility "TextScaleFactor", 100 .. 225):
// read with the rest, and again when that key changes (Settings writes it
// without always broadcasting WM_SETTINGCHANGE). USHELLNT_TEXT_SCALE
// (1.0 .. 2.25) sets it for development and tests, on any system.
class SystemPrefs : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    explicit SystemPrefs(QObject *parent = nullptr);
    ~SystemPrefs() override;

    static Theme::SystemPrefs read();
    // Read again soon (after sleep or unlock: a setting may have changed
    // while no message could arrive); changed() only if it did.
    void recheck() { m_settle.start(); }

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

signals:
    void changed(const Theme::SystemPrefs &prefs);

private:
    QTimer m_settle;
#ifdef Q_OS_WIN
    // The Accessibility key, watched for the text size (see above).
    void watchTextScale();
    void *m_accessKey = nullptr;   // HKEY
    void *m_accessEvent = nullptr; // HANDLE
    QWinEventNotifier *m_accessNotifier = nullptr;
#endif
};
