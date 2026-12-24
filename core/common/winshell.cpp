// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "winshell.h"

#include "droppaths.h"
#include "hermetic.h"

#include "shellstate.h"
#include "winhandles.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QtEndian>

#include <appmodel.h>
#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <vector>

namespace WinShell {

namespace {

// The shell's bitmaps are 32-bit premultiplied BGRA; QImage::fromHBITMAP
// lost the alpha channel (black backgrounds), so read the bits directly.
QImage imageFromBitmap(HBITMAP bitmap)
{
    BITMAP bm{};
    if (!GetObjectW(bitmap, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0)
        return QImage();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bm.bmWidth;
    bi.bmiHeader.biHeight = -bm.bmHeight; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    QImage image(bm.bmWidth, bm.bmHeight, QImage::Format_ARGB32_Premultiplied);
    const Win::ScreenDc dc;
    const int lines = dc ? GetDIBits(dc.get(), bitmap, 0, UINT(bm.bmHeight), image.bits(), &bi, DIB_RGB_COLORS) : 0;
    if (lines != bm.bmHeight)
        return QImage();
    // An icon without any alpha is opaque, not invisible.
    bool anyAlpha = false;
    for (int y = 0; y < image.height() && !anyAlpha; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width() && !anyAlpha; ++x)
            anyAlpha = qAlpha(row[x]) != 0;
    }
    return anyAlpha ? image : image.convertToFormat(QImage::Format_RGB32);
}

} // namespace

QString exePath(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return QString();
    wchar_t path[MAX_PATH * 2];
    DWORD size = MAX_PATH * 2;
    QString result;
    if (QueryFullProcessImageNameW(p, 0, path, &size))
        result = QString::fromWCharArray(path, int(size));
    CloseHandle(p);
    return result;
}

QString processAumid(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return QString();
    wchar_t id[APPLICATION_USER_MODEL_ID_MAX_LENGTH];
    UINT32 length = APPLICATION_USER_MODEL_ID_MAX_LENGTH;
    QString result;
    if (GetApplicationUserModelId(p, &length, id) == ERROR_SUCCESS)
        result = QString::fromWCharArray(id);
    CloseHandle(p);
    return result;
}

QString windowAumid(HWND h)
{
    Win::Com<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(store.out()))) || !store)
        return QString();
    Win::PropVariant pv;
    QString id;
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, pv.out())) && pv.get().vt == VT_LPWSTR && pv.get().pwszVal)
        id = QString::fromWCharArray(pv.get().pwszVal);
    return id;
}

// The shell item behind an appId: the Store/registered app, or the exe.
IShellItem *shellItemFor(const QString &appId)
{
    const QString parsing = QFileInfo(appId).isAbsolute() ? QDir::toNativeSeparators(appId)
                                                         : QStringLiteral("shell:AppsFolder\\") + appId;
    IShellItem *item = nullptr;
    SHCreateItemFromParsingName(reinterpret_cast<const wchar_t *>(parsing.utf16()), nullptr,
                                IID_PPV_ARGS(&item));
    return item;
}

bool isThere(const QString &appId)
{
    if (!QFileInfo(appId).isAbsolute())
        return bool(Win::Com<IShellItem>(shellItemFor(appId)));
    const QString path = QDir::toNativeSeparators(appId);
    if (path.size() < 3 || path.at(1) != QLatin1Char(':'))
        return true; // \\server\share
    const UINT drive = GetDriveTypeW(reinterpret_cast<const wchar_t *>(path.left(3).utf16()));
    if (drive == DRIVE_REMOTE || drive == DRIVE_NO_ROOT_DIR || drive == DRIVE_UNKNOWN)
        return true;
    if (GetFileAttributesW(reinterpret_cast<const wchar_t *>(path.utf16())) != INVALID_FILE_ATTRIBUTES)
        return true;
    // Only "not there" is gone, not "no access" (Store apps' folders).
    const DWORD error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

QString displayName(const QString &appId)
{
    QString name;
    if (IShellItem *item = shellItemFor(appId)) {
        wchar_t *text = nullptr;
        // An exe: its description ("Windows Explorer", "Microsoft Edge"),
        // as Task Manager shows it, rather than the file name.
        IShellItem2 *item2 = nullptr;
        if (QFileInfo(appId).isAbsolute() && SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&item2))) && item2) {
            if (SUCCEEDED(item2->GetString(PKEY_FileDescription, &text)) && text) {
                name = QString::fromWCharArray(text).trimmed();
                CoTaskMemFree(text);
                text = nullptr;
            }
            item2->Release();
        }
        if (name.isEmpty() && SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text)) && text) {
            name = QString::fromWCharArray(text);
            CoTaskMemFree(text);
        }
        item->Release();
    }
    if (name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
        name.chop(4);
    return name.isEmpty() ? QFileInfo(appId).completeBaseName() : name;
}

// Saves the app's icon as <cache>/<hash>.png once; returns its file URL.
QUrl iconFor(const QString &appId)
{
    const QString dir = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("icon-cache"));
    QDir().mkpath(dir);
    const QString file = QDir(dir).absoluteFilePath(
        QString::fromLatin1(QCryptographicHash::hash(appId.toUtf8(), QCryptographicHash::Sha1).toHex()) +
        QStringLiteral("-%1-v2.png").arg(kIconSize)); // v2: alpha kept
    if (QFileInfo::exists(file))
        return QUrl::fromLocalFile(file);
    const Win::Com<IShellItem> item(shellItemFor(appId));
    if (!item)
        return QUrl();
    Win::Com<IShellItemImageFactory> factory;
    HBITMAP made = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(factory.out()))) && factory)
        factory->GetImage(SIZE{kIconSize, kIconSize}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &made);
    const Win::GdiObject bitmap(made); // DeleteObject on every way out
    if (!bitmap)
        return QUrl();
    const QImage image = imageFromBitmap(made);
    if (image.isNull() || !image.save(file))
        return QUrl();
    return QUrl::fromLocalFile(file);
}

// Tests (USHELLNT_LAUNCH_FAKE, or any hermetic run): what would start goes
// to the launch log (USHELLNT_LAUNCH_LOG, or one in the state folder) - no
// app, no UAC prompt.
static bool recordedInstead(const QString &what)
{
    if (!Hermetic::set("USHELLNT_LAUNCH_FAKE"))
        return false;
    QFile log(Hermetic::file("USHELLNT_LAUNCH_LOG", QStringLiteral("launch.log")));
    if (!log.fileName().isEmpty() && log.open(QIODevice::Append))
        log.write(what.toUtf8() + '\n');
    return true;
}

void launch(const QString &appId)
{
    if (recordedInstead(QStringLiteral("launch ") + appId))
        return;
    const QString target = QFileInfo(appId).isAbsolute() ? QDir::toNativeSeparators(appId)
                                                         : QStringLiteral("shell:AppsFolder\\") + appId;
    ShellExecuteW(nullptr, L"open", reinterpret_cast<const wchar_t *>(target.utf16()), nullptr, nullptr,
                  SW_SHOWNORMAL);
}

bool isPackagedAppId(const QString &appId)
{
    return !appId.isEmpty() && !QFileInfo(appId).isAbsolute() && appId.contains(QLatin1Char('!'));
}

bool launchElevated(const QString &appId, QString *error, QString *reason)
{
    const auto fail = [error, reason](const QString &code, const QString &why) {
        if (error)
            *error = why;
        if (reason)
            *reason = code;
        return false;
    };
    if (appId.isEmpty())
        return fail(QStringLiteral("noApp"), QStringLiteral("no app"));
    if (isPackagedAppId(appId))
        return fail(QStringLiteral("packaged"), QStringLiteral("a packaged app cannot run as administrator"));
    if (recordedInstead(QStringLiteral("launch elevated ") + appId))
        return true;
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof(info);
    // No error box of the shell's own (a "No" to UAC is not an error to
    // show); the UAC prompt itself still appears.
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.nShow = SW_SHOWNORMAL;
    const QString native = QDir::toNativeSeparators(appId);
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (QFileInfo(appId).isAbsolute()) {
        info.lpFile = reinterpret_cast<const wchar_t *>(native.utf16());
    } else {
        // A desktop app known by its AUMID (a Start menu shortcut): its
        // shell item in AppsFolder, invoked with the "runas" verb as the
        // Start menu does.
        IShellItem *item = shellItemFor(appId);
        if (!item)
            return fail(QStringLiteral("noApp"), QStringLiteral("no such app"));
        const HRESULT hr = SHGetIDListFromObject(item, &pidl);
        item->Release();
        if (FAILED(hr) || !pidl)
            return fail(QStringLiteral("noApp"), QStringLiteral("no such app"));
        info.fMask |= SEE_MASK_IDLIST | SEE_MASK_INVOKEIDLIST;
        info.lpIDList = pidl;
    }
    const BOOL ok = ShellExecuteExW(&info);
    const DWORD code = ok ? 0 : GetLastError();
    if (pidl)
        CoTaskMemFree(pidl);
    if (ok)
        return true;
    if (code == ERROR_CANCELLED)
        return fail(QStringLiteral("cancelled"), QStringLiteral("the user said no"));
    return fail(QStringLiteral("failed"), QStringLiteral("Windows error %1").arg(code));
}

bool isDroppablePath(const QString &path)
{
    // The shape in core/common/droppaths.h (tested everywhere), then that
    // it is there.
    const QString native = QDir::toNativeSeparators(path);
    return DropPaths::hasDroppableShape(native) && QFileInfo::exists(native);
}

namespace {

QString shellItemString(IShellItem *item, REFPROPERTYKEY key)
{
    QString value;
    IShellItem2 *item2 = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&item2))) && item2) {
        wchar_t *text = nullptr;
        if (SUCCEEDED(item2->GetString(key, &text)) && text) {
            value = QString::fromWCharArray(text);
            CoTaskMemFree(text);
        }
        item2->Release();
    }
    return value;
}

} // namespace

bool launchWithFiles(const QString &appId, const QStringList &paths, QString *reason, QString *detail)
{
    const auto fail = [reason, detail](const QString &code, const QString &why) {
        if (reason)
            *reason = code;
        if (detail)
            *detail = why;
        return false;
    };
    if (appId.isEmpty())
        return fail(QStringLiteral("unsupported"), QStringLiteral("no app"));
    if (paths.isEmpty())
        return fail(QStringLiteral("paths"), QStringLiteral("no paths"));
    if (paths.size() > 100)
        return fail(QStringLiteral("tooMany"), QStringLiteral("%1 paths (1 to 100)").arg(paths.size()));
    for (const QString &p : paths) {
        if (!isDroppablePath(p))
            return fail(QStringLiteral("paths"), QStringLiteral("refused: %1").arg(p));
    }
    if (recordedInstead(QStringLiteral("launch ") + appId + QStringLiteral(" with ") + paths.join(QLatin1Char('|'))))
        return true;

    if (isPackagedAppId(appId)) {
        // A Store app: its own file activation, or nothing (no fallback to
        // the files' default apps - the user dropped them on this one).
        std::vector<PIDLIST_ABSOLUTE> pidls;
        bool parsed = true;
        for (const QString &p : paths) {
            PIDLIST_ABSOLUTE pidl = nullptr;
            const QString native = QDir::toNativeSeparators(p);
            if (FAILED(SHParseDisplayName(reinterpret_cast<const wchar_t *>(native.utf16()), nullptr, &pidl, 0,
                                          nullptr))
                || !pidl) {
                parsed = false;
                break;
            }
            pidls.push_back(pidl);
        }
        std::vector<PCIDLIST_ABSOLUTE> list(pidls.begin(), pidls.end());
        IShellItemArray *items = nullptr;
        IApplicationActivationManager *manager = nullptr;
        HRESULT hr = E_FAIL;
        if (parsed && SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(list.size()), list.data(), &items))
            && SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                          IID_PPV_ARGS(&manager)))) {
            DWORD pid = 0;
            hr = manager->ActivateForFile(reinterpret_cast<const wchar_t *>(appId.utf16()), items, L"open", &pid);
        }
        if (manager)
            manager->Release();
        if (items)
            items->Release();
        for (PIDLIST_ABSOLUTE pidl : pidls)
            CoTaskMemFree(pidl);
        if (!parsed)
            return fail(QStringLiteral("paths"), QStringLiteral("a path the shell cannot parse"));
        if (FAILED(hr)) // most often: no file type association in its manifest
            return fail(QStringLiteral("unsupported"),
                        QStringLiteral("file activation refused (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0')));
        return true;
    }

    // A desktop app: its program, and its shortcut's own arguments first
    // when it is known by an AUMID (a Start menu shortcut).
    QString program;
    QString arguments;
    if (QFileInfo(appId).isAbsolute()) {
        program = QDir::toNativeSeparators(appId);
        if (!DropPaths::isProgram(program) || !QFileInfo::exists(program))
            return fail(QStringLiteral("unsupported"), QStringLiteral("not a program: %1").arg(appId));
    } else {
        IShellItem *item = shellItemFor(appId);
        if (!item)
            return fail(QStringLiteral("unsupported"), QStringLiteral("no such app"));
        program = shellItemString(item, PKEY_Link_TargetParsingPath);
        arguments = shellItemString(item, PKEY_Link_Arguments).trimmed();
        item->Release();
        if (!DropPaths::isProgram(program) || !QFileInfo::exists(program))
            return fail(QStringLiteral("unsupported"), QStringLiteral("no program behind %1").arg(appId));
    }
    for (const QString &p : paths)
        arguments += (arguments.isEmpty() ? QString() : QStringLiteral(" ")) + DropPaths::quotedArgument(QDir::toNativeSeparators(p));
    if (arguments.size() > 32000)
        return fail(QStringLiteral("tooMany"), QStringLiteral("too long for a command line"));

    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = reinterpret_cast<const wchar_t *>(program.utf16());
    info.lpParameters = reinterpret_cast<const wchar_t *>(arguments.utf16());
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info))
        return fail(QStringLiteral("failed"), QStringLiteral("Windows error %1").arg(GetLastError()));
    return true;
}

QString appIdOfShortcut(const QString &lnkPath)
{
    const QString native = QDir::toNativeSeparators(lnkPath);
    QString id;
    IShellLinkW *link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
        return id;
    IPersistFile *file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
        if (SUCCEEDED(file->Load(reinterpret_cast<const wchar_t *>(native.utf16()), STGM_READ))) {
            // The shortcut's own AUMID (Edge, Store apps, File Explorer).
            // Read from the link's property store: IShellItem2 on the .lnk
            // file does not return it for every shortcut.
            IPropertyStore *store = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store))) && store) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    id = QString::fromWCharArray(pv.pwszVal);
                PropVariantClear(&pv);
                store->Release();
            }
            wchar_t target[MAX_PATH * 2];
            if (id.isEmpty() && link->GetPath(target, MAX_PATH * 2, nullptr, 0) == S_OK && target[0])
                id = QString::fromWCharArray(target).toLower();
        }
        file->Release();
    }
    link->Release();
    // File Explorer's windows have no AUMID of their own: they belong to
    // explorer.exe, so its pin must use the same appId.
    if (id.compare(QLatin1String("Microsoft.Windows.Explorer"), Qt::CaseInsensitive) == 0) {
        wchar_t windows[MAX_PATH];
        if (GetWindowsDirectoryW(windows, MAX_PATH))
            id = (QString::fromWCharArray(windows) + QStringLiteral("\\explorer.exe")).toLower();
    }
    return id;
}

QList<QByteArray> taskbandItems(const QByteArray &favorites)
{
    // Each pin: a byte (0), its size (a little-endian DWORD), its item ID
    // list; 0xFF after the last one.
    QList<QByteArray> out;
    qsizetype pos = 0;
    while (pos + 5 <= favorites.size() && quint8(favorites.at(pos)) != 0xFF) {
        const quint32 size = qFromLittleEndian<quint32>(favorites.constData() + pos + 1);
        pos += 5;
        if (size > quint32(favorites.size() - pos))
            break; // cut short: nothing after it can be trusted
        const QByteArray item = favorites.mid(pos, size);
        pos += size;
        // Whole: SHITEMIDs (a WORD size each, at least 3 bytes) ending in a 0.
        qsizetype at = 0;
        bool whole = false;
        while (at + 2 <= item.size()) {
            const quint16 cb = qFromLittleEndian<quint16>(item.constData() + at);
            if (cb == 0) {
                whole = at > 0;
                break;
            }
            if (cb < 3)
                break;
            at += cb;
        }
        if (whole)
            out.append(item.left(at + 2));
    }
    return out;
}

QString appIdOfEntry(const QString &entry)
{
    const bool path = entry.contains(QLatin1Char('\\')) || entry.contains(QLatin1Char('/'));
    if (path && entry.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
        return appIdOfShortcut(entry);
    if (path)
        return QDir::toNativeSeparators(entry).toLower();
    return entry;
}

QStringList appIdsOfTaskband(const QByteArray &favorites)
{
    QStringList ids;
    for (const QByteArray &list : taskbandItems(favorites)) {
        auto *pidl = static_cast<PIDLIST_ABSOLUTE>(CoTaskMemAlloc(SIZE_T(list.size())));
        if (!pidl)
            continue;
        memcpy(pidl, list.constData(), size_t(list.size()));
        IShellItem *item = nullptr;
        const HRESULT made = SHCreateItemFromIDList(pidl, IID_PPV_ARGS(&item));
        CoTaskMemFree(pidl);
        if (FAILED(made) || !item)
            continue;
        QString id;
        wchar_t *name = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
            // A shortcut (or a program) on disk.
            const QString path = QString::fromWCharArray(name);
            if (path.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive)
                || path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
                id = appIdOfEntry(path);
        } else if (SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &name)) && name) {
            // An app in shell:AppsFolder: its parsing name, as listed there.
            id = appIdOfEntry(QString::fromWCharArray(name));
        }
        CoTaskMemFree(name);
        item->Release();
        if (!id.isEmpty() && !ids.contains(id))
            ids.append(id);
    }
    return ids;
}

bool inputDesktopIsUsers()
{
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desk)
        return false;
    CloseDesktop(desk);
    return true;
}

} // namespace WinShell
