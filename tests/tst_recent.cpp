// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// recent/1.2's pieces on their own: a jump list's DestList stream (made up
// here, byte by byte - never a copy of a real one), its compound file on
// Windows, the file type icons cached by extension, and the provider
// still serving recent/1.0 and 1.1 next to 1.2.

#include "destlist.h"
#include "fileicons.h"
#include "testtime.h"

#include "rep_recent_1_0_replica.h"
#include "rep_recent_1_1_replica.h"
#include "rep_recent_1_2_replica.h"

#include <ushellnt/provider.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QPluginLoader>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTest>

#include <cstring>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <objbase.h>
#endif

namespace {

// One entry of a made-up DestList.
struct Made
{
    QString path;
    qint32 pin = -1;
    quint64 fileTime = 0;
    quint32 number = 0;
};

void put16(QByteArray *b, quint16 v)
{
    for (int i = 0; i < 2; ++i)
        b->append(char((v >> (8 * i)) & 0xFF));
}
void put32(QByteArray *b, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        b->append(char((v >> (8 * i)) & 0xFF));
}
void put64(QByteArray *b, quint64 v)
{
    for (int i = 0; i < 8; ++i)
        b->append(char((v >> (8 * i)) & 0xFF));
}
quint32 floatBits(float f)
{
    quint32 bits = 0;
    std::memcpy(&bits, &f, sizeof bits);
    return bits;
}

// A DestList stream as Windows writes it (version 1: Windows 7 and 8;
// 3 and 4: Windows 10 and 11), from the layout in destlist.h.
QByteArray makeDestList(quint32 version, const QList<Made> &entries)
{
    QByteArray b;
    quint32 pinnedCount = 0;
    for (const Made &m : entries)
        if (m.pin >= 0)
            ++pinnedCount;
    put32(&b, version);
    put32(&b, quint32(entries.size()));
    put32(&b, pinnedCount);
    put32(&b, floatBits(1.0f));
    put32(&b, quint32(entries.size())); // last issued entry number
    put32(&b, 0);
    put32(&b, quint32(entries.size())); // additions and removals
    put32(&b, 0);
    for (const Made &m : entries) {
        put64(&b, 0);                          // checksum
        b.append(QByteArray(64, '\0'));        // droids
        b.append(QByteArray("TESTPC").leftJustified(16, '\0')); // NetBIOS name
        put32(&b, m.number);
        put32(&b, 0);
        put32(&b, floatBits(2.0f));            // access count
        put64(&b, m.fileTime);
        put32(&b, quint32(m.pin));
        if (version >= 3)
            b.append(QByteArray(16, '\0'));    // four more fields
        put16(&b, quint16(m.path.size()));
        for (const QChar c : m.path)
            put16(&b, c.unicode());
        if (version >= 3)
            put32(&b, 0);
    }
    return b;
}

quint64 fileTimeOf(const QDateTime &t)
{
    return quint64(t.toMSecsSinceEpoch()) * 10000 + 116444736000000000ULL;
}

QList<Made> sample()
{
    const QDateTime when(QDate(2026, 12, 1), QTime(9, 30), QTimeZone::UTC);
    return {
        {QStringLiteral("C:\\Users\\me\\Documents\\notes.txt"), -1, fileTimeOf(when), 1},
        {QStringLiteral("C:\\Users\\me\\Documents\\plan.docx"), 1, fileTimeOf(when.addDays(1)), 2},
        {QStringLiteral("D:\\Projects\\budget.xlsx"), 0, fileTimeOf(when.addDays(2)), 3},
        {QStringLiteral("https://example.com/page"), 2, 0, 4},
        {QStringLiteral("\\\\server\\share\\minutes.pdf"), 3, 0, 5},
    };
}

QStringList paths(const QList<DestList::Entry> &entries)
{
    QStringList out;
    for (const DestList::Entry &e : entries)
        out << e.path;
    return out;
}

} // namespace

class TestRecent : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#else
        // The provider reads recently-used.xbel here, never the user's own.
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8());
#endif
        if (qEnvironmentVariableIsEmpty("USHELLNT_STATE_DIR"))
            qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toUtf8());
    }

    // Every entry read back, the pinned ones in the order they were
    // pinned, the times as Windows wrote them.
    void destListPinned_data()
    {
        QTest::addColumn<quint32>("version");
        QTest::newRow("Windows 7 (1)") << 1u;
        QTest::newRow("Windows 10 (3)") << 3u;
        QTest::newRow("Windows 11 (4)") << 4u;
    }
    void destListPinned()
    {
        QFETCH(quint32, version);
        QList<DestList::Entry> all;
        QVERIFY(DestList::parse(makeDestList(version, sample()), &all));
        QCOMPARE(all.size(), 5);
        QCOMPARE(all.at(0).path, QString("C:\\Users\\me\\Documents\\notes.txt"));
        QCOMPARE(all.at(0).pinOrder, -1);
        QCOMPARE(all.at(2).number, 3u);
        QCOMPARE(all.at(1).count, 2.0f);
        QCOMPARE(all.at(0).time,
                 QDateTime(QDate(2026, 12, 1), QTime(9, 30), QTimeZone::UTC).toMSecsSinceEpoch());
        QCOMPARE(all.at(3).time, qint64(0));

        const QList<DestList::Entry> pinned = DestList::pinned(all);
        QCOMPARE(paths(pinned), QStringList({"D:\\Projects\\budget.xlsx", "C:\\Users\\me\\Documents\\plan.docx",
                                             "https://example.com/page", "\\\\server\\share\\minutes.pdf"}));
        // What the provider keeps: local files and shares, not addresses.
        QVERIFY(DestList::isLocalPath(pinned.at(0).path));
        QVERIFY(!DestList::isLocalPath(pinned.at(2).path));
        QVERIFY(DestList::isLocalPath(pinned.at(3).path));
        QVERIFY(!DestList::isLocalPath("::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"));
        QVERIFY(!DestList::isLocalPath("knownfolder:{FDD39AD0-238F-46AF-ADB4-6C85480369C7}"));
        QVERIFY(!DestList::isLocalPath("\\\\?\\C:\\x"));

        // Nothing pinned: an empty list, read fine.
        QList<Made> none = sample();
        for (Made &m : none)
            m.pin = -1;
        QVERIFY(DestList::parse(makeDestList(version, none), &all));
        QVERIFY(DestList::pinned(all).isEmpty());
        QVERIFY(DestList::parse(makeDestList(version, {}), &all));
        QVERIFY(all.isEmpty());
    }

    // A stream this code does not know, or one cut short: nothing, never
    // a guess.
    void destListDamaged()
    {
        const QByteArray good = makeDestList(4, sample());
        QList<DestList::Entry> all;
        DestList::Entry leftOver;
        leftOver.path = QStringLiteral("left over");
        auto refused = [&all, &leftOver](const QByteArray &data) {
            all = {leftOver};
            return !DestList::parse(data, &all) && all.isEmpty();
        };
        QVERIFY(refused(QByteArray()));
        QVERIFY(refused(good.left(31)));
        QVERIFY(refused(good.left(good.size() - 1)));  // the last entry's tail missing
        QVERIFY(refused(good.left(32 + 60)));          // cut inside an entry

        QByteArray v = good;
        v[0] = 2; // a version between the known ones
        QVERIFY(refused(v));
        v[0] = 7;
        QVERIFY(refused(v));

        QByteArray count = good;
        count[4] = char(0xFF); count[5] = char(0xFF); // 65535 entries
        QVERIFY(refused(count));

        QByteArray pins = good;
        pins[8] = 9; // more pinned than entries
        QVERIFY(refused(pins));

        // The first path's length: none, and past the end.
        QByteArray zero = good;
        zero[32 + 128] = 0; zero[32 + 129] = 0;
        QVERIFY(refused(zero));
        QByteArray huge = good;
        huge[32 + 128] = char(0xFF); huge[32 + 129] = char(0x7F);
        QVERIFY(refused(huge));

        // Too big to be a jump list's.
        QVERIFY(refused(good + QByteArray(DestList::kMaxStream, '\0')));
    }

    // The stream inside its compound file, as the provider reads it: a
    // copy in memory, the file never opened for writing.
    void compoundFile()
    {
#ifndef Q_OS_WIN
        QSKIP("compound files are read with Windows' own structured storage");
#else
        const QByteArray stream = makeDestList(4, sample());
        const QString file = QDir::toNativeSeparators(m_dir.filePath("0123456789abcdef.automaticDestinations-ms"));
        IStorage *storage = nullptr;
        QVERIFY(SUCCEEDED(StgCreateStorageEx(reinterpret_cast<const wchar_t *>(file.utf16()),
                                             STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, STGFMT_STORAGE, 0,
                                             nullptr, nullptr, IID_IStorage, reinterpret_cast<void **>(&storage))));
        auto write = [storage](const wchar_t *name, const QByteArray &data) {
            IStream *s = nullptr;
            if (FAILED(storage->CreateStream(name, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &s)) || !s)
                return false;
            ULONG written = 0;
            const bool ok = SUCCEEDED(s->Write(data.constData(), ULONG(data.size()), &written))
                            && written == ULONG(data.size());
            s->Release();
            return ok;
        };
        QVERIFY(write(L"1", QByteArray(300, 'L')));   // an entry's link: not read here
        QVERIFY(write(L"DestList", stream));
        storage->Commit(STGC_DEFAULT);
        storage->Release();

        const qint64 before = QFileInfo(file).lastModified().toMSecsSinceEpoch();
        QCOMPARE(DestList::readStream(file), stream);
        QCOMPARE(QFileInfo(file).lastModified().toMSecsSinceEpoch(), before);
        QList<DestList::Entry> all;
        QVERIFY(DestList::parse(DestList::readStream(file), &all));
        QCOMPARE(DestList::pinned(all).size(), 4);

        // Not a compound file, a missing one: nothing.
        QFile junk(m_dir.filePath("junk.automaticDestinations-ms"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(4096, 'x'));
        junk.close();
        QVERIFY(DestList::readStream(junk.fileName()).isEmpty());
        QVERIFY(DestList::readStream(m_dir.filePath("missing.automaticDestinations-ms")).isEmpty());
#endif
    }

    // One icon per file type, from the extension alone (the files here do
    // not exist), kept to kCap files.
    void iconsByExtension()
    {
        QCOMPARE(FileIcons::key("C:/a/Report.DOCX", false), QString("docx"));
        QCOMPARE(FileIcons::key("/a/archive.tar.gz", false), QString("gz"));
        QCOMPARE(FileIcons::key("/a/Makefile", false), QString("file"));
        QCOMPARE(FileIcons::key("/a/odd.ex e", false), QString("file"));
        QCOMPARE(FileIcons::key("/a/Folder", true), QString("folder"));
#ifdef Q_OS_WIN
        const QString cache = m_dir.filePath("icons");
        const QUrl a = FileIcons::iconUrl("C:\\nowhere\\a.txt", false, cache);
        QVERIFY(!a.isEmpty());
        QVERIFY(QFileInfo::exists(a.toLocalFile()));
        QCOMPARE(FileIcons::iconUrl("D:\\elsewhere\\B.TXT", false, cache), a);
        QCOMPARE(QDir(cache).entryList({"*.png"}, QDir::Files).size(), 1);
        const QUrl folder = FileIcons::iconUrl("C:\\nowhere\\folder", true, cache);
        QVERIFY(!folder.isEmpty());
        QVERIFY(folder != a);
        QVERIFY(!FileIcons::iconUrl("C:\\nowhere\\c.zzqq", false, cache).isEmpty());
        QCOMPARE(QDir(cache).entryList({"*.png"}, QDir::Files).size(), 3);

        // Full: the oldest go first.
        const QString full = m_dir.filePath("full");
        QVERIFY(QDir().mkpath(full));
        for (int i = 0; i < FileIcons::kCap; ++i) {
            QFile f(QDir(full).filePath(QString("old%1.png").arg(i)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        QVERIFY(!FileIcons::iconUrl("C:\\nowhere\\d.txt", false, full).isEmpty());
        QVERIFY(QDir(full).entryList({"*.png"}, QDir::Files).size() <= FileIcons::kCap);
        QVERIFY(QFileInfo::exists(QDir(full).filePath("txt.png")));
#else
        QCOMPARE(FileIcons::iconName("/nowhere/a.txt", false), QString("text-plain"));
        QCOMPARE(FileIcons::iconName("/nowhere/b.TXT", false), QString("text-plain"));
        QCOMPARE(FileIcons::iconName("/nowhere/folder", true), QString("folder"));
        QCOMPARE(FileIcons::iconName("/nowhere/c.zzqq", false), QString());
#endif
    }

    // A consumer of 1.0 or 1.1 (an older shell, someone else's widget)
    // still gets the provider; 1.2 adds the pinned files.
    void servedVersions()
    {
        QPluginLoader loader(QStringLiteral(RECENT_PLUGIN));
        QObject *instance = loader.instance();
        QVERIFY2(instance, qPrintable(loader.errorString()));
        auto *plugin = qobject_cast<UShellNT::ProviderPlugin *>(instance);
        QVERIFY(plugin);

        const QUrl url(QStringLiteral("local:ushellnt-tst-recent-%1").arg(QCoreApplication::applicationPid()));
        QRemoteObjectHost host(url);
        QVERIFY(plugin->start(&host, {}));

        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(url));
        QScopedPointer<RecentV1_0Replica> v10(node.acquire<RecentV1_0Replica>());
        QScopedPointer<RecentV1_1Replica> v11(node.acquire<RecentV1_1Replica>());
        QScopedPointer<RecentV1_2Replica> v12(node.acquire<RecentV1_2Replica>());
        QVERIFY(v10->waitForSource(TestTime::ms(5000)));
        QVERIFY(v11->waitForSource(TestTime::ms(5000)));
        QVERIFY(v12->waitForSource(TestTime::ms(5000)));
        QVERIFY(v10->files().isEmpty());
        QVERIFY(v11->tasks().isEmpty());
        QVERIFY(v12->pinned().isEmpty()); // nothing watched yet
    }
};

QTEST_GUILESS_MAIN(TestRecent)
#include "tst_recent.moc"
