// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The pinned items of a Windows jump list, read only (recent/1.2).
//
// An app's automatic jump list is a file in the Recent folder's
// AutomaticDestinations, named like its CustomDestinations file (a CRC-64
// of the AppID, see recent.cpp) with ".automaticDestinations-ms": an OLE
// compound file with a shell link per entry and a "DestList" stream that
// lists them. Windows keeps no documented API for its pins
// (IApplicationDestinations only removes), so the stream is read here as
// the forensic literature describes it (libyal's "Jump lists format"):
//
//   header, 32 bytes:  version (1: Windows 7 and 8; 3, 4: Windows 10, 11),
//                      entry count, pinned count, then counters
//   each entry:        checksum (8), four droids (64), the computer's
//                      NetBIOS name (16), entry number (4) - its stream's
//                      name in hex -, ? (4), access count (float, 4),
//                      last used (FILETIME, 8), pin order (int32 at 108,
//                      -1 when not pinned), then for version 1 the path's
//                      length in characters (uint16 at 112) and the path
//                      as UTF-16; for 3 and 4 four more fields (16 bytes)
//                      first - the length at 128 - and 4 bytes after the
//                      path.
//
// Defensive: an unknown version, a count past what fits, a path running
// past the end - nothing is returned, never a guess. The stream and the
// file are read whole into memory with a size cap; the file is never
// written and never locked (the copy is opened, not the file).

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtEndian>

#include <algorithm>
#include <cstring>

#ifdef Q_OS_WIN
#  include <QFile>
#  include <windows.h>
#  include <objbase.h>
#endif

namespace DestList {

struct Entry
{
    QString path;
    quint32 number = 0; // the entry's stream, in hex
    float count = 0;    // how often it was used
    qint64 time = 0;    // last used, ms since the epoch (0 = unknown)
    qint32 pinOrder = -1; // -1: not pinned
};

constexpr qsizetype kMaxStream = 4 * 1024 * 1024;
constexpr qint64 kMaxFile = 32 * 1024 * 1024;
constexpr quint32 kMaxEntries = 4096;

// A FILETIME (100 ns since 1601) as ms since 1970; 0 for none.
inline qint64 msFromFileTime(quint64 ft)
{
    constexpr quint64 k1970 = 116444736000000000ULL;
    return ft > k1970 ? qint64((ft - k1970) / 10000) : 0;
}

// The entries of a DestList stream, in its order. False (and none) when
// the stream is not one this code knows.
inline bool parse(const QByteArray &data, QList<Entry> *out)
{
    out->clear();
    if (data.size() < 32 || data.size() > kMaxStream)
        return false;
    const auto *p = reinterpret_cast<const uchar *>(data.constData());
    const quint32 version = qFromLittleEndian<quint32>(p);
    const quint32 count = qFromLittleEndian<quint32>(p + 4);
    const quint32 pinnedCount = qFromLittleEndian<quint32>(p + 8);
    if (version != 1 && version != 3 && version != 4)
        return false;
    if (count > kMaxEntries || pinnedCount > count)
        return false;
    const bool v1 = version == 1;
    const qsizetype fixed = v1 ? 114 : 130; // up to and with the path's length
    const qsizetype after = v1 ? 0 : 4;
    QList<Entry> entries;
    qsizetype at = 32;
    for (quint32 i = 0; i < count; ++i) {
        if (at + fixed > data.size())
            return false;
        const uchar *e = p + at;
        Entry entry;
        entry.number = qFromLittleEndian<quint32>(e + 88);
        const quint32 bits = qFromLittleEndian<quint32>(e + 96);
        std::memcpy(&entry.count, &bits, sizeof bits);
        entry.time = msFromFileTime(qFromLittleEndian<quint64>(e + 100));
        entry.pinOrder = qFromLittleEndian<qint32>(e + 108);
        if (entry.pinOrder < -1)
            entry.pinOrder = -1;
        const quint16 length = qFromLittleEndian<quint16>(e + fixed - 2);
        const qsizetype bytes = qsizetype(length) * 2;
        if (length == 0 || at + fixed + bytes + after > data.size())
            return false;
        QString path(length, Qt::Uninitialized);
        for (quint16 c = 0; c < length; ++c)
            path[c] = QChar(qFromLittleEndian<quint16>(e + fixed + 2 * c));
        entry.path = path;
        entries.append(entry);
        at += fixed + bytes + after;
    }
    *out = entries;
    return true;
}

// The pinned ones, in the order they were pinned.
inline QList<Entry> pinned(const QList<Entry> &all)
{
    QList<Entry> out;
    for (const Entry &e : all)
        if (e.pinOrder >= 0)
            out.append(e);
    std::stable_sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) { return a.pinOrder < b.pinOrder; });
    return out;
}

// A local file or folder path ("C:\..." or "\\server\..."), not a URL or
// a shell name ("knownfolder:{...}", "::{...}").
inline bool isLocalPath(const QString &path)
{
    if (path.startsWith(QLatin1String("\\\\")))
        return path.size() > 2 && !path.startsWith(QLatin1String("\\\\?\\"));
    return path.size() >= 3 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':')
           && (path.at(2) == QLatin1Char('\\') || path.at(2) == QLatin1Char('/'));
}

#ifdef Q_OS_WIN

// The DestList stream of an .automaticDestinations-ms file; empty when the
// file is missing, too big, not a compound file or without the stream.
// COM must be initialised on the calling thread.
inline QByteArray readStream(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxFile || f.size() < 512)
        return {};
    const QByteArray bytes = f.readAll();
    f.close();
    QByteArray out;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, SIZE_T(bytes.size()));
    if (!memory)
        return out;
    if (void *to = GlobalLock(memory)) {
        std::memcpy(to, bytes.constData(), size_t(bytes.size()));
        GlobalUnlock(memory);
    } else {
        GlobalFree(memory);
        return out;
    }
    ILockBytes *lockBytes = nullptr;
    if (FAILED(CreateILockBytesOnHGlobal(memory, TRUE, &lockBytes)) || !lockBytes) {
        GlobalFree(memory);
        return out;
    }
    IStorage *storage = nullptr;
    if (SUCCEEDED(StgOpenStorageOnILockBytes(lockBytes, nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, nullptr, 0,
                                             &storage))
        && storage) {
        IStream *stream = nullptr;
        if (SUCCEEDED(storage->OpenStream(L"DestList", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stream))
            && stream) {
            STATSTG stat{};
            if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0
                && stat.cbSize.QuadPart <= quint64(kMaxStream)) {
                out.resize(qsizetype(stat.cbSize.QuadPart));
                ULONG got = 0;
                if (FAILED(stream->Read(out.data(), ULONG(out.size()), &got)) || got != ULONG(out.size()))
                    out.clear();
            }
            stream->Release();
        }
        storage->Release();
    }
    lockBytes->Release(); // frees the memory too (fDeleteOnRelease)
    return out;
}

#endif

} // namespace DestList
