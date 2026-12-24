// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of tray/1.0 and 1.1 on Windows: hosts the notification area next
// to Explorer (prototypes/win32/tray-host, findings in its README).
//
// Shell_NotifyIcon() sends WM_COPYDATA to the first top-level window of the
// class "Shell_TrayWnd" it finds. The provider makes its own topmost window
// of that class, so apps reach it first; it records every icon and passes
// every message on to Explorer's taskbar, so Explorer - its tray, and the
// AppBar messages the shell itself sends - keeps working (each the way it
// came, posted or sent: passon.h). Then it
// broadcasts "TaskbarCreated" so running apps add their icons again. When
// the provider ends, its window goes and apps find Explorer's again.
//
// Balloons (NIF_INFO) go on to Explorer with the rest of the message, as
// without the shell (while Explorer's taskbar is hidden Windows may not
// show them); consumers hear of each one (tray/1.0 balloon), a few at most
// within a few seconds per icon.
// Callback messages reach an app as Explorer would send them (version 4:
// the event in LOWORD(lParam), the icon id in HIWORD, the point in wParam;
// older: the icon id in wParam, the event in lParam).
//
// appIds (1.1): the appIds of the visible top-level windows of each icon's
// process, as the windows provider names them (its AUMID, the process's
// package AUMID, else its exe) - so a consumer can find the badge an app
// puts on its taskbar button (windows/1.1) and draw it on its tray icon.

#include <ushellnt/provider.h>
#include <ushellnt/pace.h>

#include "hermetic.h"
#include "rep_tray_1_0_source.h"
#include "rep_tray_1_1_source.h"
#include "shellstate.h"
#include "traylogic.h"
#include "winshell.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QRemoteObjectHostBase>
#include <QSet>

#include <QTimer>
#include <QUrl>

#include <windows.h>
#include <shellapi.h>

#include "passon.h"

#ifndef NIF_SHOWTIP
#define NIF_SHOWTIP 0x00000080
#endif

namespace {

// The 32-bit layout shell32 sends in WM_COPYDATA, also on 64-bit Windows:
// handles are truncated to 32 bits (window and icon handles fit).
struct NotifyIconData32
{
    DWORD cbSize;
    DWORD hWnd;
    UINT uID;
    UINT uFlags;
    UINT uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState;
    DWORD dwStateMask;
    WCHAR szInfo[256];
    UINT uVersion; // union with uTimeout
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID guidItem;
    DWORD hBalloonIcon;
};
static_assert(sizeof(NotifyIconData32) == 956, "NOTIFYICONDATA 32-bit layout");

struct ShellTrayData
{
    DWORD signature; // 0x34753423
    DWORD message;   // NIM_ADD, NIM_MODIFY, ...
    NotifyIconData32 nid;
};
constexpr DWORD kTraySignature = 0x34753423;

// Shell_NotifyIconGetRect's WM_COPYDATA (dwData 3), as shell32 sends it
// to the notification area: which icon, and which corner is asked for.
struct IconRectQuery
{
    DWORD magic;   // kIconRectMagic
    DWORD message; // 1: top-left corner, 2: bottom-right corner
    DWORD cbSize;
    DWORD padding;
    DWORD hWnd;    // 32-bit, as in the tray's own messages
    UINT uID;
    GUID guidItem;
};
constexpr DWORD kIconRectMagic = 0x34753423;

struct Icon
{
    QString key;     // hwnd:uid or the GUID - how apps name it
    QString iconId;  // what consumers see; stable across app restarts
    DWORD hwnd = 0;
    UINT uid = 0;
    UINT callbackMessage = 0;
    UINT version = 0;
    DWORD pid = 0;
    QString appId;
    QString appName;
    QString tooltip;
    bool showTipFlag = false; // NIF_SHOWTIP with its last tooltip
    QUrl iconUrl;
    QString iconFile;
    QByteArray iconHash; // of the picture in iconFile: the same one again changes nothing
    bool monochrome = false;
    bool hidden = false;
    QList<TrayLogic::IconChange> iconChanges; // the last few
    QList<qint64> balloonTimes; // ms, its recent balloons
    bool blinking = false;
    QStringList appIds; // its own appId first, then its windows'
};

class Tray;
Tray *g_tray = nullptr;
LRESULT CALLBACK trayProc(HWND h, UINT m, WPARAM w, LPARAM l);

// The appId the windows provider gives a window (plugins/ushellnt.win.windows):
// the AUMID it sets, its package's, else its exe in lowercase.
QString appIdOf(HWND h)
{
    QString id = WinShell::windowAumid(h);
    if (id.isEmpty())
        id = WinShell::processAumid(h);
    if (id.isEmpty())
        id = WinShell::exePath(h).toLower();
    return id;
}

QString guidString(const GUID &g)
{
    wchar_t text[40];
    StringFromGUID2(g, text, 40);
    return QString::fromWCharArray(text);
}

class Tray : public TrayV1_1SimpleSource
{
public:
    Tray()
    {
        g_tray = this;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // display names
        m_cache = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("tray-icons"));
        QDir(m_cache).removeRecursively(); // icons of an earlier run
        QDir().mkpath(m_cache);
        // A hermetic test run (core/common/hermetic.h): no Shell_TrayWnd of
        // ours - the machine's tray icons stay Explorer's. An empty tray.
        if (Hermetic::on())
            return;

        m_explorer = findExplorer();
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = trayProc;
        wc.hInstance = inst;
        wc.lpszClassName = L"Shell_TrayWnd";
        RegisterClassW(&wc);
        m_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"Shell_TrayWnd", L"",
                                   WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
        // Apps running as administrator may send to us too.
        ChangeWindowMessageFilterEx(m_window, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
        m_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        ChangeWindowMessageFilterEx(m_window, m_taskbarCreated, MSGFLT_ALLOW, nullptr);
        SetWindowPos(m_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);

        // Stay the first Shell_TrayWnd (Explorer's comes back to the top
        // when it restarts), and end blinking that stopped.
        // Not while locked (Explorer coming back is caught at the first look
        // after), every 2 s on battery (docs/power.md).
        UShellNT::pace(m_tick, 1000, [this] { tick(); });
        m_tick.start();
        m_publish.setSingleShot(true);
        m_publish.setInterval(50);
        QObject::connect(&m_publish, &QTimer::timeout, this, [this] { publish(); });

        // Running apps add their icons again - to us first.
        SendNotifyMessageW(HWND_BROADCAST, m_taskbarCreated, 0, 0);
    }
    ~Tray() override
    {
        if (m_window)
            DestroyWindow(m_window); // apps find Explorer's taskbar again
        g_tray = nullptr;
    }

    void activate(QString iconId, int x, int y) override { click(iconId, x, y, WM_LBUTTONDOWN, WM_LBUTTONUP, NIN_SELECT); }
    void doubleClick(QString iconId, int x, int y) override { click(iconId, x, y, WM_LBUTTONDBLCLK, WM_LBUTTONUP, 0); }
    void middleClick(QString iconId, int x, int y) override { click(iconId, x, y, WM_MBUTTONDOWN, WM_MBUTTONUP, 0); }
    void contextMenu(QString iconId, int x, int y) override
    {
        click(iconId, x, y, WM_RBUTTONDOWN, WM_RBUTTONUP, WM_CONTEXTMENU);
    }
    void wheel(QString, int) override {} // the notification area has no wheel message
    void hover(QString iconId, bool entered, int x, int y) override
    {
        Icon *ic = byId(iconId);
        if (!ic || ic->version < 4)
            return;
        const POINT p = point(x, y);
        if (entered)
            touched(*ic, p); // a hover card asks where the icon is too
        post(*ic, p, entered ? NIN_POPUPOPEN : NIN_POPUPCLOSE);
    }
    LRESULT handle(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        if (m == WM_COPYDATA) {
            auto *cds = reinterpret_cast<COPYDATASTRUCT *>(l);
            if (!cds)
                return FALSE; // nothing to read, nothing to pass on
            if (cds->dwData == 1 && cds->lpData && cds->cbData >= 8) {
                ShellTrayData data{};
                memcpy(&data, cds->lpData, qMin<size_t>(cds->cbData, sizeof data));
                if (data.signature == kTraySignature) {
                    const bool incomplete = onTrayMessage(data.message, data.nid);
                    // An app that answered TaskbarCreated with NIM_MODIFY
                    // only (Windows Security) never told us where to send
                    // clicks. "Failed" makes most such apps add the icon
                    // again, in full; Explorer still has it, so it loses
                    // nothing (seen 2026-12-03: clicks reached OneDrive but
                    // not Windows Security).
                    if (incomplete)
                        return FALSE;
                }
            }
            // 3 = where an icon is (Shell_NotifyIconGetRect): apps put
            // their flyout next to it. Right after the user touched the
            // icon on one of our bars - on any screen - the answer is that
            // place, so the flyout opens there and not at Explorer's tray
            // on the main screen.
            if (cds->dwData == 3 && cds->lpData && cds->cbData >= sizeof(IconRectQuery)) {
                IconRectQuery q{};
                memcpy(&q, cds->lpData, sizeof q);
                LRESULT here = 0;
                if (q.magic == kIconRectMagic && answerIconRect(q, &here))
                    return here;
            }
            // 0 = SHAppBarMessage, 1 = Shell_NotifyIcon, 3 = icon rectangle
            // queries: Explorer answers all of them.
            const LRESULT r = forward(m, w, l);
            return (cds->dwData == 1 && !r) ? TRUE : r;
        }
        if (m == m_taskbarCreated && m_taskbarCreated) {
            m_explorer = findExplorer(); // Explorer restarted
            return 0;
        }
        if (m >= WM_USER && m < 0x8000)
            return forward(m, w, l);
        return DefWindowProcW(h, m, w, l);
    }

private:
    HWND findExplorer() const
    {
        HWND h = nullptr;
        while ((h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr)))
            if (h != m_window)
                return h;
        return nullptr;
    }
    LRESULT forward(UINT m, WPARAM w, LPARAM l)
    {
        if (!m_explorer || !IsWindow(m_explorer))
            m_explorer = findExplorer();
        return m_explorer ? TrayPassOn::passOn(m_explorer, m, w, l) : 0;
    }

    // Shell_NotifyIconGetRect's question: "where is this icon" - asked
    // twice, once for the top-left corner (message 1) and once for the
    // bottom-right one (message 2), each answered as MAKELONG(x, y) in
    // physical pixels. The icon is the place of the user's last touch on
    // it, if recent: a square of an icon's size around that point.
    bool answerIconRect(const IconRectQuery &q, LRESULT *answer) const
    {
        GUID none{};
        const bool byGuid = memcmp(&q.guidItem, &none, sizeof none) != 0;
        const QString key = byGuid ? guidString(q.guidItem) : QStringLiteral("%1:%2").arg(q.hWnd).arg(q.uID);
        const auto it = m_touched.constFind(key);
        if (it == m_touched.constEnd() || it->at.elapsed() > kTouchedMs)
            return false; // not touched lately: Explorer's own answer
        const LONG half = kIconRectSize / 2;
        const POINT p = it->point;
        if (q.message == 1)
            *answer = LRESULT(LONG(MAKELONG(SHORT(p.x - half), SHORT(p.y - half))));
        else if (q.message == 2)
            *answer = LRESULT(LONG(MAKELONG(SHORT(p.x + half), SHORT(p.y + half))));
        else
            return false;
        return true;
    }
    void touched(const Icon &ic, POINT p)
    {
        Touch &t = m_touched[ic.key];
        t.point = p;
        t.at.start();
    }

    Icon *byKey(const QString &key)
    {
        auto it = m_icons.find(key);
        return it == m_icons.end() ? nullptr : &it.value();
    }
    Icon *byId(const QString &iconId)
    {
        for (Icon &ic : m_icons)
            if (ic.iconId == iconId)
                return &ic;
        return nullptr;
    }

    // Returns true for an icon we know too little about to use (no callback
    // message): the caller then answers "failed".
    bool onTrayMessage(DWORD message, const NotifyIconData32 &n)
    {
        // An all-zero GUID names nothing: such an icon is its window's and
        // id's, or every app that sends one would share a single icon.
        GUID none{};
        const bool byGuid = (n.uFlags & NIF_GUID) && memcmp(&n.guidItem, &none, sizeof none) != 0;
        const QString key = byGuid ? guidString(n.guidItem) : QStringLiteral("%1:%2").arg(n.hWnd).arg(n.uID);
        Icon *ic = byKey(key);
        const HWND sender = HWND(ULONG_PTR(n.hWnd));
        DWORD senderPid = 0;
        if (n.hWnd)
            GetWindowThreadProcessId(sender, &senderPid);
        if (ic && byGuid && senderPid && senderPid != ic->pid) {
            // A GUID icon is its exe's (Explorer ties the GUID to the
            // path): the same app started again takes it over, with its
            // new window; another app does not get to change or remove it.
            const QString exe = WinShell::exePath(sender).toLower();
            if (!exe.isEmpty() && !ic->appId.isEmpty() && exe != ic->appId)
                return false;
            ic->hwnd = n.hWnd;
            ic->uid = n.uID;
            ic->pid = senderPid;
            ic->version = 0; // the new process says its version again
        } else if (ic && !byGuid && senderPid && ic->pid && senderPid != ic->pid) {
            // The window handle of an app that ended is now another
            // process's: the old icon is gone, the message is the new app's.
            forget(key);
            ic = nullptr;
        }
        // Some apps (Windows Security) answer TaskbarCreated with NIM_MODIFY
        // for an icon this host has never seen: that counts as NIM_ADD.
        const bool modifyAsAdd = message == NIM_MODIFY && !ic && (n.uFlags & NIF_ICON);
        if (modifyAsAdd)
            message = NIM_ADD;
        switch (message) {
        case NIM_ADD:
            if (!ic) {
                Icon fresh;
                fresh.key = key;
                fresh.hwnd = n.hWnd;
                fresh.uid = n.uID;
                GetWindowThreadProcessId(HWND(ULONG_PTR(n.hWnd)), &fresh.pid);
                const QString exe = WinShell::exePath(HWND(ULONG_PTR(n.hWnd)));
                fresh.appId = exe.toLower();
                fresh.appName = exe.isEmpty() ? QString() : WinShell::displayName(fresh.appId);
                // Stable for the consumer: the GUID, else the app and its id
                // (a second copy of the same app gets a number).
                const QString base = byGuid ? key : QStringLiteral("%1#%2").arg(fresh.appId).arg(n.uID);
                fresh.iconId = TrayLogic::uniqueId(base, [this](const QString &id) { return byId(id) != nullptr; });
                ic = &m_icons.insert(key, fresh).value();
                m_order.append(key);
            }
            apply(*ic, n);
            break;
        case NIM_MODIFY:
            if (ic)
                apply(*ic, n);
            break;
        case NIM_DELETE:
            if (ic)
                forget(key);
            break;
        case NIM_SETVERSION:
            // 0, 3 (NOTIFYICON_VERSION) or 4: Explorer refuses any other.
            if (ic && n.uVersion <= 4)
                ic->version = n.uVersion;
            break;
        default:
            return false;
        }
        m_publish.start();
        return modifyAsAdd && ic && ic->callbackMessage == 0;
    }

    void apply(Icon &ic, const NotifyIconData32 &n)
    {
        if (n.uFlags & NIF_MESSAGE)
            ic.callbackMessage = n.uCallbackMessage;
        // An app that sets the same picture again (many do, every second)
        // changes nothing: no new file, no new URL for the bars to load.
        if ((n.uFlags & NIF_ICON) && saveIcon(ic, HICON(ULONG_PTR(n.hIcon)))) {
            // Back and forth between two pictures: blinking for attention
            // (a meter's ever new pictures are not).
            TrayLogic::addChange(ic.iconChanges, QDateTime::currentMSecsSinceEpoch(), ic.iconHash);
            if (TrayLogic::isBlinking(ic.iconChanges))
                ic.blinking = true;
        }
        if (n.uFlags & NIF_TIP) {
            ic.tooltip = TrayLogic::normalisedTip(QString::fromWCharArray(n.szTip, int(wcsnlen(n.szTip, 128))));
            // Version 4 apps draw their own hover card unless they ask for
            // the standard tooltip (NIF_SHOWTIP), as with Explorer.
            ic.showTipFlag = n.uFlags & NIF_SHOWTIP;
        }
        if ((n.uFlags & NIF_STATE) && (n.dwStateMask & NIS_HIDDEN))
            ic.hidden = n.dwState & NIS_HIDDEN;
        // A balloon: the message goes on to Explorer whole; consumers
        // hear of it, a few at most from one icon at a time.
        if ((n.uFlags & NIF_INFO) && n.szInfo[0]
            && TrayLogic::balloonAllowed(ic.balloonTimes, QDateTime::currentMSecsSinceEpoch())) {
            const int kind = (n.dwInfoFlags & NIIF_ICON_MASK) == NIIF_INFO      ? 1
                             : (n.dwInfoFlags & NIIF_ICON_MASK) == NIIF_WARNING ? 2
                             : (n.dwInfoFlags & NIIF_ICON_MASK) == NIIF_ERROR   ? 3
                                                                                : 0;
            const QString title = QString::fromWCharArray(n.szInfoTitle, int(wcsnlen(n.szInfoTitle, 64)));
            const QString text = QString::fromWCharArray(n.szInfo, int(wcsnlen(n.szInfo, 256)));
            emit balloon(ic.iconId, title, text, kind);
        }
    }

    // A picture no larger than most x most (an app may hand over a huge
    // icon; a tray icon is 16 to 48 pixels).
    static QImage capped(const QImage &image, int most)
    {
        if (image.isNull() || (image.width() <= most && image.height() <= most))
            return image;
        return image.scaled(most, most, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    // The icon as a PNG in the cache; a changed icon is a new file (and URL).
    // Returns false when nothing changed (the same picture again).
    bool saveIcon(Icon &ic, HICON icon)
    {
        // QImage::fromHICON reads the icon's bitmaps and frees them; the
        // icon itself is the app's (never copied here, never destroyed).
        const QImage image =
            icon ? capped(QImage::fromHICON(icon), kIconMax).convertToFormat(QImage::Format_ARGB32) : QImage();
        QByteArray hash;
        if (!image.isNull())
            hash = QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char *>(image.constBits()),
                                                           image.sizeInBytes()),
                                            QCryptographicHash::Sha1)
                   + QByteArray::number(image.width());
        if (hash == ic.iconHash && (hash.isEmpty() || QFile::exists(ic.iconFile)))
            return false;
        QFile::remove(ic.iconFile);
        ic.iconFile.clear();
        ic.iconUrl.clear();
        ic.iconHash = hash;
        if (image.isNull())
            return true;
        // White (or grey) only, on transparent: made for a dark taskbar.
        bool any = false, coloured = false;
        for (int y = 0; y < image.height() && !coloured; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(row[x]) < 40)
                    continue;
                any = true;
                const int r = qRed(row[x]), g = qGreen(row[x]), b = qBlue(row[x]);
                if (qMax(r, qMax(g, b)) - qMin(r, qMin(g, b)) > 24 || qMin(r, qMin(g, b)) < 200) {
                    coloured = true;
                    break;
                }
            }
        }
        ic.monochrome = any && !coloured;
        ic.iconFile = QDir(m_cache).absoluteFilePath(
            QString::fromLatin1(QCryptographicHash::hash(ic.key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16)) +
            QStringLiteral("-%1.png").arg(++m_serial));
        if (image.save(ic.iconFile))
            ic.iconUrl = QUrl::fromLocalFile(ic.iconFile);
        return true;
    }

    // The icon goes from this provider's lists, with its files.
    void forget(const QString &key)
    {
        if (const Icon *ic = byKey(key))
            QFile::remove(ic->iconFile);
        m_icons.remove(key);
        m_order.removeAll(key);
        m_touched.remove(key);
    }

    void publish()
    {
        QVariantList list;
        for (const QString &key : std::as_const(m_order)) {
            const Icon &ic = m_icons.value(key);
            list.append(QVariantMap{{QStringLiteral("iconId"), ic.iconId},
                                    {QStringLiteral("appId"), ic.appId},
                                    {QStringLiteral("appName"), ic.appName},
                                    {QStringLiteral("tooltip"), ic.tooltip},
                                    // Not one of tray/1.x's documented keys: a consumer
                                    // that knows it shows the tooltip only when true.
                                    {QStringLiteral("showTip"), ic.version < 4 || ic.showTipFlag},
                                    {QStringLiteral("iconUrl"), ic.iconUrl},
                                    {QStringLiteral("monochrome"), ic.monochrome},
                                    {QStringLiteral("blinking"), ic.blinking},
                                    {QStringLiteral("hidden"), ic.hidden},
                                    {QStringLiteral("appIds"), ic.appIds.isEmpty() ? QStringList{ic.appId} : ic.appIds},
                                    // Windows has no "attention" apart from
                                    // blinking; badges come from the windows.
                                    {QStringLiteral("attention"), false}});
        }
        setIcons(list);
    }

    // Each icon's appIds: its own, then those of its process's visible
    // top-level windows (one pass over the windows for all icons; a
    // window's appId is read once). Returns true when any changed.
    struct AppIdPass
    {
        Tray *self = nullptr;
        QSet<DWORD> wanted;
        QHash<DWORD, QStringList> byPid;
        QSet<HWND> seen;
    };
    static BOOL CALLBACK appIdWindow(HWND h, LPARAM l)
    {
        auto *p = reinterpret_cast<AppIdPass *>(l);
        if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER))
            return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!p->wanted.contains(pid))
            return TRUE;
        p->seen.insert(h);
        const auto known = p->self->m_windowApps.constFind(h);
        const QString id = known != p->self->m_windowApps.cend() ? known.value() : appIdOf(h);
        p->self->m_windowApps.insert(h, id);
        QStringList &ids = p->byPid[pid];
        if (!id.isEmpty() && !ids.contains(id))
            ids.append(id);
        return TRUE;
    }
    bool readAppIds()
    {
        AppIdPass pass;
        pass.self = this;
        for (const Icon &ic : std::as_const(m_icons))
            if (ic.pid)
                pass.wanted.insert(ic.pid);
        if (pass.wanted.isEmpty())
            return false;
        EnumWindows(appIdWindow, reinterpret_cast<LPARAM>(&pass));
        // A window that went is read again if a new one takes its handle.
        for (auto it = m_windowApps.begin(); it != m_windowApps.end();) {
            if (pass.seen.contains(it.key()))
                ++it;
            else
                it = m_windowApps.erase(it);
        }
        bool changed = false;
        for (Icon &ic : m_icons) {
            QStringList ids{ic.appId};
            for (const QString &id : pass.byPid.value(ic.pid))
                if (!ids.contains(id))
                    ids.append(id);
            if (ids != ic.appIds) {
                ic.appIds = ids;
                changed = true;
            }
        }
        return changed;
    }

    void tick()
    {
        // Locked (or a UAC prompt): nobody sees the tray, so no topmost, no
        // clean-up and no walk over every window; it all catches up on the
        // first tick after unlocking.
        if (!WinShell::inputDesktopIsUsers())
            return;
        SetWindowPos(m_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        bool changed = false;
        QStringList gone;
        for (auto it = m_icons.begin(); it != m_icons.end(); ++it) {
            Icon &ic = it.value();
            // An app that ended without removing its icon - also when its
            // window's handle is already another process's.
            const HWND h = HWND(ULONG_PTR(ic.hwnd));
            DWORD pid = 0;
            if (!IsWindow(h) || (GetWindowThreadProcessId(h, &pid) && ic.pid && pid != ic.pid)) {
                gone.append(it.key());
                continue;
            }
            if (ic.blinking && !ic.iconChanges.isEmpty()
                && now - ic.iconChanges.last().at > TrayLogic::kBlinkWindowMs) {
                ic.blinking = false;
                changed = true;
            }
        }
        for (const QString &key : std::as_const(gone))
            forget(key);
        if (!gone.isEmpty())
            changed = true;
        // Which apps the icons belong to: a walk over every window, so every
        // 5 s, and at once (next tick) after an icon came or went.
        if ((++m_ticks % 5 == 0 || changed || m_icons.size() != m_appIdsFor) && readAppIds())
            changed = true;
        m_appIdsFor = m_icons.size();
        if (changed)
            m_publish.start();
    }

    // tray/1.0's "where the pointer is": exactly -1, -1 (the frozen
    // interface says so). Any other point is a real one, negative ones
    // included: a monitor left of or above the main one has them, and a
    // point there must not turn into the pointer's position.
    static bool atPointer(int x, int y) { return x == -1 && y == -1; }

    static POINT point(int x, int y)
    {
        POINT p{x, y};
        // Where the click was, in physical pixels as Explorer gives them:
        // this process is not DPI aware (a QCoreApplication), so
        // GetCursorPos would scale the point on a monitor with another
        // scale than the main one, and the app's menu would open off to
        // the side - on the second screen's tray, not the clicked icon.
        if (atPointer(x, y))
            GetPhysicalCursorPos(&p);
        return p;
    }
    void post(const Icon &ic, POINT p, UINT event)
    {
        const HWND target = HWND(ULONG_PTR(ic.hwnd));
        if (ic.version >= 4)
            PostMessageW(target, ic.callbackMessage, MAKEWPARAM(p.x, p.y), MAKELPARAM(event, ic.uid));
        else
            PostMessageW(target, ic.callbackMessage, ic.uid, event);
    }
    void click(const QString &iconId, int x, int y, UINT down, UINT up, UINT then)
    {
        Icon *ic = byId(iconId);
        if (!ic)
            return;
        // The core gave us the right to the foreground for this click: pass
        // it on, the app's menu or window must come to the front.
        AllowSetForegroundWindow(ic->pid);
        const POINT p = point(x, y);
        touched(*ic, p); // its flyout asks where the icon is: here
        post(*ic, p, down);
        post(*ic, p, up);
        // NIN_SELECT and WM_CONTEXTMENU come with version 3 already (version
        // 4 only changed how the message is packed, see post()).
        if (then && ic->version >= 3)
            post(*ic, p, then);
    }

    HWND m_window = nullptr;
    HWND m_explorer = nullptr;
    UINT m_taskbarCreated = 0;
    QHash<QString, Icon> m_icons;
    QStringList m_order;
    QString m_cache;
    int m_serial = 0;
    int m_ticks = 0;
    qsizetype m_appIdsFor = -1; // how many icons the last readAppIds() saw
    QTimer m_tick;
    QTimer m_publish;
    QHash<HWND, QString> m_windowApps; // appIdOf, read once per window
    // Where the user last touched each icon (by key), on whichever bar and
    // screen: the answer to "where is the icon" for a while after.
    struct Touch
    {
        POINT point{};
        QElapsedTimer at;
    };
    QHash<QString, Touch> m_touched;
    static constexpr qint64 kTouchedMs = 30000;
    static constexpr LONG kIconRectSize = 32; // physical pixels
    static constexpr int kIconMax = 64;             // pixels, the largest icon picture kept
};

LRESULT CALLBACK trayProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return g_tray ? g_tray->handle(h, m, w, l) : DefWindowProcW(h, m, w, l);
}

} // namespace

class TrayPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_tray = std::make_unique<Tray>();
        return host->enableRemoting<TrayV1_0SourceAPI>(m_tray.get())
               && host->enableRemoting<TrayV1_1SourceAPI>(m_tray.get());
    }

private:
    std::unique_ptr<Tray> m_tray;
};

#include "tray.moc"
