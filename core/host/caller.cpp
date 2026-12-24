// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "caller.h"

#include "hermetic.h"
#include "kiosk.h"
#include "manifest.h"
#include "noexplorer.h"
#include "permissions.h"
#include "pluginindex.h"
#include "pluginregistry.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QPointer>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlContext>
#include <QQmlEngine>
#include <QSet>
#include <QThread>

#include <iterator>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <cwctype>
#include <string>
#endif

// The engine's record of the running JavaScript (Qt's private API: the
// shell ships with the Qt it was built against, so the two always match).
#include <private/qqmlcontextdata_p.h>
#include <private/qv4engine_p.h>

Q_LOGGING_CATEGORY(lcCaller, "ushellnt.permissions")

namespace {

QPointer<QQmlEngine> g_engine;
const PluginRegistry *g_registry = nullptr;

// Where a file of code belongs: a plugin id; kCore for the core's own
// (compiled in, and C++'s evaluate() with no file at all); kNeutral for
// the core's made-up addresses (the services' proxies); kUnknown for
// anything else - made-up addresses, files outside every plugin, "inline"
// code, the network.
const QString kCore = QStringLiteral("\x01core");
const QString kNeutral = QStringLiteral("\x01neutral");
const QString kUnknown = QStringLiteral("\x01unknown");
QHash<QString, QString> g_whose; // source -> the above, learnt as asked
QSet<QString> g_neutral;         // the core's made-up addresses

// For the URL gate, which the engine asks from its loader threads.
QMutex g_gateLock;
QStringList g_pluginFolders; // folderKey()s of every plugin's folder
QStringList g_importPaths;   // folderKey()s of the engine's import paths
QSet<QString> g_refusedLoads; // logged once each

QHash<QString, int> g_refused; // "plugin\npermission" -> times
QSet<QString> g_logged;

QPointer<LinkGate> g_links;
QStringList g_launched;

// The schemes Qt.openUrlExternally() is watched for (QDesktopServices has
// no catch-all): the web, files, mail, calls and the meeting apps the
// meeting widget joins, the Store and Settings.
const QStringList kWatched = {
    QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("file"), QStringLiteral("ftp"),
    QStringLiteral("mailto"), QStringLiteral("tel"), QStringLiteral("sip"), QStringLiteral("callto"),
    QStringLiteral("msteams"), QStringLiteral("zoommtg"), QStringLiteral("zoomus"), QStringLiteral("webex"),
    QStringLiteral("ms-settings"), QStringLiteral("ms-windows-store"), QStringLiteral("shell"),
};

// Schemes no plugin may open, whatever its manifest asks for: handlers
// that run code, install packages or search the disk with what the
// address says (ms-msdt: of "Follina", search-ms:, ms-officecmd:,
// ms-appinstaller:), and script or data addresses. Watched too, so they
// reach the gate at all.
const QStringList kRefusedSchemes = {
    QStringLiteral("ms-msdt"), QStringLiteral("search-ms"), QStringLiteral("search"),
    QStringLiteral("ms-officecmd"), QStringLiteral("ms-appinstaller"), QStringLiteral("ms-cxh"),
    QStringLiteral("ms-cxh-full"), QStringLiteral("ms-word"), QStringLiteral("ms-excel"),
    QStringLiteral("ms-powerpoint"), QStringLiteral("ms-access"), QStringLiteral("ms-visio"),
    QStringLiteral("javascript"), QStringLiteral("vbscript"), QStringLiteral("data"),
    QStringLiteral("jar"), QStringLiteral("hcp"),
};

// What a file: link a plugin opens may not be: a program or script, which
// a click on it would run (a folder, a picture, a document opens in its
// app as the user would open it).
const QStringList kProgramSuffixes = {
    QStringLiteral("exe"), QStringLiteral("com"), QStringLiteral("bat"), QStringLiteral("cmd"),
    QStringLiteral("ps1"), QStringLiteral("psm1"), QStringLiteral("psd1"), QStringLiteral("vbs"),
    QStringLiteral("vbe"), QStringLiteral("js"), QStringLiteral("jse"), QStringLiteral("wsf"),
    QStringLiteral("wsh"), QStringLiteral("hta"), QStringLiteral("msi"), QStringLiteral("msp"),
    QStringLiteral("msix"), QStringLiteral("msixbundle"), QStringLiteral("appx"),
    QStringLiteral("appxbundle"), QStringLiteral("appinstaller"), QStringLiteral("scr"),
    QStringLiteral("pif"), QStringLiteral("cpl"), QStringLiteral("lnk"), QStringLiteral("url"),
    QStringLiteral("reg"), QStringLiteral("jar"), QStringLiteral("application"),
    QStringLiteral("appref-ms"), QStringLiteral("library-ms"), QStringLiteral("search-ms"),
    QStringLiteral("searchconnector-ms"), QStringLiteral("settingcontent-ms"),
    QStringLiteral("diagcab"), QStringLiteral("chm"), QStringLiteral("inf"), QStringLiteral("sct"),
    QStringLiteral("dll"), QStringLiteral("sys"), QStringLiteral("gadget"), QStringLiteral("xll"),
};

// The schemes watched beyond kWatched (kRefusedSchemes, and on Windows
// every URL protocol the system knows): for unwatchLinks().
QStringList g_watchedMore;

QString folderKey(const QString &path)
{
    return Caller::pathKey(path);
}

// A qrc: address as the resource's path (":/qt/qml/...").
QString resourcePath(const QString &source)
{
    if (source.startsWith(QLatin1String(":/")))
        return source;
    return QLatin1Char(':') + QUrl(source).path();
}

bool under(const QString &path, const QStringList &folders)
{
    for (const QString &folder : folders)
        if (Caller::inFolder(path, folder))
            return true;
    return false;
}

QString whose(const QString &source)
{
    if (source.isEmpty())
        return kCore; // evaluate() from C++: no file at all
    const auto known = g_whose.constFind(source);
    if (known != g_whose.constEnd())
        return *known;
    QString result = kUnknown; // made up, "inline", data:, the network ...
    bool neutral = false;
    {
        QMutexLocker lock(&g_gateLock);
        neutral = g_neutral.contains(source);
    }
    if (neutral) {
        result = kNeutral;
    } else if (source.startsWith(QLatin1String("qrc:")) || source.startsWith(QLatin1String(":/"))) {
        // Compiled into the shell (or into a Qt module) - when it really is:
        // a made-up qrc: address given to Qt.createQmlObject() is no one's.
        if (QFile::exists(resourcePath(source)))
            result = kCore;
    } else if (source.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        const QString local = Caller::localPath(source);
        if (!g_registry) {
            result = kCore; // no plugins at all (a tool): nothing a plugin wrote
        } else if (!local.isEmpty() && QFileInfo::exists(local)) {
            const QString path = folderKey(local);
            qsizetype best = -1;
            for (const Manifest &m : g_registry->plugins()) {
                const QString folder = folderKey(m.folder);
                if (Caller::inFolder(path, folder) && folder.size() > best) {
                    best = folder.size(); // the innermost folder, should one sit in another
                    result = m.id;
                }
            }
            // Qt's own modules on the disk (a build with Qt beside it)
            // add no one; any other file outside every plugin is no one's.
            if (best < 0) {
                QMutexLocker lock(&g_gateLock);
                if (under(path, g_importPaths))
                    result = kNeutral;
            }
        }
    }
    g_whose.insert(source, result);
    return result;
}

// What a frame of code from `source` adds to `who`; returns where it is from.
QString add(Caller::Who *who, const QString &source)
{
    const QString w = whose(source);
    if (w == kCore || w == kNeutral)
        return w;
    QStringList &list = w == kUnknown ? who->unknown : who->plugins;
    const QString name = w == kUnknown ? (source.isEmpty() ? QStringLiteral("?") : source) : w;
    if (!list.contains(name))
        list.append(name);
    return w;
}

QString saying(const QString &permission)
{
    if (permission == QLatin1String("launch"))
        return QStringLiteral("open apps, files or links");
    if (permission == QLatin1String("processes"))
        return QStringLiteral("start programs");
    if (permission == QLatin1String("windows"))
        return QStringLiteral("close, move or hide other apps' windows");
    if (permission == QLatin1String("secrets"))
        return QStringLiteral("keep secrets");
    if (permission == QLatin1String("files"))
        return QStringLiteral("read those files");
    if (permission == QLatin1String("internal"))
        return QStringLiteral("use what the shell keeps for its own bars and panels");
    if (permission == QLatin1String("shell"))
        return QStringLiteral("run that shell command");
    return permission;
}

// The first plugin (or code of no one's) that is not trusted.
QString untrusted(const Caller::Who &who)
{
    if (!who.unknown.isEmpty())
        return who.unknown.first();
    for (const QString &id : who.plugins)
        if (!Caller::official(id))
            return id;
    return QString();
}

void refuse(const QString &who, const QString &permission, const QString &why, QString *refusal)
{
    if (refusal)
        *refusal = why;
    const QString key = who + QLatin1Char('\n') + permission;
    ++g_refused[key];
    if (!g_logged.contains(key)) {
        g_logged.insert(key);
        qCWarning(lcCaller).noquote() << why << "(logged once)";
        // The plugin index shows what was refused.
        emit PluginEvents::instance()->changed();
    }
}

} // namespace

namespace Caller {

void setEngine(QQmlEngine *engine)
{
    g_engine = engine;
}

void setRegistry(const PluginRegistry *registry)
{
    g_registry = registry;
    g_whose.clear(); // folders may have come or gone
    QStringList folders;
    if (registry)
        for (const Manifest &m : registry->plugins())
            folders.append(folderKey(m.folder));
    QMutexLocker lock(&g_gateLock);
    g_pluginFolders = folders;
}

Who current(const QObject *owner)
{
    Who who;
    QQmlEngine *engine = g_engine;
    if (owner) {
        if (QQmlContext *context = QQmlEngine::contextForObject(owner)) {
            add(&who, context->baseUrl().toString());
            if (!engine)
                engine = context->engine();
        }
    }
    if (!engine || QThread::currentThread() != engine->thread())
        return who; // not from QML: C++ (or another thread) asks
    QV4::ExecutionEngine *v4 = engine->handle();
    if (!v4)
        return who;
    const QV4::StackTrace trace = v4->stackTrace();
    bool someone = false; // a frame of the core's, a plugin's or no one's
    for (const QV4::StackFrame &frame : trace)
        someone = add(&who, frame.source) != kNeutral || someone;
    // Whoever made the object whose code runs counts too: a plugin can
    // declare one of the core's own types (they share the UShellNT import)
    // and drive it with a binding, whose value the core's handler then acts
    // on with only the core's frames on the stack. The running code's QML
    // context sits inside the context of the file that created the object:
    // walk out to the first plugin's file around it, and through that
    // plugin's own files - but no further than the core's file around them.
    // The core puts a widget into a bar through a WidgetSlot (the core's)
    // that the bar - a plugin, ushellnt.dock - declares: the bar holds the
    // widget, it did not make the widget's code run, and its rights (or
    // their lack: the dock asks for nothing) are not the widget's. Walking
    // to the top made every widget in the dock lose "launch", "processes"
    // ... (VM run 11: tst_permissions, the script widget).
    if (const QQmlRefPointer<QQmlContextData> calling = v4->callingQmlContext()) {
        bool inPlugin = false;
        for (QQmlRefPointer<QQmlContextData> c = calling; c; c = c->parent()) {
            const QString url = c->url().toString();
            if (url.isEmpty())
                continue;
            const QString w = whose(url);
            if (w == kUnknown || w == kNeutral)
                continue; // an address no one owns stays out: the stack spoke for it
            if (w == kCore) {
                if (inPlugin)
                    break; // the core's file holding the plugin's: not its maker
                continue;
            }
            inPlugin = true;
            add(&who, url);
        }
    }
    // Only neutral code running (a service's proxy, Qt's own files): what
    // started it is not on the stack - an object a plugin made with a
    // proxy's address, run later by a timer. No one's.
    // The name carries the file, so the refusal in the log says what ran.
    if (!trace.isEmpty() && !someone && who.plugins.isEmpty() && who.unknown.isEmpty())
        who.unknown.append(QStringLiteral("neutral code alone (%1)").arg(trace.first().source));
    return who;
}

bool declares(const QString &pluginId, const QString &permission, const QString &detail)
{
    const Manifest *m = g_registry ? g_registry->find(pluginId) : nullptr;
    if (!m)
        return false;
    const QJsonValue p = m->json.value(QStringLiteral("permissions")).toObject().value(permission);
    if (permission == QLatin1String("files") || permission == QLatin1String("network"))
        return detail.isEmpty() ? !p.toArray().isEmpty() : p.toArray().contains(QJsonValue(detail));
    return p.toBool();
}

bool allow(const QString &permission, const QObject *owner, QString *refusal, const QString &actingFor)
{
    const Who who = current(owner);
    if (!who.unknown.isEmpty()) {
        refuse(who.unknown.first(), permission,
               QStringLiteral("code from %1 may not %2: it is no plugin's").arg(who.unknown.first(), saying(permission)),
               refusal);
        return false;
    }
    QStringList need = who.plugins;
    if (!actingFor.isEmpty() && !need.contains(actingFor))
        need.append(actingFor);
    for (const QString &id : std::as_const(need))
        if (!declares(id, permission)) {
            refuse(id, permission,
                   QStringLiteral("%1 may not %2: its manifest does not ask for \"%3\"").arg(id, saying(permission), permission),
                   refusal);
            return false;
        }
    return true;
}

bool allowOwn(const QString &pluginId, const QString &what, const QObject *owner, QString *refusal,
              const std::function<bool(const QString &caller)> &related)
{
    const Who who = current(owner);
    if (!who.unknown.isEmpty()) {
        refuse(who.unknown.first(), what,
               QStringLiteral("code from %1 may not touch %2 of %3").arg(who.unknown.first(), what, pluginId), refusal);
        return false;
    }
    for (const QString &id : who.plugins)
        if (id != pluginId && !(related && related(id))) {
            refuse(id, what, QStringLiteral("%1 may not touch %2 of %3: only its own").arg(id, what, pluginId), refusal);
            return false;
        }
    return true;
}

bool may(const QString &permission, const QString &detail)
{
    const Who who = current();
    if (!who.unknown.isEmpty())
        return false;
    for (const QString &id : who.plugins)
        if (!declares(id, permission, detail))
            return false;
    return true;
}

bool official(const QString &pluginId)
{
    const Manifest *m = g_registry ? g_registry->find(pluginId) : nullptr;
    return m && g_registry->source(m->folder, m->id) == QLatin1String("official");
}

bool trusted(const QObject *owner)
{
    return untrusted(current(owner)).isEmpty();
}

bool internal(const QString &what, const QObject *owner, QString *refusal)
{
    const QString who = untrusted(current(owner));
    if (who.isEmpty())
        return true;
    refuse(who, QStringLiteral("internal"),
           QStringLiteral("%1 may not %2 (%3): the shell keeps it for its own bars and panels")
               .arg(who, saying(QStringLiteral("internal")), what),
           refusal);
    return false;
}

void refuseCurrent(const QString &kind, const QString &why, QString *refusal)
{
    const Who who = current();
    QString name = untrusted(who);
    if (name.isEmpty())
        name = who.plugins.value(0, QStringLiteral("?"));
    refuse(name, kind, QStringLiteral("%1 may not %2: %3").arg(name, saying(kind), why), refusal);
}

void addNeutralSource(const QUrl &url)
{
    {
        QMutexLocker lock(&g_gateLock);
        g_neutral.insert(url.toString());
    }
    g_whose.remove(url.toString());
}

void setImportPaths(const QStringList &paths)
{
    QStringList keys;
    for (const QString &path : paths) {
        if (path.startsWith(QLatin1String("qrc:")) || path.startsWith(QLatin1Char(':')))
            continue; // resources are let through anyway
        const QString local = localPath(path);
        if (!local.isEmpty())
            keys.append(folderKey(QFileInfo(local).absoluteFilePath()));
    }
    QMutexLocker lock(&g_gateLock);
    g_importPaths = keys;
    g_whose.clear(); // what counted as no one's may be Qt's now
}

QString pathKey(const QString &path)
{
    if (path.isEmpty())
        return QString();
    QString p = QDir::fromNativeSeparators(path);
#ifdef Q_OS_WIN
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (p.startsWith(QLatin1String("//?/UNC/"), Qt::CaseInsensitive))
        p = QLatin1String("//") + p.mid(8);
    else if (p.startsWith(QLatin1String("//?/")) || p.startsWith(QLatin1String("//./")))
        p = p.mid(4);
    // 8.3 short names (a "~" in a part) name the same file as the long
    // ones: ask Windows for those, when the path exists.
    if (p.contains(QLatin1Char('~'))) {
        const std::wstring in = QDir::toNativeSeparators(p).toStdWString();
        const DWORD n = GetLongPathNameW(in.c_str(), nullptr, 0);
        if (n > 0) {
            std::wstring out(n, L'\0');
            const DWORD got = GetLongPathNameW(in.c_str(), out.data(), n);
            if (got > 0 && got < n) {
                out.resize(got);
                p = QDir::fromNativeSeparators(QString::fromStdWString(out));
            }
        }
    }
#endif
    p = QDir::cleanPath(p);
    // cleanPath keeps a drive's root ("C:/") and drops any other trailing "/".
#ifdef Q_OS_WIN
    p = p.toLower();
#endif
    return p;
}

QString localPath(const QString &source)
{
    if (source.isEmpty())
        return QString();
    if (source.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        const QUrl url(source);
        QString local = url.toLocalFile();
        // "file:C:/x" (no slashes): Qt may read it as a relative path.
        if (local.isEmpty())
            local = url.path();
#ifdef Q_OS_WIN
        // "/C:/x": the drive read as part of an absolute path.
        if (local.size() > 2 && local.at(0) == QLatin1Char('/') && local.at(1).isLetter()
            && local.at(2) == QLatin1Char(':'))
            local.remove(0, 1);
#endif
        return local;
    }
    // A plain Windows path ("C:\\x") is a path, not a URL with a scheme "c".
    if (source.size() > 1 && source.at(1) == QLatin1Char(':') && source.at(0).isLetter()
        && (source.size() == 2 || source.at(2) == QLatin1Char('/') || source.at(2) == QLatin1Char('\\')))
        return source;
    if (source.startsWith(QLatin1Char('/')) || source.startsWith(QLatin1Char('\\')))
        return source; // an absolute path, or a share ("\\\\server\\share")
    return QString(); // qrc:, :/, data:, http:, "inline", "eval code" ...
}

bool inFolder(const QString &path, const QString &folder)
{
    if (folder.isEmpty() || path.size() <= folder.size() || !path.startsWith(folder))
        return false;
    if (folder.endsWith(QLatin1Char('/'))) // a drive's or the file system's root
        return true;
    return path.at(folder.size()) == QLatin1Char('/');
}

bool loadAllowed(const QUrl &url)
{
    if (url.isEmpty() || url.scheme() == QLatin1String("qrc"))
        return true; // text from C++ (no address), the core's and Qt's resources
    if (!url.isLocalFile())
        return false; // the network, data:, anything else
    const QString path = folderKey(localPath(url.toString()));
    QMutexLocker lock(&g_gateLock);
    return g_neutral.contains(url.toString()) || under(path, g_pluginFolders) || under(path, g_importPaths);
}

namespace {

class UrlGate : public QQmlAbstractUrlInterceptor
{
public:
    QUrl intercept(const QUrl &url, DataType type) override
    {
        if (type != QmlFile && type != JavaScriptFile && type != QmldirFile)
            return url; // pictures, fonts, sounds: a plugin may show them
        if (Caller::loadAllowed(url))
            return url;
        bool first = false;
        {
            QMutexLocker lock(&g_gateLock);
            first = !g_refusedLoads.contains(url.toString());
            g_refusedLoads.insert(url.toString());
        }
        if (first)
            qCWarning(lcCaller).noquote() << "not loading" << url.toString()
                                          << "as code: outside the shell, Qt's modules and every plugin's folder (logged once)";
        // An address with nothing behind it: the load fails with "no such file".
        return QUrl(QStringLiteral("qrc:/ushellnt/refused/") + url.fileName());
    }
};

} // namespace

QQmlAbstractUrlInterceptor *urlGate()
{
    static UrlGate gate;
    return &gate;
}

QVariantList refusedFor(const QString &pluginId)
{
    QVariantList out;
    for (auto it = g_refused.constBegin(); it != g_refused.constEnd(); ++it) {
        const QString who = it.key().section(QLatin1Char('\n'), 0, 0);
        if (who == pluginId)
            out.append(QVariantMap{{QStringLiteral("kind"), it.key().section(QLatin1Char('\n'), 1)},
                                   {QStringLiteral("count"), it.value()}});
    }
    return out;
}

QString refusedLink(const QUrl &url)
{
    const QString scheme = url.scheme().toLower();
    if (kRefusedSchemes.contains(scheme))
        return QStringLiteral("%1: links are not for plugins").arg(scheme);
    if (scheme == QLatin1String("file")) {
        // Another computer's share: opening it sends the user's sign-in
        // to that computer.
        const QString host = url.host();
        if (!host.isEmpty() && host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) != 0)
            return QStringLiteral("files on another computer (%1) are not for plugins").arg(host);
        const QString local = url.toLocalFile();
        if (local.startsWith(QLatin1String("//")) || local.startsWith(QLatin1String("\\\\")))
            return QStringLiteral("files on another computer are not for plugins");
        const QString suffix = QFileInfo(local).suffix().toLower();
        if (kProgramSuffixes.contains(suffix) && !QFileInfo(local).isDir())
            return QStringLiteral("a .%1 file runs as a program - not from a link").arg(suffix);
    }
    return QString();
}

namespace {

void watchMore(const QStringList &schemes)
{
    if (!g_links)
        return;
    for (const QString &scheme : schemes) {
        if (kWatched.contains(scheme) || g_watchedMore.contains(scheme))
            continue;
        g_watchedMore.append(scheme);
        QDesktopServices::setUrlHandler(scheme, g_links, "open");
    }
}

#ifdef Q_OS_WIN
// Every URL protocol registered on this machine (a key under
// HKEY_CLASSES_ROOT with a "URL Protocol" value): QDesktopServices has no
// catch-all, and a scheme not watched would go to the system without a
// word to the gate. Read on a thread of its own (tens of thousands of
// keys); a protocol registered while the shell runs is watched from its
// next start.
QStringList urlProtocols()
{
    QStringList out;
    HKEY root = HKEY_CLASSES_ROOT;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD size = DWORD(std::size(name));
        const LONG r = RegEnumKeyExW(root, i, name, &size, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_NO_MORE_ITEMS)
            break;
        if (r != ERROR_SUCCESS || size == 0 || name[0] == L'.' || name[0] == L'*')
            continue;
        // RFC 3986: a letter, then letters, digits, "+", "-" and ".".
        bool scheme = iswalpha(name[0]) && name[0] < 128;
        for (DWORD k = 1; scheme && k < size; ++k)
            scheme = name[k] < 128 && (iswalnum(name[k]) || name[k] == L'+' || name[k] == L'-' || name[k] == L'.');
        if (!scheme)
            continue;
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, name, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
            continue;
        const bool protocol = RegQueryValueExW(key, L"URL Protocol", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        RegCloseKey(key);
        if (protocol)
            out.append(QString::fromWCharArray(name, int(size)).toLower());
    }
    return out;
}
#endif

} // namespace

void watchLinks()
{
    if (g_links)
        return;
    g_links = new LinkGate;
    for (const QString &scheme : kWatched)
        QDesktopServices::setUrlHandler(scheme, g_links, "open");
    watchMore(kRefusedSchemes);
#ifdef Q_OS_WIN
    // Not in a hermetic test run: it reads the machine's registry (only
    // reads, but the tests leave the machine alone).
    if (!Hermetic::on()) {
        auto found = std::make_shared<QStringList>();
        QThread *reader = QThread::create([found] { *found = urlProtocols(); });
        QObject::connect(reader, &QThread::finished, g_links.data(), [found] { watchMore(*found); });
        QObject::connect(reader, &QThread::finished, reader, &QObject::deleteLater);
        reader->start(QThread::LowPriority);
    }
#endif
}

void unwatchLinks()
{
    if (!g_links)
        return;
    for (const QString &scheme : kWatched)
        QDesktopServices::unsetUrlHandler(scheme);
    for (const QString &scheme : std::as_const(g_watchedMore))
        QDesktopServices::unsetUrlHandler(scheme);
    g_watchedMore.clear();
    delete g_links.data();
}

QStringList launched()
{
    return g_launched;
}

} // namespace Caller

void LinkGate::open(const QUrl &url)
{
    // Qt calls this synchronously from Qt.openUrlExternally(), so the
    // plugin that asked is still on the stack.
    // Kiosk mode: nothing opens, whoever asks - a folder, a page of
    // Settings or a web page is a way out of the kiosk's apps.
    if (Kiosk::instance() && Kiosk::instance()->active()) {
        qCInfo(lcCaller).noquote() << "kiosk mode: not opened," << url.scheme() + QLatin1Char(':');
        return;
    }
    const bool settingsPage = url.scheme().compare(QLatin1String("ms-settings"), Qt::CaseInsensitive) == 0
                              && Permissions::isSettingsPage(url.toString());
    // What no plugin opens, "launch" or not: the core alone may.
    const QString refused = Caller::refusedLink(url);
    if (!refused.isEmpty() && !Caller::current().core()) {
        Caller::refuseCurrent(QStringLiteral("launch"), refused);
        return;
    }
    if (!settingsPage && !Caller::allow(QStringLiteral("launch")))
        return;
    // Without Explorer Windows' Settings cannot open: said, not tried.
    if (NoExplorer::instance() && NoExplorer::instance()->holdBack(url.toString()))
        return;
    if (Hermetic::set("USHELLNT_LAUNCH_FAKE")) {
        g_launched.append(url.toString());
        return;
    }
    // Called again from inside its handler, openUrl() goes to the system.
    QDesktopServices::openUrl(url);
}
