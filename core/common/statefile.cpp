// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "statefile.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonParseError>
#include <QList>
#include <QLockFile>
#include <QLoggingCategory>
#include <QMutex>
#include <QSaveFile>
#include <QThread>

#include <utility>

Q_LOGGING_CATEGORY(lcStateFile, "ushellnt.statefile")

namespace StateFile {

namespace {

QMutex g_notesLock;
QList<Noted> g_notes;

// A file held open for a moment (a sync tool, a virus scanner) is opened
// again a few times before it counts as unreadable.
bool openRead(QFile &file)
{
    bool open = file.open(QIODevice::ReadOnly);
    for (int i = 0; !open && i < 3 && file.exists(); ++i) {
        QThread::msleep(100);
        open = file.open(QIODevice::ReadOnly);
    }
    return open;
}

// The file as an object; false and why not.
bool parse(const QString &path, qint64 maxBytes, QJsonObject *out, QString *why, bool *opened, QByteArray *bytes)
{
    QFile file(path);
    *opened = openRead(file);
    if (!*opened) {
        *why = QStringLiteral("cannot be opened");
        return false;
    }
    if (file.size() > maxBytes) {
        *why = QStringLiteral("is too big (%1 bytes) to be ours").arg(file.size());
        return false;
    }
    *bytes = file.readAll();
    if (bytes->isEmpty()) {
        *why = QStringLiteral("is empty");
        return false;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(*bytes, &error);
    if (!doc.isObject()) {
        *why = error.error != QJsonParseError::NoError ? QStringLiteral("is not valid JSON: %1").arg(error.errorString())
                                                        : QStringLiteral("is not a JSON object");
        return false;
    }
    *out = doc.object();
    return true;
}

void keepBroken(const QString &path)
{
    const QString broken = brokenPath(path);
    QFile::remove(broken);
    if (!QFile::copy(path, broken))
        qCWarning(lcStateFile).noquote() << "cannot keep" << QDir::toNativeSeparators(path) << "aside as"
                                         << QDir::toNativeSeparators(broken);
}

} // namespace

QString backupPath(const QString &path)
{
    return path + QStringLiteral(".bak");
}

QString brokenPath(const QString &path)
{
    return path + QStringLiteral(".broken");
}

QString newerPath(const QString &path)
{
    return path + QStringLiteral(".newer");
}

bool save(const QString &path, const QByteArray &bytes, bool backup, bool ownerOnly, QString *error)
{
    const auto fail = [&](const QString &why) {
        qCWarning(lcStateFile).noquote() << "cannot write" << QDir::toNativeSeparators(path) << "-" << why;
        if (error)
            *error = why;
        return false;
    };
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return fail(QStringLiteral("cannot make its folder"));
    for (const QString &target : backup ? QStringList{path, backupPath(path)} : QStringList{path}) {
        QSaveFile file(target);
        // Never written in place: a folder that does not allow the temporary
        // file fails the write instead of truncating the old file first.
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly))
            return fail(file.errorString());
        if (ownerOnly)
            file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (file.write(bytes) != bytes.size()) {
            file.cancelWriting();
            file.commit();
            return fail(file.errorString());
        }
        if (!file.commit())
            return fail(file.errorString());
    }
    return true;
}

bool saveJson(const QString &path, const QJsonObject &json, bool backup, QJsonDocument::JsonFormat format,
              bool ownerOnly, QString *error)
{
    return save(path, QJsonDocument(json).toJson(format), backup, ownerOnly, error);
}

Loaded loadJson(const QString &path, const QString &store, qint64 maxBytes)
{
    Loaded result;
    if (!QFile::exists(path))
        return result; // Missing
    bool opened = false;
    QByteArray bytes;
    QString why;
    if (parse(path, maxBytes, &result.json, &why, &opened, &bytes)) {
        result.source = Source::File;
        return result;
    }
    if (!opened) {
        // There, but held by someone else: not broken, nothing moved; a
        // first start's defaults for now, the file read next time.
        qCWarning(lcStateFile).noquote() << QDir::toNativeSeparators(path) << why << "- left as it is";
        result.why = why;
        return result;
    }
    result.why = why;
    keepBroken(path);
    QJsonObject backup;
    QByteArray backupBytes;
    QString backupWhy;
    bool backupOpened = false;
    if (QFile::exists(backupPath(path))
        && parse(backupPath(path), maxBytes, &backup, &backupWhy, &backupOpened, &backupBytes)) {
        qCWarning(lcStateFile).noquote() << QDir::toNativeSeparators(path) << why << "- the last good copy is used";
        // The next start finds a good file.
        save(path, backupBytes);
        result.json = backup;
        result.source = Source::Backup;
        if (!store.isEmpty())
            note(Note::Restored, store, path);
        return result;
    }
    qCWarning(lcStateFile).noquote() << QDir::toNativeSeparators(path) << why << "- no good copy: started afresh;"
                                     << "kept as" << QDir::toNativeSeparators(brokenPath(path));
    result.source = Source::Broken;
    if (!store.isEmpty())
        note(Note::Reset, store, path);
    return result;
}

int format(const QJsonObject &json, int absent)
{
    const QJsonValue v = json.value(QStringLiteral("format"));
    return v.isDouble() ? v.toInt(absent) : absent;
}

QString keepNewer(const QString &path, const QJsonObject &json, int known, const QString &store)
{
    if (format(json) <= known)
        return QString();
    const QString copy = newerPath(path);
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray bytes = source.readAll();
    QFile old(copy);
    const bool same = old.open(QIODevice::ReadOnly)
                      && QCryptographicHash::hash(old.readAll(), QCryptographicHash::Sha256)
                             == QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    old.close();
    if (!same) {
        if (!save(copy, bytes))
            return QString();
        qCWarning(lcStateFile).noquote() << QDir::toNativeSeparators(path) << "is of format" << format(json)
                                         << "- this version knows" << known << "; a copy is kept as"
                                         << QDir::toNativeSeparators(copy);
        if (!store.isEmpty())
            note(Note::Newer, store, path);
    }
    return copy;
}

QJsonObject keepUnknown(const QJsonObject &stored, const QJsonObject &ours)
{
    QJsonObject out = stored;
    for (auto it = ours.begin(); it != ours.end(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

void note(Note kind, const QString &store, const QString &path)
{
    QMutexLocker locker(&g_notesLock);
    for (const Noted &n : std::as_const(g_notes))
        if (n.kind == kind && n.path == path)
            return;
    g_notes.append(Noted{kind, store, path});
}

QList<Noted> takeNotes()
{
    QMutexLocker locker(&g_notesLock);
    return std::exchange(g_notes, {});
}

Lock::Lock(const QString &path, int waitMs) : m_lock(std::make_unique<QLockFile>(path + QStringLiteral(".lock")))
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    // A lock older than this belongs to a process that hung or died
    // without QLockFile noticing (another machine's, over a share).
    m_lock->setStaleLockTime(30000);
    if (!m_lock->tryLock(waitMs))
        qCWarning(lcStateFile).noquote() << "cannot lock" << QDir::toNativeSeparators(path) << "- another process holds it";
}

Lock::~Lock() = default; // QLockFile unlocks

bool Lock::locked() const
{
    return m_lock->isLocked();
}

} // namespace StateFile
