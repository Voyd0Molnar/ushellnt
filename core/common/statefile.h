// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <memory>

class QLockFile;

// The files the shell keeps between runs (settings, state, records), written
// and read the same careful way (docs/state-files.md):
//
// - written whole or not at all: a power cut or a crash during a write
//   leaves the old file, never half of the new one (QSaveFile, no direct
//   write fallback);
// - with a last good copy (`<file>.bak`) where losing the file would cost
//   the user work, which a broken file falls back to - the broken one kept
//   beside it (`<file>.broken`) for whoever wants what was in it;
// - never read whole when it is bigger than any file of ours could be;
// - with a format number ("format", 1 when missing - every 0.x file): a
//   file of a newer format than this version knows (the user went back to
//   an older version, or the Store rolled an update back) is kept as
//   `<file>.newer` before this version writes its own shape over it, and
//   its unknown keys stay in what is written;
// - read, changed and written under a lock when more than one process
//   writes it (Lock).
//
// What went wrong is collected (note()) and said to the user once by the
// host (takeNotes()): nothing is reset without a word.
namespace StateFile {

// Bigger than this is no file of ours (an editor's swap file, a mistake):
// not read.
inline constexpr qint64 kMaxBytes = 16 * 1024 * 1024;

QString backupPath(const QString &path);
QString brokenPath(const QString &path);
QString newerPath(const QString &path);

// `bytes` to `path`, whole or not at all; the folder is made. With
// `backup`, `<path>.bak` too (after the file: it is the copy of a file
// that was written). `ownerOnly`: no one else may read it (secrets).
bool save(const QString &path, const QByteArray &bytes, bool backup = false, bool ownerOnly = false,
          QString *error = nullptr);
bool saveJson(const QString &path, const QJsonObject &json, bool backup = false,
              QJsonDocument::JsonFormat format = QJsonDocument::Indented, bool ownerOnly = false,
              QString *error = nullptr);

enum class Source {
    Missing, // no file: a first start
    File,    // the file, read
    Backup,  // the file was broken; its last good copy was read and written back
    Broken,  // the file was broken and no good copy was there
};

struct Loaded
{
    QJsonObject json;
    Source source = Source::Missing;
    QString why; // what was wrong with the file (Backup, Broken)
    bool ok() const { return source == Source::File || source == Source::Backup; }
};

// Reads `path` as a JSON object. A file that cannot be (too big, not JSON,
// not an object, cut short) is kept as `<path>.broken`; its last good copy
// (`<path>.bak`), when it is one, is read instead and written back, so the
// next start finds a good file. A file that exists but cannot be opened at
// all (held by a scanner) is not broken: Missing, nothing moved. `store` is
// how the note names it (an English word or two; empty: no note).
Loaded loadJson(const QString &path, const QString &store = QString(), qint64 maxBytes = kMaxBytes);

// The file's format number: "format", `absent` when it has none.
int format(const QJsonObject &json, int absent = 1);

// `json` (read from `path`) is of a newer format than `known`: a copy of
// the file is kept as `<path>.newer` (once per content - a later start
// with the same file does not copy again) and a note made. Returns the
// copy's path, or empty when `json` is not newer or the copy failed.
QString keepNewer(const QString &path, const QJsonObject &json, int known, const QString &store = QString());

// `stored` over `ours`: every key of `stored` this version does not set
// itself (a newer version's) survives a save. `ours` wins for its keys.
QJsonObject keepUnknown(const QJsonObject &stored, const QJsonObject &ours);

// What to tell the user, one line per file (English, with the path):
// collected by loadJson / keepNewer, taken once by the host after start.
enum class Note { Restored, Reset, Newer };
void note(Note kind, const QString &store, const QString &path);
struct Noted
{
    Note kind;
    QString store;
    QString path;
};
QList<Noted> takeNotes();

// Several processes change the same file (the shell, its providers, the
// guard, `ushellnt msg`): read, change and write while holding this.
// `<path>.lock` (QLockFile, given up by a process that died); waits up to
// `waitMs`. locked() false: going on would risk losing someone's change.
class Lock
{
public:
    explicit Lock(const QString &path, int waitMs = 3000);
    ~Lock();
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
    bool locked() const;

private:
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace StateFile
