// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of windows/1.0 to 1.4 on Windows: the windows a taskbar
// would show, their apps and icons, the actions on them, (1.1) the progress
// and badges apps put on their taskbar buttons, (1.2) placing and
// hiding windows for scratchpads, (1.3) sliding them, and (1.4) the buttons
// under a window's thumbnail.
//
// - Which windows: visible, not cloaked (other virtual desktops, suspended
//   Store apps), no owner unless WS_EX_APPWINDOW, not tool windows, with a
//   title - the rules of prototypes/win32.
// - appId: the window's AppUserModelID when it has one (Store apps, and
//   apps that set it), else the executable's path in lowercase.
// - Icons: the shell's image for the app (shell:AppsFolder\<AUMID> or the
//   exe), which the prototype found sharp at every size and right for Store
//   apps; saved once per app as a PNG in the state folder's icon cache.
// - Updates: a shell hook (window created, destroyed, activated, flashing,
//   title changed) plus a slow safety poll.
// - activate() relies on the host calling AllowSetForegroundWindow for this
//   process right before; without it Windows only flashes the button.
// - Progress and badges (ITaskbarList3): shell32 sends them to the window
//   named by the "TaskbandHWND" property of the first Shell_TrayWnd - the
//   way Cairo's ManagedShell receives them: WM_USER+64 progress value,
//   +65 progress state, +79 overlay icon, +85 its description in shared
//   memory. While Explorer's taskbar is hidden ("replace the taskbar") or
//   gone, the property names our hook window and we keep them, passing
//   each on to Explorer's taskband, so its buttons are right when it
//   shows again. While it shows, the property names Explorer's taskband -
//   also on the tray provider's own Shell_TrayWnd, which apps reach first
//   and which has none of its own - and these calls are Explorer's alone:
//   there is one receiver. Unless the layout asks for them next to it
//   (windows/1.5 setProgressNextToExplorer, "progressNextToExplorer"):
//   then we stay the receiver while it shows too, and pass every call on.
//   A call that came with shared memory (the badge's description, the
//   thumbnail buttons and their image list) is passed on with a copy of
//   its bytes (SHAllocShared, made the way the app made its own), freed
//   once Explorer has answered; one bigger than the copy's cap (1 MB), or
//   from an app we may not reach (elevated), is not passed on, and
//   Explorer's button misses it.
//   All of that is the GitHub edition's. The Store edition (edition.h,
//   docs/store-compliance.md) touches no window of Explorer's: it takes
//   the property only on the tray provider's own Shell_TrayWnd (the
//   first one while it runs), only while Explorer's taskbar is hidden or
//   gone, passes nothing on, and has no "next to Explorer".
// - Hidden windows (scratchpads put away): SW_HIDE takes them off the screen
//   and the taskbar. Their handles are kept in <state>/hidden-windows.txt,
//   so a provider that crashed shows them again when it starts; one that
//   ends shows them at once. place() counts the invisible resize borders
//   of Windows 10 and 11 (DWMWA_EXTENDED_FRAME_BOUNDS), so a window put at
//   the top of the screen touches it.
// - Sliding (windows/1.3, scratchpads): slideIn() and slideAway() move the
//   window in small steps on a timer (SetWindowPos without activating it or
//   changing the z-order), never waiting on the UI thread; the window is
//   activated only at the end of a slide in. A window slid away is hidden
//   and put back where it was, so setHidden(false) brings it back there.
//   With "Animation effects" off in Windows' settings
//   (SPI_GETCLIENTAREAANIMATION), or 0 ms, they are place() and setHidden().
// - Thumbnail buttons (windows/1.4: a player's previous, play/pause, next):
//   ITaskbarList3::ThumbBarAddButtons, ThumbBarUpdateButtons and
//   ThumbBarSetImageList reach the same receiver as WM_USER+76, +77 and +78
//   (the numbers Cairo's ManagedShell logs) with the window in wParam and
//   the data in shared memory, as for the badge's description. Neither the
//   layout of that memory nor the image list's form is documented, so both
//   are read defensively: THUMBBUTTON arrays of a 64-bit or a 32-bit app,
//   with or without a count in front, accepted only when every field makes
//   sense; an image list only when the memory holds one written by
//   ImageList_Write ("IL"). The first message of each kind is logged with
//   its first bytes, to settle the layout on a real machine. Icons are
//   USER objects, usable from here; each becomes a PNG once (cache capped).
//   A click goes to the window as Explorer sends it: WM_COMMAND with
//   MAKEWPARAM(id, THBN_CLICKED). They are passed on to Explorer with a
//   copy of their memory made for its process (see progress above). Apps
//   wait for "TaskbarButtonCreated" before adding buttons; Explorer sends
//   it while it runs (also with its taskbar hidden), and when it does not
//   run this provider sends it to each new window.

#include <ushellnt/provider.h>
#include <ushellnt/lrucache.h>
#include <ushellnt/pace.h>

#include "rep_windows_1_0_source.h"
#include "rep_windows_1_1_source.h"
#include "rep_windows_1_2_source.h"
#include "rep_windows_1_3_source.h"
#include "rep_windows_1_4_source.h" // still served: enableRemoting<WindowsV1_4SourceAPI>
#include "rep_windows_1_5_source.h" // still served: enableRemoting<WindowsV1_5SourceAPI>
#include "rep_windows_1_6_source.h" // still served: enableRemoting<WindowsV1_6SourceAPI>
#include "rep_windows_1_7_source.h"
#include "edition.h"
#include "hermetic.h"
#include "leftovers.h"
#include "statefile.h"
#include "shellstate.h"
#include "winhandles.h"
#include "winshell.h"

#include <QCryptographicHash>
#include <QSet>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLoggingCategory>
#include <QPoint>
#include <QRemoteObjectHostBase>
#include <QStandardItemModel>
#include <QTimer>
#include <QUrl>

#include <cstring>

#include <windows.h>
#include <appmodel.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

namespace {

// Writing "TaskbandHWND" on Explorer's own window and passing calls on to
// its taskband: the GitHub edition's alone (core/common/edition.h,
// docs/store-compliance.md).
constexpr bool kExplorerTaskband = Edition::kGitHub;

enum Role {
    WindowIdRole = Qt::UserRole + 1,
    AppIdRole,
    AppNameRole,
    TitleRole,
    IconUrlRole,
    StateRole,
    ActiveRole,
    AttentionRole,
    ScreenRole,
};


struct Window
{
    HWND hwnd = nullptr;
    QString appId;
    QString title;
    int state = 0;
    QString screen;
};

QString windowTitle(HWND h)
{
    wchar_t text[512];
    const int n = GetWindowTextW(h, text, 512);
    return QString::fromWCharArray(text, n);
}

bool isTaskbarWindow(HWND h)
{
    if (!IsWindowVisible(h))
        return false;
    // The desktop and the system's own bars are visible top-level windows
    // with titles too.
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    for (const wchar_t *shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        if (!wcscmp(cls, shell))
            return false;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    const bool appWindow = ex & WS_EX_APPWINDOW;
    if (!appWindow && (GetWindow(h, GW_OWNER) || (ex & WS_EX_TOOLWINDOW)))
        return false;
    if (ex & WS_EX_NOACTIVATE)
        return false; // shells' own bars, ours included
    BOOL cloaked = FALSE;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked)
        return false;
    return GetWindowTextLengthW(h) > 0;
}

// appId of a window: its AUMID (the window's own, else its package's),
// else the executable's path in lowercase - as in sdk/interfaces/README.md.
QString appIdOf(HWND h)
{
    QString id = WinShell::windowAumid(h);
    if (id.isEmpty())
        id = WinShell::processAumid(h);
    if (id.isEmpty())
        id = WinShell::exePath(h).toLower();
    return id;
}

QString monitorName(HWND h)
{
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    return QString::fromWCharArray(mi.szDevice);
}

bool coversMonitor(HWND h)
{
    RECT r;
    if (!GetWindowRect(h, &r))
        return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    return EqualRect(&r, &mi.rcMonitor);
}

Q_LOGGING_CATEGORY(lcTaskbar, "ushellnt.windows.taskbar")

// ITaskbarList's messages to the taskband (WM_USER + n).
enum TaskbandMessage : UINT {
    ActivateTab = WM_USER + 50,
    MarkFullscreen = WM_USER + 60,
    ProgressValue = WM_USER + 64,
    ProgressState = WM_USER + 65,
    RegisterTab = WM_USER + 67,
    UnregisterTab = WM_USER + 68,
    SetTabOrder = WM_USER + 71,
    SetTabActive = WM_USER + 72,
    ThumbBarAddButtons = WM_USER + 76,
    ThumbBarUpdateButtons = WM_USER + 77,
    ThumbBarSetImageList = WM_USER + 78,
    OverlayIcon = WM_USER + 79,
    OverlayDescription = WM_USER + 85,
};
// shell32 scales SetProgressValue(completed, total) to 0 .. this.
constexpr double kProgressMax = 0xFFFE;

// SHAllocShared, SHLockShared, SHUnlockShared and SHFreeShared by name:
// shlwapi exports them by name (XP SP2 on); shell32 only by ordinal, so a
// lookup by name there finds nothing and every caller would quietly do
// nothing.
FARPROC sharedFunction(const char *name)
{
    static const HMODULE shlwapi = LoadLibraryW(L"shlwapi.dll");
    FARPROC f = shlwapi ? GetProcAddress(shlwapi, name) : nullptr;
    if (!f) {
        static const HMODULE shell = LoadLibraryW(L"shell32.dll");
        f = shell ? GetProcAddress(shell, name) : nullptr;
    }
    return f;
}

// A copy of the shared memory an app's ITaskbarList call came with (the
// badge's description, the thumbnail buttons), at most `cap` bytes and
// never past the mapping's end. Empty when there is none.
//
// SHLockShared must be given the process the handle was made for (the
// dwProcessId given to SHAllocShared). Which one shell32 picks for these
// calls is not documented: the receiver's (the usual pattern - the handle
// is then one of ours) or the app's own. Ours is tried first, then the
// app's; `forReceiver` says which one worked, so a copy passed on to
// Explorer is made the same way (forwardShared). A wrong guess maps no
// section, or one whose bytes the readers below refuse.
QByteArray sharedBytes(HWND window, HANDLE shared, qsizetype cap = 64 * 1024, bool *forReceiver = nullptr)
{
    using Lock = void *(WINAPI *)(HANDLE, DWORD);
    using Unlock = BOOL(WINAPI *)(void *);
    static const auto lock = reinterpret_cast<Lock>(sharedFunction("SHLockShared"));
    static const auto unlock = reinterpret_cast<Unlock>(sharedFunction("SHUnlockShared"));
    if (!lock || !unlock || !shared)
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    bool receiver = true;
    void *data = lock(shared, GetCurrentProcessId());
    if (!data && pid && pid != GetCurrentProcessId()) {
        receiver = false;
        data = lock(shared, pid);
    }
    if (!data)
        return {};
    if (forReceiver)
        *forReceiver = receiver;
    QByteArray copy;
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(data, &info, sizeof info) == sizeof info) {
        const auto start = reinterpret_cast<const char *>(data);
        const qsizetype left = reinterpret_cast<const char *>(info.BaseAddress) + info.RegionSize - start;
        if (left > 0)
            copy = QByteArray(start, qMin(left, cap));
    }
    unlock(data);
    return copy;
}

// One button under a window's thumbnail (THUMBBUTTON, as far as it was set).
struct ThumbButton
{
    int id = 0;
    DWORD mask = 0;     // THB_BITMAP 1, THB_ICON 2, THB_TOOLTIP 4, THB_FLAGS 8
    int bitmap = -1;    // index in the window's image list
    quint64 icon = 0;   // HICON
    QString tooltip;
    DWORD flags = 0;    // THBF_*
    QUrl iconUrl;       // the icon as a PNG, made when the message came (the app may destroy it later)
};

// THUMBBUTTON as a 64-bit and a 32-bit app lay it out (shobjidl.h:
// dwMask, iId, iBitmap, hIcon, szTip[260], dwFlags).
struct ThumbLayout
{
    int stride, icon, iconSize, tip, flags;
};
constexpr ThumbLayout kThumb64{552, 16, 8, 24, 544};
constexpr ThumbLayout kThumb32{540, 12, 4, 16, 536};
constexpr int kMaxThumbButtons = 7; // Windows' limit

template<typename T>
T readAt(const QByteArray &data, qsizetype at)
{
    T v{};
    std::memcpy(&v, data.constData() + at, sizeof v);
    return v;
}

// One THUMBBUTTON at `at`, if every field makes sense.
bool readThumb(const QByteArray &data, qsizetype at, const ThumbLayout &l, ThumbButton *out)
{
    if (at < 0 || at + l.stride > data.size())
        return false;
    const DWORD mask = readAt<DWORD>(data, at);
    const UINT id = readAt<UINT>(data, at + 4);
    const UINT bitmap = readAt<UINT>(data, at + 8);
    const quint64 icon = l.iconSize == 8 ? readAt<quint64>(data, at + l.icon) : readAt<quint32>(data, at + l.icon);
    const DWORD flags = readAt<DWORD>(data, at + l.flags);
    if (mask == 0 || (mask & ~DWORD(0xF)) || id > 0xFFFF || (flags & ~DWORD(0x3F)) || (icon >> 32))
        return false;
    const auto *tip = reinterpret_cast<const wchar_t *>(data.constData() + at + l.tip);
    int length = 0;
    while (length < 260 && tip[length])
        ++length;
    if (length == 260)
        return false; // no end: not a THUMBBUTTON
    out->id = int(id);
    out->mask = mask;
    out->bitmap = (mask & 0x1) ? int(bitmap) : -1;
    out->icon = (mask & 0x2) ? icon : 0;
    out->tooltip = (mask & 0x4) ? QString::fromWCharArray(tip, length) : QString();
    out->flags = (mask & 0x8) ? flags : 0;
    return true;
}

// The buttons in a ThumbBar message's memory: a count (4 or 8 bytes) then
// the array, or the array alone; a 64-bit app's layout first.
QList<ThumbButton> readThumbs(const QByteArray &data)
{
    for (const ThumbLayout &l : {kThumb64, kThumb32}) {
        for (int header : {4, 8}) {
            if (data.size() < header)
                continue;
            const quint32 count = readAt<quint32>(data, 0);
            if (count < 1 || count > kMaxThumbButtons)
                continue;
            QList<ThumbButton> list;
            for (quint32 i = 0; i < count; ++i) {
                ThumbButton b;
                if (!readThumb(data, header + qsizetype(i) * l.stride, l, &b))
                    break;
                list.append(b);
            }
            if (list.size() == qsizetype(count))
                return list;
        }
        QList<ThumbButton> list;
        for (int i = 0; i < kMaxThumbButtons; ++i) {
            ThumbButton b;
            if (!readThumb(data, qsizetype(i) * l.stride, l, &b))
                break;
            list.append(b);
        }
        if (!list.isEmpty())
            return list;
    }
    return {};
}

// The pictures of an image list ImageList_Write put in the memory ("IL"
// in front, maybe after a count), else none.
QList<QImage> readImageList(const QByteArray &data)
{
    QList<QImage> images;
    for (qsizetype at : {0, 4, 8}) {
        if (data.size() < at + 2 || data.at(at) != 'I' || data.at(at + 1) != 'L')
            continue;
        IStream *stream = SHCreateMemStream(reinterpret_cast<const BYTE *>(data.constData() + at), UINT(data.size() - at));
        if (!stream)
            return images;
        HIMAGELIST list = ImageList_Read(stream);
        stream->Release();
        if (!list)
            continue;
        const int count = qMin(ImageList_GetImageCount(list), 64);
        for (int i = 0; i < count; ++i) {
            const Win::Icon icon(ImageList_GetIcon(list, i, ILD_TRANSPARENT)); // ours: a copy
            images.append(icon ? QImage::fromHICON(icon.get()) : QImage());
        }
        ImageList_Destroy(list);
        return images;
    }
    return images;
}

// The desktop's shell process: Explorer, when it is the shell.
DWORD shellProcess()
{
    DWORD pid = 0;
    if (HWND desktop = GetShellWindow())
        GetWindowThreadProcessId(desktop, &pid);
    return pid;
}

// Explorer's own taskbar (not the tray provider's Shell_TrayWnd).
HWND explorerTray()
{
    const DWORD shell = shellProcess();
    for (HWND h = FindWindowExW(nullptr, nullptr, L"Shell_TrayWnd", nullptr); h;
         h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid && pid == shell)
            return h;
    }
    return nullptr;
}

class Windows;
Windows *g_provider = nullptr;

class Windows : public WindowsV1_7SimpleSource
{
public:
    Windows()
    {
        g_provider = this;
        // Physical pixels on every monitor, as the host counts them
        // (scratchpads' place() and slides, the fullscreen check): this
        // process is a QCoreApplication and not DPI aware, so without this
        // SetWindowPos and GetWindowRect would be scaled by the main
        // monitor's factor (a window put at 1.5x its place at 150 %), and
        // mixed with DWMWA_EXTENDED_FRAME_BOUNDS, which is always physical.
        // Per thread: every call here runs on this (the main) thread.
        using SetContext = DPI_AWARENESS_CONTEXT(WINAPI *)(DPI_AWARENESS_CONTEXT);
        if (const auto set = reinterpret_cast<SetContext>(
                GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"))) {
            if (!set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
                set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE); // Windows 10 before 1703
        }
        m_model.setItemRoleNames({{WindowIdRole, "windowId"}, {AppIdRole, "appId"}, {AppNameRole, "appName"},
                                  {TitleRole, "title"}, {IconUrlRole, "iconUrl"}, {StateRole, "state"},
                                  {ActiveRole, "active"}, {AttentionRole, "attention"}, {ScreenRole, "screen"}});
        setWindows(&m_model);

        // Coalesce bursts of shell events into one refresh.
        m_refresh.setSingleShot(true);
        m_refresh.setInterval(30);
        QObject::connect(&m_refresh, &QTimer::timeout, this, [this] { refresh(); });
        // Safety net for title changes some apps never announce.
        // Locked: nobody sees the list (events still refresh it), so none
        // then; every 4 s on battery (docs/power.md).
        UShellNT::pace(m_poll, 2000, [this] {
            claimTaskband(); // the taskbar shown or hidden, a new tray window
            refresh();
        });
        m_poll.start();
        // A window is told of before it gets there: looked at once more.
        m_settled.setSingleShot(true);
        m_settled.setInterval(300);
        QObject::connect(&m_settled, &QTimer::timeout, this, [this] { refresh(); });

        createHookWindow();
        m_badgeDir = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("badges"));
        QDir(m_badgeDir).removeRecursively(); // an earlier run's
        QDir().mkpath(m_badgeDir);
        m_thumbDir = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("thumb-buttons"));
        QDir(m_thumbDir).removeRecursively(); // an earlier run's
        QDir().mkpath(m_thumbDir);
        m_publish.setSingleShot(true);
        m_publish.setInterval(100); // progress can change many times a second
        QObject::connect(&m_publish, &QTimer::timeout, this, [this] { publish(); });
        m_slideTimer.setTimerType(Qt::PreciseTimer);
        m_slideTimer.setInterval(15); // about one step a frame
        QObject::connect(&m_slideTimer, &QTimer::timeout, this, [this] { stepSlides(); });
        claimTaskband();
        showHiddenOfEarlierRun();
        refresh();
    }

    ~Windows() override
    {
        // A window halfway out goes back where it was.
        for (const Slide &slide : std::as_const(m_slides))
            if (slide.away && IsWindow(slide.window))
                SetWindowPos(slide.window, nullptr, slide.before.left, slide.before.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        // Nothing stays hidden after us.
        for (auto it = m_hidden.cbegin(); it != m_hidden.cend(); ++it)
            if (IsWindow(it.key()))
                ShowWindowAsync(it.key(), SW_SHOWNA);
        QFile::remove(hiddenFile());
        // The property back to Explorer's taskband, or gone.
        if (m_tray && IsWindow(m_tray) && GetPropW(m_tray, L"TaskbandHWND") == m_hookWindow) {
            if (m_explorerBand && IsWindow(m_explorerBand))
                SetPropW(m_tray, L"TaskbandHWND", m_explorerBand);
            else
                RemovePropW(m_tray, L"TaskbandHWND");
        }
        listen(false);
        if (m_hookWindow) {
            DeregisterShellHookWindow(m_hookWindow);
            DestroyWindow(m_hookWindow);
        }
    }

    // A hermetic test run (core/common/hermetic.h) - a test whose plugin
    // folders lack the mock provider gets this one: the machine's windows
    // are listed, never activated, moved, hidden, closed or ended, and
    // Explorer's TaskbandHWND is never touched. Launches go through WinShell,
    // which only records them then.
    static bool leaveAlone() { return Hermetic::on(); }

    void activate(quint64 windowId) override
    {
        HWND h = reinterpret_cast<HWND>(windowId);
        if (leaveAlone() || !IsWindow(h))
            return;
        // ShowWindow waits for the window's own thread: a hung app would
        // freeze this provider (every bar's window list with it). Posted.
        if (IsIconic(h))
            ShowWindowAsync(h, SW_RESTORE);
        SetForegroundWindow(h);
        m_lastActivated = h;
        m_refresh.start(); // z-order changed
    }
    void minimize(quint64 windowId) override { sysCommand(windowId, SC_MINIMIZE); }
    void restore(quint64 windowId) override { sysCommand(windowId, SC_RESTORE); }
    void maximize(quint64 windowId) override { sysCommand(windowId, SC_MAXIMIZE); }
    void close(quint64 windowId) override
    {
        if (!leaveAlone())
            PostMessageW(reinterpret_cast<HWND>(windowId), WM_CLOSE, 0, 0);
    }

    void terminate(quint64 windowId) override
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(windowId), &pid);
        // Never this provider, a window already gone (pid 0) or the
        // desktop's own shell (a File Explorer window is explorer.exe:
        // ending it would take the desktop and Explorer's taskbar along).
        if (leaveAlone() || !pid || pid == GetCurrentProcessId() || pid == shellProcess())
            return;
        if (HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
            TerminateProcess(p, 1);
            CloseHandle(p);
        }
    }

    void launch(QString appId) override
    {
        WinShell::launch(appId);
    }

    // windows/1.6: "Run as administrator". UAC asks the user; a packaged
    // app cannot be elevated and is refused here (the consumer hides the
    // choice for one, this is the backstop). 1.7 tells the consumer why
    // nothing started - except the user's own "No" in the UAC prompt.
    void launchElevated(QString appId) override
    {
        QString why, reason;
        if (WinShell::launchElevated(appId, &why, &reason)) {
            qCInfo(lcTaskbar).noquote() << "started as administrator:" << appId;
            return;
        }
        qCInfo(lcTaskbar).noquote() << "not started as administrator:" << appId << "-" << why;
        if (reason != QLatin1String("cancelled"))
            emit launchElevatedFailed(appId, reason);
    }

    // windows/1.7: files dropped on the app's button, opened with it - or
    // nothing, and the consumer hears why (never another app).
    void launchWithFiles(QString appId, QStringList paths) override
    {
        QString reason, why;
        if (WinShell::launchWithFiles(appId, paths, &reason, &why)) {
            qCInfo(lcTaskbar).noquote() << "opened" << paths.size() << "file(s) with" << appId;
            return;
        }
        qCInfo(lcTaskbar).noquote() << "did not open files with" << appId << "-" << reason << why;
        emit launchWithFilesFailed(appId, reason);
    }

    void cycle(QString appId) override
    {
        // The app's windows, topmost first (m_windows is in z-order).
        QList<HWND> mine;
        for (const Window &w : std::as_const(m_windows))
            if (w.appId == appId && IsWindow(w.hwnd))
                mine.append(w.hwnd);
        if (mine.isEmpty())
            return launch(appId);
        // GetForegroundWindow() is 0 for a moment after an activation, so
        // also count the window we activated last.
        const HWND foreground = GetForegroundWindow();
        const bool appActive = mine.contains(foreground) || mine.contains(m_lastActivated);
        if (!appActive)
            return activate(quint64(mine.first()));
        if (mine.size() == 1)
            return minimize(quint64(mine.first()));
        // The one furthest back comes to the front: with two windows they
        // alternate, with more every one gets its turn.
        activate(quint64(mine.last()));
    }

    void place(quint64 windowId, int x, int y, int width, int height) override
    {
        HWND h = reinterpret_cast<HWND>(windowId);
        if (leaveAlone() || !IsWindow(h))
            return;
        if (m_hidden.contains(h))
            setHidden(windowId, false);
        if (IsIconic(h) || IsZoomed(h))
            ShowWindowAsync(h, SW_RESTORE);
        m_slides.remove(h); // a slide under way ends here
        // The window's rectangle includes invisible borders: grow the target by them.
        const RECT m = invisibleBorders(h);
        SetWindowPos(h, HWND_TOP, x - m.left, y - m.top, width + m.left + m.right, height + m.top + m.bottom,
                     SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS);
        activate(windowId);
    }

    void slideIn(quint64 windowId, int fromX, int fromY, int x, int y, int width, int height, int durationMs) override
    {
        HWND h = reinterpret_cast<HWND>(windowId);
        // A hung window would only stutter through a slide: placed at once.
        if (leaveAlone() || durationMs <= 0 || !systemAnimations() || !IsWindow(h) || IsHungAppWindow(h))
            return place(windowId, x, y, width, height);
        if (IsIconic(h) || IsZoomed(h))
            ShowWindowAsync(h, SW_RESTORE);
        // Put away: shown below from the slide's start, not where it was.
        if (m_hidden.remove(h)) {
            saveHidden();
            m_refresh.start();
        }
        const RECT m = invisibleBorders(h);
        Slide slide;
        slide.window = h;
        slide.from = QPoint(fromX - m.left, fromY - m.top);
        slide.to = QPoint(x - m.left, y - m.top);
        slide.ms = qMin(durationMs, 1000);
        // At the start, with its new size, over the others but not active.
        SetWindowPos(h, HWND_TOP, slide.from.x(), slide.from.y(), width + m.left + m.right, height + m.top + m.bottom,
                     SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        slide.clock.start();
        m_slides.insert(h, slide);
        m_slideTimer.start();
    }

    void slideAway(quint64 windowId, int x, int y, int durationMs) override
    {
        HWND h = reinterpret_cast<HWND>(windowId);
        if (leaveAlone() || durationMs <= 0 || !systemAnimations() || !IsWindow(h) || !IsWindowVisible(h) || m_hidden.contains(h)
            || IsHungAppWindow(h))
            return setHidden(windowId, true);
        Slide slide;
        slide.window = h;
        slide.away = true;
        RECT now{};
        if (!GetWindowRect(h, &now))
            return setHidden(windowId, true);
        slide.from = QPoint(now.left, now.top);
        // Comes back where it was - where a slide in under way was going.
        slide.before = now;
        const auto under = m_slides.constFind(h);
        if (under != m_slides.cend() && !under->away)
            OffsetRect(&slide.before, under->to.x() - now.left, under->to.y() - now.top);
        const RECT m = invisibleBorders(h);
        slide.to = QPoint(x - m.left, y - m.top);
        slide.ms = qMin(durationMs, 1000);
        slide.clock.start();
        m_slides.insert(h, slide);
        m_slideTimer.start();
    }

    void setHidden(quint64 windowId, bool hidden) override
    {
        if (leaveAlone())
            return;
        HWND h = reinterpret_cast<HWND>(windowId);
        m_slides.remove(h); // whatever was sliding stops where it is
        if (hidden) {
            if (!IsWindow(h) || m_hidden.contains(h))
                return;
            QString appId = m_apps.value(h);
            if (appId.isEmpty())
                appId = appIdOf(h);
            m_hidden.insert(h, QVariantMap{{QStringLiteral("windowId"), windowId},
                                           {QStringLiteral("appId"), appId},
                                           {QStringLiteral("title"), windowTitle(h)},
                                           {QStringLiteral("screen"), monitorName(h)}});
            ShowWindowAsync(h, SW_HIDE);
        } else {
            if (!m_hidden.remove(h))
                return;
            if (IsWindow(h))
                ShowWindowAsync(h, SW_SHOW);
        }
        saveHidden();
        m_refresh.start();
    }

    void onShellEvent(WPARAM event, LPARAM lParam)
    {
        if (event == HSHELL_FLASH) {
            m_attention.insert(HWND(lParam));
            emit attentionRequested(quint64(lParam));
        } else if (event == HSHELL_WINDOWACTIVATED || event == HSHELL_RUDEAPPACTIVATED) {
            m_attention.remove(HWND(lParam)); // looked at: no longer asking
        }
        m_refresh.start();
    }

    // Windows sends the shell messages above only while Explorer runs
    // (tried in Windows 11: none without it, whatever SPI_SETMINIMIZEDMETRICS
    // says). Without it the list would be up to a poll behind, so windows'
    // own events are heard then, and only then.
    void listen(bool on)
    {
        if (on == !m_events.isEmpty())
            return;
        for (HWINEVENTHOOK hook : std::as_const(m_events))
            UnhookWinEvent(hook);
        m_events.clear();
        if (!on)
            return;
        constexpr DWORD kRanges[][2] = {{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
                                        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
                                        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE}, // and SHOW
                                        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}};
        for (const auto &range : kRanges)
            if (HWINEVENTHOOK hook = SetWinEventHook(range[0], range[1], nullptr, windowEvent, 0, 0,
                                                     WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS))
                m_events.append(hook);
        qCInfo(lcTaskbar) << "no Explorer: windows' own events are heard," << m_events.size() << "of 4";
    }

    static void CALLBACK windowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD)
    {
        if (!g_provider || !window || object != OBJID_WINDOW || child != CHILDID_SELF)
            return;
        // Every menu, tooltip and child window comes and goes too.
        if (event != EVENT_SYSTEM_FOREGROUND && !g_provider->m_apps.contains(window)
            && (event == EVENT_OBJECT_DESTROY || event == EVENT_OBJECT_HIDE || !isTaskbarWindow(window)))
            return;
        if (event == EVENT_SYSTEM_FOREGROUND)
            g_provider->m_attention.remove(window); // looked at: no longer asking
        if (!g_provider->m_refresh.isActive()) // not put off by a stream of them
            g_provider->m_refresh.start();
        g_provider->m_settled.start();
    }

    // Who gets ITaskbarList's calls: us while Explorer's taskbar is hidden
    // or gone, else Explorer's taskband (see the top of the file).
    void claimTaskband()
    {
        const HWND first = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (leaveAlone() || !first || !m_hookWindow)
            return;
        if (m_explorerBand && !IsWindow(m_explorerBand))
            m_explorerBand = nullptr; // Explorer restarted
        const HWND explorer = explorerTray();
        if (explorer && !m_explorerBand) {
            HWND band = HWND(GetPropW(explorer, L"TaskbandHWND"));
            if (!band || band == m_hookWindow || !IsWindow(band)) {
                // Its buttons' window, when the property is ours already.
                HWND rebar = FindWindowExW(explorer, nullptr, L"ReBarWindow32", nullptr);
                band = rebar ? FindWindowExW(rebar, nullptr, L"MSTaskSwWClass", nullptr) : nullptr;
            }
            m_explorerBand = band;
        }
        const bool explorerShows = explorer && IsWindowVisible(explorer) && m_explorerBand;
        // Ours while it is hidden or gone, and next to it when asked. The
        // Store edition (core/common/edition.h, "explorer-taskband") never
        // writes the property on Explorer's own window: only on the tray
        // provider's, which apps reach first while it runs.
        const bool mayTake = kExplorerTaskband || (first != explorer);
        const bool take = mayTake && (!explorerShows || m_nextToExplorer);
        const HWND want = take ? m_hookWindow : m_explorerBand;
        if (m_tray && m_tray != first && IsWindow(m_tray) && GetPropW(m_tray, L"TaskbandHWND") == m_hookWindow)
            SetPropW(m_tray, L"TaskbandHWND", m_explorerBand); // no longer the first
        if (GetPropW(first, L"TaskbandHWND") != want && (kExplorerTaskband || first != explorer))
            SetPropW(first, L"TaskbandHWND", want);
        m_tray = first;
        if (m_receiving != take) {
            m_receiving = take;
            qCInfo(lcTaskbar) << (m_receiving ? "receiving progress and badges" : "progress and badges go to Explorer");
            if (!m_receiving) {
                m_progress.clear();
                m_badges.clear();
                m_thumbs.clear();
                m_thumbImages.clear();
                m_publish.start();
            } else {
                announceButtons(); // when Explorer does not run, apps learn of their buttons from us
            }
        }
    }

    // "TaskbarButtonCreated" to the windows on the list that have not had
    // it from us: apps wait for it before ThumbBarAddButtons (and some
    // before progress). Explorer sends it while it runs, its taskbar hidden
    // or not; only without Explorer do we.
    void announceButtons()
    {
        static const UINT created = RegisterWindowMessageW(L"TaskbarButtonCreated");
        if (leaveAlone() || !m_receiving || (m_explorerBand && IsWindow(m_explorerBand)) || explorerTray())
            return;
        for (const Window &w : std::as_const(m_windows)) {
            if (m_announced.contains(w.hwnd))
                continue;
            m_announced.insert(w.hwnd);
            PostMessageW(w.hwnd, created, 0, 0);
        }
    }

    // windows/1.5: progress and badges on our buttons while Explorer's
    // taskbar shows too (the layout's "progressNextToExplorer").
    void setProgressNextToExplorer(bool on) override
    {
        if (!kExplorerTaskband)
            on = false; // the GitHub edition's alone
        if (m_nextToExplorer == on)
            return;
        m_nextToExplorer = on;
        qCInfo(lcTaskbar) << (on ? "progress and badges asked for next to Explorer's taskbar"
                                 : "progress and badges left to Explorer's taskbar while it shows");
        claimTaskband();
    }

    void clickThumbButton(quint64 windowId, int buttonId) override
    {
        const HWND h = reinterpret_cast<HWND>(windowId);
        const QString id = QString::number(windowId);
        if (leaveAlone() || !IsWindow(h) || !m_thumbs.contains(id))
            return;
        for (const ThumbButton &b : std::as_const(m_thumbs[id])) {
            if (b.id != buttonId)
                continue;
            // THBF_DISABLED 1, THBF_HIDDEN 8, THBF_NONINTERACTIVE 0x10.
            if (b.flags & (0x1 | 0x8 | 0x10))
                return;
            PostMessageW(h, WM_COMMAND, MAKEWPARAM(WORD(buttonId), THBN_CLICKED), 0);
            return;
        }
    }

    LRESULT onTaskband(UINT m, WPARAM w, LPARAM l)
    {
        const QString id = QString::number(quint64(w));
        switch (m) {
        case ProgressValue: {
            QVariantMap p = m_progress.value(id).toMap();
            if (p.isEmpty())
                p.insert(QStringLiteral("state"), QStringLiteral("normal"));
            p.insert(QStringLiteral("value"), qBound(0.0, double(quint32(l)) / kProgressMax, 1.0));
            if (!m_loggedValue) { // the scale, seen once per run
                m_loggedValue = true;
                qCInfo(lcTaskbar) << "progress value" << quint64(l);
            }
            m_progress.insert(id, p);
            break;
        }
        case ProgressState: {
            QString state;
            if (l & 0x4) // TBPF_ERROR
                state = QStringLiteral("error");
            else if (l & 0x8) // TBPF_PAUSED
                state = QStringLiteral("paused");
            else if (l & 0x1) // TBPF_INDETERMINATE
                state = QStringLiteral("indeterminate");
            else if (l & 0x2) // TBPF_NORMAL
                state = QStringLiteral("normal");
            if (state.isEmpty()) { // TBPF_NOPROGRESS
                m_progress.remove(id);
            } else {
                QVariantMap p = m_progress.value(id).toMap();
                p.insert(QStringLiteral("state"), state);
                if (!p.contains(QStringLiteral("value")))
                    p.insert(QStringLiteral("value"), 0.0);
                m_progress.insert(id, p);
            }
            break;
        }
        case OverlayIcon:
            setBadgeIcon(id, HICON(l));
            break;
        case OverlayDescription:
            setBadgeDescription(id, HWND(w), HANDLE(l));
            break;
        case ThumbBarAddButtons:
        case ThumbBarUpdateButtons:
        case ThumbBarSetImageList:
            onThumbBar(m, HWND(w), HANDLE(l));
            break;
        default:
            break;
        }
        if (m == ProgressValue || m == ProgressState || m == OverlayIcon || m == OverlayDescription
            || m == ThumbBarAddButtons || m == ThumbBarUpdateButtons || m == ThumbBarSetImageList)
            m_publish.start();
        // Explorer keeps its own record of what can be passed on - in the
        // GitHub edition: its taskband's private messages are not for the
        // Store's (its buttons catch up at the app's next call).
        if (!kExplorerTaskband)
            return 0;
        switch (m) {
        case ActivateTab: case MarkFullscreen: case ProgressValue: case ProgressState: case RegisterTab:
        case UnregisterTab: case SetTabOrder: case SetTabActive: case OverlayIcon:
            if (m_explorerBand && IsWindow(m_explorerBand)) {
                DWORD_PTR result = 0;
                SendMessageTimeoutW(m_explorerBand, m, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result);
                return LRESULT(result);
            }
            break;
        case OverlayDescription: case ThumbBarAddButtons: case ThumbBarUpdateButtons: case ThumbBarSetImageList:
            if (m_explorerBand && IsWindow(m_explorerBand))
                return forwardShared(m, w, l);
            break;
        default:
            break;
        }
        return 0;
    }

private:
    // A call that came with shared memory, passed on to Explorer's taskband
    // with a copy of the bytes (the app may free its own when we answer).
    // The copy is made the way the app made its memory, as sharedBytes()
    // found it (for the receiver, or for the app's process). Explorer reads
    // it while it handles the message; after a timeout it may still read
    // it, and the little memory is left. An app we may not reach
    // (an elevated one) gets no copy, and Explorer's button misses it.
    LRESULT forwardShared(UINT m, WPARAM w, LPARAM l)
    {
        using Alloc = HANDLE(WINAPI *)(const void *, DWORD, DWORD);
        using Free = BOOL(WINAPI *)(HANDLE, DWORD);
        static const auto alloc = reinterpret_cast<Alloc>(sharedFunction("SHAllocShared"));
        static const auto release = reinterpret_cast<Free>(sharedFunction("SHFreeShared"));
        constexpr qsizetype cap = 1024 * 1024;
        DWORD app = 0;
        GetWindowThreadProcessId(HWND(w), &app);
        DWORD explorer = 0;
        GetWindowThreadProcessId(m_explorerBand, &explorer);
        if (!alloc || !release || !app || !explorer || !l)
            return 0;
        bool forReceiver = true;
        const QByteArray data = sharedBytes(HWND(w), HANDLE(l), cap, &forReceiver);
        if (data.isEmpty() || data.size() >= cap) { // none, or maybe cut short
            if (!m_loggedNotPassed.contains(m)) {
                m_loggedNotPassed.insert(m);
                qCInfo(lcTaskbar) << "taskbar message" << (m - WM_USER) << "not passed on to Explorer:"
                                  << (data.isEmpty() ? "no data" : "too big");
            }
            return 0;
        }
        // Made the way the app's came: for the receiver (now Explorer) or
        // for the app's process. A handle made for the receiver is the
        // receiver's to free (the usual pattern): freeing it here too could
        // close another handle of Explorer's that took its number. One made
        // for the app's process is freed here, once Explorer has answered.
        const DWORD owner = forReceiver ? explorer : app;
        const HANDLE copy = alloc(data.constData(), DWORD(data.size()), owner);
        if (!copy)
            return 0;
        DWORD_PTR result = 0;
        if (SendMessageTimeoutW(m_explorerBand, m, w, LPARAM(copy), SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result)
            && !forReceiver)
            release(copy, owner);
        return LRESULT(result);
    }

    static LRESULT CALLBACK hookProc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        static const UINT shellHook = RegisterWindowMessageW(L"SHELLHOOK");
        static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        if (m == shellHook && g_provider) {
            g_provider->onShellEvent(w & 0x7fff, l);
            return 0;
        }
        if (m == taskbarCreated && g_provider) {
            g_provider->claimTaskband(); // Explorer, or the tray provider, made a new Shell_TrayWnd
            return 0;
        }
        if (m >= ActivateTab && m <= WM_USER + 90 && g_provider)
            return g_provider->onTaskband(m, w, l);
        return DefWindowProcW(h, m, w, l);
    }

    void setBadgeIcon(const QString &id, HICON icon)
    {
        if (!icon) {
            m_badges.remove(id);
            return;
        }
        const QImage image = QImage::fromHICON(icon).convertToFormat(QImage::Format_ARGB32);
        if (image.isNull())
            return;
        const QByteArray bytes(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes());
        const QString file = QDir(m_badgeDir).absoluteFilePath(
            QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(16)) + QStringLiteral(".png"));
        if (!m_badgeFiles.contains(file)) {
            if (!QFileInfo::exists(file))
                image.save(file);
            m_badgeFiles.insert(file);
        }
        QVariantMap b = m_badges.value(id).toMap();
        b.insert(QStringLiteral("iconUrl"), QUrl::fromLocalFile(file));
        if (!b.contains(QStringLiteral("description")))
            b.insert(QStringLiteral("description"), QString());
        m_badges.insert(id, b);
    }

    // The text comes in shared memory shell32 made (see sharedBytes). Read
    // only up to its terminator inside the mapping, never past it.
    void setBadgeDescription(const QString &id, HWND window, HANDLE shared)
    {
        if (!shared || !m_badges.contains(id))
            return;
        const QByteArray data = sharedBytes(window, shared, 4096);
        if (data.size() < qsizetype(sizeof(wchar_t)))
            return;
        const auto *text = reinterpret_cast<const wchar_t *>(data.constData());
        const qsizetype most = data.size() / qsizetype(sizeof(wchar_t));
        qsizetype length = 0;
        while (length < most && text[length])
            ++length;
        QVariantMap b = m_badges.value(id).toMap();
        b.insert(QStringLiteral("description"), QString::fromWCharArray(text, length).left(200));
        m_badges.insert(id, b);
    }

    // ThumbBarAddButtons, ThumbBarUpdateButtons, ThumbBarSetImageList.
    void onThumbBar(UINT m, HWND window, HANDLE shared)
    {
        if (!IsWindow(window))
            return;
        const QString id = QString::number(quint64(window));
        const QByteArray data = sharedBytes(window, shared);
        if (!m_loggedThumb.contains(m)) { // the layout, seen once per run and kind
            m_loggedThumb.insert(m);
            qCInfo(lcTaskbar).noquote() << "thumbnail message" << (m - WM_USER) << "lParam" << quint64(quintptr(shared))
                                        << "bytes" << data.size() << data.left(64).toHex(' ');
        }
        if (m == ThumbBarSetImageList) {
            const QList<QImage> images = readImageList(data);
            if (images.isEmpty() && !data.isEmpty())
                qCInfo(lcTaskbar) << "an image list this provider cannot read: buttons drawn from it stay empty";
            m_thumbImages.insert(id, images);
            return;
        }
        QList<ThumbButton> read = readThumbs(data);
        for (ThumbButton &b : read)
            if (b.icon) // a USER object: readable from here, now, while the app keeps it
                b.iconUrl = thumbPicture(QImage::fromHICON(HICON(quintptr(b.icon))));
        if (read.isEmpty()) {
            if (!data.isEmpty() && !m_loggedUnread) {
                m_loggedUnread = true;
                qCWarning(lcTaskbar) << "thumbnail buttons in a layout not understood - left out";
            }
            return;
        }
        if (m == ThumbBarAddButtons) {
            m_thumbs.insert(id, read);
            return;
        }
        // An update changes only what its mask names, button by button.
        QList<ThumbButton> &list = m_thumbs[id];
        for (const ThumbButton &u : read) {
            for (ThumbButton &b : list) {
                if (b.id != u.id)
                    continue;
                if (u.mask & 0x1)
                    b.bitmap = u.bitmap;
                if (u.mask & 0x2) {
                    b.icon = u.icon;
                    b.iconUrl = u.iconUrl;
                }
                if (u.mask & 0x4)
                    b.tooltip = u.tooltip;
                if (u.mask & 0x8)
                    b.flags = u.flags;
                b.mask |= u.mask;
            }
        }
    }

    // A picture as a PNG in the cache, by its pixels; empty when null.
    QUrl thumbPicture(const QImage &picture)
    {
        if (picture.isNull())
            return {};
        const QImage image = picture.convertToFormat(QImage::Format_ARGB32);
        const QByteArray bytes(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes());
        const QString file = QDir(m_thumbDir).absoluteFilePath(
            QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(16)) + QStringLiteral(".png"));
        if (!m_thumbFiles.contains(file)) {
            if (!QFileInfo::exists(file))
                image.save(file);
            m_thumbFiles.insert(file);
        }
        return QUrl::fromLocalFile(file);
    }

    // What windows/1.4 publishes for a window's buttons.
    QVariantList thumbRows(const QString &id)
    {
        QVariantList rows;
        const QList<QImage> images = m_thumbImages.value(id);
        for (const ThumbButton &b : std::as_const(m_thumbs[id])) {
            QUrl icon = b.iconUrl;
            if (icon.isEmpty() && b.bitmap >= 0 && b.bitmap < images.size())
                icon = thumbPicture(images.at(b.bitmap));
            rows.append(QVariantMap{{QStringLiteral("id"), b.id},
                                    {QStringLiteral("iconUrl"), icon},
                                    {QStringLiteral("tooltip"), b.tooltip},
                                    {QStringLiteral("enabled"), !(b.flags & 0x1)},      // THBF_DISABLED
                                    {QStringLiteral("dismiss"), bool(b.flags & 0x2)},   // THBF_DISMISSONCLICK
                                    {QStringLiteral("background"), !(b.flags & 0x4)},   // THBF_NOBACKGROUND
                                    {QStringLiteral("hidden"), bool(b.flags & 0x8)},    // THBF_HIDDEN
                                    {QStringLiteral("interactive"), !(b.flags & 0x10)}}); // THBF_NONINTERACTIVE
        }
        return rows;
    }

    // Past the cap, the pictures no button shows any more go.
    void trimThumbCache()
    {
        constexpr qsizetype kCap = 300;
        if (m_thumbFiles.size() <= kCap)
            return;
        QSet<QString> used;
        for (const QVariant &rows : std::as_const(m_thumbPublished))
            for (const QVariant &row : rows.toList())
                used.insert(row.toMap().value(QStringLiteral("iconUrl")).toUrl().toLocalFile());
        // Also the pictures of buttons kept but not published (a window not on the list yet).
        for (const QList<ThumbButton> &list : std::as_const(m_thumbs))
            for (const ThumbButton &b : list)
                used.insert(b.iconUrl.toLocalFile());
        for (auto it = m_thumbFiles.begin(); it != m_thumbFiles.end();) {
            if (used.contains(*it)) {
                ++it;
            } else {
                QFile::remove(*it);
                it = m_thumbFiles.erase(it);
            }
        }
    }

    QString hiddenFile() const
    {
        return Leftovers::hiddenWindowsFile();
    }

    void saveHidden()
    {
        QVariantList list;
        QList<QByteArray> lines;
        for (auto it = m_hidden.cbegin(); it != m_hidden.cend(); ++it) {
            list.append(it.value());
            // With its process: a handle number alone may name another
            // app's window after that one closed (core/common/leftovers.h).
            DWORD pid = 0;
            GetWindowThreadProcessId(it.key(), &pid);
            lines << Leftovers::hiddenWindowLine(quint64(it.key()), quint32(pid));
        }
        if (lines.isEmpty()) {
            QFile::remove(hiddenFile());
        } else {
            // Whole or not at all: this list is the only way back to the
            // windows should the provider crash, and a write cut short by
            // that crash would lose it.
            StateFile::save(hiddenFile(), lines.join('\n'));
        }
        if (list != hiddenWindows())
            setHiddenWindows(list);
    }

    // A provider that crashed left windows hidden: back they come - only
    // windows still of the same process, from a record of this boot.
    void showHiddenOfEarlierRun()
    {
        Leftovers::showHiddenWindows();
    }

    void publish()
    {
        // Gone with their windows; published for the windows on the list (a
        // new window's badge waits until the list has it).
        QSet<QString> listed;
        for (const Window &w : std::as_const(m_windows))
            listed.insert(QString::number(quint64(w.hwnd)));
        for (QVariantMap *map : {&m_progress, &m_badges})
            for (auto it = map->begin(); it != map->end();)
                it = IsWindow(HWND(it.key().toULongLong())) ? std::next(it) : map->erase(it);
        auto onList = [&listed](const QVariantMap &all) {
            QVariantMap out;
            for (auto it = all.cbegin(); it != all.cend(); ++it)
                if (listed.contains(it.key()))
                    out.insert(it.key(), it.value());
            return out;
        };
        const QVariantMap p = onList(m_progress), b = onList(m_badges);
        if (progress() != p)
            setProgress(p);
        if (badges() != b)
            setBadges(b);

        for (auto it = m_thumbs.begin(); it != m_thumbs.end();)
            it = IsWindow(HWND(it.key().toULongLong())) ? std::next(it) : m_thumbs.erase(it);
        for (auto it = m_thumbImages.begin(); it != m_thumbImages.end();)
            it = m_thumbs.contains(it.key()) || IsWindow(HWND(it.key().toULongLong())) ? std::next(it)
                                                                                       : m_thumbImages.erase(it);
        QVariantMap thumbs;
        for (auto it = m_thumbs.cbegin(); it != m_thumbs.cend(); ++it)
            if (listed.contains(it.key()) && !it.value().isEmpty())
                thumbs.insert(it.key(), thumbRows(it.key()));
        m_thumbPublished = thumbs;
        if (thumbButtons() != thumbs)
            setThumbButtons(thumbs);
        trimThumbCache();
        trimBadgeCache();
    }

    // The same for the badges: an app that draws its unread count is a new
    // picture for every count, for weeks. Past the cap, those no window
    // shows any more go.
    void trimBadgeCache()
    {
        constexpr qsizetype kCap = 100;
        if (m_badgeFiles.size() <= kCap)
            return;
        QSet<QString> used;
        for (const QVariant &b : std::as_const(m_badges))
            used.insert(b.toMap().value(QStringLiteral("iconUrl")).toUrl().toLocalFile());
        for (auto it = m_badgeFiles.begin(); it != m_badgeFiles.end();) {
            if (used.contains(*it)) {
                ++it;
            } else {
                QFile::remove(*it);
                it = m_badgeFiles.erase(it);
            }
        }
    }

    void createHookWindow()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = hookProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"uShellNT.WindowsProvider";
        RegisterClassW(&wc);
        // A hidden top-level window: shell hooks are not sent to
        // message-only windows. Qt's event loop pumps its messages.
        m_hookWindow = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr,
                                       nullptr, wc.hInstance, nullptr);
        if (m_hookWindow) {
            RegisterShellHookWindow(m_hookWindow);
            // Apps running as administrator reach it too.
            for (UINT m : {UINT(ProgressValue), UINT(ProgressState), UINT(OverlayIcon), UINT(OverlayDescription),
                           UINT(ThumbBarAddButtons), UINT(ThumbBarUpdateButtons), UINT(ThumbBarSetImageList)})
                ChangeWindowMessageFilterEx(m_hookWindow, m, MSGFLT_ALLOW, nullptr);
        }
    }

    void sysCommand(quint64 windowId, WPARAM command)
    {
        if (leaveAlone())
            return;
        PostMessageW(reinterpret_cast<HWND>(windowId), WM_SYSCOMMAND, command, 0);
    }

    void refresh()
    {
        listen(!explorerTray());
        QList<Window> now;
        EnumWindows(
            [](HWND h, LPARAM l) -> BOOL {
                if (isTaskbarWindow(h))
                    reinterpret_cast<QList<Window> *>(l)->append(Window{h});
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&now));

        // Hidden windows that closed meanwhile.
        bool hiddenGone = false;
        for (auto it = m_hidden.begin(); it != m_hidden.end();) {
            if (IsWindow(it.key())) {
                ++it;
            } else {
                it = m_hidden.erase(it);
                hiddenGone = true;
            }
        }
        if (hiddenGone)
            saveHidden();

        const HWND foreground = GetForegroundWindow();
        bool fullscreen = false;
        for (Window &w : now) {
            auto known = m_apps.constFind(w.hwnd);
            if (known != m_apps.cend()) {
                w.appId = *known;
            } else {
                w.appId = appIdOf(w.hwnd);
                m_apps.insert(w.hwnd, w.appId);
            }
            w.title = windowTitle(w.hwnd);
            w.state = IsIconic(w.hwnd) ? Minimized : IsZoomed(w.hwnd) ? Maximized : Normal;
            if (w.hwnd == foreground && coversMonitor(w.hwnd)) {
                w.state = Fullscreen;
                fullscreen = true;
            }
            w.screen = monitorName(w.hwnd);
        }

        // Opened and closed windows.
        QSet<HWND> before, after;
        for (const Window &w : std::as_const(m_windows))
            before.insert(w.hwnd);
        for (const Window &w : std::as_const(now))
            after.insert(w.hwnd);
        for (HWND h : after - before)
            emit windowOpened(quint64(h));
        for (HWND h : before - after) {
            emit windowClosed(quint64(h));
            m_apps.remove(h);
            m_attention.remove(h);
            m_announced.remove(h);
        }
        // A window that flashed but never made the list (owned, cloaked, a
        // tool window) and is gone since is forgotten too: kept, the set
        // would grow for weeks, and a later window given the same handle
        // number would ask for attention it never asked for.
        m_attention.removeIf([&after](HWND h) { return !after.contains(h) && !IsWindow(h); });
        if (after != before)
            m_publish.start(); // progress, badges and thumbnail buttons follow the list

        // A closed window's own row goes: the others' stay, with what is in
        // them (rewritten, they are empty in the shell until fetched again).
        for (qsizetype i = m_windows.size() - 1; i >= 0; --i) {
            if (!after.contains(m_windows[i].hwnd)) {
                m_model.removeRow(int(i));
                m_windows.removeAt(i);
            }
        }
        // The model: rows in z-order, rebuilt only when a window came or the
        // order changed, else updated in place.
        bool sameOrder = now.size() == m_windows.size();
        for (qsizetype i = 0; sameOrder && i < now.size(); ++i)
            sameOrder = now[i].hwnd == m_windows[i].hwnd;
        if (!sameOrder)
            m_model.setRowCount(int(now.size()));
        for (int i = 0; i < now.size(); ++i) {
            const Window &w = now[i];
            QStandardItem *item = sameOrder ? m_model.item(i) : new QStandardItem;
            auto set = [item](int role, const QVariant &v) {
                if (item->data(role) != v)
                    item->setData(v, role);
            };
            set(WindowIdRole, quint64(w.hwnd));
            set(AppIdRole, w.appId);
            if (item->data(AppNameRole).isNull())
                set(AppNameRole, nameFor(w.appId));
            set(TitleRole, w.title);
            if (item->data(IconUrlRole).isNull())
                set(IconUrlRole, iconUrlFor(w.appId));
            set(StateRole, w.state);
            set(ActiveRole, w.hwnd == foreground);
            set(AttentionRole, m_attention.contains(w.hwnd));
            set(ScreenRole, w.screen);
            if (!sameOrder)
                m_model.setItem(i, item);
        }
        m_windows = now;
        announceButtons();
        setActiveWindowId(after.contains(foreground) ? quint64(foreground) : 0);
        setFullscreenActive(fullscreen);
    }

    QString nameFor(const QString &appId)
    {
        return m_names.get(appId, [&] { return WinShell::displayName(appId); });
    }

    QUrl iconUrlFor(const QString &appId)
    {
        return m_icons.get(appId, [&] { return WinShell::iconFor(appId); });
    }

    // The invisible resize borders a window's rectangle includes (7 px each
    // side but the top at 100 %), from DWM; 0 when it does not say.
    static RECT invisibleBorders(HWND h)
    {
        RECT outer{}, frame{}, m{};
        if (GetWindowRect(h, &outer)
            && SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame))) {
            m.left = frame.left - outer.left;
            m.top = frame.top - outer.top;
            m.right = outer.right - frame.right;
            m.bottom = outer.bottom - frame.bottom;
        }
        return m;
    }

    // "Animation effects" in Windows' settings (Accessibility, Visual effects).
    static bool systemAnimations()
    {
        BOOL on = TRUE;
        if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0))
            return true;
        return on != FALSE;
    }

    // One step of every slide under way, eased out (fast, then settling).
    void stepSlides()
    {
        for (auto it = m_slides.begin(); it != m_slides.end();) {
            Slide &slide = it.value();
            if (!IsWindow(slide.window)) {
                it = m_slides.erase(it);
                continue;
            }
            const double t = qBound(0.0, double(slide.clock.elapsed()) / slide.ms, 1.0);
            const double e = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
            const QPoint at = slide.from + (slide.to - slide.from) * e;
            // Async: another process's window that stops answering mid-slide
            // must not stop this timer (and the provider) with it.
            SetWindowPos(slide.window, nullptr, at.x(), at.y(), 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
            if (t < 1.0) {
                ++it;
                continue;
            }
            const HWND window = slide.window;
            const bool away = slide.away;
            const RECT before = slide.before;
            it = m_slides.erase(it);
            if (away) {
                // Hidden, then back where it was before the slide.
                setHidden(quint64(window), true);
                SetWindowPos(window, nullptr, before.left, before.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_HIDEWINDOW | SWP_ASYNCWINDOWPOS);
            } else {
                activate(quint64(window));
            }
            it = m_slides.begin(); // setHidden and activate may have changed the list
        }
        if (m_slides.isEmpty())
            m_slideTimer.stop();
    }

    struct Slide
    {
        HWND window = nullptr;
        QPoint from, to; // the window's rectangle's top-left, invisible borders included
        RECT before{};   // slideAway: where it goes back once hidden
        int ms = 1;
        bool away = false;
        QElapsedTimer clock;
    };

    QStandardItemModel m_model;
    QList<Window> m_windows;
    QHash<HWND, QString> m_apps;
    // By app: capped - an app updating into a new versioned folder is a
    // new appId each time (sdk/include/ushellnt/lrucache.h).
    UShellNT::LruCache<QString, QString> m_names{256};
    UShellNT::LruCache<QString, QUrl> m_icons{256};
    QSet<HWND> m_attention;
    QTimer m_refresh;
    QTimer m_settled;
    QTimer m_poll;
    QList<HWINEVENTHOOK> m_events; // only without Explorer
    HWND m_hookWindow = nullptr;
    HWND m_lastActivated = nullptr;
    // ITaskbarList: the Shell_TrayWnd whose property we set, Explorer's
    // taskband, and what apps put on their buttons.
    HWND m_tray = nullptr;
    HWND m_explorerBand = nullptr;
    bool m_receiving = false;
    bool m_nextToExplorer = false;  // windows/1.5: receiving while Explorer's taskbar shows too
    QSet<UINT> m_loggedNotPassed;   // shared-memory calls Explorer could not get, logged once
    bool m_loggedValue = false;
    QVariantMap m_progress;
    QVariantMap m_badges;
    QString m_badgeDir;
    // windows/1.4: thumbnail buttons and image lists by window, as kept and
    // as published; their pictures' cache.
    QHash<QString, QList<ThumbButton>> m_thumbs;
    QHash<QString, QList<QImage>> m_thumbImages;
    QVariantMap m_thumbPublished;
    QString m_thumbDir;
    QSet<QString> m_thumbFiles;
    QSet<QString> m_badgeFiles; // the badge pictures saved, trimmed past a cap
    QSet<UINT> m_loggedThumb;
    bool m_loggedUnread = false;
    QSet<HWND> m_announced; // sent "TaskbarButtonCreated" (no Explorer)
    QTimer m_publish;
    QHash<HWND, QVariantMap> m_hidden; // scratchpads put away
    QHash<HWND, Slide> m_slides;        // windows/1.3: windows moving in or out
    QTimer m_slideTimer;
};

} // namespace

class WindowsPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // shell items, property stores
        m_windows = new Windows;
        return host->enableRemoting<WindowsV1_0SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_1SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_2SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_3SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_4SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_5SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_6SourceAPI>(m_windows) &&
               host->enableRemoting<WindowsV1_7SourceAPI>(m_windows);
    }

private:
    Windows *m_windows = nullptr;
};

#include "windows.moc"
