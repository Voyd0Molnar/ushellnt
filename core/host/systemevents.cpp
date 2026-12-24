// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "systemevents.h"

#include <ushellnt/pace.h>

#include <QLoggingCategory>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <wtsapi32.h>
#endif

Q_LOGGING_CATEGORY(lcSystemEvents, "ushellnt.system")

#ifdef Q_OS_WIN

// GUID_CONSOLE_DISPLAY_STATE (winnt.h), written out: the header only
// declares it, and which library defines it differs between SDKs.
static const GUID kConsoleDisplayState = {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};
// GUID_POWER_SAVING_STATUS (winnt.h), likewise: battery saver (energy saver
// on Windows 11) switched on or off. Mains or battery comes as
// PBT_APMPOWERSTATUSCHANGE already.
static const GUID kPowerSavingStatus = {0xe00958c0, 0xc213, 0x4ace, {0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5}};

// A hidden top-level window: broadcasts (WM_POWERBROADCAST,
// WM_DISPLAYCHANGE, WM_TIMECHANGE) reach top-level windows only, never a
// message-only one; never shown, it takes no place in Alt+Tab.
struct SystemEvents::Native
{
    HWND hwnd = nullptr;
    HPOWERNOTIFY power = nullptr;
    bool session = false;

    HPOWERNOTIFY display = nullptr;
    HPOWERNOTIFY saver = nullptr;

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto *self = reinterpret_cast<SystemEvents *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) {
            int displayState = -1;
            if (message == WM_POWERBROADCAST && wParam == PBT_POWERSETTINGCHANGE && lParam) {
                const auto *setting = reinterpret_cast<const POWERBROADCAST_SETTING *>(lParam);
                if (IsEqualGUID(setting->PowerSetting, kConsoleDisplayState) && setting->DataLength >= sizeof(DWORD))
                    displayState = int(*reinterpret_cast<const DWORD *>(setting->Data));
                else if (IsEqualGUID(setting->PowerSetting, kPowerSavingStatus))
                    self->simulate(PowerChanged); // read again, as for mains or battery
            }
            self->simulateNative(message, wParam, displayState);
            switch (message) {
            case WM_POWERBROADCAST:
                return TRUE;
            case WM_WTSSESSION_CHANGE:
            case WM_TIMECHANGE:
                return 0;
            }
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void start(SystemEvents *owner)
    {
        static const wchar_t *className = L"uShellNT.SystemEvents";
        static const bool registered = [] {
            WNDCLASSW wc{};
            wc.lpfnWndProc = proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = className;
            return RegisterClassW(&wc) != 0;
        }();
        if (!registered)
            return;
        hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, className, L"uShellNT system events", WS_POPUP,
                               0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hwnd) {
            qCWarning(lcSystemEvents) << "no window for system events:" << GetLastError();
            return;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(owner));
        // Modern standby (S0ix) sends its resume through this.
        power = RegisterSuspendResumeNotification(hwnd, DEVICE_NOTIFY_WINDOW_HANDLE);
        session = WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);
        // The displays dark or lit: Windows sends the state as it is now at
        // once, then each change.
        display = RegisterPowerSettingNotification(hwnd, &kConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
        saver = RegisterPowerSettingNotification(hwnd, &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
    }

    void stop()
    {
        if (!hwnd)
            return;
        if (session)
            WTSUnRegisterSessionNotification(hwnd);
        if (power)
            UnregisterSuspendResumeNotification(power);
        if (display)
            UnregisterPowerSettingNotification(display);
        if (saver)
            UnregisterPowerSettingNotification(saver);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
        hwnd = nullptr;
    }
};

#else

struct SystemEvents::Native
{
    void start(SystemEvents *) {}
    void stop() {}
};

#endif

SystemEvents::SystemEvents(QObject *parent) : QObject(parent), m_native(new Native)
{
    m_settle.setSingleShot(true);
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_RESYNC_SETTLE_MS", &ok);
    m_settle.setInterval(ok && ms >= 0 ? ms : 1500);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        m_woke = false; // the burst is over: the next wake is told again
        if (m_reasons.isEmpty())
            return;
        const QString reasons = m_reasons.join(QStringLiteral(", "));
        m_reasons.clear();
        qCInfo(lcSystemEvents).noquote() << "resync after" << reasons;
        emit resync(reasons);
    });
    m_powerSaving = UShellNT::Pace::saving();
    m_native->start(this);
}

void SystemEvents::readPower()
{
    setPowerSaving(UShellNT::Pace::saving());
}

void SystemEvents::setPowerSaving(bool saving)
{
    if (saving == m_powerSaving)
        return;
    m_powerSaving = saving;
    qCInfo(lcSystemEvents) << (saving ? "power saving: on battery or saver on" : "power saving: off");
    emit powerSavingChanged(saving);
}

SystemEvents::~SystemEvents()
{
    m_native->stop();
    delete m_native;
}

void SystemEvents::simulate(Event event)
{
    handle(event);
}

QString SystemEvents::name(Event event)
{
    switch (event) {
    case Suspending: return QStringLiteral("suspending");
    case Resumed: return QStringLiteral("resumed");
    case Locked: return QStringLiteral("locked");
    case Unlocked: return QStringLiteral("unlocked");
    case Connected: return QStringLiteral("connected");
    case Disconnected: return QStringLiteral("disconnected");
    case DisplayChanged: return QStringLiteral("display changed");
    case TimeChanged: return QStringLiteral("time changed");
    case PowerChanged: return QStringLiteral("power changed");
    case DisplayOff: return QStringLiteral("display off");
    case DisplayOn: return QStringLiteral("display on");
    }
    return QString();
}

// Windows' numbers (winuser.h, pbt.h, wtsapi32.h), written out so the
// mapping is the same - and tested - on every platform.
int SystemEvents::fromNative(quint32 message, quintptr wParam, int displayState)
{
    constexpr quint32 kTimeChange = 0x001E;     // WM_TIMECHANGE
    constexpr quint32 kDisplayChange = 0x007E;  // WM_DISPLAYCHANGE
    constexpr quint32 kPowerBroadcast = 0x0218; // WM_POWERBROADCAST
    constexpr quint32 kSessionChange = 0x02B1;  // WM_WTSSESSION_CHANGE
    switch (message) {
    case kPowerBroadcast:
        switch (wParam) {
        case 0x0004: return Suspending; // PBT_APMSUSPEND
        // Both come after a wake by the user; only the automatic one after
        // a wake by a timer - one resync is enough (settled).
        case 0x0007:                     // PBT_APMRESUMESUSPEND
        case 0x0012: return Resumed;     // PBT_APMRESUMEAUTOMATIC
        case 0x000A: return PowerChanged; // PBT_APMPOWERSTATUSCHANGE
        case 0x8013:                     // PBT_POWERSETTINGCHANGE
            if (displayState == 0)
                return DisplayOff;
            if (displayState == 1 || displayState == 2) // on, dimmed
                return DisplayOn;
            return -1;
        }
        return -1;
    case kSessionChange:
        switch (wParam) {
        case 0x1:                        // WTS_CONSOLE_CONNECT
        case 0x3: return Connected;      // WTS_REMOTE_CONNECT
        case 0x2:                        // WTS_CONSOLE_DISCONNECT
        case 0x4: return Disconnected;   // WTS_REMOTE_DISCONNECT
        case 0x7: return Locked;         // WTS_SESSION_LOCK
        case 0x8: return Unlocked;       // WTS_SESSION_UNLOCK
        }
        return -1;
    case kDisplayChange:
        return DisplayChanged;
    case kTimeChange:
        return TimeChanged;
    }
    return -1;
}

bool SystemEvents::simulateNative(quint32 message, quintptr wParam, int displayState)
{
    const int event = fromNative(message, wParam, displayState);
    if (event < 0)
        return false;
    handle(Event(event));
    return true;
}

void SystemEvents::handle(Event event)
{
    // The displays' state comes once at the start and may repeat: only a
    // change is news.
    if ((event == DisplayOff && m_displayOff) || (event == DisplayOn && !m_displayOff))
        return;
    qCInfo(lcSystemEvents).noquote() << name(event);
    const bool wasUnseen = unseen();
    switch (event) {
    case Locked: m_locked = true; break;
    case Unlocked: m_locked = false; break;
    case Disconnected: m_disconnected = true; break;
    case Connected: m_disconnected = false; break;
    case DisplayOff: m_displayOff = true; break;
    case DisplayOn: m_displayOff = false; break;
    // Back from sleep the displays are lit, whether or not Windows said so
    // before the resume.
    case Resumed: m_displayOff = false; break;
    default: break;
    }
    emit happened(event);
    if (unseen() != wasUnseen)
        emit unseenChanged(unseen());
    // Waking is told once per burst: Windows sends PBT_APMRESUMEAUTOMATIC
    // and then PBT_APMRESUMESUSPEND for one resume, and an unlock or a
    // reconnect often follows at once - one "woke" for all of it, named
    // after the first. The time being set is told every time (it moved).
    auto wake = [this](Event e) {
        if (m_woke)
            return;
        m_woke = true;
        emit timeJumped(name(e));
    };
    switch (event) {
    case Suspending:
        m_asleep = true;
        m_woke = false; // the next resume is news again
        m_settle.stop(); // nothing to check on the way down
        return;
    case Locked:
    case Disconnected:
    case DisplayOff:
        return; // checked when it comes back
    case TimeChanged:
        emit timeJumped(name(event));
        return;
    case PowerChanged:
        readPower();
        return; // told (happened), nothing to lay out again
    case Resumed:
        m_asleep = false;
        wake(event); // the clock is right at once, the screens later
        break;
    case Unlocked:
    case Connected:
        // A long lock may have been a sleep the shell missed (and RDP
        // changes the displays): read the time again too.
        wake(event);
        break;
    case DisplayChanged:
    case DisplayOn:
        break;
    }
    if (!m_reasons.contains(name(event)))
        m_reasons.append(name(event));
    m_settle.start(); // a burst gives one resync, after the last of it
}
