// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "fonts.h"

#include "edition.h"
#include "hermetic.h"
#include "shellstate.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QSettings>
#include <QtGlobal>


#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcFonts, "ushellnt.fonts")

namespace Fonts {

namespace {

QStringList &loaded()
{
    static QStringList families;
    return families;
}

// Each bundled file's families (loadBundled()).
QHash<QString, QStringList> &fileFamilies()
{
    static QHash<QString, QStringList> files;
    return files;
}

QString bundledDir()
{
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("fonts"));
}

// --- The GitHub edition's install into Windows ("fonts-install") ---------
//
// The same as Windows' own "Install" for one user: the file copied into
// %LOCALAPPDATA%\Microsoft\Windows\Fonts, a value under HKCU's Fonts key
// naming it, AddFontResource and WM_FONTCHANGE so open apps see it. What
// was done is kept in <state>/fonts-installed.json - each file, whether we
// copied it (a file already there is not ours to delete) and the value the
// registry had before - so uninstall puts back exactly that.
//
// USHELLNT_FONTS_DRYRUN names a folder standing for Windows in tests: the
// fonts go to <folder>/Fonts, the registry values to <folder>/fonts-key.json;
// no AddFontResource, no broadcast.
const QString kFontsKey = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts");

QString dryRun()
{
    return Hermetic::file("USHELLNT_FONTS_DRYRUN", QStringLiteral("windows"));
}

const QString kBundledRecord = QStringLiteral("fonts-installed.json");

QString recordFile(const QString &record)
{
    return QDir(ShellState::dir()).absoluteFilePath(record);
}

QJsonObject readJson(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

bool writeJson(const QString &file, const QJsonObject &o)
{
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

QString userFontDir()
{
    if (!dryRun().isEmpty())
        return QDir(dryRun()).absoluteFilePath(QStringLiteral("Fonts"));
    return QDir(qEnvironmentVariable("LOCALAPPDATA")).absoluteFilePath(QStringLiteral("Microsoft/Windows/Fonts"));
}

// A value of the Fonts key: null when it is not there.
QJsonValue keyValue(const QString &name)
{
    if (!dryRun().isEmpty()) {
        const QJsonObject key = readJson(QDir(dryRun()).absoluteFilePath(QStringLiteral("fonts-key.json")));
        return key.contains(name) ? key.value(name) : QJsonValue(QJsonValue::Null);
    }
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    QSettings key(kFontsKey, QSettings::NativeFormat);
    return key.contains(name) ? QJsonValue(key.value(name).toString()) : QJsonValue(QJsonValue::Null);
#else
    Q_UNUSED(name)
    return QJsonValue(QJsonValue::Null);
#endif
}

// Sets a value of the Fonts key, or removes it for null.
void setKeyValue(const QString &name, const QJsonValue &value)
{
    if (!dryRun().isEmpty()) {
        const QString file = QDir(dryRun()).absoluteFilePath(QStringLiteral("fonts-key.json"));
        QJsonObject key = readJson(file);
        if (value.isNull())
            key.remove(name);
        else
            key.insert(name, value);
        writeJson(file, key);
        return;
    }
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    QSettings key(kFontsKey, QSettings::NativeFormat);
    if (value.isNull())
        key.remove(name);
    else
        key.setValue(name, value.toString());
    key.sync();
#else
    Q_UNUSED(name)
    Q_UNUSED(value)
#endif
}

// Windows loads (or lets go of) the font and tells the open apps.
void announce(const QString &file, bool added)
{
    if (!dryRun().isEmpty())
        return;
#if defined(Q_OS_WIN) && defined(USHELLNT_EDITION_GITHUB)
    const auto path = reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(file).utf16());
    if (added)
        AddFontResourceW(path);
    else
        RemoveFontResourceW(path);
    SendMessageTimeoutW(HWND_BROADCAST, WM_FONTCHANGE, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
#else
    Q_UNUSED(file)
    Q_UNUSED(added)
#endif
}

bool usable(QString *error)
{
    if (!Edition::allows(QLatin1StringView("fonts-install"))) {
        if (error)
            *error = QStringLiteral("only the GitHub edition installs fonts into Windows; the Store's package shares them with every app while it is installed");
        return false;
    }
#ifndef Q_OS_WIN
    if (dryRun().isEmpty()) {
        if (error)
            *error = QStringLiteral("installing the bundled fonts is for Windows");
        return false;
    }
#endif
    return true;
}

} // namespace

bool bundledInstalled()
{
    return installedFiles(kBundledRecord);
}

bool installedFiles(const QString &record)
{
    return QFile::exists(recordFile(record));
}

QStringList installBundled(QString *error)
{
    if (!usable(error))
        return {};
    if (bundledInstalled()) {
        if (error)
            *error = QStringLiteral("the bundled fonts are installed already");
        return {};
    }
    loadBundled();
    if (fileFamilies().isEmpty()) {
        if (error)
            *error = QStringLiteral("no bundled fonts in %1").arg(QDir::toNativeSeparators(bundledDir()));
        return {};
    }
    return installFiles(fileFamilies(), kBundledRecord, error);
}

QStringList installFiles(const QHash<QString, QStringList> &files, const QString &record, QString *error)
{
    if (!usable(error))
        return {};
    if (installedFiles(record)) {
        if (error)
            *error = QStringLiteral("these fonts are installed already");
        return {};
    }
    const QString dir = userFontDir();
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("cannot make %1").arg(QDir::toNativeSeparators(dir));
        return {};
    }
    QJsonArray done;
    QStringList families;
    QStringList sources = files.keys();
    sources.sort();
    for (const QString &source : std::as_const(sources)) {
        const QStringList names = files.value(source);
        const QFileInfo info(source);
        const QString target = QDir(dir).absoluteFilePath(info.fileName());
        const bool there = QFile::exists(target);
        if (!there && !QFile::copy(source, target)) {
            qCWarning(lcFonts).noquote() << "cannot copy" << info.fileName() << "to" << QDir::toNativeSeparators(dir);
            continue;
        }
        const QString kind = info.suffix().compare(QLatin1String("otf"), Qt::CaseInsensitive) == 0
                                 ? QStringLiteral(" (OpenType)") : QStringLiteral(" (TrueType)");
        const QString value = names.join(QStringLiteral(" & ")) + kind;
        const QJsonValue before = keyValue(value);
        setKeyValue(value, QDir::toNativeSeparators(target));
        announce(target, true);
        done.append(QJsonObject{{QStringLiteral("file"), target},
                                {QStringLiteral("copied"), !there},
                                {QStringLiteral("value"), value},
                                {QStringLiteral("before"), before}});
        for (const QString &n : names)
            if (!families.contains(n))
                families << n;
    }
    if (done.isEmpty()) {
        if (error)
            *error = QStringLiteral("no font could be copied to %1").arg(QDir::toNativeSeparators(dir));
        return {};
    }
    if (!writeJson(recordFile(record), QJsonObject{{QStringLiteral("files"), done}})) {
        qCWarning(lcFonts) << "installed, but what was done could not be kept: uninstall will not find it";
    }
    qCInfo(lcFonts).noquote() << "installed into Windows for this user:" << families.join(QStringLiteral(", "));
    return families;
}

bool uninstallBundled(QString *error)
{
    if (!usable(error))
        return false;
    if (!bundledInstalled()) {
        if (error)
            *error = QStringLiteral("the bundled fonts were not installed by µShellNT");
        return false;
    }
    return uninstallFiles(kBundledRecord, error);
}

bool uninstallFiles(const QString &record, QString *error)
{
    if (!usable(error))
        return false;
    if (!installedFiles(record)) {
        if (error)
            *error = QStringLiteral("these fonts were not installed by µShellNT");
        return false;
    }
    const QJsonArray files = readJson(recordFile(record)).value(QStringLiteral("files")).toArray();
    QStringList kept;
    for (const QJsonValue &v : files) {
        const QJsonObject o = v.toObject();
        const QString target = o.value(QStringLiteral("file")).toString();
        announce(target, false);
        setKeyValue(o.value(QStringLiteral("value")).toString(), o.value(QStringLiteral("before")));
        // Only a file we copied; one in use (an app has it open) stays until
        // the next sign-in, when nothing names it any more.
        if (o.value(QStringLiteral("copied")).toBool() && QFile::exists(target) && !QFile::remove(target))
            kept << QFileInfo(target).fileName();
    }
    QFile::remove(recordFile(record));
    if (!kept.isEmpty())
        qCInfo(lcFonts).noquote() << "in use, left until the next sign-in:" << kept.join(QStringLiteral(", "));
    qCInfo(lcFonts).noquote() << "out of Windows again:" << record;
    return true;
}

QStringList families(bool monoOnly)
{
    QStringList out;
    for (const QString &family : QFontDatabase::families()) {
        if (QFontDatabase::isPrivateFamily(family))
            continue;
        if (monoOnly && !QFontDatabase::isFixedPitch(family))
            continue;
        out << family;
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

QStringList loadBundled()
{
    static bool done = false;
    if (done)
        return loaded();
    done = true;
    const QDir dir(bundledDir());
    const QStringList files = dir.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf"), QStringLiteral("*.ttc")},
                                            QDir::Files, QDir::Name);
    if (files.isEmpty())
        qCWarning(lcFonts).noquote() << "no fonts of its own in" << QDir::toNativeSeparators(dir.path());
    for (const QString &file : files) {
        const int id = QFontDatabase::addApplicationFont(dir.absoluteFilePath(file));
        if (id < 0) {
            qCWarning(lcFonts).noquote() << "cannot read" << file;
            continue;
        }
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        fileFamilies().insert(dir.absoluteFilePath(file), families);
        for (const QString &family : families)
            if (!loaded().contains(family))
                loaded() << family;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Icon glyphs in labels (a bar's text, a script widget's output) come
    // from the private use area: Symbols Nerd Font draws them in any font.
    for (const QString &family : std::as_const(loaded())) {
        if (family.contains(QLatin1String("Nerd Font"))) {
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Common, family);
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Unknown, family);
        }
    }
#endif
    if (!loaded().isEmpty())
        qCInfo(lcFonts).noquote() << "fonts of its own:" << loaded().join(QStringLiteral(", "));
    return loaded();
}

QStringList bundled()
{
    return loaded();
}

} // namespace Fonts
