// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "plugininstall.h"

#include "control.h"
#include "manifest.h"
#include "policy.h"
#include "scaffold.h"
#include "shellstate.h"
#include "archive.h"
#include "watchdog.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QUrl>

#include <optional>

namespace {

const QString kRemoved = QStringLiteral(".removed");

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

bool fail(QString *error, const QString &why)
{
    if (error)
        *error = why;
    return false;
}

QString clean(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// `path` is `dir` or inside it (case ignored on Windows, as its file system does).
bool within(const QString &path, const QString &dir)
{
    const Qt::CaseSensitivity cs =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    const QString p = clean(path), d = clean(dir);
    return p.compare(d, cs) == 0 || p.startsWith(d + QLatin1Char('/'), cs);
}

bool isArchive(const QString &path)
{
    const QString lower = path.toLower();
    for (const char *ext : {".zip", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".txz", ".tar.bz2", ".tar.zst"})
        if (lower.endsWith(QLatin1String(ext)))
            return true;
    return false;
}

// Unpacks `archive` into `into`: every entry checked first (no absolute
// paths, no drive, no ".."), and the size, file count and time capped
// (Archive). An archive with a link in it is refused before anything is
// written (Archive::Limits::allowSymlinks stays off); inspect() still looks
// for links in a plugin folder given as a folder.
bool unpack(const QString &archive, const QString &into, QString *error, Archive::Progress *progress)
{
    // On the GUI thread it may take a while and nothing is stuck: the
    // watchdog waits. On InstallJob's worker the GUI thread keeps running
    // scripts, so the watchdog keeps counting (ushellnt-msg has none).
    std::optional<Watchdog::Busy> busy;
    if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread())
        busy.emplace();
    return Archive::unpack(archive, into, Archive::Limits(), error, progress);
}

// A link anywhere in the folder (a symbolic link, a junction), or "".
QString firstLink(const QString &folder)
{
    QDirIterator it(folder, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        if (fi.isSymLink() || fi.isJunction() || fi.isShortcut())
            return QDir(folder).relativeFilePath(fi.filePath());
    }
    return QString();
}

// Copies a folder of plain files into `to` (made); false on the first failure.
bool copyTree(const QString &from, const QString &to)
{
    if (!QDir().mkpath(to))
        return false;
    QDirIterator it(from, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo fi = it.fileInfo();
        if (fi.isSymLink() || fi.isJunction())
            return false; // inspect() refuses them; nothing follows one here
        const QString target = QDir(to).absoluteFilePath(QDir(from).relativeFilePath(path));
        if (fi.isDir() ? !QDir().mkpath(target) : !QFile::copy(path, target))
            return false;
    }
    return true;
}

// A folder moved; copied (and the original deleted) when a rename is refused.
bool moveFolder(const QString &from, const QString &to)
{
    if (QDir().rename(from, to))
        return true;
    if (!copyTree(from, to)) {
        Archive::removeTree(to);
        return false;
    }
    if (!Archive::removeTree(from)) {
        // Some file there is in use: leave the original whole, drop the copy.
        Archive::removeTree(to);
        return false;
    }
    return true;
}

QString described(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    const QJsonObject o = v.toObject();
    return o.value(QStringLiteral("en")).toString(o.isEmpty() ? QString() : o.begin().value().toString());
}

void nameTheApplication()
{
    // The shell's names, so AppDataLocation is the shell's folder.
    QCoreApplication::setApplicationName(QStringLiteral("uShellNT"));
    QCoreApplication::setOrganizationName(QStringLiteral("uShellNT"));
    ShellState::usePortable();
}

// Asks a running shell to look for plugins again; quiet when none runs.
void tellShell()
{
    QLocalSocket socket;
    if (!Control::connectToShell(socket, 1000)) {
        out() << "µShellNT is not running: it finds the change when it starts.\n";
        return;
    }
    const QJsonArray args{QStringLiteral("plugins"), QStringLiteral("rescan")};
    socket.write(QJsonDocument(QJsonObject{{QStringLiteral("args"), args}}).toJson(QJsonDocument::Compact) + '\n');
    socket.flush();
    QByteArray line;
    while (!line.endsWith('\n') && (socket.bytesAvailable() > 0 || socket.waitForReadyRead(10000)))
        line += socket.readAll();
    const QString answer = QJsonDocument::fromJson(line).object().value(QStringLiteral("output")).toString();
    if (!answer.isEmpty())
        out() << "µShellNT: " << answer << (answer.endsWith(QLatin1Char('\n')) ? "" : "\n");
}

bool confirmed(const QString &question)
{
    out() << question << " [y/N] ";
    out().flush();
    const QString answer = QTextStream(stdin).readLine().trimmed().toLower();
    return answer == QLatin1String("y") || answer == QLatin1String("yes");
}

int usage()
{
    err() << "Usage: ushellnt install <folder or archive> [--yes]\n"
             "       ushellnt remove <id> [--yes]\n";
    return 1;
}

int installCommand(const QStringList &args)
{
    const bool yes = args.contains(QStringLiteral("--yes")) || args.contains(QStringLiteral("-y"));
    QStringList positional;
    for (const QString &a : args.mid(1))
        if (!a.startsWith(QLatin1Char('-')))
            positional << a;
    if (positional.size() != 1)
        return usage();
    const QString dir = PluginInstall::userPluginDir();
    const PluginInstall::Offer o = PluginInstall::inspect(positional.first(), dir);
    if (!o.id.isEmpty()) {
        out() << o.name << " (" << o.id << ") " << o.version << ", a " << o.kind << "\n";
        if (!o.description.isEmpty())
            out() << "  " << o.description << "\n";
        if (o.asks.isEmpty())
            out() << "It asks for nothing.\n";
        else
            out() << "It asks to:\n";
        for (const QString &a : o.asks)
            out() << "  - " << a << "\n";
    }
    for (const QString &w : o.warnings)
        out() << "warning  " << w << "\n";
    for (const QString &p : o.problems)
        err() << "problem  " << p << "\n";
    if (!o.ok()) {
        err() << "Not installed.\n";
        return 1;
    }
    const QString shown = Scaffold::onDisk(dir);
    if (!yes && !confirmed(QStringLiteral("Install it into %1?").arg(shown))) {
        out() << "Not installed.\n";
        return 1;
    }
    QString error;
    if (!PluginInstall::install(o, dir, &error)) {
        err() << "Not installed: " << error << "\n";
        return 1;
    }
    out() << "Installed " << o.id << " into " << Scaffold::onDisk(QDir(dir).absoluteFilePath(o.id)) << "\n";
    out().flush();
    tellShell();
    return 0;
}

int removeCommand(const QStringList &args)
{
    const bool yes = args.contains(QStringLiteral("--yes")) || args.contains(QStringLiteral("-y"));
    QStringList positional;
    for (const QString &a : args.mid(1))
        if (!a.startsWith(QLatin1Char('-')))
            positional << a;
    if (positional.size() != 1)
        return usage();
    const QString id = positional.first();
    const QString dir = PluginInstall::userPluginDir();
    if (PluginInstall::folderOf(id, dir).isEmpty()) {
        if (PluginInstall::reserved(id))
            err() << id << " comes with µShellNT: turn it off in the plugin index instead.\n";
        else
            err() << "No plugin " << id << " in " << Scaffold::onDisk(dir) << "\n";
        return 1;
    }
    if (!yes && !confirmed(QStringLiteral("Remove %1?").arg(id))) {
        out() << "Not removed.\n";
        return 1;
    }
    QString error;
    if (!PluginInstall::remove(id, dir, &error)) {
        err() << "Not removed: " << error << "\n";
        return 1;
    }
    const QString kept = QDir(dir).absoluteFilePath(kRemoved + QLatin1Char('/') + id);
    out() << "Removed " << id << ". Kept in " << Scaffold::onDisk(kept) << " until the next removal of it:\n"
          << "  ushellnt install \"" << Scaffold::onDisk(kept) << "\" puts it back.\n";
    out().flush();
    tellShell();
    return 0;
}

} // namespace

namespace PluginInstall {

QString userPluginDir()
{
    const QString data = ShellState::portable() ? ShellState::portableDir()
                                                : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(data).absoluteFilePath(QStringLiteral("plugins"));
}

bool reserved(const QString &id)
{
    return id.startsWith(QLatin1String("ushellnt."));
}

QString reservedReason()
{
    return QStringLiteral("ushellnt.* ids are kept for the plugins that come with µShellNT");
}

QString folderOf(const QString &id, const QString &userDir)
{
    const QDir dir(userDir);
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\')) || id.startsWith(QLatin1Char('.')))
        return QString();
    QString byName;
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (name.startsWith(QLatin1Char('.')))
            continue; // .removed, .installing-*
        const QString folder = dir.absoluteFilePath(name);
        Manifest m;
        QString error;
        if (Manifest::read(folder, &m, &error) && m.id == id)
            return folder;
        if (name == id)
            byName = folder; // a broken manifest: the folder's name stands in
    }
    return byName;
}

Offer inspect(const QString &path, const QString &userDir, Archive::Progress *progress)
{
    Offer o;
    o.given = path;
    // The administrator's policy (DisablePluginInstall): nothing is
    // unpacked when nothing may be installed.
    const Policy::Rules policy = Policy::current();
    if (policy.pluginInstallOff) {
        o.problems << policy.installRefusal(QString());
        return o;
    }
    QString local = path;
    const QUrl url(path);
    if (url.isLocalFile()) {
        local = url.toLocalFile();
    } else if (path.contains(QLatin1String("://"))) {
        o.problems << QStringLiteral("only files on this computer can be installed - nothing is downloaded");
        return o;
    }
    const QFileInfo fi(local);
    QString root;
    if (!fi.exists()) {
        o.problems << QStringLiteral("no file or folder %1").arg(QDir::toNativeSeparators(local));
        return o;
    }
    if (fi.isFile()) {
        if (!isArchive(local)) {
            o.problems << QStringLiteral("%1 is neither a plugin folder nor an archive (.zip, .tar.gz, ...)").arg(fi.fileName());
            return o;
        }
        // Removed without following links when the offer goes (a refused
        // archive may hold one; QTemporaryDir's own removal could walk in).
        o.unpacked = std::shared_ptr<QTemporaryDir>(new QTemporaryDir, [](QTemporaryDir *dir) {
            const QString path = dir->isValid() ? dir->path() : QString();
            delete dir;
            Archive::removeTree(path);
        });
        o.unpacked->setAutoRemove(false);
        QString error;
        if (!o.unpacked->isValid() || !unpack(local, o.unpacked->path(), &error, progress)) {
            o.problems << (error.isEmpty() ? QStringLiteral("no room to unpack it") : error);
            return o;
        }
        root = o.unpacked->path();
    } else {
        root = fi.absoluteFilePath();
    }

    // The plugin's folder: this one, or its only sub-folder with a manifest
    // (archives often have a folder of their own around the plugin).
    if (QFile::exists(QDir(root).absoluteFilePath(QStringLiteral("plugin.json")))) {
        o.folder = root;
    } else {
        QStringList found;
        for (const QString &name : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (QFile::exists(QDir(root).absoluteFilePath(name + QStringLiteral("/plugin.json"))))
                found << name;
        if (found.isEmpty()) {
            o.problems << QStringLiteral("no plugin in it (no plugin.json)");
            return o;
        }
        if (found.size() > 1) {
            o.problems << QStringLiteral("%1 plugins in it (%2): pick one of their folders").arg(found.size()).arg(found.join(QStringLiteral(", ")));
            return o;
        }
        o.folder = QDir(root).absoluteFilePath(found.first());
    }

    Manifest m;
    QString error;
    if (!Manifest::read(o.folder, &m, &error)) {
        o.problems << error;
        return o;
    }
    o.id = m.id;
    o.name = m.name().isEmpty() ? m.id : m.name();
    o.kind = m.kind;
    o.version = m.version;
    o.description = described(m.json.value(QStringLiteral("description")));
    o.permissions = m.json.value(QStringLiteral("permissions")).toObject();

    const Scaffold::Report r = Scaffold::check(o.folder);
    o.problems << r.problems;
    o.warnings << r.warnings;
    o.asks << r.asks;
    if (reserved(m.id))
        o.problems << QStringLiteral("its id %1: %2").arg(m.id, reservedReason());
    // DisablePlugins, AllowPlugins: one the shell would not load is not put in.
    if (const QString refusal = policy.installRefusal(m.id); !refusal.isEmpty())
        o.problems << refusal;
    const QString link = firstLink(o.folder);
    if (!link.isEmpty())
        o.problems << QStringLiteral("it has a link in it (%1): a plugin is plain files").arg(QDir::toNativeSeparators(link));
    if (!m.runsOn(currentPlatform()))
        o.warnings << QStringLiteral("it is not made for %1: it will be listed, not run").arg(currentPlatform());

    const QString removedDir = QDir(userDir).absoluteFilePath(kRemoved);
    if (within(o.folder, userDir) && !within(o.folder, removedDir)) {
        o.problems << QStringLiteral("it is in your plugin folder already");
        return o;
    }
    o.replaces = folderOf(m.id, userDir);
    const QString target = QDir(userDir).absoluteFilePath(m.id);
    if (o.replaces.isEmpty() && QFileInfo::exists(target))
        o.problems << QStringLiteral("%1 is there and holds something else").arg(QDir::toNativeSeparators(target));
    if (!o.replaces.isEmpty()) {
        Manifest old;
        QString oldError;
        o.warnings << (Manifest::read(o.replaces, &old, &oldError)
                           ? QStringLiteral("it replaces version %1 you have").arg(old.version)
                           : QStringLiteral("it replaces the one you have"));
    }
    return o;
}

bool install(const Offer &offer, const QString &userDir, QString *error)
{
    if (!offer.ok() || offer.id.isEmpty() || offer.folder.isEmpty())
        return fail(error, offer.problems.value(0, QStringLiteral("nothing to install")));
    if (!QDir().mkpath(userDir))
        return fail(error, QStringLiteral("cannot write in %1").arg(QDir::toNativeSeparators(userDir)));
    const QDir dir(userDir);
    // Copied beside it first: a half-copied plugin is never in the folder.
    const QString staging = dir.absoluteFilePath(QStringLiteral(".installing-") + offer.id);
    Archive::removeTree(staging);
    if (!copyTree(offer.folder, staging)) {
        Archive::removeTree(staging);
        return fail(error, QStringLiteral("cannot copy it into %1").arg(QDir::toNativeSeparators(userDir)));
    }
    const QString existing = folderOf(offer.id, userDir);
    if (!existing.isEmpty() && !remove(offer.id, userDir, error)) {
        Archive::removeTree(staging);
        return false;
    }
    const QString target = dir.absoluteFilePath(offer.id);
    if (!moveFolder(staging, target)) {
        Archive::removeTree(staging);
        if (!existing.isEmpty())
            restore(offer.id, userDir, nullptr);
        return fail(error, QStringLiteral("cannot put it in %1").arg(QDir::toNativeSeparators(target)));
    }
    return true;
}

bool remove(const QString &id, const QString &userDir, QString *error)
{
    const QString folder = folderOf(id, userDir);
    if (folder.isEmpty())
        return fail(error, reserved(id) ? QStringLiteral("%1 comes with µShellNT: it can be turned off, not removed").arg(id)
                                        : QStringLiteral("%1 is not in your plugin folder").arg(id));
    const QString removedDir = QDir(userDir).absoluteFilePath(kRemoved);
    if (!QDir().mkpath(removedDir))
        return fail(error, QStringLiteral("cannot write in %1").arg(QDir::toNativeSeparators(userDir)));
    const QString kept = QDir(removedDir).absoluteFilePath(id);
    Archive::removeTree(kept); // the one removed before
    if (!moveFolder(folder, kept))
        return fail(error, QStringLiteral("some of its files are in use (a provider runs?) - turn it off, start "
                                          "µShellNT again, then remove it"));
    return true;
}

bool restore(const QString &id, const QString &userDir, QString *error)
{
    // Putting one back is installing it again.
    if (const QString refusal = Policy::current().installRefusal(id); !refusal.isEmpty())
        return fail(error, refusal);
    const QString kept = QDir(userDir).absoluteFilePath(kRemoved + QLatin1Char('/') + id);
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\')) || !QFileInfo(kept).isDir())
        return fail(error, QStringLiteral("%1 was not removed").arg(id));
    if (!folderOf(id, userDir).isEmpty())
        return fail(error, QStringLiteral("%1 is installed again").arg(id));
    const QString target = QDir(userDir).absoluteFilePath(id);
    if (QFileInfo::exists(target))
        return fail(error, QStringLiteral("%1 is there and holds something else").arg(QDir::toNativeSeparators(target)));
    if (!moveFolder(kept, target))
        return fail(error, QStringLiteral("cannot put it back in %1").arg(QDir::toNativeSeparators(userDir)));
    return true;
}

QStringList removed(const QString &userDir)
{
    return QDir(QDir(userDir).absoluteFilePath(kRemoved)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
}

bool handles(const QString &command)
{
    return command == QLatin1String("install") || command == QLatin1String("remove");
}

int run(const QStringList &args)
{
    nameTheApplication();
    if (args.value(0) == QLatin1String("install"))
        return installCommand(args);
    if (args.value(0) == QLatin1String("remove"))
        return removeCommand(args);
    return usage();
}

} // namespace PluginInstall
