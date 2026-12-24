// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Windows virtual desktops, by what is documented and stable only:
//  - the list, the current one and the names from Explorer's registry key
//    HKCU\…\Explorer\VirtualDesktops (VirtualDesktopIDs: 16 bytes per
//    desktop; CurrentVirtualDesktop - on Windows 10 under
//    SessionInfo\<session>\VirtualDesktops; Desktops\{id}\Name), watched
//    with RegNotifyChangeKeyValue;
//  - the windows on each from IVirtualDesktopManager::GetWindowDesktopId;
//  - switching and a new desktop with the keys Windows gives every user
//    (Ctrl+Win+Left/Right, Ctrl+Win+D), as the internal COM interfaces
//    change their ids with every Windows build.
// IVirtualDesktopManager moves only our own windows, so there is no
// moveActiveWindow; there is no rename either (no API for it).

#include "backend.h"

#include <ushellnt/pace.h>

#include <QTimer>
#include <QUuid>
#include <QWinEventNotifier>

#include <cstring>

#include <windows.h>
#include <shobjidl.h>

namespace {

const wchar_t *const Key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";

QByteArray readBinary(HKEY root, const QString &path, const wchar_t *value)
{
    DWORD size = 0;
    if (RegGetValueW(root, reinterpret_cast<const wchar_t *>(path.utf16()), value, RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return {};
    QByteArray data(int(size), '\0');
    if (RegGetValueW(root, reinterpret_cast<const wchar_t *>(path.utf16()), value, RRF_RT_REG_BINARY, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return {};
    data.resize(int(size));
    return data;
}

QString readString(const QString &path, const wchar_t *value)
{
    wchar_t buffer[260];
    DWORD size = sizeof buffer;
    if (RegGetValueW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t *>(path.utf16()), value, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS)
        return {};
    return QString::fromWCharArray(buffer);
}

QUuid uuidAt(const QByteArray &data, int offset)
{
    GUID g;
    std::memcpy(&g, data.constData() + offset, sizeof g);
    return QUuid(g);
}

void pressCombo(WORD key)
{
    INPUT in[6] = {};
    const WORD keys[3] = {VK_CONTROL, VK_LWIN, key};
    for (int i = 0; i < 3; ++i) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wVk = keys[i];
        if (keys[i] == VK_LEFT || keys[i] == VK_RIGHT)
            in[i].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        in[5 - i] = in[i];
        in[5 - i].ki.dwFlags |= KEYEVENTF_KEYUP;
    }
    SendInput(6, in, sizeof(INPUT));
}

class WinDesktops : public Backend
{
public:
    explicit WinDesktops(QObject *parent) : Backend(parent)
    {
        CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&m_manager));
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        m_sessionKey = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\%1\\VirtualDesktops").arg(session);
        if (RegOpenKeyExW(HKEY_CURRENT_USER, Key, 0, KEY_NOTIFY | KEY_READ, &m_key) == ERROR_SUCCESS) {
            m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            m_notifier = new QWinEventNotifier(m_event, this);
            connect(m_notifier, &QWinEventNotifier::activated, this, [this] {
                watch();
                read();
            });
            watch();
        }
        // The windows per desktop, and Windows 10's current desktop under
        // another key.
        // The registry's change event still reads at once; the timer only
        // for what it misses, and not while locked; half as often on
        // battery (docs/power.md).
        UShellNT::pace(m_timer, 1500, [this] {
            if (sessionShown())
                read();
        });
        m_timer.start();
        m_steps.setInterval(120);
        connect(&m_steps, &QTimer::timeout, this, &WinDesktops::stepOnce);
        read();
    }
    ~WinDesktops() override
    {
        if (m_manager)
            m_manager->Release();
        if (m_key)
            RegCloseKey(m_key);
        if (m_event)
            CloseHandle(m_event);
    }
    QString name() const override { return QStringLiteral("windows"); }
    QStringList features() const override { return {QStringLiteral("create")}; }

    void switchTo(const QString &id) override
    {
        int from = -1, to = -1;
        const QVariantList list = rows();
        for (int i = 0; i < list.size(); ++i) {
            const QVariantMap r = list[i].toMap();
            if (r.value(QStringLiteral("shown")).toBool())
                from = i;
            if (r.value(QStringLiteral("id")).toString() == id)
                to = i;
        }
        if (from < 0 || to < 0 || from == to)
            return;
        m_pending = to - from;
        m_steps.start();
        stepOnce();
    }
    void create() override { pressCombo('D'); }

private:
    // One desktop further: Explorer slides, so the presses are spaced.
    void stepOnce()
    {
        if (m_pending == 0) {
            m_steps.stop();
            return;
        }
        pressCombo(m_pending > 0 ? VK_RIGHT : VK_LEFT);
        m_pending += m_pending > 0 ? -1 : 1;
    }

    void watch()
    {
        RegNotifyChangeKeyValue(m_key, TRUE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, m_event, TRUE);
    }

    void read()
    {
        const QString key = QString::fromWCharArray(Key);
        const QByteArray ids = readBinary(HKEY_CURRENT_USER, key, L"VirtualDesktopIDs");
        QByteArray current = readBinary(HKEY_CURRENT_USER, key, L"CurrentVirtualDesktop");
        if (current.size() < 16)
            current = readBinary(HKEY_CURRENT_USER, m_sessionKey, L"CurrentVirtualDesktop");
        QList<QUuid> desktops;
        for (int at = 0; at + 16 <= ids.size(); at += 16)
            desktops << uuidAt(ids, at);
        const QUuid shown = current.size() >= 16 ? uuidAt(current, 0) : QUuid();
        if (desktops.isEmpty())
            desktops << shown; // only ever one desktop: Explorer has not written the list

        QHash<QUuid, int> windows;
        if (m_manager) {
            struct Walk
            {
                IVirtualDesktopManager *manager;
                QHash<QUuid, int> *windows;
            } walk{m_manager, &windows};
            EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
                auto *w = reinterpret_cast<Walk *>(param);
                if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) || GetWindowTextLengthW(hwnd) == 0
                    || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
                    return TRUE;
                GUID g;
                if (SUCCEEDED(w->manager->GetWindowDesktopId(hwnd, &g)) && g != GUID_NULL)
                    ++(*w->windows)[QUuid(g)];
                return TRUE;
            }, reinterpret_cast<LPARAM>(&walk));
        }

        QVariantList rows;
        for (int i = 0; i < desktops.size(); ++i) {
            const QUuid &d = desktops[i];
            const QString id = d.toString(QUuid::WithoutBraces);
            const QString name = readString(key + QStringLiteral("\\Desktops\\") + d.toString(QUuid::WithBraces).toUpper(), L"Name");
            rows << workspaceRow(id, name, i + 1, QString(), d == shown, d == shown, m_manager ? windows.value(d) : -1);
        }
        setRows(rows);
    }

    IVirtualDesktopManager *m_manager = nullptr;
    HKEY m_key = nullptr;
    HANDLE m_event = nullptr;
    QWinEventNotifier *m_notifier = nullptr;
    QString m_sessionKey;
    QTimer m_timer, m_steps;
    int m_pending = 0;
};

} // namespace

Backend *makeWinDesktops(QObject *parent)
{
    return new WinDesktops(parent);
}
