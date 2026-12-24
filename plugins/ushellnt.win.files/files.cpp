// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of files/1.0: files and folders by name, for the shell's search.
//
// They come from Windows' own index (Windows Search), asked in its SQL
// through its OLE DB provider (Search.CollatorDSO; query.h makes the
// statement). It gives a file's address only: the row's name, folder, date
// and icon are read here from the few files that are shown, so an entry of
// the index whose file is gone falls out, and a hidden file stays hidden.
// Nothing is walked, nothing is kept.
//
// Everything runs on a thread of its own - the index may take its time, a
// picture is made by whatever handler Windows has for the type - and only
// the last search asked for is answered.
//
// Tests: USHELLNT_FILES_FAKE names a folder that is searched instead of the
// index ("off" as its value: the index does not answer), and
// USHELLNT_FILES_OPENED a file that open() and reveal() append
// "open\t<path>" and "reveal\t<path>" to instead of opening. In a hermetic
// run without them nothing is found and nothing opened.

#include <ushellnt/provider.h>

#include "rep_files_1_0_source.h"

#include "droppaths.h"
#include "fileicons.h"
#include "hermetic.h"
#include "query.h"
#include "shellstate.h"
#include "winhandles.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLoggingCategory>
#include <QRemoteObjectHostBase>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cstddef>

#include <windows.h>

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#define DBINITCONSTANTS // DBGUID_DEFAULT is defined here, not in a library
#include <oledb.h>
#include <msdasc.h>

Q_LOGGING_CATEGORY(lcFiles, "ushellnt.files")

namespace {

const wchar_t *wide(const QString &s)
{
    return reinterpret_cast<const wchar_t *>(s.utf16());
}

QString hex(HRESULT hr)
{
    return QStringLiteral("0x%1").arg(quint32(hr), 8, 16, QLatin1Char('0'));
}

// Windows' index through OLE DB. The connection is made at the first
// question and kept; one that broke is made anew at the next.
class Index
{
public:
    enum class Answer { Rows, Refused, Off };

    // The addresses the statement gives. Refused: this statement only (a
    // text the index finds nothing to look for in).
    Answer ask(const QString &sql, QStringList *urls)
    {
        if (!connect())
            return Answer::Off;
        Win::Com<ICommandText> command;
        HRESULT hr = m_session->CreateCommand(nullptr, __uuidof(ICommandText), reinterpret_cast<IUnknown **>(command.out()));
        if (FAILED(hr) || !command) {
            qCWarning(lcFiles).noquote() << "the index's session broke:" << hex(hr);
            m_session.reset();
            return Answer::Off;
        }
        Win::Com<IRowset> rows;
        hr = command->SetCommandText(DBGUID_DEFAULT, wide(sql));
        if (SUCCEEDED(hr))
            hr = command->Execute(nullptr, __uuidof(IRowset), nullptr, nullptr, reinterpret_cast<IUnknown **>(rows.out()));
        if (FAILED(hr)) {
            qCInfo(lcFiles).noquote() << "the index refused a question:" << hex(hr);
            m_session.reset(); // the service may have gone: asked anew next time
            return Answer::Refused;
        }
        if (rows)
            read(rows.get(), urls);
        return Answer::Rows;
    }
    void close() { m_session.reset(); }

private:
    struct Row
    {
        DBSTATUS status;
        DBLENGTH length;
        wchar_t url[4096];
    };

    bool connect()
    {
        if (m_session)
            return true;
        Win::Com<IDataInitialize> maker;
        HRESULT hr = CoCreateInstance(__uuidof(MSDAINITIALIZE), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(maker.out()));
        Win::Com<IDBInitialize> source;
        if (SUCCEEDED(hr))
            hr = maker->GetDataSource(nullptr, CLSCTX_INPROC_SERVER,
                                      L"provider=Search.CollatorDSO.1;EXTENDED PROPERTIES=\"Application=Windows\"",
                                      __uuidof(IDBInitialize), reinterpret_cast<IUnknown **>(source.out()));
        if (SUCCEEDED(hr))
            hr = source->Initialize();
        Win::Com<IDBCreateSession> sessions;
        if (SUCCEEDED(hr))
            hr = source->QueryInterface(IID_PPV_ARGS(sessions.out()));
        if (SUCCEEDED(hr))
            hr = sessions->CreateSession(nullptr, __uuidof(IDBCreateCommand), reinterpret_cast<IUnknown **>(m_session.out()));
        if (FAILED(hr))
            qCWarning(lcFiles).noquote() << "Windows' index does not answer:" << hex(hr);
        return SUCCEEDED(hr) && m_session;
    }

    static void read(IRowset *rows, QStringList *urls)
    {
        Win::Com<IAccessor> accessor;
        if (FAILED(rows->QueryInterface(IID_PPV_ARGS(accessor.out()))))
            return;
        DBBINDING binding{};
        binding.iOrdinal = 1;
        binding.obValue = offsetof(Row, url);
        binding.obLength = offsetof(Row, length);
        binding.obStatus = offsetof(Row, status);
        binding.dwPart = DBPART_VALUE | DBPART_LENGTH | DBPART_STATUS;
        binding.dwMemOwner = DBMEMOWNER_CLIENTOWNED;
        binding.eParamIO = DBPARAMIO_NOTPARAM;
        binding.cbMaxLen = sizeof(Row::url);
        binding.wType = DBTYPE_WSTR;
        HACCESSOR handle = 0;
        if (FAILED(accessor->CreateAccessor(DBACCESSOR_ROWDATA, 1, &binding, 0, &handle, nullptr)))
            return;
        HROW some[16];
        HROW *got = some;
        DBCOUNTITEM count = 0;
        Row row;
        while (SUCCEEDED(rows->GetNextRows(DB_NULL_HCHAPTER, 0, 16, &count, &got)) && count > 0) {
            for (DBCOUNTITEM i = 0; i < count; ++i) {
                row = {};
                if (SUCCEEDED(rows->GetData(got[i], handle, &row)) && row.status == DBSTATUS_S_OK)
                    urls->append(QString::fromWCharArray(row.url, qsizetype(row.length / sizeof(wchar_t))));
            }
            rows->ReleaseRows(count, got, nullptr, nullptr, nullptr);
        }
        accessor->ReleaseAccessor(handle, nullptr);
    }

    Win::Com<IDBCreateCommand> m_session;
};

// Does it on its own thread.
class Worker : public QObject
{
    Q_OBJECT

public:
    explicit Worker(const std::atomic<int> *latest) : m_latest(latest) {}
    ~Worker() override
    {
        m_index.close(); // before COM goes, on the thread that made it
        forgetPictures();
        if (m_com)
            CoUninitialize();
    }

public slots:
    void begin()
    {
        m_com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        forgetPictures(); // of a run that did not end by itself
    }

    void search(int ticket, const QString &text, int limit)
    {
        if (ticket != m_latest->load())
            return; // a newer one waits
        QStringList paths;
        const bool answers = find(text, qBound(1, limit, FilesQuery::kMaxLimit), &paths);
        QVariantList rows;
        for (const QString &path : std::as_const(paths)) {
            if (ticket != m_latest->load())
                return;
            if (const QVariantMap row = rowOf(path); !row.isEmpty())
                rows.append(row);
        }
        emit found(ticket, rows, answers);
    }

    void describe(int ticket, const QString &path)
    {
        QVariantMap file = DropPaths::hasDroppableShape(path) ? rowOf(path) : QVariantMap();
        if (!file.isEmpty()) {
            const QFileInfo info(path);
            file.insert(QStringLiteral("size"), info.isDir() ? qint64(-1) : info.size());
            SHFILEINFOW type{};
            if (SHGetFileInfoW(wide(path), info.isDir() ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &type, sizeof type,
                               SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
                file.insert(QStringLiteral("type"), QString::fromWCharArray(type.szTypeName));
            file.insert(QStringLiteral("pictureUrl"), info.isDir() ? QUrl() : picture(path));
        }
        emit described(ticket, file);
    }

    void open(const QString &path)
    {
        if (!may(QStringLiteral("open"), path))
            return;
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof info;
        info.fMask = SEE_MASK_NOASYNC;
        info.lpFile = wide(path);
        info.nShow = SW_SHOWNORMAL;
        // "Which app?" answered with Cancel is the user's own answer.
        if (!ShellExecuteExW(&info) && GetLastError() != ERROR_CANCELLED)
            emit openFailed(path, QStringLiteral("failed"));
    }

    void reveal(const QString &path)
    {
        if (!may(QStringLiteral("reveal"), path))
            return;
        PIDLIST_ABSOLUTE item = nullptr;
        HRESULT hr = SHParseDisplayName(wide(path), nullptr, &item, 0, nullptr);
        if (SUCCEEDED(hr))
            hr = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        CoTaskMemFree(item);
        if (FAILED(hr))
            emit openFailed(path, QStringLiteral("failed"));
    }

signals:
    void found(int ticket, const QVariantList &rows, bool answers);
    void described(int ticket, const QVariantMap &file);
    void openFailed(const QString &path, const QString &reason);

private:
    // open() and reveal() go on: a real path, a real run.
    bool may(const QString &what, const QString &path)
    {
        if (!DropPaths::hasDroppableShape(path)) {
            emit openFailed(path, QStringLiteral("path"));
            return false;
        }
        if (!QFileInfo::exists(path)) {
            emit openFailed(path, QStringLiteral("gone"));
            return false;
        }
        const QString log = qEnvironmentVariable("USHELLNT_FILES_OPENED");
        if (!log.isEmpty()) {
            QFile f(log);
            if (f.open(QIODevice::Append))
                f.write((what + QLatin1Char('\t') + path + QLatin1Char('\n')).toUtf8());
            return false;
        }
        return !Hermetic::on();
    }

    // False: the index does not answer.
    bool find(const QString &text, int limit, QStringList *paths)
    {
        const QString fake = qEnvironmentVariable("USHELLNT_FILES_FAKE");
        if (!fake.isEmpty() || Hermetic::on()) {
            if (fake == QLatin1String("off"))
                return false;
            if (!fake.isEmpty())
                findIn(fake, text, limit, paths);
            return true;
        }
        // More than asked for: some of it is left out below.
        const QString sql = FilesQuery::sql(text, FilesQuery::kMaxLimit);
        if (sql.isEmpty())
            return true;
        QStringList urls;
        Index::Answer answer = m_index.ask(sql, &urls);
        if (answer != Index::Answer::Rows) // refused, or a connection that broke since: once more, plainly
            answer = m_index.ask(FilesQuery::sql(text, FilesQuery::kMaxLimit, true), &urls);
        for (const QString &url : std::as_const(urls)) {
            const QString path = FilesQuery::pathOf(url);
            // Shortcuts are the apps of the Start menu: the search has those.
            if (paths->size() < limit && DropPaths::hasDroppableShape(path) && !FilesQuery::isProgramData(path)
                && !path.endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
                paths->append(path);
        }
        return answer == Index::Answer::Rows;
    }

    // The same question to a folder (tests).
    static void findIn(const QString &folder, const QString &text, int limit, QStringList *paths)
    {
        const QString whole = FilesQuery::tidy(text);
        const QStringList each = FilesQuery::words(text);
        QFileInfoList hits;
        for (QDirIterator it(folder, QDir::AllEntries | QDir::NoDotAndDotDot, QDirIterator::Subdirectories); it.hasNext();) {
            const QFileInfo info = it.nextFileInfo();
            const QStringList name = FilesQuery::words(info.fileName());
            const bool all = !each.isEmpty() && std::all_of(each.cbegin(), each.cend(), [&name](const QString &w) {
                return std::any_of(name.cbegin(), name.cend(), [&w](const QString &n) { return n.startsWith(w, Qt::CaseInsensitive); });
            });
            if (all || (!whole.isEmpty() && info.fileName().startsWith(whole, Qt::CaseInsensitive)))
                hits.append(info);
        }
        std::sort(hits.begin(), hits.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
        for (const QFileInfo &info : hits.mid(0, limit))
            paths->append(QDir::toNativeSeparators(info.absoluteFilePath()));
    }

    // Empty: gone, or hidden. A file on a share is not asked: a server that
    // is away would hold everything up for seconds.
    QVariantMap rowOf(const QString &path)
    {
        const bool share = path.startsWith(QLatin1String("\\\\"));
        const QFileInfo info(path);
        if (!share && (!info.exists() || info.isHidden()))
            return {};
        const bool isFolder = !share && info.isDir();
        return {{QStringLiteral("path"), path},
                {QStringLiteral("name"), info.fileName().isEmpty() ? path : info.fileName()},
                {QStringLiteral("folder"), folderOf(path)},
                {QStringLiteral("time"), share ? qint64(0) : info.lastModified().toMSecsSinceEpoch()},
                {QStringLiteral("isFolder"), isFolder},
                {QStringLiteral("iconUrl"),
                 FileIcons::iconUrl(path, isFolder, QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("file-icons")))}};
    }

    // "C:\Users\Ann\Documents\Bills\a.pdf" -> "Documents › Bills".
    QString folderOf(const QString &path)
    {
        const QString home = QDir::toNativeSeparators(QDir::homePath());
        QString at = path.left(path.lastIndexOf(QLatin1Char('\\')));
        if (path.startsWith(QLatin1String("\\\\")))
            return at;
        if (at.compare(home, Qt::CaseInsensitive) == 0)
            return shownName(home);
        QStringList parts;
        while (at.size() > 2 && at.compare(home, Qt::CaseInsensitive) != 0) {
            parts.prepend(shownName(at));
            at = at.left(at.lastIndexOf(QLatin1Char('\\')));
        }
        if (at.size() <= 2)
            parts.prepend(at); // "C:"
        return parts.join(QStringLiteral(" \u203a "));
    }

    // A folder's name as Windows shows it ("Documents" is "Dokumenty" in a
    // Polish Windows), asked once.
    QString shownName(const QString &folder)
    {
        const QString key = folder.toLower();
        const auto known = m_names.constFind(key);
        if (known != m_names.cend())
            return *known;
        SHFILEINFOW info{};
        QString name;
        if (SHGetFileInfoW(wide(folder), 0, &info, sizeof info, SHGFI_DISPLAYNAME))
            name = QString::fromWCharArray(info.szDisplayName);
        if (name.isEmpty())
            name = folder.mid(folder.lastIndexOf(QLatin1Char('\\')) + 1);
        if (m_names.size() > 500)
            m_names.clear();
        m_names.insert(key, name);
        return name;
    }

    static QString pictureFolder() { return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("file-preview")); }

    void forgetPictures()
    {
        const QDir dir(pictureFolder());
        for (const QString &name : dir.entryList({QStringLiteral("preview-*.png")}, QDir::Files))
            QFile::remove(dir.absoluteFilePath(name));
    }

    // What Windows shows for the file in a folder of large icons - only a
    // picture of its own, never its type's icon.
    QUrl picture(const QString &path)
    {
        forgetPictures(); // one at a time: nothing of the user's files piles up
        if (path.startsWith(QLatin1String("\\\\")))
            return QUrl();
        const DWORD attributes = GetFileAttributesW(wide(path));
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return QUrl();
        SIIGBF how = SIIGBF_RESIZETOFIT | SIIGBF_THUMBNAILONLY;
        constexpr DWORD kElsewhere = FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
        if (attributes & kElsewhere)
            how |= SIIGBF_INCACHEONLY; // only in the cloud: looking must not download it
        Win::Com<IShellItemImageFactory> maker;
        if (FAILED(SHCreateItemFromParsingName(wide(path), nullptr, IID_PPV_ARGS(maker.out()))))
            return QUrl();
        HBITMAP made = nullptr;
        if (FAILED(maker->GetImage(SIZE{440, 440}, how, &made)) || !made)
            return QUrl();
        const Win::GdiObject bitmap(made);
        const QImage image = QImage::fromHBITMAP(made);
        const QString file = QDir(pictureFolder()).absoluteFilePath(QStringLiteral("preview-%1.png").arg(++m_picture));
        if (image.isNull() || !QDir().mkpath(pictureFolder()) || !image.save(file, "PNG"))
            return QUrl();
        return QUrl::fromLocalFile(file);
    }

    const std::atomic<int> *m_latest;
    Index m_index;
    QHash<QString, QString> m_names;
    int m_picture = 0;
    bool m_com = false;
};

class Files : public FilesV1_0SimpleSource
{
public:
    Files() : m_worker(new Worker(&m_latest))
    {
        m_worker->moveToThread(&m_thread);
        QObject::connect(&m_thread, &QThread::started, m_worker, &Worker::begin);
        QObject::connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
        QObject::connect(m_worker, &Worker::found, this, [this](int ticket, const QVariantList &rows, bool answers) {
            setIndexState(answers ? QStringLiteral("ready") : QStringLiteral("off"));
            emit found(ticket, rows);
        });
        QObject::connect(m_worker, &Worker::described, this, [this](int ticket, const QVariantMap &file) { emit described(ticket, file); });
        QObject::connect(m_worker, &Worker::openFailed, this,
                         [this](const QString &path, const QString &reason) { emit openFailed(path, reason); });
        m_thread.start();
    }
    ~Files() override
    {
        m_latest = -1; // what waits is skipped
        m_thread.quit();
        m_thread.wait(3000);
    }

    void search(int ticket, QString text, int limit) override
    {
        m_latest = ticket;
        QMetaObject::invokeMethod(m_worker, [w = m_worker, ticket, text, limit] { w->search(ticket, text, limit); });
    }
    void describe(int ticket, QString path) override
    {
        QMetaObject::invokeMethod(m_worker, [w = m_worker, ticket, path] { w->describe(ticket, path); });
    }
    void open(QString path) override
    {
        QMetaObject::invokeMethod(m_worker, [w = m_worker, path] { w->open(path); });
    }
    void reveal(QString path) override
    {
        QMetaObject::invokeMethod(m_worker, [w = m_worker, path] { w->reveal(path); });
    }

private:
    std::atomic<int> m_latest{0};
    QThread m_thread;
    Worker *m_worker;
};

} // namespace

class FilesPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<FilesV1_0SourceAPI>(&m_files);
    }

private:
    Files m_files;
};

#include "files.moc"
