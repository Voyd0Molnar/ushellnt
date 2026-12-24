// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "manifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>

namespace {

const QStringList kKinds = {QStringLiteral("provider"), QStringLiteral("widget"),
                            QStringLiteral("surface"),  QStringLiteral("theme"),
                            QStringLiteral("command"),  QStringLiteral("language"),
                            QStringLiteral("panel")};

// A path inside the plugin folder: relative, no "..".
bool safeRelative(const QString &path)
{
    return !path.isEmpty() && QDir::isRelativePath(path) &&
           !path.split(QRegularExpression(QStringLiteral("[/\\\\]"))).contains(QStringLiteral(".."));
}

struct Version
{
    int major = 0, minor = 0, patch = 0;
    int parts = 0; // how many were written: "^1" has 1
};

bool parseVersion(QString text, Version *v)
{
    static const QRegularExpression re(QStringLiteral(R"(^(\d+)(?:\.(\d+))?(?:\.(\d+))?$)"));
    const auto m = re.match(text.trimmed());
    if (!m.hasMatch())
        return false;
    v->major = m.captured(1).toInt();
    v->minor = m.captured(2).toInt();
    v->patch = m.captured(3).toInt();
    v->parts = m.lastCapturedIndex();
    return true;
}

int compare(const Version &a, int major, int minor, int patch)
{
    if (a.major != major)
        return a.major < major ? -1 : 1;
    if (a.minor != minor)
        return a.minor < minor ? -1 : 1;
    if (a.patch != patch)
        return a.patch < patch ? -1 : 1;
    return 0;
}

// One comparator: "^1.2", "~1.2", ">=0.1", ">1", "<=2", "<2.0", "=1.2.3",
// "1.2.3". A range is one or two of them with a space between, all of which
// must hold - what sdk/schema/plugin.schema.json ("range") accepts, and
// what tools/check-plugin.py evaluates the same way.
bool comparatorIncludes(const QString &item, int major, int minor, int patch)
{
    Version v;
    for (const char *op : {">=", "<=", ">", "<", "="}) {
        const QLatin1StringView o(op);
        if (!item.startsWith(o))
            continue;
        if (!parseVersion(item.mid(o.size()), &v))
            return false;
        const int c = compare(v, major, minor, patch); // the bound against the version
        if (o == QLatin1String(">="))
            return c <= 0;
        if (o == QLatin1String("<="))
            return c >= 0;
        if (o == QLatin1String(">"))
            return c < 0;
        if (o == QLatin1String("<"))
            return c > 0;
        return c == 0;
    }
    if (item.startsWith(QLatin1Char('^'))) {
        if (!parseVersion(item.mid(1), &v) || compare(v, major, minor, patch) > 0)
            return false;
        // ^1.2 → <2.0.0;  ^0.1 → <0.2.0;  ^0.0.3 → <0.0.4
        if (v.major > 0 || v.parts == 1)
            return major == v.major;
        if (v.minor > 0 || v.parts == 2)
            return major == 0 && minor == v.minor;
        return major == 0 && minor == 0 && patch == v.patch;
    }
    if (item.startsWith(QLatin1Char('~'))) {
        // ~1.2 and ~1.2.3 → <1.3.0;  ~1 → <2.0.0
        if (!parseVersion(item.mid(1), &v) || compare(v, major, minor, patch) > 0)
            return false;
        return v.parts == 1 ? major == v.major : major == v.major && minor == v.minor;
    }
    return parseVersion(item, &v) && compare(v, major, minor, patch) == 0;
}

} // namespace

bool rangeIncludes(const QString &range, int major, int minor, int patch)
{
    const QStringList items = range.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (items.isEmpty() || items.size() > 2)
        return false;
    for (const QString &item : items)
        if (!comparatorIncludes(item, major, minor, patch))
            return false;
    return true;
}

QString currentPlatform()
{
#ifdef Q_OS_WIN
    return QStringLiteral("windows");
#else
    return QStringLiteral("linux");
#endif
}

namespace {
QString g_language; // Manifest::setLanguage
}

void Manifest::setLanguage(const QString &code)
{
    g_language = code;
}

QString Manifest::name(const QString &language) const
{
    const QJsonValue n = json.value(QStringLiteral("name"));
    if (n.isString())
        return n.toString();
    const QJsonObject names = n.toObject();
    const QString lang = !language.isEmpty() ? language
                         : !g_language.isEmpty() ? g_language
                                                 : QLocale().name().section(QLatin1Char('_'), 0, 0);
    if (names.contains(lang))
        return names.value(lang).toString();
    return names.value(QStringLiteral("en")).toString(id);
}

QUrl Manifest::qmlUrl() const
{
    const QString qml = entry.value(QStringLiteral("qml")).toString();
    return qml.isEmpty() ? QUrl() : QUrl::fromLocalFile(QDir(folder).absoluteFilePath(qml));
}

QString Manifest::tokensPath() const
{
    const QString tokens = entry.value(QStringLiteral("tokens")).toString();
    return tokens.isEmpty() ? QString() : QDir(folder).absoluteFilePath(tokens);
}

QVariantMap Manifest::settingDefaults() const
{
    QVariantMap defaults;
    const QJsonObject settings = json.value(QStringLiteral("settings")).toObject();
    for (auto it = settings.begin(); it != settings.end(); ++it)
        defaults.insert(it.key(), it->toObject().value(QStringLiteral("default")).toVariant());
    return defaults;
}

bool Manifest::runsOn(const QString &platform) const
{
    const QJsonArray platforms = json.value(QStringLiteral("platforms")).toArray();
    return platforms.isEmpty() || platforms.contains(platform);
}

bool Manifest::read(const QString &folder, Manifest *out, QString *error)
{
    QFile file(QDir(folder).absoluteFilePath(QStringLiteral("plugin.json")));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read plugin.json");
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!doc.isObject()) {
        *error = QStringLiteral("plugin.json is not valid JSON: %1").arg(parseError.errorString());
        return false;
    }

    Manifest m;
    m.folder = QFileInfo(folder).absoluteFilePath();
    m.json = doc.object();
    m.id = m.json.value(QStringLiteral("id")).toString();
    m.kind = m.json.value(QStringLiteral("kind")).toString();
    m.version = m.json.value(QStringLiteral("version")).toString();
    m.api = m.json.value(QStringLiteral("api")).toString();
    m.entry = m.json.value(QStringLiteral("entry")).toObject();

    static const QRegularExpression idRe(QStringLiteral(R"(^[a-z][a-z0-9-]*(\.[a-z][a-z0-9-]*)+$)"));
    if (m.json.value(QStringLiteral("manifest")).toInt() != 1) {
        *error = QStringLiteral("unknown manifest format (\"manifest\" must be 1)");
    } else if (!idRe.match(m.id).hasMatch()) {
        *error = QStringLiteral("invalid id \"%1\"").arg(m.id);
    } else if (!kKinds.contains(m.kind)) {
        *error = QStringLiteral("unknown kind \"%1\"").arg(m.kind);
    } else if (m.api.isEmpty() || !rangeIncludes(m.api, kApiMajor, kApiMinor, kApiPatch)) {
        *error = QStringLiteral("needs core API %1, this core is %2.%3.%4")
                     .arg(m.api.isEmpty() ? QStringLiteral("(none)") : m.api)
                     .arg(kApiMajor).arg(kApiMinor).arg(kApiPatch);
    } else if (m.entry.isEmpty()) {
        *error = QStringLiteral("no entry");
    } else {
        for (const char *key : {"qml", "tokens", "translations"}) {
            const QString path = m.entry.value(QLatin1String(key)).toString();
            if (path.isEmpty())
                continue;
            if (!safeRelative(path))
                *error = QStringLiteral("entry.%1 must be a path inside the plugin folder").arg(QLatin1String(key));
            else if (!QFileInfo::exists(QDir(m.folder).absoluteFilePath(path)))
                *error = QStringLiteral("entry.%1 \"%2\" does not exist").arg(QLatin1String(key), path);
            if (!error->isEmpty())
                break;
        }
    }
    if (!error->isEmpty())
        return false;
    *out = m;
    return true;
}
