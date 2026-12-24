// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>

#include <atomic>

// Archives someone else made (plugins): unpacked with the
// system's tar (Windows' own bsdtar, which reads zip too), after a look at
// what is in them. tar itself keeps entries inside the folder; this does
// not rely on it alone: an entry with an absolute path, a drive, or a ".."
// refuses the whole archive before anything is written, and the unpacking
// stops when it grows past a size, takes too long or holds too many files.
namespace Archive {

struct Limits
{
    int timeoutMs = 2 * 60 * 1000;          // listing and unpacking, each
    qint64 maxBytes = 512LL * 1024 * 1024;  // unpacked, all files together
    int maxEntries = 20000;
    // Symbolic links in the archive: off, a plugin is plain files and one
    // refuses the archive before anything is written (tar never writes
    // through one either). Hard links are refused always.
    bool allowSymlinks = false;
};

// Shared with a caller on another thread (InstallJob): how far the
// unpacking is, and a request to stop. Plain atomics, so the worker thread
// writes and the GUI thread reads without a lock; `cancel` is looked at
// between the steps (at most every half second while tar runs).
struct Progress
{
    std::atomic<bool> cancel{false};
    std::atomic<qint64> done{0};  // files unpacked (or copied) so far
    std::atomic<qint64> total{0}; // files in the archive, once listed; 0 until then
    bool cancelled() const { return cancel.load(std::memory_order_relaxed); }
};

// The error text unpack() and its callers give for a cancelled job.
QString cancelledText();

// The system's tar program ("" when there is none).
QString tarProgram();

// Why an entry of that name may not be unpacked ("" when it may): an
// absolute path, a drive ("C:..."), a ".." part.
QString badEntry(const QString &name);

// Why an entry may not be unpacked, from its line in `tar -tv` ("" when it
// may): its type is the first letter, as in `ls -l` - "h" a hard link,
// "l" a symbolic link (only with `allowSymlinks`). Windows' bsdtar and GNU
// tar both print it that way, for zip archives too.
QString badType(const QByteArray &verboseLine, bool allowSymlinks);

// Removes the folder `path` and everything in it without ever following a
// link: a symbolic link or a junction (any reparse point on Windows) found
// inside is removed itself, never what it points to; `path` itself being a
// link removes just the link. QDir::removeRecursively() is not used for
// folders an archive made: whether it leaves a junction's (or a mount
// point's) target alone depends on how the Qt version classifies the
// link, and a wrong guess deletes files outside. True when nothing is left.
bool removeTree(const QString &path);

// Unpacks `archive` into the folder `into` (which exists). On failure,
// false with `error` set ("could not unpack <name>: why"); what was
// unpacked so far stays in `into` for the caller to remove (removeTree(),
// never QDir::removeRecursively(): it may hold a link). Runs on any
// thread (QProcess with waitFor..., no event loop, nothing of the GUI);
// with `progress`, it counts there and stops (cancelledText()) when asked.
bool unpack(const QString &archive, const QString &into, const Limits &limits, QString *error,
            Progress *progress = nullptr);

} // namespace Archive
