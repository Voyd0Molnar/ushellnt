// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// A file's type icon for a jump list's rows (recent/1.2), never from the
// file itself: only its extension counts (a folder is "folder").
//  - Windows: the shell's icon for the extension (SHGetFileInfo with
//    SHGFI_USEFILEATTRIBUTES: no file is opened, also for one that is
//    gone or on a slow share), saved once per extension as a PNG in a
//    cache folder with at most kCap files - the oldest go first.
//  - Elsewhere: the icon theme name of the extension's MIME type.

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QString>
#include <QUrl>

#include <algorithm>

#ifdef Q_OS_WIN
#  include <QImage>
#  include <windows.h>
#  include <shellapi.h>
#  include "winhandles.h"
#endif

namespace FileIcons {

constexpr int kCap = 256;

// What the cache is keyed by: the extension in lowercase letters and
// digits (at most 16), "folder", or "file" for none.
inline QString key(const QString &path, bool isDir)
{
    if (isDir)
        return QStringLiteral("folder");
    QString ext;
    const QString suffix = QFileInfo(path).suffix().toLower();
    for (const QChar c : suffix)
        if ((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')))
            ext += c;
    if (ext.isEmpty() || ext.size() > 16 || ext != suffix)
        return QStringLiteral("file");
    return ext;
}

// The icon theme name for the file's type ("text-plain", "folder").
inline QString iconName(const QString &path, bool isDir)
{
    if (isDir)
        return QStringLiteral("folder");
    static QMimeDatabase db;
    const QMimeType type = db.mimeTypeForFile(path, QMimeDatabase::MatchExtension);
    if (!type.isValid() || type.isDefault())
        return QString();
    return type.iconName();
}

// Keeps the folder under kCap PNGs (the oldest removed) before one more.
inline void trim(const QString &dir)
{
    QFileInfoList files = QDir(dir).entryInfoList({QStringLiteral("*.png")}, QDir::Files, QDir::Time | QDir::Reversed);
    while (files.size() >= kCap) {
        QFile::remove(files.takeFirst().filePath());
    }
}

#ifdef Q_OS_WIN

// file: URL of the PNG for the file's type in `cacheDir`, made the first
// time; empty if Windows gives no icon. COM must be initialised.
inline QUrl iconUrl(const QString &path, bool isDir, const QString &cacheDir)
{
    const QString k = key(path, isDir);
    const QString png = QDir(cacheDir).absoluteFilePath(k + QStringLiteral(".png"));
    if (QFileInfo::exists(png))
        return QUrl::fromLocalFile(png);
    if (!QDir().mkpath(cacheDir))
        return QUrl();
    // A made-up name of that type: nothing is looked up on the disk.
    const QString name = isDir ? QStringLiteral("folder") : (k == QLatin1String("file") ? QStringLiteral("file")
                                                                                        : QStringLiteral("file.") + k);
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(reinterpret_cast<const wchar_t *>(name.utf16()),
                        isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info,
                        SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)
        || !info.hIcon)
        return QUrl();
    const Win::Icon icon(info.hIcon); // freed on every way out
    const QImage image = QImage::fromHICON(icon.get());
    if (image.isNull())
        return QUrl();
    trim(cacheDir);
    return image.save(png, "PNG") ? QUrl::fromLocalFile(png) : QUrl();
}

#endif

} // namespace FileIcons
