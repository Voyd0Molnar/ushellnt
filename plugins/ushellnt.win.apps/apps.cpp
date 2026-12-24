// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of apps/1.0 on Windows.
//
// - Pins are kept in pins.json in the state folder. On the first run they
//   are imported from the Windows taskbar's pinned shortcuts (User Pinned\
//   TaskBar); if there are none, File Explorer and Edge are pinned.
// - Windows' own "Pin to taskbar" and "Unpin from taskbar" (Start, File
//   Explorer) go on working while the shell hides Explorer's taskbar: that
//   folder is watched, and what was pinned or unpinned there since the
//   last look (explorer-pins.json) is pinned or unpinned here too. Store
//   apps pinned from Start leave no shortcut there, only an entry in
//   Explorer's own list (Taskband's Favorites in the registry): that list
//   is read and watched too (VM, 2026-12-20: Store, MIDDEN and safe mode
//   pinned from Start never showed up). Installed from the MSIX the
//   registry's change notice never came (the package sees its own view of
//   the key), so the list is also looked at again whenever the foreground
//   window changes - Start or Explorer's menu has just closed after a pin -
//   and resolved only when its bytes changed: no polling.
// - A pin whose app is gone is not shown, but kept (pinlist.h). Looked at
//   when the pins change and, every few seconds at most, when another window
//   comes to the front: an app was uninstalled or installed in one.
// - pin() also takes a shortcut's or a program's path (a .lnk or .exe
//   dropped on the dock) and pins the app it starts, or a Start entry
//   dragged from Start (an AUMID or a known-folder path).
// - Installed apps: everything in shell:AppsFolder (what Start lists), read
//   only while a consumer is interested.
// - appIds come from WinShell, the same code windows/1 uses.

#include <ushellnt/provider.h>

#include "rep_apps_1_0_source.h"
#include "hermetic.h"
#include "pinlist.h"
#include "shellstate.h"
#include "winshell.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRemoteObjectHostBase>
#include <QSaveFile>
#include <QSet>
#include <QStandardItemModel>
#include <QTimer>
#include <QWinEventNotifier>

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace {

enum Role { AppIdRole = Qt::UserRole + 1, NameRole, IconUrlRole };

QString pinsFile()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("pins.json"));
}

QString explorerPinsFile()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("explorer-pins.json"));
}

QString taskbarPinsDir()
{
    return QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) +
           QStringLiteral("/Microsoft/Internet Explorer/Quick Launch/User Pinned/TaskBar");
}

QStringList readList(const QString &path, bool *found = nullptr)
{
    QStringList out;
    QFile file(path);
    if (found)
        *found = file.open(QIODevice::ReadOnly);
    else
        file.open(QIODevice::ReadOnly);
    if (file.isOpen())
        for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array())
            if (!v.toString().isEmpty())
                out.append(v.toString());
    return out;
}

void writeList(const QString &path, const QStringList &list)
{
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonArray::fromStringList(list)).toJson());
        file.commit();
    }
}

// What a dropped file, a Start entry or a caller's appId stands for.
QString appIdOf(const QString &appIdOrPath)
{
    return WinShell::appIdOfEntry(appIdOrPath);
}

const wchar_t kTaskband[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband";

// Explorer's list of its pins (Taskband's Favorites). In a hermetic run a
// file stands in for it (USHELLNT_TASKBAND_FILE or <state>/hermetic/
// taskband.bin), never the machine's registry.
QString taskbandFile()
{
    return Hermetic::file("USHELLNT_TASKBAND_FILE", QStringLiteral("taskband.bin"));
}

QByteArray taskbandFavorites()
{
    if (const QString file = taskbandFile(); !file.isEmpty()) {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kTaskband, L"Favorites", RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS
        || size == 0)
        return {};
    QByteArray data(qsizetype(size), Qt::Uninitialized);
    if (RegGetValueW(HKEY_CURRENT_USER, kTaskband, L"Favorites", RRF_RT_REG_BINARY, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return {};
    data.resize(qsizetype(size));
    return data;
}

// The apps Explorer's taskbar has pinned now (its shortcuts' folder).
QStringList explorerPins(bool log = false)
{
    // Explorer's own list first (its order, Store apps too), then any
    // shortcut in the folder it does not name (older Windows).
    QStringList ids = WinShell::appIdsOfTaskband(taskbandFavorites());
    if (log)
        qInfo("taskbar pins listed by Explorer: %s", qPrintable(ids.join(QLatin1String(", "))));
    const QDir dir(taskbarPinsDir());
    // Qt takes a .lnk for a symlink, and one without a target file ("File
    // Explorer") for a broken one, which only QDir::System lists.
    for (const QString &lnk : dir.entryList({QStringLiteral("*.lnk")}, QDir::Files | QDir::System, QDir::Name)) {
        const QString id = WinShell::appIdOfShortcut(dir.absoluteFilePath(lnk));
        if (log)
            qInfo("taskbar pin %s -> %s", qPrintable(lnk), id.isEmpty() ? "(skipped)" : qPrintable(id));
        if (!id.isEmpty() && !ids.contains(id))
            ids.append(id);
    }
    return ids;
}

QStringList importTaskbarPins()
{
    QStringList ids = explorerPins(true);
    if (ids.isEmpty()) {
        wchar_t windows[MAX_PATH];
        GetWindowsDirectoryW(windows, MAX_PATH);
        ids << (QString::fromWCharArray(windows) + QStringLiteral("\\explorer.exe")).toLower()
            << QStringLiteral("MSEdge");
    }
    return ids;
}

class Apps : public AppsV1_0SimpleSource
{
public:
    Apps()
    {
        for (QStandardItemModel *m : {&m_pinned, &m_installed})
            m->setItemRoleNames({{AppIdRole, "appId"}, {NameRole, "name"}, {IconUrlRole, "iconUrl"}});
        setPinned(&m_pinned);
        setInstalled(&m_installed);
        loadPins();
        // Windows' own pin and unpin, while its taskbar is hidden.
        m_settle.setSingleShot(true);
        m_settle.setInterval(500); // Explorer writes the shortcut, then its icon
        connect(&m_settle, &QTimer::timeout, this, [this] { followExplorer(); });
        const QString dir = taskbarPinsDir();
        if (QDir(dir).exists())
            m_watch.addPath(dir);
        connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, [this] { m_settle.start(); });
        // Explorer's list of its pins: the registry key, or the file that
        // stands in for it in a hermetic run.
        if (const QString file = taskbandFile(); !file.isEmpty()) {
            m_watch.addPath(QFileInfo(file).absolutePath());
        } else if (RegOpenKeyExW(HKEY_CURRENT_USER, kTaskband, 0, KEY_NOTIFY, &m_band) == ERROR_SUCCESS) {
            m_bandChanged = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (m_bandChanged && watchBand()) {
                m_bandNotifier.setHandle(m_bandChanged);
                connect(&m_bandNotifier, &QWinEventNotifier::activated, this, [this] {
                    watchBand(); // one notification per RegNotifyChangeKeyValue
                    m_settle.start();
                });
                m_bandNotifier.setEnabled(true);
            }
            // The foreground window changed: Start or a menu closed.
            s_instance = this;
            m_lastBand = taskbandFavorites();
            m_foreground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &Apps::foregroundChanged,
                                           0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        }
    }

    ~Apps() override
    {
        if (m_foreground)
            UnhookWinEvent(m_foreground);
        if (s_instance == this)
            s_instance = nullptr;
        m_bandNotifier.setEnabled(false);
        if (m_band)
            RegCloseKey(m_band);
        if (m_bandChanged)
            CloseHandle(m_bandChanged);
    }

    void pin(QString appId, int index) override
    {
        appId = appIdOf(appId);
        if (appId.isEmpty())
            return;
        m_pins = PinList::withPin(m_pins, m_shown, appId, index);
        // Shown while this shell runs even if Windows does not know the app
        // (a running program with an id of its own): never a pin that
        // seems to do nothing.
        m_pinnedNow.insert(appId);
        savePins();
        showPins();
    }

    void unpin(QString appId) override
    {
        appId = appIdOf(appId);
        if (m_pins.removeAll(appId) > 0) {
            savePins();
            showPins();
        }
    }

    void setInterest(QString consumerId, QStringList groups) override
    {
        if (groups.contains(QStringLiteral("installed")))
            m_installedWanted.insert(consumerId);
        else
            m_installedWanted.remove(consumerId);
        if (!m_installedWanted.isEmpty() && m_installed.rowCount() == 0)
            QTimer::singleShot(0, this, [this] { listInstalled(); });
    }

private:
    void loadPins()
    {
        bool found = false;
        m_pins = readList(pinsFile(), &found);
        if (!found) {
            m_pins = importTaskbarPins();
            savePins();
        }
        bool seen = false;
        readList(explorerPinsFile(), &seen);
        if (!seen) // the first look: what is there now is already accounted for
            writeList(explorerPinsFile(), explorerPins());
        showPins();
        followExplorer(); // pinned or unpinned in Windows while the shell was not running
    }

    // Pins Explorer gained since the last look are pinned here (at the end),
    // pins it lost are unpinned; the shell's own pins are never written there.
    void followExplorer()
    {
        if (taskbandFile().isEmpty())
            m_lastBand = taskbandFavorites();
        const QStringList before = readList(explorerPinsFile());
        const QStringList now = explorerPins();
        if (now == before)
            return;
        bool changed = false;
        for (const QString &id : now)
            if (!before.contains(id) && !m_pins.contains(id)) {
                qInfo("pinned in Windows: %s", qPrintable(id));
                m_pins.append(id);
                changed = true;
            }
        for (const QString &id : before)
            if (!now.contains(id) && m_pins.removeAll(id) > 0) {
                qInfo("unpinned in Windows: %s", qPrintable(id));
                changed = true;
            }
        writeList(explorerPinsFile(), now);
        if (changed) {
            savePins();
            showPins();
        }
    }

    void savePins() const
    {
        writeList(pinsFile(), m_pins);
    }

    QStandardItem *itemFor(const QString &appId, const QString &name = QString())
    {
        auto *item = new QStandardItem;
        item->setData(appId, AppIdRole);
        item->setData(name.isEmpty() ? WinShell::displayName(appId) : name, NameRole);
        item->setData(WinShell::iconFor(appId), IconUrlRole);
        return item;
    }

    QStringList pinsThere()
    {
        m_looked.start();
        return PinList::shown(m_pins, [this](const QString &id) { return m_pinnedNow.contains(id) || WinShell::isThere(id); });
    }

    void showPins()
    {
        m_shown = pinsThere();
        for (const QString &id : std::as_const(m_pins))
            if (!m_shown.contains(id))
                qInfo("pinned, but not installed now: %s", qPrintable(id));
        m_pinned.setRowCount(0);
        for (const QString &id : std::as_const(m_shown))
            m_pinned.appendRow(itemFor(id));
    }

    // An app may have gone or come back since the last look.
    void lookAgain()
    {
        if (m_looked.isValid() && m_looked.elapsed() < 5000)
            return;
        if (pinsThere() != m_shown)
            showPins();
    }

    void listInstalled()
    {
        IShellItem *folder = nullptr;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))))
            return;
        IEnumShellItems *items = nullptr;
        QList<QPair<QString, QString>> apps; // name, appId
        if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items))) && items) {
            IShellItem *item = nullptr;
            while (items->Next(1, &item, nullptr) == S_OK) {
                wchar_t *name = nullptr, *parsing = nullptr;
                item->GetDisplayName(SIGDN_NORMALDISPLAY, &name);
                item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &parsing);
                if (name && parsing) {
                    // A path (desktop apps) or an AUMID; paths as appIds are lowercase.
                    QString id = QString::fromWCharArray(parsing);
                    if (id.contains(QLatin1Char('\\')))
                        id = id.toLower();
                    apps.append({QString::fromWCharArray(name), id});
                }
                CoTaskMemFree(name);
                CoTaskMemFree(parsing);
                item->Release();
            }
            items->Release();
        }
        folder->Release();
        std::sort(apps.begin(), apps.end(), [](const auto &a, const auto &b) {
            return QString::localeAwareCompare(a.first, b.first) < 0;
        });
        m_installed.setRowCount(0);
        for (const auto &app : std::as_const(apps))
            m_installed.appendRow(itemFor(app.second, app.first));
    }

    QStandardItemModel m_pinned;
    QStandardItemModel m_installed;
    QStringList m_pins;        // the user's, as in pins.json
    QStringList m_shown;       // those in m_pinned: the app is there
    QSet<QString> m_pinnedNow; // pinned while this shell runs
    QElapsedTimer m_looked;
    QSet<QString> m_installedWanted;
    static void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
    {
        if (!s_instance)
            return;
        // Explorer writes the list as the menu closes: look a moment later.
        QTimer::singleShot(400, s_instance, [] {
            if (!s_instance)
                return;
            s_instance->lookAgain();
            const QByteArray band = taskbandFavorites();
            if (band != s_instance->m_lastBand) {
                s_instance->m_lastBand = band;
                s_instance->m_settle.start();
            }
        });
    }

    bool watchBand()
    {
        return RegNotifyChangeKeyValue(m_band, FALSE, REG_NOTIFY_CHANGE_LAST_SET, m_bandChanged, TRUE) == ERROR_SUCCESS;
    }

    QFileSystemWatcher m_watch;
    QTimer m_settle;
    HKEY m_band = nullptr;
    HANDLE m_bandChanged = nullptr;
    QWinEventNotifier m_bandNotifier;
    HWINEVENTHOOK m_foreground = nullptr;
    QByteArray m_lastBand; // Explorer's list as last seen
    static inline Apps *s_instance = nullptr;
};

} // namespace

class AppsPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_apps = new Apps;
        return host->enableRemoting<AppsV1_0SourceAPI>(m_apps);
    }

private:
    Apps *m_apps = nullptr;
};

#include "apps.moc"
