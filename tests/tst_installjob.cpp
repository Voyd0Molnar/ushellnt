// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Plugin archives unpack on a thread of their own (InstallJob): the GUI thread keeps running meanwhile, progress comes,
// a cancel stops it and leaves nothing behind, a bad archive ends with why.

#include "archive.h"
#include "installjob.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <atomic>

class TestInstallJob : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    InstallJob *m_job = nullptr;

    QString path(const QString &name) const { return m_dir.filePath(name); }
    static void write(const QString &file, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    // A .tar.gz of src/<folder>, or "" without a tar program.
    QString tar(const QString &archive, const QString &folder)
    {
        const QString program = Archive::tarProgram();
        if (program.isEmpty())
            return QString();
        QProcess p;
        p.start(program, {"-czf", archive, "-C", path("src"), folder});
        p.waitForFinished(30000);
        return p.exitCode() == 0 ? archive : QString();
    }
    // Anything the unpacking left in `dir`: its ".unpack-*" folders.
    static QStringList leftovers(const QString &dir)
    {
        return QDir(dir).entryList({".unpack-*"}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    }
    // Waits until the job has finished (the queued collect() ran).
    bool waitIdle(int ms = 30000)
    {
        QElapsedTimer clock;
        clock.start();
        while (m_job->running() && clock.elapsed() < ms)
            QTest::qWait(20);
        return !m_job->running();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_job = new InstallJob(this);
        QCOMPARE(InstallJob::instance(), m_job);
    }

    void unpacksOffTheGuiThread()
    {
        // A small archive: two folders, a few files each.
        for (const char *folder : {"Small", "Small-Dark"}) {
            write(path(QString("src/pack/%1/index.txt").arg(folder)), "x");
            for (int i = 0; i < 20; ++i)
                write(path(QString("src/pack/%1/apps/48/app%2.png").arg(folder).arg(i)), "png");
        }
        const QString archive = tar(path("small.tar.gz"), "pack");
        if (archive.isEmpty())
            QSKIP("no tar here");
        const QString into = path("unpacked");
        QVERIFY(QDir().mkpath(into));

        // The GUI thread keeps turning while the work runs.
        int ticks = 0;
        QTimer ticker;
        ticker.setInterval(5);
        connect(&ticker, &QTimer::timeout, this, [&ticks] { ++ticks; });
        ticker.start();

        QSignalSpy progress(m_job, &InstallJob::progress);
        QSignalSpy finished(m_job, &InstallJob::finished);
        std::atomic<bool> onWorker{false};
        QVariantMap seen;
        QThread *gui = QThread::currentThread();
        QString why;
        QVERIFY(m_job->start(
            "plugin", archive,
            [archive, into, gui, &onWorker](Archive::Progress &p) {
                onWorker = QThread::currentThread() != gui;
                QString error;
                const bool ok = Archive::unpack(archive, into, Archive::Limits(), &error, &p);
                return QVariantMap{{"ok", ok}, {"error", error}};
            },
            [&seen, gui](const QVariantMap &result) {
                QCOMPARE(QThread::currentThread(), gui); // done runs on the GUI thread
                seen = result;
            },
            &why));
        QVERIFY(m_job->running());
        QCOMPARE(m_job->kind(), QString("plugin"));
        QCOMPARE(m_job->archiveName(), QString("small.tar.gz"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
        QVERIFY(onWorker.load());
        QVERIFY(ticks > 0);
        QVERIFY(!progress.isEmpty());
        QVERIFY2(seen.value("ok").toBool(), qPrintable(seen.value("error").toString()));
        QCOMPARE(finished.first().at(0).toString(), QString("plugin"));
        // The last count: everything there was.
        QVERIFY(m_job->total() > 0);
        QCOMPARE(m_job->done(), m_job->total());
        QVERIFY(QFile::exists(into + "/pack/Small/apps/48/app0.png"));
        QVERIFY(QFile::exists(into + "/pack/Small-Dark/apps/48/app19.png"));
        QVERIFY(!m_job->running());
    }

    void oneAtATime()
    {
        QSignalSpy finished(m_job, &InstallJob::finished);
        QVERIFY(m_job->start("plugin", path("a.zip"), [](Archive::Progress &p) {
            while (!p.cancelled())
                QThread::msleep(10);
            return QVariantMap{{"ok", false}};
        }, nullptr));
        QString why;
        QVERIFY(!m_job->start("other", path("b.zip"), [](Archive::Progress &) { return QVariantMap{{"ok", true}}; }, nullptr, &why));
        QCOMPARE(why, QString("busy"));
        QCOMPARE(m_job->kind(), QString("plugin"));
        m_job->cancel();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QVERIFY(finished.first().at(1).toMap().value("cancelled").toBool());
        QVERIFY(waitIdle());
    }

    void cancelLeavesNothing()
    {
        // A work that unpacks into a temp folder in the target, as an
        // installer does, and is stopped half way.
        const QString into = path("cancelled");
        QDir().mkpath(into);
        QSignalSpy finished(m_job, &InstallJob::finished);
        std::atomic<bool> started{false};
        QVERIFY(m_job->start("other", path("big.tar.xz"), [into, &started](Archive::Progress &p) {
            QTemporaryDir tmp(QDir(into).absoluteFilePath(".unpack-XXXXXX"));
            p.total = 1000;
            for (int i = 0; i < 1000 && !p.cancelled(); ++i) {
                QFile f(tmp.filePath(QString("f%1").arg(i)));
                if (f.open(QIODevice::WriteOnly))
                    f.write("x");
                p.done = i + 1;
                started = true;
                QThread::msleep(5);
            }
            return QVariantMap{{"ok", !p.cancelled()}, {"error", p.cancelled() ? Archive::cancelledText() : QString()}};
        }, nullptr));
        QTRY_VERIFY_WITH_TIMEOUT(started.load(), 10000);
        m_job->cancel();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        const QVariantMap result = finished.first().at(1).toMap();
        QVERIFY(result.value("cancelled").toBool());
        QCOMPARE(result.value("error").toString(), Archive::cancelledText());
        QVERIFY(leftovers(into).isEmpty());
        QVERIFY(m_job->done() < 1000);
    }

    void cancelledUnpackWritesNothing()
    {
        write(path("src/one/file.txt"), "x");
        const QString archive = tar(path("one.tar.gz"), "one");
        if (archive.isEmpty())
            QSKIP("no tar here");
        const QString into = path("never");
        QDir().mkpath(into);
        Archive::Progress progress;
        progress.cancel = true;
        QString error;
        QVERIFY(!Archive::unpack(archive, into, Archive::Limits(), &error, &progress));
        QCOMPARE(error, Archive::cancelledText());
        QVERIFY(QDir(into).isEmpty());
    }

    void badArchiveEndsWithWhy()
    {
        write(path("broken.tar.gz"), "not an archive");
        const QString into = path("bad");
        QVERIFY(QDir().mkpath(into));
        QSignalSpy finished(m_job, &InstallJob::finished);
        const QString archive = path("broken.tar.gz");
        QVERIFY(m_job->start("plugin", archive, [archive, into](Archive::Progress &p) {
            QString error;
            const bool ok = Archive::unpack(archive, into, Archive::Limits(), &error, &p);
            return QVariantMap{{"ok", ok}, {"error", error}};
        }, nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
        const QVariantMap result = finished.first().at(1).toMap();
        QVERIFY(!result.value("ok").toBool());
        QVERIFY(!result.value("cancelled").toBool());
        if (!Archive::tarProgram().isEmpty())
            QVERIFY2(result.value("error").toString().startsWith("could not unpack broken.tar.gz"),
                     qPrintable(result.value("error").toString()));
        QVERIFY(QDir(into).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty());
    }

    void quittingWaitsForTheWorker()
    {
        std::atomic<bool> ended{false};
        QVERIFY(m_job->start("plugin", path("c.zip"), [&ended](Archive::Progress &p) {
            while (!p.cancelled())
                QThread::msleep(10);
            ended = true;
            return QVariantMap{{"ok", false}};
        }, [](const QVariantMap &) { QFAIL("no done after a shutdown"); }));
        QVERIFY(m_job->shutdown(5000));
        QVERIFY(ended.load());
        QVERIFY(!m_job->running());
        QTest::qWait(50); // the queued collect() finds nothing to do
        QVERIFY(!m_job->running());
    }

    void afterAShutdownTheNextJobIsItsOwn()
    {
        // The worker shutdown() took away may still have its collect()
        // queued: started at once, the next job is not collected by it
        // (which waited for the new worker on the GUI thread).
        QVERIFY(m_job->start("plugin", path("f.zip"), [](Archive::Progress &p) {
            while (!p.cancelled())
                QThread::msleep(10);
            return QVariantMap{{"ok", false}};
        }, nullptr));
        QVERIFY(m_job->shutdown(5000));
        QSignalSpy finished(m_job, &InstallJob::finished);
        std::atomic<bool> release{false};
        QVariantMap seen;
        QVERIFY(m_job->start("other", path("g.zip"), [&release](Archive::Progress &) {
            while (!release.load())
                QThread::msleep(5);
            return QVariantMap{{"ok", true}};
        }, [&seen](const QVariantMap &result) { seen = result; }));
        QTest::qWait(100); // the old worker's collect() runs here
        QVERIFY(m_job->running());
        QCOMPARE(m_job->kind(), QString("other"));
        release = true;
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QVERIFY(seen.value("ok").toBool());
        QVERIFY(!seen.value("cancelled").toBool());
        QVERIFY(waitIdle());
    }

    void cancelAfterTheWorkIsDone()
    {
        // The work has finished (the files are in place) and its result is
        // on the way to the GUI thread when the user presses Stop: the
        // result says what happened, not "cancelled".
        std::atomic<bool> returned{false};
        QSignalSpy finished(m_job, &InstallJob::finished);
        QVERIFY(m_job->start("other", path("d.zip"), [&returned](Archive::Progress &) {
            returned = true;
            return QVariantMap{{"ok", true}, {"names", QStringList{"Theme"}}};
        }, nullptr));
        QElapsedTimer clock;
        clock.start();
        while (!returned.load() && clock.elapsed() < 10000)
            QThread::msleep(5);
        QThread::msleep(100); // the worker ends; no events here, so collect() waits
        QVERIFY(m_job->running());
        m_job->cancel();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        const QVariantMap result = finished.first().at(1).toMap();
        QVERIFY(result.value("ok").toBool());
        QVERIFY(!result.value("cancelled").toBool());
        QCOMPARE(result.value("names").toStringList(), QStringList{"Theme"});
        QVERIFY(waitIdle());
    }

    void destroyedWhileRunning()
    {
        // Another job object (not the instance): destroyed with a worker
        // running, it stops the work and waits; `done` never runs.
        auto *job = new InstallJob;
        QCOMPARE(InstallJob::instance(), m_job);
        std::atomic<bool> ended{false};
        bool doneCalled = false;
        QVERIFY(job->start("plugin", path("e.zip"), [&ended](Archive::Progress &p) {
            while (!p.cancelled())
                QThread::msleep(10);
            ended = true;
            return QVariantMap{{"ok", false}};
        }, [&doneCalled](const QVariantMap &) { doneCalled = true; }));
        QTest::qWait(30);
        delete job;
        QVERIFY(ended.load());
        QTest::qWait(50);
        QVERIFY(!doneCalled);
        QCOMPARE(InstallJob::instance(), m_job);
    }
};

QTEST_GUILESS_MAIN(TestInstallJob)
#include "tst_installjob.moc"
