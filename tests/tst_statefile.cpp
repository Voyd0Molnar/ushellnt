// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// StateFile (core/common/statefile.h): the shell's files written whole or
// not at all, a broken one falling back to its last good copy, a newer
// version's file kept, a lock for files several processes change.

#include "statefile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

class TestStateFile : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString file(const char *name) const { return m_dir.filePath(QString::fromLatin1(name)); }

    static QByteArray bytesOf(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    static void put(const QString &path, const QByteArray &bytes)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }

private slots:
    void init()
    {
        StateFile::takeNotes(); // each case starts with none
    }

    void missingIsAFirstStart()
    {
        const StateFile::Loaded loaded = StateFile::loadJson(file("none.json"), "test");
        QCOMPARE(loaded.source, StateFile::Source::Missing);
        QVERIFY(!loaded.ok());
        QVERIFY(loaded.json.isEmpty());
        QVERIFY(StateFile::takeNotes().isEmpty());
    }

    void savedIsRead()
    {
        const QString path = file("plain.json");
        QVERIFY(StateFile::saveJson(path, QJsonObject{{"a", 1}, {"b", "two"}}));
        const StateFile::Loaded loaded = StateFile::loadJson(path, "test");
        QCOMPARE(loaded.source, StateFile::Source::File);
        QCOMPARE(loaded.json.value("b").toString(), QString("two"));
        QVERIFY(!QFile::exists(StateFile::backupPath(path))); // asked for none
        QVERIFY(StateFile::takeNotes().isEmpty());
    }

    // Cut short by a power cut: the last good copy is read and written
    // back, the broken file kept beside it, the user told once.
    void truncatedFallsBackToTheBackup()
    {
        const QString path = file("layout-like.json");
        QVERIFY(StateFile::saveJson(path, QJsonObject{{"accent", "#ff8800"}, {"glassTint", 0.3}}, true));
        QVERIFY(QFile::exists(StateFile::backupPath(path)));
        const QByteArray good = bytesOf(path);
        put(path, good.left(good.size() / 2));

        const StateFile::Loaded loaded = StateFile::loadJson(path, "test");
        QCOMPARE(loaded.source, StateFile::Source::Backup);
        QVERIFY(loaded.ok());
        QVERIFY(!loaded.why.isEmpty());
        QCOMPARE(loaded.json.value("accent").toString(), QString("#ff8800"));
        QCOMPARE(bytesOf(StateFile::brokenPath(path)), good.left(good.size() / 2)); // what was there, kept
        QCOMPARE(bytesOf(path), good);                                                // the next start finds a good file
        QVERIFY(QFile::exists(StateFile::backupPath(path)));                          // and the copy stays
        const QList<StateFile::Noted> notes = StateFile::takeNotes();
        QCOMPARE(notes.size(), 1);
        QCOMPARE(notes.first().kind, StateFile::Note::Restored);
        QCOMPARE(notes.first().path, path);
        QVERIFY(StateFile::takeNotes().isEmpty()); // said once
        QCOMPARE(StateFile::loadJson(path, "test").source, StateFile::Source::File);
    }

    void brokenWithoutBackupIsSaid()
    {
        const QString path = file("broken.json");
        put(path, "{ \"items\": [ 1, 2");
        const StateFile::Loaded loaded = StateFile::loadJson(path, "test");
        QCOMPARE(loaded.source, StateFile::Source::Broken);
        QVERIFY(!loaded.ok());
        QVERIFY(loaded.json.isEmpty());
        QVERIFY(QFile::exists(StateFile::brokenPath(path)));
        const QList<StateFile::Noted> notes = StateFile::takeNotes();
        QCOMPARE(notes.size(), 1);
        QCOMPARE(notes.first().kind, StateFile::Note::Reset);
    }

    void emptyOrNotAnObjectIsBroken()
    {
        const QString empty = file("empty.json");
        put(empty, QByteArray());
        QCOMPARE(StateFile::loadJson(empty).source, StateFile::Source::Broken);
        const QString array = file("array.json");
        put(array, "[ 1, 2, 3 ]");
        QCOMPARE(StateFile::loadJson(array).source, StateFile::Source::Broken);
        QVERIFY(StateFile::takeNotes().isEmpty()); // no store named: no note
    }

    void tooBigIsNotRead()
    {
        const QString path = file("big.json");
        put(path, "{ \"x\": \"" + QByteArray(4096, 'a') + "\" }");
        QCOMPARE(StateFile::loadJson(path, QString(), 1024).source, StateFile::Source::Broken);
        QCOMPARE(StateFile::loadJson(path, QString(), 1024 * 1024).source, StateFile::Source::File);
    }

    // A write that cannot be finished leaves the old file as it was.
    void failedSaveKeepsTheOldFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("kept.json");
        QVERIFY(StateFile::saveJson(path, QJsonObject{{"version", 1}}));
        const QByteArray before = bytesOf(path);
#ifdef Q_OS_WIN
        // A read-only file is not replaced (the rename over it fails).
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser));
#else
        // A folder that takes no new file: the temporary file cannot be made.
        QVERIFY(QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        {
            QFile probe(dir.filePath("probe"));
            if (probe.open(QIODevice::WriteOnly)) { // root writes anyway
                probe.close();
                probe.remove();
                QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
                QSKIP("this user can write into a read-only folder");
            }
        }
#endif
        QString error;
        QVERIFY(!StateFile::saveJson(path, QJsonObject{{"version", 2}}, false, QJsonDocument::Indented, false, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(bytesOf(path), before);
#ifdef Q_OS_WIN
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#else
        QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
        QCOMPARE(StateFile::loadJson(path).json.value("version").toInt(), 1);
    }

    void ownerOnly()
    {
#ifdef Q_OS_WIN
        QSKIP("permissions are an access list on Windows");
#else
        const QString path = file("secret.json");
        QVERIFY(StateFile::saveJson(path, QJsonObject{{"k", "v"}}, false, QJsonDocument::Compact, true));
        const QFileDevice::Permissions p = QFileInfo(path).permissions();
        QVERIFY(!(p & (QFileDevice::ReadGroup | QFileDevice::ReadOther | QFileDevice::WriteGroup | QFileDevice::WriteOther)));
#endif
    }

    void formatNumbers()
    {
        QCOMPARE(StateFile::format(QJsonObject{}), 1); // every 0.x file
        QCOMPARE(StateFile::format(QJsonObject{{"format", 3}}), 3);
        QCOMPARE(StateFile::format(QJsonObject{{"format", "3"}}), 1); // not a number: none
        QCOMPARE(StateFile::format(QJsonObject{}, 0), 0);
    }

    // A file of a newer version: kept as it is, once per content.
    void newerFileIsKept()
    {
        const QString path = file("newer.json");
        const QJsonObject json{{"format", 2}, {"futureThing", true}};
        QVERIFY(StateFile::saveJson(path, json));
        QCOMPARE(StateFile::keepNewer(path, QJsonObject{{"format", 1}}, 1, "test"), QString()); // not newer
        const QString copy = StateFile::keepNewer(path, json, 1, "test");
        QCOMPARE(copy, StateFile::newerPath(path));
        QCOMPARE(bytesOf(copy), bytesOf(path));
        QList<StateFile::Noted> notes = StateFile::takeNotes();
        QCOMPARE(notes.size(), 1);
        QCOMPARE(notes.first().kind, StateFile::Note::Newer);
        QCOMPARE(StateFile::keepNewer(path, json, 1, "test"), copy); // the same file again
        QVERIFY(StateFile::takeNotes().isEmpty());                   // no second word
    }

    void unknownKeysSurvive()
    {
        const QJsonObject stored{{"format", 2}, {"futureThing", true}, {"accent", "#000000"}};
        const QJsonObject ours{{"accent", "#ff8800"}};
        const QJsonObject out = StateFile::keepUnknown(stored, ours);
        QCOMPARE(out.value("accent").toString(), QString("#ff8800"));
        QVERIFY(out.value("futureThing").toBool());
        QCOMPARE(out.value("format").toInt(), 2);
    }

    // Two writers of one file: the second waits for the first.
    void lockIsExclusive()
    {
        const QString path = file("shared.json");
        {
            StateFile::Lock first(path);
            QVERIFY(first.locked());
            StateFile::Lock second(path, 100);
            QVERIFY(!second.locked());
        }
        StateFile::Lock again(path, 100);
        QVERIFY(again.locked());
    }
};

QTEST_GUILESS_MAIN(TestStateFile)
#include "tst_statefile.moc"
