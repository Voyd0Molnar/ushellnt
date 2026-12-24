// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of recent/1.0, 1.1 and 1.2: the files an app opened lately,
// (1.1) its own tasks and categories, and (1.2) the files pinned in its
// jump list and each file's type icon, for its button's menu.
//
// Windows, two sources merged:
//  - the app's own list, IApplicationDocumentLists for its AUMID (what
//    SHAddToRecentDocs and the common file dialogs record for it);
//  - the shell's Recent folder (%APPDATA%\Microsoft\Windows\Recent), each
//    shortcut's target given to the app that opens its type by default
//    (AssocQueryString: its exe, or its AUMID), folders to File Explorer.
//    Apps without an AUMID of their own get their list only from here:
//    the jump list of an implicit AppID is a hashed file of Explorer's.
//
// Linux: recently-used.xbel (freedesktop's Desktop Bookmark spec, written by
// GTK, KDE and Electron apps) in $XDG_DATA_HOME, each bookmark's
// applications matched to the app's desktop file (by its ID, its Exec
// program or its name). Local files that still exist only.
//
// Tasks (1.1):
//  - Windows: the app's CustomDestinations file in the Recent folder -
//    named by a CRC-64 (polynomial 0x92C64265D32139A4, reflected, from all
//    ones) of its AppID in capitals as UTF-16, found by comparing with the
//    files there (Edge, "MSEdge": ccba5a5986c77e43). Apps known by their
//    exe have an AppID Windows derives itself: theirs is the file whose
//    tasks start that exe. The file: version, category count, then each
//    category - type 0 (a name, entries), 1 (a known one: frequent or
//    recent, nothing to read), 2 (the tasks, entries) - and 0xBABFFBAB
//    after each. An entry is a class ID and the object's IPersistStream
//    data: Windows reads the shell link, its title (PKEY_Title, "@..."
//    resolved) and icon; separators are left out.
//  - Linux: the desktop file's actions ([Desktop Action ...]).
//
// Pinned (1.2, Windows): the app's AutomaticDestinations file - its AppID's
// CRC-64 like CustomDestinations; for an app known by its exe, the AppID
// Windows derives from the exe's path with its known folder written as the
// folder's GUID ("{1AC14E77-...}\notepad.exe"), every likely spelling
// tried - and the pinned entries of its DestList stream (destlist.h), read
// only. Linux has none.
// Icons (1.2): the file type's icon, never the file's own (fileicons.h):
// a PNG per extension on Windows, an icon theme name elsewhere.
//
// Read again when the source changes (a file watcher, settled for 500 ms)
// and when a consumer asks for more apps. USHELLNT_RECENT_OPENED names a
// file that open() appends "<appId>\t<path>" to instead of opening, and
// runTask() "task\t<appId>\t<id>" (tests).

#include <ushellnt/provider.h>

#include "rep_recent_1_0_source.h"
#include "rep_recent_1_1_source.h"
#include "rep_recent_1_2_source.h"

#include "destlist.h"
#include "hermetic.h"
#include "fileicons.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QProcess>
#include <QRemoteObjectHostBase>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QXmlStreamReader>

#ifdef Q_OS_WIN
#  include "shellstate.h"
#  include <QCryptographicHash>
#  include <QImage>
#  include <windows.h>
#  include <objbase.h>
#  include <propkey.h>
#  include <propsys.h>
#  include <shellapi.h>
#  include <shlobj.h>
#  include <shlwapi.h>
#  include <shobjidl.h>
#endif

namespace {

constexpr int kPerApp = 10;
constexpr int kApps = 64;

struct File
{
    QString path, name;
    qint64 time = 0;
};

[[maybe_unused]] constexpr int kPinned = 10; // pinned files per app (Windows)

// One of an app's own entries (1.1), and how to run it.
struct Task
{
    QString id, title, description, category;
    QUrl icon;
    QString target;    // the program it starts, lowercase (Windows: to find an exe's file)
    QString arguments, directory;
    QByteArray idList; // Windows: the link's item (PIDL)
    QString exec;      // Linux: the action's Exec
    QVariantMap toMap() const
    {
        return {{QStringLiteral("id"), id}, {QStringLiteral("title"), title},
                {QStringLiteral("description"), description}, {QStringLiteral("iconUrl"), icon},
                {QStringLiteral("category"), category}};
    }
};

QString shownName(const QString &path)
{
    const QFileInfo info(path);
    return info.fileName().isEmpty() ? QDir::toNativeSeparators(path) : info.fileName();
}

// Newest first, each path once, at most kPerApp.
QList<File> tidy(QList<File> files, bool keepOrder)
{
    if (!keepOrder)
        std::stable_sort(files.begin(), files.end(), [](const File &a, const File &b) { return a.time > b.time; });
    QList<File> out;
    QSet<QString> seen;
    for (const File &f : std::as_const(files)) {
#ifdef Q_OS_WIN
        const QString key = f.path.toLower();
#else
        const QString key = f.path;
#endif
        if (seen.contains(key))
            continue;
        seen.insert(key);
        out.append(f);
        if (out.size() == kPerApp)
            break;
    }
    return out;
}

#ifdef Q_OS_WIN

QString fromWide(const wchar_t *s)
{
    return s ? QString::fromWCharArray(s) : QString();
}

bool isAumid(const QString &appId)
{
    return !QFileInfo(appId).isAbsolute();
}

QString explorerExe()
{
    wchar_t dir[MAX_PATH];
    const UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    return (QString::fromWCharArray(dir, int(n)) + QStringLiteral("\\explorer.exe")).toLower();
}

// The app that opens a file of this extension by default: its exe in
// lowercase and its AUMID, if it has one.
struct Handler
{
    QString exe, aumid;
};

Handler handlerFor(const QString &extension)
{
    Handler h;
    const std::wstring ext = extension.toStdWString();
    wchar_t buffer[MAX_PATH * 2];
    DWORD size = MAX_PATH * 2;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NOTRUNCATE, ASSOCSTR_EXECUTABLE, ext.c_str(), L"open", buffer, &size)))
        h.exe = fromWide(buffer).toLower();
    size = MAX_PATH * 2;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NOTRUNCATE, ASSOCSTR_APPID, ext.c_str(), nullptr, buffer, &size)))
        h.aumid = fromWide(buffer);
    return h;
}

// The app's own list (IApplicationDocumentLists), in its order.
QList<File> documentList(const QString &aumid)
{
    QList<File> files;
    IApplicationDocumentLists *lists = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ApplicationDocumentLists, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&lists))))
        return files;
    IObjectArray *array = nullptr;
    if (SUCCEEDED(lists->SetAppID(reinterpret_cast<const wchar_t *>(aumid.utf16())))
        && SUCCEEDED(lists->GetList(ADLT_RECENT, kPerApp, IID_PPV_ARGS(&array))) && array) {
        UINT count = 0;
        array->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IShellItem *item = nullptr;
            if (FAILED(array->GetAt(i, IID_PPV_ARGS(&item))) || !item)
                continue;
            wchar_t *path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                const QString p = fromWide(path);
                files.append({p, shownName(p), 0});
                CoTaskMemFree(path);
            }
            item->Release();
        }
        array->Release();
    }
    lists->Release();
    return files;
}

// The shell's Recent folder, newest first: each shortcut's target and the
// app that opens it.
struct Link
{
    QString target, handlerExe, handlerAumid;
    qint64 time = 0;
};

class RecentFolder
{
public:
    QString dir() const
    {
        wchar_t *path = nullptr;
        QString d;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &path)) && path)
            d = QDir::fromNativeSeparators(fromWide(path));
        CoTaskMemFree(path);
        return d;
    }

    QList<Link> read()
    {
        QList<Link> links;
        const QString d = dir();
        if (d.isEmpty())
            return links;
        const QFileInfoList entries = QDir(d).entryInfoList({QStringLiteral("*.lnk")}, QDir::Files, QDir::Time);
        QHash<QString, Resolved> keep;
        for (const QFileInfo &lnk : entries.mid(0, 200)) {
            const qint64 time = lnk.lastModified().toMSecsSinceEpoch();
            Resolved r = m_resolved.value(lnk.filePath());
            if (r.time != time) {
                r = {targetOf(lnk.filePath()), time};
            }
            keep.insert(lnk.filePath(), r);
            if (r.target.isEmpty())
                continue;
            const QFileInfo target(r.target);
            Handler h;
            if (target.isDir()) {
                h.exe = explorerExe();
            } else {
                const QString ext = QLatin1Char('.') + target.suffix().toLower();
                if (ext.size() < 2)
                    continue;
                auto it = m_handlers.find(ext);
                if (it == m_handlers.end())
                    it = m_handlers.insert(ext, handlerFor(ext));
                h = it.value();
            }
            links.append({r.target, h.exe, h.aumid, time});
        }
        m_resolved = keep;
        return links;
    }

    // A file's handler can change (the user picks another default app).
    void forgetHandlers() { m_handlers.clear(); }

private:
    struct Resolved
    {
        QString target;
        qint64 time = -1;
    };

    static QString targetOf(const QString &lnkPath)
    {
        QString target;
        IShellLinkW *link = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
            return target;
        IPersistFile *file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
            const QString native = QDir::toNativeSeparators(lnkPath);
            if (SUCCEEDED(file->Load(reinterpret_cast<const wchar_t *>(native.utf16()), STGM_READ))) {
                wchar_t path[MAX_PATH * 2];
                // The raw path, never "resolved": that searches the disk
                // for a moved file and can take seconds.
                if (link->GetPath(path, MAX_PATH * 2, nullptr, SLGP_RAWPATH) == S_OK && path[0])
                    target = fromWide(path);
            }
            file->Release();
        }
        link->Release();
        return target;
    }

    QHash<QString, Resolved> m_resolved;
    QHash<QString, Handler> m_handlers;
};

// The name Windows gives an AppID's jump list files.
QString appIdHash(const QString &appId)
{
    static quint64 table[256] = {};
    if (!table[1])
        for (quint64 i = 0; i < 256; ++i) {
            quint64 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (c >> 1) ^ 0x92C64265D32139A4ULL : c >> 1;
            table[i] = c;
        }
    quint64 crc = ~0ULL;
    const QString upper = appId.toUpper();
    const QByteArray bytes(reinterpret_cast<const char *>(upper.utf16()), upper.size() * 2);
    for (char b : bytes)
        crc = table[(crc ^ quint8(b)) & 0xFF] ^ (crc >> 8);
    return QString::number(crc, 16).rightJustified(16, QLatin1Char('0'));
}

QString customDestinationsDir()
{
    wchar_t *path = nullptr;
    QString d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &path)) && path)
        d = QDir::fromNativeSeparators(fromWide(path)) + QStringLiteral("/CustomDestinations");
    CoTaskMemFree(path);
    return d;
}

QString automaticDestinationsDir()
{
    wchar_t *path = nullptr;
    QString d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &path)) && path)
        d = QDir::fromNativeSeparators(fromWide(path)) + QStringLiteral("/AutomaticDestinations");
    CoTaskMemFree(path);
    return d;
}

// The AppIDs Windows may have given an app: its AUMID, or for an exe the
// path with its known folder as that folder's GUID (how Windows derives an
// implicit AppID), and the plain path last.
QStringList appIdCandidates(const QString &appId)
{
    if (isAumid(appId))
        return {appId};
    const QString exe = QDir::toNativeSeparators(appId);
    QStringList out;
    static const KNOWNFOLDERID folders[] = {
        FOLDERID_System,           FOLDERID_SystemX86,         FOLDERID_ProgramFilesX64,
        FOLDERID_ProgramFilesX86,  FOLDERID_ProgramFilesCommonX64, FOLDERID_ProgramFilesCommonX86,
        FOLDERID_Windows,          FOLDERID_UserProgramFiles,  FOLDERID_LocalAppData,
        FOLDERID_RoamingAppData,   FOLDERID_Profile,
    };
    for (const KNOWNFOLDERID &id : folders) {
        wchar_t *path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path)) && path) {
            const QString dir = fromWide(path);
            if (!dir.isEmpty() && exe.startsWith(dir + QLatin1Char('\\'), Qt::CaseInsensitive)) {
                wchar_t guid[64];
                if (StringFromGUID2(id, guid, 64) > 0)
                    out << fromWide(guid) + exe.mid(dir.size());
            }
        }
        CoTaskMemFree(path);
    }
    out << exe;
    out.removeDuplicates();
    return out;
}

QString iconCache()
{
    const QString d = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("jumplist-icons"));
    QDir().mkpath(d);
    return d;
}

// A PNG of an icon resource ("file,index"), made once.
QUrl iconPng(const QString &file, int index)
{
    if (file.isEmpty())
        return QUrl();
    const QString key = QString::fromLatin1(
        QCryptographicHash::hash((file.toLower() + QLatin1Char(',') + QString::number(index)).toUtf8(), QCryptographicHash::Sha1)
            .toHex().left(16));
    const QString png = QDir(iconCache()).absoluteFilePath(key + QStringLiteral(".png"));
    if (QFileInfo::exists(png))
        return QUrl::fromLocalFile(png);
    HICON icon = nullptr;
    if (FAILED(SHDefExtractIconW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(file).utf16()), index, 0,
                                 &icon, nullptr, 32)) || !icon)
        return QUrl();
    const QImage image = QImage::fromHICON(icon);
    DestroyIcon(icon);
    return !image.isNull() && image.save(png) ? QUrl::fromLocalFile(png) : QUrl();
}

QString propertyString(IPropertyStore *store, const PROPERTYKEY &key)
{
    QString s;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(store->GetValue(key, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
        s = fromWide(pv.pwszVal);
    PropVariantClear(&pv);
    return s;
}

// "@{package...}" and "@file.dll,-123": the text they name.
QString resolved(const QString &text)
{
    if (!text.startsWith(QLatin1Char('@')))
        return text;
    wchar_t out[512];
    if (SUCCEEDED(SHLoadIndirectString(reinterpret_cast<const wchar_t *>(text.utf16()), out, 512, nullptr)))
        return fromWide(out);
    return QString();
}

// One entry: the object Windows saved, read back by Windows. False when
// the file is not what we expect (we stop there).
bool readEntry(IStream *stream, const QString &category, int number, QList<Task> *out)
{
    CLSID clsid;
    ULONG got = 0;
    if (FAILED(stream->Read(&clsid, sizeof clsid, &got)) || got != sizeof clsid)
        return false;
    IPersistStream *persist = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&persist))) || !persist)
        return false;
    bool ok = SUCCEEDED(persist->Load(stream));
    IShellLinkW *link = nullptr;
    if (ok && SUCCEEDED(persist->QueryInterface(IID_PPV_ARGS(&link))) && link) {
        Task t;
        t.category = category;
        t.id = QString::number(number);
        bool separator = false;
        IPropertyStore *store = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store))) && store) {
            t.title = resolved(propertyString(store, PKEY_Title));
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_IsDestListSeparator, &pv)) && pv.vt == VT_BOOL)
                separator = pv.boolVal != VARIANT_FALSE;
            PropVariantClear(&pv);
            store->Release();
        }
        wchar_t buffer[MAX_PATH * 2];
        if (SUCCEEDED(link->GetPath(buffer, MAX_PATH * 2, nullptr, SLGP_RAWPATH)) && buffer[0])
            t.target = fromWide(buffer).toLower();
        if (SUCCEEDED(link->GetArguments(buffer, MAX_PATH * 2)))
            t.arguments = fromWide(buffer);
        if (SUCCEEDED(link->GetWorkingDirectory(buffer, MAX_PATH * 2)))
            t.directory = fromWide(buffer);
        if (SUCCEEDED(link->GetDescription(buffer, MAX_PATH * 2)))
            t.description = resolved(fromWide(buffer));
        int iconIndex = 0;
        QString iconFile;
        if (SUCCEEDED(link->GetIconLocation(buffer, MAX_PATH * 2, &iconIndex)) && buffer[0]) {
            wchar_t expanded[MAX_PATH * 2];
            ExpandEnvironmentStringsW(buffer, expanded, MAX_PATH * 2);
            iconFile = fromWide(expanded);
        }
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(link->GetIDList(&pidl)) && pidl) {
            t.idList = QByteArray(reinterpret_cast<const char *>(pidl), int(ILGetSize(pidl)));
            CoTaskMemFree(pidl);
        }
        if (t.title.isEmpty())
            t.title = t.description.isEmpty() ? QFileInfo(t.target).completeBaseName() : t.description;
        t.icon = iconPng(iconFile.isEmpty() ? t.target : iconFile, iconFile.isEmpty() ? 0 : iconIndex);
        if (!separator && !t.title.isEmpty())
            out->append(t);
        link->Release();
    }
    persist->Release();
    return ok;
}

// The categories of a CustomDestinations file, tasks last as Windows shows them.
QList<Task> readCustomDestinations(const QString &file)
{
    QList<Task> custom, tasks;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 4 * 1024 * 1024)
        return {};
    const QByteArray data = f.readAll();
    IStream *stream = SHCreateMemStream(reinterpret_cast<const BYTE *>(data.constData()), UINT(data.size()));
    if (!stream)
        return {};
    auto read32 = [stream](quint32 *v) {
        ULONG got = 0;
        return SUCCEEDED(stream->Read(v, 4, &got)) && got == 4;
    };
    quint32 version = 0, categories = 0, unknown = 0;
    int number = 0;
    if (read32(&version) && read32(&categories) && read32(&unknown) && version == 2 && categories < 64) {
        for (quint32 c = 0; c < categories; ++c) {
            quint32 type = 0, count = 0, footer = 0;
            if (!read32(&type))
                break;
            QString name;
            bool ok = true;
            if (type == 0) {
                quint16 length = 0;
                ULONG got = 0;
                if (FAILED(stream->Read(&length, 2, &got)) || got != 2 || length > 512)
                    break;
                QList<char16_t> chars(length);
                if (FAILED(stream->Read(chars.data(), length * 2, &got)) || got != ULONG(length * 2))
                    break;
                name = resolved(QString(reinterpret_cast<const QChar *>(chars.constData()), length));
                ok = read32(&count) && count < 256;
                for (quint32 i = 0; ok && i < count; ++i)
                    ok = readEntry(stream, name.isEmpty() ? QStringLiteral("…") : name, number++, &custom);
            } else if (type == 1) {
                quint32 known = 0; // frequent or recent: ours come from the files list
                ok = read32(&known);
            } else if (type == 2) {
                ok = read32(&count) && count < 256;
                for (quint32 i = 0; ok && i < count; ++i)
                    ok = readEntry(stream, QString(), number++, &tasks);
            } else {
                ok = false;
            }
            if (!ok || !read32(&footer) || footer != 0xBABFFBAB)
                break;
        }
    }
    stream->Release();
    return custom + tasks;
}

void runTask(const Task &t)
{
    const std::wstring args = t.arguments.toStdWString(), dir = t.directory.toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_FLAG_NO_UI;
    info.lpVerb = nullptr;
    info.nShow = SW_SHOWNORMAL;
    info.lpParameters = args.empty() ? nullptr : args.c_str();
    info.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    std::wstring file;
    if (!t.idList.isEmpty()) {
        info.fMask |= SEE_MASK_IDLIST;
        info.lpIDList = const_cast<char *>(t.idList.constData());
    } else {
        file = t.target.toStdWString();
        info.lpFile = file.c_str();
    }
    ShellExecuteExW(&info);
}

bool exists(const QString &path)
{
    // A network path that is gone can take seconds to answer: kept.
    return path.startsWith(QLatin1String("\\\\")) || QFileInfo::exists(path);
}

bool isFolder(const QString &path)
{
    // A share is not asked (it can take seconds): a file, unless it ends in "\".
    if (path.startsWith(QLatin1String("\\\\")))
        return path.endsWith(QLatin1Char('\\'));
    return QFileInfo(path).isDir();
}

// The type icon of a row (1.2).
void addIcon(QVariantMap *row, const QString &path)
{
    const QUrl url = FileIcons::iconUrl(path, isFolder(path),
                                        QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("file-icons")));
    if (!url.isEmpty())
        row->insert(QStringLiteral("iconUrl"), url);
}

void openWith(const QString &appId, const QString &path)
{
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    if (isAumid(appId)) {
        // A Store app opens it through activation; others with an AUMID
        // (Chrome, Edge ...) fail there and get the file's default app.
        IApplicationActivationManager *manager = nullptr;
        IShellItem *item = nullptr;
        IShellItemArray *items = nullptr;
        bool done = false;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                       IID_PPV_ARGS(&manager)))
            && SUCCEEDED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item)))
            && SUCCEEDED(SHCreateShellItemArrayFromShellItem(item, IID_PPV_ARGS(&items)))) {
            DWORD pid = 0;
            done = SUCCEEDED(manager->ActivateForFile(reinterpret_cast<const wchar_t *>(appId.utf16()), items,
                                                      L"open", &pid));
        }
        if (items)
            items->Release();
        if (item)
            item->Release();
        if (manager)
            manager->Release();
        if (!done)
            ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    const QFileInfo info(path);
    const QString handler = info.isDir() ? explorerExe() : handlerFor(QLatin1Char('.') + info.suffix().toLower()).exe;
    if (handler == QDir::toNativeSeparators(appId).toLower()) {
        ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    QProcess::startDetached(QDir::toNativeSeparators(appId), {QDir::toNativeSeparators(path)});
}

#else // Linux and other freedesktop systems

QStringList dataDirs()
{
    QString home = qEnvironmentVariable("XDG_DATA_HOME");
    if (home.isEmpty())
        home = QDir::homePath() + QStringLiteral("/.local/share");
    QStringList dirs{home};
    dirs += qEnvironmentVariable("XDG_DATA_DIRS", QStringLiteral("/usr/local/share:/usr/share"))
                .split(QLatin1Char(':'), Qt::SkipEmptyParts);
    return dirs;
}

QString xbelPath()
{
    return dataDirs().constFirst() + QStringLiteral("/recently-used.xbel");
}

// A desktop entry's Exec split into words (quotes and backslashes as the
// spec has them).
QStringList words(const QString &exec)
{
    QStringList out;
    QString word;
    bool any = false;
    QChar quote;
    for (qsizetype i = 0; i < exec.size(); ++i) {
        const QChar c = exec.at(i);
        if (!quote.isNull()) {
            if (c == quote) {
                quote = QChar();
            } else if (c == QLatin1Char('\\') && quote == QLatin1Char('"') && i + 1 < exec.size()) {
                word += exec.at(++i);
            } else {
                word += c;
            }
        } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            quote = c;
            any = true;
        } else if (c.isSpace()) {
            if (any || !word.isEmpty())
                out << word;
            word.clear();
            any = false;
        } else if (c == QLatin1Char('\\') && i + 1 < exec.size()) {
            word += exec.at(++i);
        } else {
            word += c;
        }
    }
    if (any || !word.isEmpty())
        out << word;
    return out;
}

// The program an Exec line runs, by its file name: "env FOO=1 kate %U" -> "kate".
QString programOf(const QString &exec)
{
    QStringList w = words(exec);
    while (!w.isEmpty()
           && (w.first() == QLatin1String("env") || w.first().contains(QLatin1Char('='))))
        w.removeFirst();
    return w.isEmpty() ? QString() : QFileInfo(w.first()).fileName().toLower();
}

struct Desktop
{
    QString exec;
    QSet<QString> names; // what an xbel application name may be for this app
    bool found = false;
    QList<Task> actions; // [Desktop Action ...], in the order of Actions=
};

Desktop desktopEntry(const QString &appId)
{
    Desktop d;
    QString id = appId;
    if (!id.endsWith(QLatin1String(".desktop")))
        id += QLatin1String(".desktop");
    QString base = id.chopped(8).toLower();
    d.names << base << base.section(QLatin1Char('.'), -1);
    for (const QString &dir : dataDirs()) {
        QFile f(dir + QStringLiteral("/applications/") + id);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        bool inEntry = false;
        QString name, action;
        QStringList order;
        QHash<QString, Task> actions;
        while (!f.atEnd()) {
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            if (line.startsWith(QLatin1Char('['))) {
                inEntry = line == QLatin1String("[Desktop Entry]");
                action = line.startsWith(QLatin1String("[Desktop Action ")) ? line.mid(16).chopped(1) : QString();
                continue;
            }
            if (!action.isEmpty()) {
                Task &t = actions[action];
                t.id = action;
                if (line.startsWith(QLatin1String("Name=")) && t.title.isEmpty())
                    t.title = line.mid(5);
                else if (line.startsWith(QLatin1String("Exec=")) && t.exec.isEmpty())
                    t.exec = line.mid(5);
                else if (line.startsWith(QLatin1String("Icon=")) && QFileInfo(line.mid(5)).isAbsolute())
                    t.icon = QUrl::fromLocalFile(line.mid(5));
                continue;
            }
            if (!inEntry)
                continue;
            if (line.startsWith(QLatin1String("Exec=")) && d.exec.isEmpty())
                d.exec = line.mid(5);
            else if (line.startsWith(QLatin1String("Name=")) && name.isEmpty())
                name = line.mid(5);
            else if (line.startsWith(QLatin1String("Actions=")))
                order = line.mid(8).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        }
        for (const QString &a : std::as_const(order)) {
            const Task t = actions.value(a);
            if (!t.title.isEmpty() && !t.exec.isEmpty())
                d.actions.append(t);
        }
        d.found = true;
        if (!name.isEmpty())
            d.names << name.toLower();
        if (!programOf(d.exec).isEmpty())
            d.names << programOf(d.exec);
        break;
    }
    return d;
}

qint64 parseTime(const QString &s)
{
    QDateTime t = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!t.isValid()) {
        // GTK writes microseconds ("…T10:00:00.123456Z").
        static const QRegularExpression fraction(QStringLiteral("\\.(\\d{3})\\d+"));
        QString cut = s;
        cut.replace(fraction, QStringLiteral(".\\1"));
        t = QDateTime::fromString(cut, Qt::ISODateWithMs);
    }
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}

struct Use
{
    QString app;     // the application's name, lowercase
    QString program; // its Exec program, lowercase
    qint64 time = 0;
};

struct Bookmark
{
    QString path;
    qint64 time = 0;
    QList<Use> uses;
};

QList<Bookmark> readXbel(const QString &file)
{
    QList<Bookmark> out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    QXmlStreamReader xml(&f);
    Bookmark current;
    bool inBookmark = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("bookmark")
            && xml.namespaceUri().isEmpty()) {
            current = {};
            inBookmark = true;
            const QUrl url(xml.attributes().value(QLatin1String("href")).toString());
            if (url.isLocalFile())
                current.path = url.toLocalFile();
            current.time = parseTime(xml.attributes().value(QLatin1String("modified")).toString());
        } else if (xml.isStartElement() && inBookmark && xml.name() == QLatin1String("application")) {
            const auto a = xml.attributes();
            Use use;
            use.app = a.value(QLatin1String("name")).toString().toLower();
            use.program = programOf(a.value(QLatin1String("exec")).toString());
            use.time = parseTime(a.value(QLatin1String("modified")).toString());
            if (!use.time)
                use.time = current.time;
            current.uses.append(use);
        } else if (xml.isEndElement() && xml.name() == QLatin1String("bookmark") && xml.namespaceUri().isEmpty()) {
            inBookmark = false;
            if (!current.path.isEmpty() && !current.uses.isEmpty())
                out.append(current);
        }
    }
    return out;
}

bool exists(const QString &path)
{
    return QFileInfo::exists(path);
}

// The type icon of a row (1.2): a theme name.
void addIcon(QVariantMap *row, const QString &path)
{
    const QString name = FileIcons::iconName(path, QFileInfo(path).isDir());
    if (!name.isEmpty())
        row->insert(QStringLiteral("iconName"), name);
}

// An action's Exec, without the field codes (no file is given).
void runTask(const Task &t)
{
    QStringList args;
    for (const QString &word : words(t.exec))
        if (!(word.size() == 2 && word.startsWith(QLatin1Char('%'))))
            args << QString(word).replace(QLatin1String("%%"), QLatin1String("%"));
    if (!args.isEmpty()) {
        const QString program = args.takeFirst();
        QProcess::startDetached(program, args);
    }
}

void openWith(const QString &appId, const QString &path)
{
    const Desktop d = desktopEntry(appId);
    QStringList w = words(d.exec);
    if (!d.found || w.isEmpty()) {
        QProcess::startDetached(QStringLiteral("xdg-open"), {path});
        return;
    }
    QStringList args;
    bool placed = false;
    for (const QString &word : std::as_const(w)) {
        if (word == QLatin1String("%f") || word == QLatin1String("%F")) {
            args << path;
            placed = true;
        } else if (word == QLatin1String("%u") || word == QLatin1String("%U")) {
            args << QUrl::fromLocalFile(path).toString();
            placed = true;
        } else if (word.size() == 2 && word.startsWith(QLatin1Char('%'))) {
            continue; // %i %c %k and the deprecated ones
        } else {
            QString a = word;
            args << a.replace(QLatin1String("%%"), QLatin1String("%"));
        }
    }
    if (!placed)
        args << path;
    const QString program = args.takeFirst();
    QProcess::startDetached(program, args);
}

#endif

class Recent : public RecentV1_2SimpleSource
{
public:
    Recent()
    {
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_source = m_folder.dir();
#else
        m_source = xbelPath();
#endif
        m_settle.setSingleShot(true);
        m_settle.setInterval(500);
        QObject::connect(&m_settle, &QTimer::timeout, this, [this] { refresh(); });
        QObject::connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { changed(); });
        QObject::connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { changed(); });
        rewatch();
    }

    void watch(QStringList appIds) override
    {
        bool added = false;
        for (const QString &id : std::as_const(appIds)) {
            if (id.isEmpty())
                continue;
            if (!m_apps.removeOne(id))
                added = true;
            m_apps.append(id);
        }
        while (m_apps.size() > kApps)
            m_apps.removeFirst();
        if (added)
            refresh();
    }

    void open(QString appId, QString path) override
    {
        const QString log = qEnvironmentVariable("USHELLNT_RECENT_OPENED");
        if (!log.isEmpty()) {
            QFile f(log);
            if (f.open(QIODevice::Append))
                f.write((appId + QLatin1Char('\t') + path + QLatin1Char('\n')).toUtf8());
            return;
        }
        if (Hermetic::on())
            return; // a hermetic test run (core/common/hermetic.h): nothing is opened
        openWith(appId, path);
    }

    void runTask(QString appId, QString id) override
    {
        const QString log = qEnvironmentVariable("USHELLNT_RECENT_OPENED");
        if (!log.isEmpty()) {
            QFile f(log);
            if (f.open(QIODevice::Append))
                f.write((QStringLiteral("task\t") + appId + QLatin1Char('\t') + id + QLatin1Char('\n')).toUtf8());
            return;
        }
        if (Hermetic::on())
            return;
        for (const Task &t : m_tasks.value(appId))
            if (t.id == id)
                return ::runTask(t);
    }

private:
    void changed()
    {
        rewatch(); // a file replaced by rename is no longer watched
        m_settle.start();
    }

    void rewatch()
    {
        QStringList want;
#ifdef Q_OS_WIN
        if (!m_source.isEmpty())
            want << m_source;
        if (QFileInfo::exists(customDestinationsDir()))
            want << customDestinationsDir();
        if (QFileInfo::exists(automaticDestinationsDir()))
            want << automaticDestinationsDir();
#else
        // The folder (GTK replaces the file) and the file (KDE rewrites it).
        const QFileInfo info(m_source);
        if (info.dir().exists())
            want << info.absolutePath();
        if (info.exists())
            want << m_source;
#endif
        const QStringList now = m_watcher.files() + m_watcher.directories();
        for (const QString &p : std::as_const(want))
            if (!now.contains(p))
                m_watcher.addPath(p);
    }

    void refresh()
    {
        QVariantMap map;
        if (!m_apps.isEmpty()) {
            const QHash<QString, QList<File>> lists = read();
            for (auto it = lists.cbegin(); it != lists.cend(); ++it) {
                const QVariantList rows = toRows(it.value());
                if (!rows.isEmpty())
                    map.insert(it.key(), rows);
            }
        }
        if (map != files())
            setFiles(map);

        // 1.2: the pinned files.
        QVariantMap pinnedMap;
        if (!m_apps.isEmpty()) {
            const QHash<QString, QList<File>> lists = readPinned();
            for (auto it = lists.cbegin(); it != lists.cend(); ++it) {
                const QVariantList rows = toRows(it.value());
                if (!rows.isEmpty())
                    pinnedMap.insert(it.key(), rows);
            }
        }
        if (pinnedMap != pinned())
            setPinned(pinnedMap);

        // 1.1: the apps' own entries.
        m_tasks = m_apps.isEmpty() ? QHash<QString, QList<Task>>() : readTasks();
        QVariantMap taskMap;
        for (auto it = m_tasks.cbegin(); it != m_tasks.cend(); ++it) {
            QVariantList rows;
            for (const Task &t : it.value())
                rows.append(t.toMap());
            if (!rows.isEmpty())
                taskMap.insert(it.key(), rows);
        }
        if (taskMap != tasks())
            setTasks(taskMap);
    }

    static QVariantList toRows(const QList<File> &files)
    {
        QVariantList rows;
        for (const File &f : files) {
            QVariantMap row{{QStringLiteral("path"), f.path},
                            {QStringLiteral("name"), f.name},
                            {QStringLiteral("time"), f.time}};
            addIcon(&row, f.path);
            rows.append(row);
        }
        return rows;
    }

    // The files pinned in each watched app's jump list (Windows), in the
    // order they were pinned; each AutomaticDestinations file is read
    // again only when it changed.
    QHash<QString, QList<File>> readPinned()
    {
        QHash<QString, QList<File>> out;
#ifdef Q_OS_WIN
        const QString dir = automaticDestinationsDir();
        QHash<QString, QPair<qint64, QList<File>>> keep;
        for (const QString &appId : std::as_const(m_apps)) {
            for (const QString &candidate : appIdCandidates(appId)) {
                const QString name = appIdHash(candidate) + QStringLiteral(".automaticDestinations-ms");
                const QFileInfo file(QDir(dir).filePath(name));
                if (!file.exists())
                    continue;
                const qint64 stamp = file.lastModified().toMSecsSinceEpoch() ^ file.size();
                auto cached = m_automatic.constFind(name);
                QPair<qint64, QList<File>> entry;
                if (cached != m_automatic.cend() && cached->first == stamp) {
                    entry = *cached;
                } else {
                    entry.first = stamp;
                    QList<DestList::Entry> all;
                    if (DestList::parse(DestList::readStream(file.filePath()), &all))
                        for (const DestList::Entry &e : DestList::pinned(all))
                            if (DestList::isLocalPath(e.path))
                                entry.second.append({e.path, shownName(e.path), e.time});
                }
                keep.insert(name, entry);
                QList<File> list;
                for (const File &f : std::as_const(entry.second))
                    if (list.size() < kPinned && exists(f.path))
                        list.append(f);
                if (!list.isEmpty())
                    out.insert(appId, list);
                break; // the first file found is the app's
            }
        }
        m_automatic = keep;
#endif
        return out;
    }

    QHash<QString, QList<Task>> readTasks()
    {
        QHash<QString, QList<Task>> out;
#ifdef Q_OS_WIN
        const QString dir = customDestinationsDir();
        // Every file, read again only when it changed.
        QHash<QString, QPair<qint64, QList<Task>>> keep;
        for (const QFileInfo &file : QDir(dir).entryInfoList({QStringLiteral("*.customDestinations-ms")}, QDir::Files)) {
            const qint64 stamp = file.lastModified().toMSecsSinceEpoch() ^ file.size();
            auto cached = m_destinations.constFind(file.fileName());
            keep.insert(file.fileName(), cached != m_destinations.cend() && cached->first == stamp
                                             ? *cached
                                             : qMakePair(stamp, readCustomDestinations(file.filePath())));
        }
        m_destinations = keep;
        for (const QString &appId : std::as_const(m_apps)) {
            QList<Task> list;
            if (isAumid(appId)) {
                list = m_destinations.value(appIdHash(appId) + QStringLiteral(".customDestinations-ms")).second;
            } else {
                // An exe's own AppID is Windows' secret: its file is the one whose tasks start it.
                const QString exe = QDir::toNativeSeparators(appId).toLower();
                for (auto it = m_destinations.cbegin(); it != m_destinations.cend() && list.isEmpty(); ++it)
                    for (const Task &t : it->second)
                        if (t.category.isEmpty() && t.target == exe) {
                            list = it->second;
                            break;
                        }
            }
            if (!list.isEmpty())
                out.insert(appId, list);
        }
#else
        for (const QString &appId : std::as_const(m_apps)) {
            const QList<Task> actions = desktopEntry(appId).actions;
            if (!actions.isEmpty())
                out.insert(appId, actions);
        }
#endif
        return out;
    }

    QHash<QString, QList<File>> read()
    {
        QHash<QString, QList<File>> out;
#ifdef Q_OS_WIN
        m_folder.forgetHandlers();
        const QList<Link> links = m_folder.read();
        for (const QString &appId : std::as_const(m_apps)) {
            QList<File> own;
            if (isAumid(appId))
                own = documentList(appId);
            QList<File> fromFolder;
            const QString exe = QDir::toNativeSeparators(appId).toLower();
            for (const Link &l : links) {
                const bool mine = isAumid(appId) ? l.handlerAumid.compare(appId, Qt::CaseInsensitive) == 0
                                                 : l.handlerExe == exe;
                if (mine && exists(l.target))
                    fromFolder.append({l.target, shownName(l.target), l.time});
            }
            QList<File> all;
            for (const File &f : std::as_const(own))
                if (exists(f.path))
                    all.append(f);
            std::stable_sort(fromFolder.begin(), fromFolder.end(),
                             [](const File &a, const File &b) { return a.time > b.time; });
            all += fromFolder;
            out.insert(appId, tidy(all, true));
        }
#else
        const QList<Bookmark> marks = readXbel(m_source);
        for (const QString &appId : std::as_const(m_apps)) {
            const Desktop d = desktopEntry(appId);
            const QString program = programOf(d.exec);
            QList<File> files;
            for (const Bookmark &b : marks) {
                for (const Use &u : b.uses) {
                    if (d.names.contains(u.app) || (!program.isEmpty() && u.program == program)) {
                        if (exists(b.path))
                            files.append({b.path, shownName(b.path), u.time});
                        break;
                    }
                }
            }
            out.insert(appId, tidy(files, false));
        }
#endif
        return out;
    }

    QStringList m_apps; // asked for, the latest last
    QHash<QString, QList<Task>> m_tasks;
#ifdef Q_OS_WIN
    QHash<QString, QPair<qint64, QList<Task>>> m_destinations; // file name -> (stamp, entries)
    QHash<QString, QPair<qint64, QList<File>>> m_automatic;    // file name -> (stamp, pinned)
#endif
    QString m_source;
    QFileSystemWatcher m_watcher;
    QTimer m_settle;
#ifdef Q_OS_WIN
    RecentFolder m_folder;
#endif
};

} // namespace

class RecentPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<RecentV1_0SourceAPI>(&m_recent) &&
               host->enableRemoting<RecentV1_1SourceAPI>(&m_recent) &&
               host->enableRemoting<RecentV1_2SourceAPI>(&m_recent);
    }

private:
    Recent m_recent;
};

#include "recent.moc"
