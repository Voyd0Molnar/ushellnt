// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "systemprefs.h"

#include "hermetic.h"

#include <QColor>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPalette>
#include <QSet>
#include <QStyleHints>

#ifdef Q_OS_WIN
#  include <QSettings>
#  include <QWinEventNotifier>
#  include <windows.h>
#  include <shobjidl.h>
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#  include <QAccessibilityHints>
#endif

namespace {

#ifdef Q_OS_WIN
QString sysColor(int index)
{
    const DWORD c = GetSysColor(index);
    return QColor(GetRValue(c), GetGValue(c), GetBValue(c)).name(QColor::HexArgb);
}

// How Windows shows the wallpaper (IDesktopWallpaper, Windows 8 and later):
// where the picture sits, the desktop's colour, a slideshow, and a picture
// per screen when the screens differ. Screens are named as Qt names them
// (the monitor's device, "\\.\DISPLAY1"). Leaves `p` as it is where
// Windows does not say.
void readDesktopWallpaper(Theme::SystemPrefs &p)
{
    // COM on this thread for the call (S_FALSE: it already was).
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct ComScope
    {
        bool ours;
        ~ComScope()
        {
            if (ours)
                CoUninitialize();
        }
    } scope{SUCCEEDED(com)};
    IDesktopWallpaper *desktop = nullptr;
    if (FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&desktop))) || !desktop) {
        // Older Windows: the registry's style ("10" fill, "6" fit, "2"
        // stretch, "22" span, "0" centre or tile).
        const QSettings desk(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"), QSettings::NativeFormat);
        const QString style = desk.value(QStringLiteral("WallpaperStyle")).toString();
        if (desk.value(QStringLiteral("TileWallpaper")).toString() == QLatin1String("1"))
            p.wallpaperPosition = QStringLiteral("tile");
        else if (style == QLatin1String("6"))
            p.wallpaperPosition = QStringLiteral("fit");
        else if (style == QLatin1String("2"))
            p.wallpaperPosition = QStringLiteral("stretch");
        else if (style == QLatin1String("22"))
            p.wallpaperPosition = QStringLiteral("span");
        else if (style == QLatin1String("0"))
            p.wallpaperPosition = QStringLiteral("center");
        return;
    }
    DESKTOP_WALLPAPER_POSITION position = DWPOS_FILL;
    if (SUCCEEDED(desktop->GetPosition(&position))) {
        switch (position) {
        case DWPOS_CENTER: p.wallpaperPosition = QStringLiteral("center"); break;
        case DWPOS_TILE: p.wallpaperPosition = QStringLiteral("tile"); break;
        case DWPOS_STRETCH: p.wallpaperPosition = QStringLiteral("stretch"); break;
        case DWPOS_FIT: p.wallpaperPosition = QStringLiteral("fit"); break;
        case DWPOS_SPAN: p.wallpaperPosition = QStringLiteral("span"); break;
        default: p.wallpaperPosition = QStringLiteral("fill"); break;
        }
    }
    COLORREF colour = 0;
    if (SUCCEEDED(desktop->GetBackgroundColor(&colour)))
        p.desktopColour = QColor(GetRValue(colour), GetGValue(colour), GetBValue(colour));
    DESKTOP_SLIDESHOW_STATE state{};
    if (SUCCEEDED(desktop->GetStatus(&state)))
        p.wallpaperSlideshow = (state & DSS_SLIDESHOW) != 0;
    // A picture per screen - only kept when they are not all the same one.
    UINT count = 0;
    QVariantMap perScreen;
    QSet<QString> pictures;
    if (SUCCEEDED(desktop->GetMonitorDevicePathCount(&count))) {
        for (UINT i = 0; i < count; ++i) {
            LPWSTR monitor = nullptr;
            if (FAILED(desktop->GetMonitorDevicePathAt(i, &monitor)) || !monitor)
                continue;
            RECT rect{};
            LPWSTR file = nullptr;
            if (SUCCEEDED(desktop->GetMonitorRECT(monitor, &rect)) && SUCCEEDED(desktop->GetWallpaper(monitor, &file))) {
                MONITORINFOEXW info{};
                info.cbSize = sizeof info;
                const HMONITOR handle = MonitorFromRect(&rect, MONITOR_DEFAULTTONULL);
                if (handle && GetMonitorInfoW(handle, reinterpret_cast<MONITORINFO *>(&info))) {
                    const QString picture = file ? QString::fromWCharArray(file) : QString();
                    perScreen.insert(QString::fromWCharArray(info.szDevice), picture);
                    pictures.insert(picture);
                }
            }
            CoTaskMemFree(file);
            CoTaskMemFree(monitor);
        }
    }
    if (pictures.size() > 1)
        p.screenWallpapers = perScreen;
    desktop->Release();
}
#endif

} // namespace

SystemPrefs::SystemPrefs(QObject *parent) : QObject(parent)
{
    // Windows sends a burst of messages for one change: read once after.
    m_settle.setSingleShot(true);
    m_settle.setInterval(250);
    connect(&m_settle, &QTimer::timeout, this, [this] { emit changed(read()); });
    qApp->installNativeEventFilter(this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged,
            &m_settle, qOverload<>(&QTimer::start));
#endif
#ifdef Q_OS_WIN
    watchTextScale();
#endif
}

SystemPrefs::~SystemPrefs()
{
    qApp->removeNativeEventFilter(this);
#ifdef Q_OS_WIN
    delete m_accessNotifier;
    if (m_accessKey)
        RegCloseKey(static_cast<HKEY>(m_accessKey));
    if (m_accessEvent)
        CloseHandle(static_cast<HANDLE>(m_accessEvent));
#endif
}

#ifdef Q_OS_WIN
void SystemPrefs::watchTextScale()
{
    HKEY key = nullptr;
    // Opened, never made: a packaged (Store) app's registry writes go to its
    // private copy, which Settings never touches. Without the key (the text
    // size never changed) WM_SETTINGCHANGE is what tells.
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", 0, KEY_NOTIFY | KEY_QUERY_VALUE, &key)
        != ERROR_SUCCESS)
        return;
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) {
        RegCloseKey(key);
        return;
    }
    m_accessKey = key;
    m_accessEvent = event;
    // One notification per arming: armed again each time it fires.
    auto arm = [this] {
        RegNotifyChangeKeyValue(static_cast<HKEY>(m_accessKey), FALSE, REG_NOTIFY_CHANGE_LAST_SET,
                                static_cast<HANDLE>(m_accessEvent), TRUE);
    };
    arm();
    m_accessNotifier = new QWinEventNotifier(event);
    connect(m_accessNotifier, &QWinEventNotifier::activated, this, [this, arm] {
        arm();
        m_settle.start();
    });
}
#endif

Theme::SystemPrefs SystemPrefs::read()
{
    Theme::SystemPrefs p;
    // The contrast theme's own colours, by Windows' names (see
    // Theme::contrastTokens(), which maps them onto the tokens).
    QVariantMap system;
#ifdef Q_OS_WIN
    // A test run (USHELLNT_HERMETIC) starts from the defaults, as on Linux
    // offscreen: the machine's transparency, contrast theme, accent,
    // wallpaper or battery saver would make what a test measures depend on
    // the computer it runs on (the VM: colours of first frames, contrast).
    // USHELLNT_SYSTEM_PREFS and the variables below still set any of them.
    if (!Hermetic::on()) {
        const QSettings personalize(
            QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
            QSettings::NativeFormat);
        p.reduceTransparency = personalize.value(QStringLiteral("EnableTransparency"), 1).toInt() == 0;
        HIGHCONTRASTW hc{};
        hc.cbSize = sizeof hc;
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0))
            p.highContrast = hc.dwFlags & HCF_HIGHCONTRASTON;
        // Accent colour: DWM keeps it as 0xAABBGGRR.
        const QSettings dwm(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\DWM"), QSettings::NativeFormat);
        const QVariant accent = dwm.value(QStringLiteral("AccentColor"));
        if (accent.isValid()) {
            const quint32 abgr = accent.toUInt();
            p.systemAccent = QColor(abgr & 0xff, (abgr >> 8) & 0xff, (abgr >> 16) & 0xff);
        }
        wchar_t wallpaper[MAX_PATH] = {};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wallpaper, 0))
            p.wallpaper = QString::fromWCharArray(wallpaper);
        p.desktopColour = QColor::fromString(sysColor(COLOR_DESKTOP));
        readDesktopWallpaper(p);
        BOOL animations = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
            p.reduceMotion = !animations;
        // Battery saver (Windows 10) / energy saver (Windows 11): bit 1 of
        // SystemStatusFlag.
        SYSTEM_POWER_STATUS power{};
        if (GetSystemPowerStatus(&power))
            p.energySaver = (power.SystemStatusFlag & 1) != 0;
        // Accessibility > Text size, in percent (absent: 100).
        const QSettings access(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Accessibility"),
                               QSettings::NativeFormat);
        const int percent = access.value(QStringLiteral("TextScaleFactor"), 100).toInt();
        p.textScale = qBound(100, percent > 0 ? percent : 100, 225) / 100.0;
        p.systemTextScale = p.textScale;
        if (p.highContrast) {
            // The colours the user's contrast theme gives windows, text,
            // selections, links, disabled text and buttons.
            system = {
                {QStringLiteral("window"), sysColor(COLOR_WINDOW)},
                {QStringLiteral("windowText"), sysColor(COLOR_WINDOWTEXT)},
                {QStringLiteral("highlight"), sysColor(COLOR_HIGHLIGHT)},
                {QStringLiteral("highlightText"), sysColor(COLOR_HIGHLIGHTTEXT)},
                {QStringLiteral("hotlight"), sysColor(COLOR_HOTLIGHT)},
                {QStringLiteral("grayText"), sysColor(COLOR_GRAYTEXT)},
                {QStringLiteral("btnFace"), sysColor(COLOR_BTNFACE)},
                {QStringLiteral("btnText"), sysColor(COLOR_BTNTEXT)},
            };
        }
    } // not hermetic
#else
    // qGuiApp is a plain cast: also "set" in a QCoreApplication (tools, tests).
    const bool gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance()) != nullptr;
#  if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    if (gui)
        p.highContrast = QGuiApplication::styleHints()->accessibility()->contrastPreference() ==
                     Qt::ContrastPreference::HighContrast;
#  endif
    // The desktop's own high-contrast palette, where it has one (Qt 6.8
    // cannot tell high contrast here before 6.10: only USHELLNT_SYSTEM_PREFS
    // turns it on then).
    if (gui && p.highContrast && QGuiApplication::platformName() != QLatin1String("offscreen")) {
        const QPalette pal = QGuiApplication::palette();
        auto name = [](const QColor &c) { return c.name(QColor::HexArgb); };
        system = {
            {QStringLiteral("window"), name(pal.color(QPalette::Window))},
            {QStringLiteral("windowText"), name(pal.color(QPalette::WindowText))},
            {QStringLiteral("highlight"), name(pal.color(QPalette::Highlight))},
            {QStringLiteral("highlightText"), name(pal.color(QPalette::HighlightedText))},
            {QStringLiteral("hotlight"), name(pal.color(QPalette::Link))},
            {QStringLiteral("grayText"), name(pal.color(QPalette::Disabled, QPalette::WindowText))},
            {QStringLiteral("btnFace"), name(pal.color(QPalette::Button))},
            {QStringLiteral("btnText"), name(pal.color(QPalette::ButtonText))},
        };
    }
    // The desktop's accent as the platform theme reports it (KDE, GNOME).
    if (gui && QGuiApplication::platformName() != QLatin1String("offscreen"))
        p.systemAccent = QGuiApplication::palette().color(QPalette::Accent);
#endif
    // For development and tests, or desktops we cannot ask.
    if (qEnvironmentVariableIsSet("USHELLNT_WALLPAPER"))
        p.wallpaper = qEnvironmentVariable("USHELLNT_WALLPAPER");
    // How it sits: fill, fit, stretch, tile, center or span.
    if (qEnvironmentVariableIsSet("USHELLNT_WALLPAPER_POSITION"))
        p.wallpaperPosition = qEnvironmentVariable("USHELLNT_WALLPAPER_POSITION");
    if (qEnvironmentVariableIsSet("USHELLNT_DESKTOP_COLOUR"))
        p.desktopColour = QColor::fromString(qEnvironmentVariable("USHELLNT_DESKTOP_COLOUR"));
    if (qEnvironmentVariableIsSet("USHELLNT_WALLPAPER_SLIDESHOW"))
        p.wallpaperSlideshow = qEnvironmentVariableIntValue("USHELLNT_WALLPAPER_SLIDESHOW") != 0;
    // A picture per screen: "<screen name>=<file>;<screen name>=<file>".
    if (qEnvironmentVariableIsSet("USHELLNT_SCREEN_WALLPAPERS")) {
        p.screenWallpapers.clear();
        const QStringList pairs = qEnvironmentVariable("USHELLNT_SCREEN_WALLPAPERS").split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString &pair : pairs) {
            const qsizetype eq = pair.indexOf(QLatin1Char('='));
            if (eq > 0)
                p.screenWallpapers.insert(pair.left(eq), pair.mid(eq + 1));
        }
    }
    if (!p.wallpaper.isEmpty())
        p.wallpaperTime = QFileInfo(p.wallpaper).lastModified();
    if (qEnvironmentVariableIsSet("USHELLNT_TEXT_SCALE")) {
        bool ok = false;
        const double scale = qEnvironmentVariable("USHELLNT_TEXT_SCALE").toDouble(&ok);
        if (ok)
            p.textScale = qBound(1.0, scale, 2.25);
    }
    if (qEnvironmentVariableIsSet("USHELLNT_SYSTEM_ACCENT"))
        p.systemAccent = QColor::fromString(qEnvironmentVariable("USHELLNT_SYSTEM_ACCENT"));
    const QStringList forced = qEnvironmentVariable("USHELLNT_SYSTEM_PREFS").split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (forced.contains(QLatin1String("no-transparency")))
        p.reduceTransparency = true;
    if (forced.contains(QLatin1String("no-animations")))
        p.reduceMotion = true;
    if (forced.contains(QLatin1String("high-contrast")))
        p.highContrast = true;
    if (forced.contains(QLatin1String("energy-saver")))
        p.energySaver = true;
    // USHELLNT_CONTRAST_COLOURS: a contrast theme's colours for tests and
    // development, "window=#000000,windowText=#ffffff,highlight=#1aebff,..."
    // in contrastTokens()'s names; laid over what the system gave.
    const QStringList given = qEnvironmentVariable("USHELLNT_CONTRAST_COLOURS").split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &pair : given) {
        const qsizetype eq = pair.indexOf(QLatin1Char('='));
        const QColor c = eq > 0 ? QColor::fromString(pair.mid(eq + 1).trimmed()) : QColor();
        if (c.isValid())
            system.insert(pair.left(eq).trimmed(), c.name(QColor::HexArgb));
    }
    // No system colours (Linux before Qt 6.10, or forced): Windows' "Night
    // sky" (contrastTokens() fills what is missing from it).
    if (p.highContrast)
        p.contrastColors = Theme::contrastTokens(system);
    return p;
}

bool SystemPrefs::nativeEventFilter(const QByteArray &type, void *message, qintptr *)
{
#ifdef Q_OS_WIN
    if (type == "windows_generic_MSG") {
        const UINT msg = static_cast<MSG *>(message)->message;
        // The saver turning on or off comes as a power status change.
        if (msg == WM_SETTINGCHANGE || msg == WM_SYSCOLORCHANGE || msg == WM_THEMECHANGED
            || (msg == WM_POWERBROADCAST && static_cast<MSG *>(message)->wParam == PBT_APMPOWERSTATUSCHANGE))
            m_settle.start();
    }
#else
    Q_UNUSED(type)
    Q_UNUSED(message)
#endif
    return false;
}
