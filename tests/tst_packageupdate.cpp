// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A Store update while the shell runs (core/host/packageupdate.h): the
// staged update's offer (once per version), Restart now and the locked
// session's restart (the version noted, the shell asked to leave), "Updated
// to" once after a start, the providers ended for the update, and none of
// it in the GitHub edition. Windows' PackageCatalog and the Store are never
// asked: a source of the test's own says "staged", the notices are hooks,
// the state folder a temporary one.

#include "edition.h"
#include "guardpolicy.h"
#include "packageupdate.h"
#include "pluginregistry.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "testtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QTest>

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    return true;
}();

namespace {

struct Offer
{
    QString title, body;
    QVariantList actions;
    std::function<void(const QString &)> answer;
};

// What the hooks were asked.
struct Seen
{
    QList<Offer> offers;
    QStringList posts; // "title|kind"
    int leaves = 0;
    bool whenLocked = true;
    QString url;
    QStringList opened;
    bool quiet = false; // offer() answers false (a mode that wants quiet)

    PackageUpdate::Hooks hooks()
    {
        PackageUpdate::Hooks h;
        h.offer = [this](const QString &title, const QString &body, const QVariantList &actions,
                         const std::function<void(const QString &)> &answer) {
            if (quiet)
                return false;
            offers.append({title, body, actions, answer});
            return true;
        };
        h.post = [this](const QString &title, const QString &, const QString &kind) {
            posts << title + QLatin1Char('|') + kind;
        };
        h.leave = [this] { ++leaves; };
        h.mayRestartWhenLocked = [this] { return whenLocked; };
        h.whatsNewUrl = [this] { return url; };
        h.open = [this](const QString &u) { opened << u; };
        return h;
    }
};

QStringList ids(const QVariantList &actions)
{
    QStringList out;
    for (const QVariant &a : actions)
        out << a.toMap().value(QStringLiteral("id")).toString();
    return out;
}

QJsonObject readJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

} // namespace

class TestPackageUpdate : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));
    }

    void shortVersions()
    {
        QCOMPARE(PackageUpdate::shortVersion(QStringLiteral("1.2.3.0")), QStringLiteral("1.2.3"));
        QCOMPARE(PackageUpdate::shortVersion(QStringLiteral("1.2.3.4")), QStringLiteral("1.2.3.4"));
        QCOMPARE(PackageUpdate::shortVersion(QStringLiteral("1.2")), QStringLiteral("1.2"));
        QCOMPARE(PackageUpdate::shortVersion(QStringLiteral(" 1.0.0.0 ")), QStringLiteral("1.0.0"));
    }

    // Staged: one offer with Restart now and Later, however often Windows
    // says it; the running version staged again (a repair) offers nothing.
    void stagedOffersOnce()
    {
        QTemporaryDir state;
        Seen seen;
        PackageUpdate::Source source;
        PackageUpdate update(&source, seen.hooks(), state.path());

        emit source.staged(QStringLiteral("1.0.0.0"));
        QCOMPARE(seen.offers.size(), 0);
        QVERIFY(update.pending().isEmpty());

        emit source.staged(QStringLiteral("1.1.0.0"));
        emit source.staged(QStringLiteral("1.1.0.0"));
        QCOMPARE(seen.offers.size(), 1);
        QCOMPARE(update.pending(), QStringLiteral("1.1.0"));
        QCOMPARE(ids(seen.offers.first().actions), QStringList({QStringLiteral("restart"), QStringLiteral("later")}));
        QVERIFY2(seen.offers.first().body.contains(QStringLiteral("1.1.0")), qPrintable(seen.offers.first().body));
        QCOMPARE(seen.leaves, 0); // never on its own while unlocked

        // Later: nothing happens, and no second card for the same version.
        seen.offers.first().answer(QStringLiteral("later"));
        QCOMPARE(seen.leaves, 0);
        emit source.staged(QStringLiteral("1.1.0.0"));
        QCOMPARE(seen.offers.size(), 1);

        // A newer one staged meanwhile is offered again.
        emit source.staged(QStringLiteral("1.2.0.0"));
        QCOMPARE(seen.offers.size(), 2);
        QCOMPARE(update.pending(), QStringLiteral("1.2.0"));
    }

    // A mode that wants quiet: no card, but the notice is kept.
    void quietKeepsItInTheHistory()
    {
        QTemporaryDir state;
        Seen seen;
        seen.quiet = true;
        PackageUpdate::Source source;
        PackageUpdate update(&source, seen.hooks(), state.path());
        emit source.staged(QStringLiteral("1.1.0.0"));
        QCOMPARE(seen.posts.size(), 1);
        QVERIFY(seen.posts.first().endsWith(QStringLiteral("|info")));
    }

    // Restart now: the version noted in update.json, the shell asked to
    // leave (the host then exits with ShellState::kExitUpdate).
    void restartNowNotesAndLeaves()
    {
        QTemporaryDir state;
        Seen seen;
        PackageUpdate::Source source;
        PackageUpdate update(&source, seen.hooks(), state.path());
        QVERIFY(!update.restartNow()); // nothing pending
        QCOMPARE(seen.leaves, 0);

        emit source.staged(QStringLiteral("1.1.0.0"));
        seen.offers.first().answer(QStringLiteral("restart"));
        QCOMPARE(seen.leaves, 1);
        const QJsonObject note = readJson(QDir(state.path()).filePath(QStringLiteral("update.json")));
        QCOMPARE(note.value(QStringLiteral("version")).toString(), QStringLiteral("1.1.0"));
        QCOMPARE(note.value(QStringLiteral("from")).toString(), QStringLiteral("1.0.0"));
    }

    // Locked for the delay with an update pending: the restart; unlocked
    // before it, nothing; the setting off (or kiosk mode), never.
    void lockedSessionRestarts()
    {
        qputenv("USHELLNT_UPDATE_LOCKED_MS", "200");
        QTemporaryDir state;
        Seen seen;
        PackageUpdate::Source source;
        PackageUpdate update(&source, seen.hooks(), state.path());
        QCOMPARE(update.lockedDelay(), 200);

        update.setLocked(true); // nothing pending yet
        emit source.staged(QStringLiteral("1.1.0.0")); // staged while locked: the wait starts now
        QTRY_COMPARE_WITH_TIMEOUT(seen.leaves, 1, TestTime::ms(3000));

        // Each case its own source: one "staged" reaches only its own.
        Seen early;
        PackageUpdate::Source earlySource;
        PackageUpdate second(&earlySource, early.hooks(), state.path());
        emit earlySource.staged(QStringLiteral("1.2.0.0"));
        second.setLocked(true);
        second.setLocked(false);
        QTest::qWait(TestTime::ms(500));
        QCOMPARE(early.leaves, 0);

        Seen off;
        off.whenLocked = false;
        PackageUpdate::Source offSource;
        PackageUpdate third(&offSource, off.hooks(), state.path());
        emit offSource.staged(QStringLiteral("1.3.0.0"));
        QVERIFY2(!off.offers.last().body.contains(QStringLiteral("locked")), qPrintable(off.offers.last().body));
        third.setLocked(true);
        QTest::qWait(TestTime::ms(500));
        QCOMPARE(off.leaves, 0);
        qunsetenv("USHELLNT_UPDATE_LOCKED_MS");
    }

    // After a start: nothing the first time, "Updated to" once after a
    // change (with What's new when there is a page), nothing the next time;
    // asked for but not installed: said once.
    void startNotes()
    {
        QTemporaryDir state;
        Seen seen;
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.0.0"), seen.hooks()), PackageUpdate::Start::First);
        QVERIFY(seen.offers.isEmpty() && seen.posts.isEmpty());
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.0.0"), seen.hooks()), PackageUpdate::Start::Same);
        QVERIFY(seen.offers.isEmpty() && seen.posts.isEmpty());

        seen.url = QStringLiteral("ms-windows-store://pdp/?ProductId=9TEST");
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.1.0.0"), seen.hooks()), PackageUpdate::Start::Updated);
        QCOMPARE(seen.offers.size(), 1);
        QVERIFY2(seen.offers.first().title.contains(QStringLiteral("1.1.0")), qPrintable(seen.offers.first().title));
        QCOMPARE(ids(seen.offers.first().actions), QStringList({QStringLiteral("whatsnew")}));
        seen.offers.first().answer(QStringLiteral("whatsnew"));
        QCOMPARE(seen.opened, QStringList({seen.url}));
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.1.0"), seen.hooks()), PackageUpdate::Start::Same);
        QCOMPARE(seen.offers.size(), 1);

        // No Store page known: a plain notice.
        seen.url.clear();
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.2.0"), seen.hooks()), PackageUpdate::Start::Updated);
        QCOMPARE(seen.posts, QStringList({QStringLiteral("Updated to 1.2.0|done")}));

        // The restart was asked for, the version stayed.
        QFile f(QDir(state.path()).filePath(QStringLiteral("update.json")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ \"version\": \"1.3.0\", \"from\": \"1.2.0\" }");
        f.close();
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.2.0"), seen.hooks()), PackageUpdate::Start::NotInstalled);
        QCOMPARE(seen.posts.size(), 2);
        QVERIFY2(seen.posts.last().endsWith(QStringLiteral("|warning")), qPrintable(seen.posts.last()));
        QVERIFY(!f.exists());
        QCOMPARE(PackageUpdate::noteStart(state.path(), QStringLiteral("1.2.0"), seen.hooks()), PackageUpdate::Start::Same);
        QCOMPARE(seen.posts.size(), 2);
    }

    // The guard's side: 74 is the update, no crash, the taskbar not put
    // back by the guard, Windows' restart registration kept.
    void guardReadsTheUpdateCode()
    {
        using namespace GuardPolicy;
        QCOMPARE(outcome(ShellState::kExitUpdate, false), Outcome::Update);
        QCOMPARE(outcome(ShellState::kExitUpdate, true), Outcome::Crash);
        QVERIFY(!countsAsCrash(Outcome::Update));
        QVERIFY(!restoresTaskbar(Outcome::Update));
        QVERIFY(keepUpdateRestart(Outcome::Update));
        QVERIFY(countsAsCrash(Outcome::Crash));
        QVERIFY(restoresTaskbar(Outcome::Crash));
        QVERIFY(restoresTaskbar(Outcome::Quit));
        QVERIFY(!restoresTaskbar(Outcome::Restart));
        QVERIFY(!restoresTaskbar(Outcome::AlreadyRunning));
    }

    // The providers end for the update and none starts again: the Store
    // cannot install while a process of the package runs.
    void providersEndForTheUpdate()
    {
        PluginRegistry plugins;
        plugins.discover({QStringLiteral(TEST_SOURCE "/tests/plugins")});
        QVERIFY(plugins.find(QStringLiteral("test.mock")));
        QQmlEngine engine;
        ServiceRegistry services(plugins);
        QVERIFY(services.get(&engine, QStringLiteral("power"), 1));
        QTRY_VERIFY_WITH_TIMEOUT(services.allAvailable(), TestTime::ms(15000));
        QVERIFY(services.running() >= 1);
        QVERIFY(services.endAll() >= 1);
        QCOMPARE(services.running(), 0);
        QTest::qWait(TestTime::ms(1500)); // past the restart pause
        QCOMPARE(services.running(), 0);
    }

    // Where updates come from: the fake source in the Store edition; the
    // GitHub edition has none, whatever is set.
    void sourceByEdition()
    {
        qputenv("USHELLNT_UPDATE_FAKE_STAGED", "1.5.0.0");
        QObject parent;
        PackageUpdate::Source *source = PackageUpdate::windowsSource(&parent);
        if constexpr (Edition::kGitHub) {
            QVERIFY(!source);
        } else {
            QVERIFY(source);
            QString staged;
            connect(source, &PackageUpdateSource::staged, &parent, [&staged](const QString &v) { staged = v; });
            QTRY_COMPARE_WITH_TIMEOUT(staged, QStringLiteral("1.5.0.0"), TestTime::ms(5000));
        }
        qunsetenv("USHELLNT_UPDATE_FAKE_STAGED");
        // Not packaged and nothing faked: nothing to listen to.
        qputenv("USHELLNT_PACKAGED", "0");
        QVERIFY(!PackageUpdate::windowsSource(&parent));
        qunsetenv("USHELLNT_PACKAGED");
    }
};

QTEST_MAIN(TestPackageUpdate)
#include "tst_packageupdate.moc"
