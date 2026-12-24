// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "scaffold.h"

#include "control.h"
#include "manifest.h"
#include "plugininstall.h"
#include "shellstate.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>

#include <string>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <appmodel.h>
#endif

namespace {

const char kRoot[] = ":/templates";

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

bool matches(const char *pattern, const QString &text)
{
    return QRegularExpression(QString::fromLatin1(pattern)).match(text).hasMatch();
}

// The schema's patterns (sdk/schema/plugin.schema.json).
const char kIdRe[] = R"(^[a-z][a-z0-9-]*(\.[a-z][a-z0-9-]*)+$)";
const char kSemverRe[] = R"(^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-[0-9A-Za-z.-]+)?$)";
const char kRangeRe[] = R"(^(\^|~|>=|<=|>|<|=)?[0-9]+(\.[0-9]+){0,2}( +(>=|<=|>|<)[0-9]+(\.[0-9]+){0,2})?$)";
const char kServiceRe[] = R"(^[a-z][a-z0-9-]*(\.[a-z][a-z0-9-]*)*$)";
const char kHostRe[] = R"(^(\*\.)?[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$)";
const char kSpdxRe[] = R"(^\(?[A-Za-z0-9.+-]+(:[A-Za-z0-9.+-]+)?( +(AND|OR|WITH) +\(?[A-Za-z0-9.+-]+\)?)*\)?$)";

// A JSON string's content - also a valid string in QML and JavaScript.
QString jsonEscaped(const QString &text)
{
    const QByteArray quoted = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact); // ["…"]
    return QString::fromUtf8(quoted.mid(2, quoted.size() - 4));
}

// A path inside the plugin folder: relative, no "..", no drive.
bool inside(const QString &path)
{
    return !path.isEmpty() && !path.startsWith(QLatin1Char('/')) && !path.contains(QLatin1Char('\\')) &&
           !path.contains(QLatin1String("..")) && !matches("^[A-Za-z]:", path);
}

bool localized(const QJsonValue &v)
{
    if (v.isString())
        return !v.toString().isEmpty();
    const QJsonObject o = v.toObject();
    if (!v.isObject() || !o.value(QStringLiteral("en")).isString())
        return false;
    for (auto it = o.begin(); it != o.end(); ++it)
        if (!matches(R"(^[a-z]{2,3}(-[A-Z]{2})?$)", it.key()) || !it->isString() || it->toString().isEmpty())
            return false;
    return true;
}

void nameTheApplication()
{
    // The shell's names, so AppDataLocation is the shell's folder.
    QCoreApplication::setApplicationName(QStringLiteral("uShellNT"));
    QCoreApplication::setOrganizationName(QStringLiteral("uShellNT"));
    ShellState::usePortable();
}

int usage()
{
    err() << "Usage: ushellnt new <kind> <id> [--name <text>] [--into <folder>] [--license <spdx>]\n"
             "       ushellnt check [<folder>...]\n"
             "       ushellnt dev <folder> | off\n"
             "Kinds: " << Scaffold::kinds().join(QStringLiteral(", ")) << "\n";
    return 1;
}

int create(const QStringList &args)
{
    QString name, into, license = QStringLiteral("MPL-2.0");
    bool official = false;
    QStringList positional;
    for (qsizetype i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        QString *target = a == QLatin1String("--name")      ? &name
                          : a == QLatin1String("--into")    ? &into
                          : a == QLatin1String("--license") ? &license
                                                            : nullptr;
        if (target) {
            if (i + 1 >= args.size())
                return usage();
            *target = args.at(++i);
        } else if (a == QLatin1String("--official")) {
            official = true;
        } else if (a.startsWith(QLatin1String("--"))) {
            err() << "unknown option " << a << "\n";
            return usage();
        } else {
            positional << a;
        }
    }
    if (positional.size() != 2)
        return usage();
    const QString kind = positional.at(0);
    const QString id = positional.at(1);

    if (!Scaffold::kinds().contains(kind)) {
        err() << "no template for \"" << kind << "\": " << Scaffold::kinds().join(QStringLiteral(", ")) << "\n";
        return 1;
    }
    if (!matches(kIdRe, id)) {
        err() << "\"" << id << "\" is not a plugin id: lowercase words with dots, e.g. myname.clock\n";
        return 1;
    }
    if (id.startsWith(QLatin1String("ushellnt.")) && !official) {
        err() << "ids in ushellnt.* are for the plugins that come with µShellNT: pick your own, e.g. myname."
              << id.mid(9) << "\n";
        return 1;
    }
    if (name.isEmpty())
        name = Scaffold::nameFor(id);
    if (name.size() > 64 || matches(R"([\x00-\x1f\x7f])", name)) {
        err() << "--name: one line, at most 64 characters\n";
        return 1;
    }
    if (!matches(kSpdxRe, license)) {
        err() << "--license: an SPDX licence id or expression, e.g. MPL-2.0, MIT, GPL-3.0-or-later\n";
        return 1;
    }

    const QString parent = into.isEmpty() ? Scaffold::userPluginDir() : QDir::current().absoluteFilePath(into);
    const QString folder = QDir(parent).absoluteFilePath(id);
    if (QDir(folder).exists() && !QDir(folder).isEmpty()) {
        err() << Scaffold::onDisk(folder) << " is not empty: nothing was written\n";
        return 1;
    }

    const QString source = QString::fromLatin1(kRoot) + QLatin1Char('/') + kind;
    QStringList written;
    QDirIterator it(source, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString from = it.next();
        const QString relative = from.mid(source.size() + 1);
        QFile in(from);
        if (!in.open(QIODevice::ReadOnly))
            continue;
        const QString text = Scaffold::fill(QString::fromUtf8(in.readAll()), relative, id, name, license);
        const QString to = QDir(folder).absoluteFilePath(relative);
        QSaveFile file(to);
        if (!QDir().mkpath(QFileInfo(to).absolutePath()) || !file.open(QIODevice::WriteOnly) ||
            file.write(text.toUtf8()) < 0 || !file.commit()) {
            err() << "cannot write " << QDir::toNativeSeparators(to) << "\n";
            return 1;
        }
        written << relative;
    }
    written.sort();

    // What was made must pass its own check; a template that falls behind
    // the shell is a bug here, not the author's.
    const Scaffold::Report report = Scaffold::check(folder);
    for (const QString &p : report.problems)
        err() << "problem: " << p << "\n";
    if (!report.problems.isEmpty())
        return 1;

    const QString shown = Scaffold::onDisk(folder);
    out() << "Made " << kind << " \"" << name << "\" (" << id << ") in\n  " << shown << "\n"
          << "Files: " << written.join(QStringLiteral(", ")) << "\n\nNext:\n"
          << "  ushellnt check \"" << shown << "\"\n";
    if (kind == QLatin1String("provider"))
        out() << "  build it against µShellNT's SDK (find_package(UShellNT COMPONENTS SDK)): see its README.md\n";
    else
        out() << "  ushellnt dev \"" << shown << "\"   (try it in the running shell, loaded again on every save)\n";
    if (into.isEmpty())
        out() << "  µShellNT loads it for good at its next start, or now: ushellnt msg plugins rescan\n";
    else
        out() << "  µShellNT looks for plugins in " << Scaffold::onDisk(Scaffold::userPluginDir())
              << " (or set USHELLNT_PLUGIN_PATH to the folder above it)\n";
    out().flush();
    return 0;
}

int checkFolders(const QStringList &args)
{
    QStringList folders = args.mid(1);
    if (folders.isEmpty())
        folders << QStringLiteral(".");
    bool clean = true;
    for (const QString &folder : std::as_const(folders)) {
        const Scaffold::Report r = Scaffold::check(folder);
        const QString shown = QDir::toNativeSeparators(QFileInfo(folder).absoluteFilePath());
        if (r.problems.isEmpty())
            out() << "ok       " << shown << "\n";
        for (const QString &p : r.problems)
            out() << "problem  " << shown << ": " << p << "\n";
        for (const QString &w : r.warnings)
            out() << "warning  " << shown << ": " << w << "\n";
        for (const QString &a : r.asks)
            out() << "  asks to " << a << "\n";
        clean = clean && r.problems.isEmpty();
    }
    out().flush();
    return clean ? 0 : 1;
}

// `ushellnt dev <folder>`: checked here first (the problems said in full,
// with the file), then handed to the running shell, which watches it.
int dev(const QStringList &args)
{
    const QString what = args.value(1);
    if (args.size() > 2)
        return usage();
    QStringList ask{QStringLiteral("dev")};
    if (!what.isEmpty() && what != QLatin1String("off")) {
        const QString folder = QFileInfo(what).absoluteFilePath();
        const Scaffold::Report r = Scaffold::check(folder);
        for (const QString &w : r.warnings)
            out() << "warning  " << w << "\n";
        for (const QString &p : r.problems)
            err() << "problem  " << p << "\n";
        if (!r.problems.isEmpty()) {
            err() << "not loaded: the shell would refuse it\n";
            return 1;
        }
        ask << folder;
    } else if (!what.isEmpty()) {
        ask << what;
    }
    out().flush();
    QString answer;
    switch (Control::ask(ask, &answer)) {
    case Control::Answer::Done:
        out() << answer << "\n";
        out().flush();
        return 0;
    case Control::Answer::Failed:
        err() << answer << "\n";
        return 1;
    case Control::Answer::NotRunning:
        err() << "µShellNT is not running: start it, then ushellnt dev again\n";
        return 1;
    case Control::Answer::NoAnswer:
        err() << "µShellNT did not answer\n";
        return 1;
    }
    return 1;
}

} // namespace

namespace Scaffold {

bool handles(const QString &command)
{
    return command == QLatin1String("new") || command == QLatin1String("check") || command == QLatin1String("dev");
}

int run(const QStringList &args)
{
    nameTheApplication();
    if (args.value(0) == QLatin1String("new"))
        return create(args);
    if (args.value(0) == QLatin1String("check"))
        return checkFolders(args);
    if (args.value(0) == QLatin1String("dev"))
        return dev(args);
    return usage();
}

QStringList kinds()
{
    return QDir(QString::fromLatin1(kRoot)).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
}

QString userPluginDir()
{
    return PluginInstall::userPluginDir();
}

// In the Store package Windows keeps what the program writes under
// %APPDATA% in the package's own copy (ShellState::packaged()): an editor,
// which runs outside the package, finds the files there. The path as the
// user can open it.
QString onDisk(const QString &path)
{
#ifdef Q_OS_WIN
    if (!ShellState::packaged())
        return QDir::toNativeSeparators(path);
    UINT32 length = 0;
    if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER || length == 0)
        return QDir::toNativeSeparators(path);
    std::wstring family(length, L'\0');
    if (GetCurrentPackageFamilyName(&length, family.data()) != ERROR_SUCCESS)
        return QDir::toNativeSeparators(path);
    family.resize(length - 1); // without the terminating zero
    const QString roaming = QDir::cleanPath(QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")));
    const QString local = QDir::cleanPath(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")));
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (roaming.isEmpty() || local.isEmpty() || !clean.startsWith(roaming + QLatin1Char('/'), Qt::CaseInsensitive))
        return QDir::toNativeSeparators(path);
    const QString copy = local + QStringLiteral("/Packages/") + QString::fromStdWString(family) +
                         QStringLiteral("/LocalCache/Roaming") + clean.mid(roaming.size());
    return QDir::toNativeSeparators(QFileInfo::exists(copy) ? copy : path);
#else
    return QDir::toNativeSeparators(path);
#endif
}

QString nameFor(const QString &id)
{
    QString last = id.section(QLatin1Char('.'), -1);
    last.replace(QLatin1Char('-'), QLatin1Char(' '));
    if (!last.isEmpty())
        last[0] = last[0].toUpper();
    return last;
}

QString typeFor(const QString &id)
{
    QString type;
    for (QString word : id.section(QLatin1Char('.'), -1).split(QLatin1Char('-'), Qt::SkipEmptyParts)) {
        word[0] = word[0].toUpper();
        type += word;
    }
    if (type.isEmpty() || !type[0].isLetter())
        type.prepend(QStringLiteral("Plugin"));
    return type;
}

QString libraryFor(const QString &id)
{
    QString lib = id;
    lib.replace(QLatin1Char('.'), QLatin1Char('_')).replace(QLatin1Char('-'), QLatin1Char('_'));
    return lib;
}

QString fill(QString text, const QString &fileName, const QString &id, const QString &name, const QString &license)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    const bool quoted = suffix == QLatin1String("json") || suffix == QLatin1String("qml") || suffix == QLatin1String("js");
    text.replace(QLatin1String("@ID@"), id);
    text.replace(QLatin1String("@NAME@"), quoted ? jsonEscaped(name) : name);
    text.replace(QLatin1String("@TYPE@"), typeFor(id));
    text.replace(QLatin1String("@LIB@"), libraryFor(id));
    text.replace(QLatin1String("@LICENSE@"), license);
    text.replace(QLatin1String("@API@"), QStringLiteral("^%1.%2").arg(kApiMajor).arg(kApiMinor));
    return text;
}

Report check(const QString &folderPath)
{
    Report r;
    const QString folder = QFileInfo(folderPath).absoluteFilePath();
    Manifest m;
    QString error;
    if (!Manifest::read(folder, &m, &error)) {
        r.problems << error;
        return r;
    }
    const QJsonObject &j = m.json;
    const QDir dir(folder);
    auto file = [&](const QString &where, const QString &path) {
        if (!inside(path))
            r.problems << QStringLiteral("%1: \"%2\" must be a path inside the plugin's folder").arg(where, path);
        else if (!QFileInfo::exists(dir.absoluteFilePath(path)))
            r.problems << QStringLiteral("%1: \"%2\" does not exist").arg(where, path);
    };

    static const QStringList keys = {
        QStringLiteral("$schema"),  QStringLiteral("manifest"),    QStringLiteral("id"),       QStringLiteral("name"),
        QStringLiteral("description"), QStringLiteral("version"),  QStringLiteral("api"),      QStringLiteral("kind"),
        QStringLiteral("license"),  QStringLiteral("authors"),     QStringLiteral("homepage"), QStringLiteral("platforms"),
        QStringLiteral("entry"),    QStringLiteral("process"),     QStringLiteral("provides"), QStringLiteral("requires"),
        QStringLiteral("optional"), QStringLiteral("permissions"), QStringLiteral("widget"),   QStringLiteral("panel"),
        QStringLiteral("cards"),    QStringLiteral("surface"),     QStringLiteral("settings")};
    for (auto it = j.begin(); it != j.end(); ++it)
        if (!keys.contains(it.key()))
            r.problems << QStringLiteral("unknown key \"%1\"").arg(it.key());

    // What every plugin has.
    if (!localized(j.value(QStringLiteral("name"))))
        r.problems << QStringLiteral("name: a text, or { \"en\": …, other languages … }");
    if (j.contains(QStringLiteral("description")) && !localized(j.value(QStringLiteral("description"))))
        r.problems << QStringLiteral("description: a text, or { \"en\": …, other languages … }");
    if (!matches(kSemverRe, m.version))
        r.problems << QStringLiteral("version \"%1\": major.minor.patch, e.g. 0.1.0").arg(m.version);
    if (j.value(QStringLiteral("license")).toString().isEmpty())
        r.problems << QStringLiteral("license: the plugin's SPDX licence id, e.g. MPL-2.0");
    for (const QJsonValue &p : j.value(QStringLiteral("platforms")).toArray())
        if (p.toString() != QLatin1String("windows") && p.toString() != QLatin1String("linux"))
            r.problems << QStringLiteral("platforms: \"windows\" or \"linux\", not \"%1\"").arg(p.toString());
    if (dir.dirName() != m.id)
        r.warnings << QStringLiteral("the folder is called \"%1\": name it after the id, \"%2\"").arg(dir.dirName(), m.id);
    if (m.id.startsWith(QLatin1String("ushellnt.")))
        r.warnings << QStringLiteral("ids in ushellnt.* are for the plugins that come with µShellNT");

    // What each kind needs.
    const QJsonObject entry = m.entry;
    auto needEntry = [&](const char *key) {
        if (!entry.contains(QLatin1String(key)))
            r.problems << QStringLiteral("a %1 needs entry.%2").arg(m.kind, QLatin1String(key));
    };
    if (m.kind == QLatin1String("widget")) {
        needEntry("qml");
        const QJsonArray sizes = j.value(QStringLiteral("widget")).toObject().value(QStringLiteral("sizes")).toArray();
        if (sizes.isEmpty())
            r.problems << QStringLiteral("a widget needs widget.sizes, e.g. [\"1x1\"]");
        for (const QJsonValue &s : sizes)
            if (!matches(R"(^[1-8]x[1-4]$)", s.toString()))
                r.problems << QStringLiteral("widget.sizes: \"%1\" is not columns x rows (1x1 … 8x4)").arg(s.toString());
        const QString popover = j.value(QStringLiteral("widget")).toObject().value(QStringLiteral("popover")).toString();
        if (!popover.isEmpty())
            file(QStringLiteral("widget.popover"), popover);
    } else if (m.kind == QLatin1String("surface")) {
        needEntry("qml");
        if (j.value(QStringLiteral("surface")).toObject().value(QStringLiteral("type")).toString().isEmpty())
            r.problems << QStringLiteral("a surface needs surface.type, e.g. \"dock\"");
    } else if (m.kind == QLatin1String("panel")) {
        needEntry("qml");
    } else if (m.kind == QLatin1String("theme")) {
        needEntry("tokens");
        QFile tokens(dir.absoluteFilePath(entry.value(QStringLiteral("tokens")).toString()));
        QJsonParseError parse;
        if (tokens.open(QIODevice::ReadOnly) && !QJsonDocument::fromJson(tokens.readAll(), &parse).isObject())
            r.problems << QStringLiteral("%1 is not a JSON object: %2").arg(tokens.fileName(), parse.errorString());
    } else if (m.kind == QLatin1String("language")) {
        needEntry("translations");
    } else if (m.kind == QLatin1String("provider")) {
        needEntry("library");
        if (j.value(QStringLiteral("provides")).toArray().isEmpty())
            r.problems << QStringLiteral("a provider needs provides: [{ \"service\": …, \"version\": \"1.0\" }]");
    }
    if (entry.contains(QStringLiteral("library")) && !matches("^[A-Za-z0-9_-]+$", entry.value(QStringLiteral("library")).toString()))
        r.problems << QStringLiteral("entry.library: the library's base name, without lib… or .dll");
    if (j.contains(QStringLiteral("process")) && m.kind != QLatin1String("provider"))
        r.problems << QStringLiteral("process: only for providers");

    // Services.
    for (const QJsonValue &v : j.value(QStringLiteral("provides")).toArray()) {
        const QJsonObject p = v.toObject();
        if (!matches(kServiceRe, p.value(QStringLiteral("service")).toString()) ||
            !matches(R"(^[0-9]+\.[0-9]+$)", p.value(QStringLiteral("version")).toString()))
            r.problems << QStringLiteral("provides: each { \"service\": \"power\", \"version\": \"1.0\" }");
    }
    for (const char *key : {"requires", "optional"}) {
        const QJsonObject ranges = j.value(QLatin1String(key)).toObject();
        for (auto it = ranges.begin(); it != ranges.end(); ++it)
            if (!matches(kServiceRe, it.key()) || !matches(kRangeRe, it->toString()))
                r.problems << QStringLiteral("%1: \"%2\": \"%3\" - a service and a range, e.g. \"media\": \"^1\"")
                                  .arg(QLatin1String(key), it.key(), it->toString());
    }

    // Control Center cards.
    for (const QJsonValue &v : j.value(QStringLiteral("cards")).toArray()) {
        const QJsonObject c = v.toObject();
        const QString id = c.value(QStringLiteral("id")).toString();
        if (!matches("^[a-z][a-z0-9-]*$", id))
            r.problems << QStringLiteral("cards: id \"%1\": lowercase letters, digits and -").arg(id);
        file(QStringLiteral("cards/%1").arg(id), c.value(QStringLiteral("qml")).toString());
        if (c.contains(QStringLiteral("name")) && !localized(c.value(QStringLiteral("name"))))
            r.problems << QStringLiteral("cards/%1: name: a text, or { \"en\": … }").arg(id);
    }

    // Permissions, and what they mean to the user (the words of the
    // plugin index, shortened).
    const QJsonObject perms = j.value(QStringLiteral("permissions")).toObject();
    static const QStringList permKeys = {QStringLiteral("network"), QStringLiteral("secrets"), QStringLiteral("launch"),
                                         QStringLiteral("processes"), QStringLiteral("windows"), QStringLiteral("files"),
                                         QStringLiteral("system")};
    for (auto it = perms.begin(); it != perms.end(); ++it)
        if (!permKeys.contains(it.key()))
            r.problems << QStringLiteral("permissions: unknown \"%1\" (%2)").arg(it.key(), permKeys.join(QStringLiteral(", ")));
    for (const QJsonValue &h : perms.value(QStringLiteral("network")).toArray()) {
        if (!matches(kHostRe, h.toString()))
            r.problems << QStringLiteral("permissions.network: \"%1\" is not a host name").arg(h.toString());
        else
            r.asks << QStringLiteral("connect to %1").arg(h.toString());
    }
    for (const char *key : {"secrets", "launch", "processes", "windows"}) {
        const QJsonValue v = perms.value(QLatin1String(key));
        if (!v.isUndefined() && !v.isBool())
            r.problems << QStringLiteral("permissions.%1: true or false").arg(QLatin1String(key));
    }
    if (perms.value(QStringLiteral("secrets")).toBool())
        r.asks << QStringLiteral("keep its own secrets (API keys, tokens)");
    if (perms.value(QStringLiteral("launch")).toBool())
        r.asks << QStringLiteral("open apps, files and web pages");
    if (perms.value(QStringLiteral("windows")).toBool())
        r.asks << QStringLiteral("close, move and hide other apps' windows");
    if (perms.value(QStringLiteral("processes")).toBool())
        r.asks << QStringLiteral("run programs and read their output");
    static const QStringList folders = {QStringLiteral("home"), QStringLiteral("documents"), QStringLiteral("downloads"),
                                        QStringLiteral("pictures"), QStringLiteral("music"), QStringLiteral("videos"),
                                        QStringLiteral("config")};
    for (const QJsonValue &f : perms.value(QStringLiteral("files")).toArray()) {
        if (!folders.contains(f.toString()))
            r.problems << QStringLiteral("permissions.files: \"%1\" is not one of %2").arg(f.toString(), folders.join(QStringLiteral(", ")));
        else
            r.asks << QStringLiteral("read files in your %1 folder").arg(f.toString());
    }
    static const QStringList system = {QStringLiteral("location"), QStringLiteral("microphone"), QStringLiteral("camera"),
                                       QStringLiteral("notifications")};
    for (const QJsonValue &s : perms.value(QStringLiteral("system")).toArray()) {
        if (!system.contains(s.toString()))
            r.problems << QStringLiteral("permissions.system: \"%1\" is not one of %2").arg(s.toString(), system.join(QStringLiteral(", ")));
        else
            r.asks << QStringLiteral("use your %1 (you turn it on in Windows' privacy settings)").arg(s.toString());
    }

    // Settings: the settings page is built from them.
    static const QStringList types = {QStringLiteral("string"), QStringLiteral("integer"), QStringLiteral("number"),
                                      QStringLiteral("boolean"), QStringLiteral("enum"), QStringLiteral("color"),
                                      QStringLiteral("secret")};
    const QJsonObject settings = j.value(QStringLiteral("settings")).toObject();
    for (auto it = settings.begin(); it != settings.end(); ++it) {
        const QJsonObject s = it->toObject();
        const QString type = s.value(QStringLiteral("type")).toString();
        const QString where = QStringLiteral("settings.%1").arg(it.key());
        if (!matches("^[a-z][A-Za-z0-9]*$", it.key()))
            r.problems << QStringLiteral("%1: a setting's key is camelCase letters and digits").arg(where);
        if (!types.contains(type))
            r.problems << QStringLiteral("%1: type is one of %2").arg(where, types.join(QStringLiteral(", ")));
        if (!localized(s.value(QStringLiteral("title"))))
            r.problems << QStringLiteral("%1: needs a title").arg(where);
        if (type == QLatin1String("enum") && s.value(QStringLiteral("options")).toArray().isEmpty())
            r.problems << QStringLiteral("%1: an enum needs options: [{ \"value\": …, \"title\": … }]").arg(where);
        if (type == QLatin1String("secret") && s.contains(QStringLiteral("default")))
            r.problems << QStringLiteral("%1: a secret has no default").arg(where);
        if (type == QLatin1String("secret") && !perms.value(QStringLiteral("secrets")).toBool())
            r.problems << QStringLiteral("%1: a secret setting needs permissions.secrets").arg(where);
    }
    return r;
}

} // namespace Scaffold
