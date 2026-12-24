// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The layout editor on its own (no bars, no host): undo gives back all of
// a widget, a burst of changes to one setting is one step and few writes,
// and a file read again leaves nothing to redo. Watched, the file changed by
// another program is read again - not one of our own writes, not a file
// half written - and wins over a write of ours still held back.

#include "layout.h"
#include "layouteditor.h"
#include "testtime.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class TestLayoutEditor : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString path() const { return m_dir.filePath("layout.json"); }

    // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
    void writeLayout()
    {
        QFile f(path());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", "
                "\"sl" "ots\": { \"end\": [ "
                "{ \"id\": \"clock\", \"plugin\": \"ushellnt.widget.clock\", "
                "\"settings\": { \"format\": \"24h\", \"showSeconds\": true }, \"screens\": \"primary\" }, "
                "{ \"id\": \"tray\", \"plugin\": \"ushellnt.widget.tray\" } ] } } ] }");
    }
    // Another program writing the file: in place, or (`replace`) as editors
    // do, a new file renamed over the old one.
    void writeOutside(const QByteArray &bytes, bool replace = false)
    {
        if (replace) {
            QSaveFile f(path());
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(bytes);
            QVERIFY(f.commit());
            return;
        }
        QFile f(path());
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }
    // A whole layout with one accent (plain strings: see writeLayout).
    static QByteArray withAccent(const char *accent)
    {
        return QByteArray("{ \"accent\": \"") + accent
               + "\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                 "{ \"id\": \"clock\", \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }";
    }
    QJsonObject onDisk() const
    {
        QFile f(path());
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    static QJsonArray endSlot(const QJsonObject &layout)
    {
        return layout.value("surfaces").toArray().at(0).toObject().value("sl" "ots").toObject().value("end").toArray();
    }

private slots:
    void init()
    {
        writeLayout();
    }

    // Removed and taken back: the same id, its settings, its screens, its place.
    void removeThenUndoGivesAllBack()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        const QJsonObject clock = endSlot(editor.json()).at(0).toObject();
        QVERIFY(editor.removeWidget("clock"));
        QCOMPARE(endSlot(editor.json()).size(), 1);
        QVERIFY(editor.undo());
        const QJsonArray back = endSlot(editor.json());
        QCOMPARE(back.size(), 2);
        QCOMPARE(back.at(0).toObject(), clock);
        QCOMPARE(back.at(0).toObject().value("id").toString(), QString("clock"));
        QCOMPARE(back.at(0).toObject().value("settings").toObject().value("format").toString(), QString("24h"));
        QCOMPARE(endSlot(onDisk()).at(0).toObject(), clock); // written back too
        QVERIFY(editor.redo());
        QCOMPARE(endSlot(editor.json()).size(), 1);
    }

    // A spin box's arrow held: 100 values of one setting in a row are one
    // undo step and a few writes; the last value reaches the file.
    void burstIsOneStep()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        const int writesBefore = editor.writes();
        // A pause of half a second ends a burst (LayoutEditor::kCoalesceMs).
        // The machine itself may stall that long between two calls (VM run
        // 28: a loaded virtual machine, ctest running tests side by side):
        // such a gap may start a step of its own, and only such a gap. Each
        // gap is measured from before one call to after the next, so it is
        // never shorter than the pause the editor saw.
        int stalls = 0;
        qint64 longest = 0;
        QElapsedTimer clock;
        clock.start();
        qint64 before = clock.elapsed();
        for (int i = 1; i <= 100; ++i) {
            const qint64 start = clock.elapsed();
            QVERIFY(editor.setValues(QJsonObject{{"glassTint", i / 100.0}}, "glassTint"));
            const qint64 gap = clock.elapsed() - before;
            if (i > 1) {
                longest = qMax(longest, gap);
                if (gap >= 500)
                    ++stalls;
            }
            before = start;
        }
        QCOMPARE(editor.json().value("glassTint").toDouble(), 1.0);
        QVERIFY(editor.writes() - writesBefore <= 3 + stalls);
        QTRY_COMPARE(onDisk().value("glassTint").toDouble(), 1.0); // the held-back write
        QVERIFY(editor.writes() - writesBefore <= 4 + stalls);
        int steps = 0;
        while (editor.json().contains("glassTint") && editor.undo())
            ++steps;
        QVERIFY2(steps >= 1 && steps <= 1 + stalls,
                 qPrintable(QString("%1 undo steps for the burst, %2 gaps of half a second or more (longest %3 ms)")
                                .arg(steps)
                                .arg(stalls)
                                .arg(longest)));
        QVERIFY(!editor.json().contains("glassTint"));
        QVERIFY(!editor.canUndo()); // the whole burst was one step (or one per stall)
        QVERIFY(!onDisk().contains("glassTint"));
    }

    // Two settings, or the same one after a pause, are steps of their own;
    // a burst that ends where it began leaves no step.
    void stepsOfTheirOwn()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QVERIFY(editor.setValues(QJsonObject{{"glassTint", 0.3}}, "glassTint"));
        QVERIFY(editor.setValues(QJsonObject{{"accent", "#ff8800"}}, "accent"));
        QVERIFY(editor.undo());
        QCOMPARE(editor.json().value("glassTint").toDouble(), 0.3);
        QVERIFY(editor.undo());
        QVERIFY(!editor.canUndo());

        QVERIFY(editor.setValues(QJsonObject{{"glassTint", 0.3}}, "glassTint"));
        QTest::qWait(LayoutEditor::kCoalesceMs + 100);
        QVERIFY(editor.setValues(QJsonObject{{"glassTint", 0.6}}, "glassTint"));
        QVERIFY(editor.undo());
        QCOMPARE(editor.json().value("glassTint").toDouble(), 0.3);
        QVERIFY(editor.undo());
        QVERIFY(!editor.canUndo());

        // On and off again in one go: nothing changed, nothing to undo.
        QVERIFY(editor.setValues(QJsonObject{{"followTextScale", true}}, "followTextScale"));
        QVERIFY(editor.setValues(QJsonObject{{"followTextScale", QJsonValue(QJsonValue::Null)}}, "followTextScale"));
        QVERIFY(!editor.canUndo());

        // Without a name every change is a step, however quick.
        QVERIFY(editor.setValue("accent", "#111111"));
        QVERIFY(editor.setValue("accent", "#222222"));
        QVERIFY(editor.undo());
        QCOMPARE(editor.json().value("accent").toString(), QString("#111111"));
    }

    // The file read again (edited by hand, `msg reload`): nothing to undo or
    // redo into the old one, and a write still held back does not overwrite it.
    void readAgainClearsSteps()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QVERIFY(editor.setValue("accent", "#ff8800"));
        QVERIFY(editor.undo());
        QVERIFY(editor.canRedo());
        for (int i = 1; i <= 5; ++i)
            editor.setValues(QJsonObject{{"glassTint", i / 10.0}}, "glassTint");
        writeLayout(); // someone else's file now
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QVERIFY(!editor.canUndo());
        QVERIFY(!editor.canRedo());
        QTest::qWait(LayoutEditor::kSaveMs + 200);
        QVERIFY(!onDisk().contains("glassTint")); // the held-back write was dropped
    }

    // Changed by another program: read again, once, with nothing to undo.
    void outsideChangeIsRead()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setWatching(true);
        QVERIFY(editor.watching());
        QVERIFY(editor.setValue("glassTint", 0.2));
        QVERIFY(editor.canUndo());
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        QSignalSpy changed(&editor, &LayoutEditor::changed);
        writeOutside(withAccent("#123456"));
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(editor.json().value("accent").toString(), QString("#123456"));
        QVERIFY(!editor.json().contains("glassTint"));
        QVERIFY(!editor.canUndo());
        QVERIFY(!editor.canRedo());
        QVERIFY(changed.count() >= 1);
        QTest::qWait(LayoutEditor::kOutsideMs + 300);
        QCOMPARE(reloaded.count(), 1); // said once
    }

    // Our own writes are no news, nor is a save of the same bytes.
    void ownSaveIsNotReadAgain()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setWatching(true);
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        QVERIFY(editor.setValue("accent", "#ff8800"));
        QVERIFY(editor.setValue("accent", "#00ff88"));
        QVERIFY(editor.undo());
        QTest::qWait(LayoutEditor::kOutsideMs + 400);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(editor.canRedo()); // nothing read again: redo is still there
        QCOMPARE(onDisk().value("accent").toString(), QString("#ff8800"));
    }

    // Half written by an editor: nothing read, nothing written - the file and
    // its last good copy stay; the finished file is read.
    void halfWrittenWaits()
    {
        LayoutEditor editor;
        editor.setBackups(true);
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setWatching(true);
        QFile backup(LayoutEditor::backupPath(path()));
        QVERIFY(backup.open(QIODevice::ReadOnly));
        const QByteArray goodCopy = backup.readAll();
        backup.close();
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        const QByteArray half = "{ \"accent\": \"#abcdef\", \"surfaces\": [ { \"plu";
        writeOutside(half);
        QTest::qWait(LayoutEditor::kOutsideMs + 400);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(!editor.json().contains("accent"));
        QFile file(path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), half); // not written over
        file.close();
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), goodCopy);
        backup.close();
        // A change of ours meanwhile waits too.
        QVERIFY(editor.setValue("glassTint", 0.5));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), half);
        file.close();
        writeOutside(withAccent("#abcdef"));
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(editor.json().value("accent").toString(), QString("#abcdef"));
        QVERIFY(!editor.json().contains("glassTint")); // the file won
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), withAccent("#abcdef")); // the new last good copy
    }

    // Replaced by a rename (editors, sync tools): seen, and seen again.
    void replacedFileStaysWatched()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setWatching(true);
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        writeOutside(withAccent("#111111"), true);
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(editor.json().value("accent").toString(), QString("#111111"));
        writeOutside(withAccent("#222222"), true);
        QTRY_COMPARE(reloaded.count(), 2);
        QCOMPARE(editor.json().value("accent").toString(), QString("#222222"));
        // And our own save after it (also a rename) is still not news.
        QVERIFY(editor.setValue("glassTint", 0.3));
        QTest::qWait(LayoutEditor::kOutsideMs + 400);
        QCOMPARE(reloaded.count(), 2);
    }

    // A write of ours held back for a burst gives way to the file changed
    // outside: theirs is read, ours never written.
    void outsideWinsOverHeldWrite()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setWatching(true);
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        for (int i = 1; i <= 5; ++i)
            QVERIFY(editor.setValues(QJsonObject{{"glassTint", i / 10.0}}, "glassTint"));
        writeOutside(withAccent("#00ff00"));
        QTRY_COMPARE(reloaded.count(), 1);
        QTest::qWait(LayoutEditor::kSaveMs + 300);
        QCOMPARE(onDisk().value("accent").toString(), QString("#00ff00"));
        QVERIFY(!onDisk().contains("glassTint"));
        QVERIFY(!editor.json().contains("glassTint"));
    }

    // Not watching (safe mode, or turned off): the file is left to itself.
    void notWatchingIsQuiet()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        writeOutside(withAccent("#333333"));
        QTest::qWait(LayoutEditor::kOutsideMs + 300);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(!editor.json().contains("accent"));
    }

    // A program that may not change the layout now (the host in kiosk mode):
    // asked, the change is left unread.
    void outsideRefused()
    {
        LayoutEditor editor;
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        editor.setOutsideAllowed([] { return false; });
        editor.setWatching(true);
        QSignalSpy reloaded(&editor, &LayoutEditor::reloadedFromFile);
        writeOutside(withAccent("#444444"));
        QTest::qWait(LayoutEditor::kOutsideMs + 400);
        QCOMPARE(reloaded.count(), 0);
        QVERIFY(!editor.json().contains("accent"));
    }

    // The user's layout cut short by a power cut: the last good copy is
    // used (with what the user had changed), the broken file kept, the
    // copy itself kept too.
    void truncatedFallsBackToTheBackup()
    {
        QFile::remove(LayoutEditor::backupPath(path()));
        QFile::remove(LayoutEditor::brokenPath(path()));
        {
            LayoutEditor editor;
            editor.setBackups(true);
            QString error;
            QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
            QVERIFY(editor.setValues(QJsonObject{{"accent", "#ff8800"}}));
        }
        QVERIFY(QFile::exists(LayoutEditor::backupPath(path())));
        QFile f(path());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray good = f.readAll();
        f.close();
        writeOutside(good.left(good.size() / 3));

        LayoutEditor editor;
        editor.setBackups(true);
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QVERIFY(!editor.recovered().isEmpty());
        QCOMPARE(editor.json().value("accent").toString(), QString("#ff8800"));
        QVERIFY(QFile::exists(LayoutEditor::brokenPath(path())));
        QVERIFY(QFile::exists(LayoutEditor::backupPath(path())));
        QCOMPARE(onDisk().value("accent").toString(), QString("#ff8800")); // a good file again
        QFile::remove(LayoutEditor::backupPath(path()));
        QFile::remove(LayoutEditor::brokenPath(path()));
    }

    // A layout saved by a newer version (format 2): kept as layout.json.newer
    // before this version writes; its unknown keys survive the next save;
    // the file then carries this version's format, so the newer version
    // migrates it rather than taking it for its own shape.
    void newerLayoutIsKeptAndItsKeysSurvive()
    {
        const QString newer = path() + ".newer";
        QFile::remove(newer);
        QFile::remove(LayoutEditor::backupPath(path()));
        writeOutside("{ \"format\": 2, \"futureThing\": { \"x\": 1 }, \"theme\": \"ushellnt.theme.liquid\", "
                     "\"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                     "{ \"id\": \"clock\", \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        LayoutEditor editor;
        editor.setBackups(true);
        QString error;
        QVERIFY2(editor.load(path(), path(), &error), qPrintable(error));
        QCOMPARE(editor.newerKept(), newer);
        QFile copy(newer);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        const QJsonObject kept = QJsonDocument::fromJson(copy.readAll()).object();
        QCOMPARE(kept.value("format").toInt(), 2);
        QVERIFY(kept.contains("futureThing"));
        copy.close();

        QVERIFY(editor.setValues(QJsonObject{{"accent", "#123456"}}));
        const QJsonObject saved = onDisk();
        QCOMPARE(saved.value("accent").toString(), QString("#123456"));
        QCOMPARE(saved.value("futureThing").toObject().value("x").toInt(), 1);
        QCOMPARE(saved.value("format").toInt(), Layout::kFormat);
        QFile::remove(newer);
        QFile::remove(LayoutEditor::backupPath(path()));
    }

    // Older files: format 1 is where numbering began, so every 0.x layout
    // (no "format") is read as it is, unchanged; a format below 1 is taken
    // through each step up to Layout::kFormat.
    void migrationsChain()
    {
        int from = -1;
        const QJsonObject plain{{"theme", "ushellnt.theme.liquid"}};
        QCOMPARE(Layout::migrate(plain, &from), plain); // a 0.x file: nothing added
        QCOMPARE(from, 1);
        const QJsonObject zero = Layout::migrate(QJsonObject{{"format", 0}, {"theme", "x"}}, &from);
        QCOMPARE(from, 0);
        QCOMPARE(zero.value("format").toInt(), Layout::kFormat);
        QCOMPARE(zero.value("theme").toString(), QString("x"));
        const QJsonObject future{{"format", Layout::kFormat + 1}, {"theme", "y"}};
        QCOMPARE(Layout::migrate(future, &from), future); // newer: left as it is
        QCOMPARE(from, Layout::kFormat + 1);
    }
};

QTEST_GUILESS_MAIN(TestLayoutEditor)
#include "tst_layouteditor.moc"
