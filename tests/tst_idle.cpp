// SPDX-License-Identifier: MPL-2.0
// Lightness at rest: the default layout, left alone after it started, keeps
// no QML timer repeating and no animation running beyond a small, named
// budget; and a locked session tells the sampling providers nobody looks.
//
// The skip-while-locked checks of the provider processes (tray, time use,
// komorebi, Windows' desktops) read the input desktop and run only on
// Windows; here: the host's own and the bar's progress slide.
//
// What counts: QML Timers that are running and repeat, QML animations that
// are running, and parented QTimers that repeat with an interval under a
// minute. Each is listed by its objectName (or its file and line) when the
// budget is passed, so the offender is named in the failure.

#include "host.h"
#include "serviceregistry.h"
#include "shell.h"
#include "systemevents.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QSignalSpy>
#include <QTime>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestIdle : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    // Allowed to repeat at rest, by the name awake() gives, each with its
    // reason. QML: none - the clock wakes once a minute with a one-shot
    // timer that restarts itself. Add one only with its reason.
    static QStringList allowed()
    {
        return {};
    }
    static constexpr int kBudget = 0; // over allowed(): a new one fails, named

    static QString nameOf(QObject *o)
    {
        if (!o->objectName().isEmpty())
            return o->objectName();
        if (QQmlContext *c = qmlContext(o)) {
            const QString url = c->baseUrl().fileName();
            return QStringLiteral("%1 in %2").arg(QString::fromLatin1(o->metaObject()->className()), url);
        }
        return QString::fromLatin1(o->metaObject()->className());
    }

    // Everything under the bars' windows and their engines' roots.
    QList<QObject *> everything() const
    {
        QList<QObject *> all;
        for (Surface *s : m_host->surfaces()) {
            all += TestItems::findChildren<QObject *>(s);
            if (QQuickItem *content = s->contentItem())
                all += TestItems::findChildren<QObject *>(content);
            if (QQuickItem *root = s->rootObject())
                all += TestItems::findChildren<QObject *>(root);
            if (QQmlEngine *e = s->engine())
                all += TestItems::findChildren<QObject *>(e);
        }
        all += m_host->findChildren<QObject *>();
        // Each once.
        QList<QObject *> unique;
        QSet<QObject *> seen;
        for (QObject *o : std::as_const(all))
            if (!seen.contains(o)) {
                seen.insert(o);
                unique.append(o);
            }
        return unique;
    }

    QStringList awake() const
    {
        QStringList names;
        for (QObject *o : everything()) {
            const char *cls = o->metaObject()->className();
            if (qstrcmp(cls, "QQmlTimer") == 0) {
                if (o->property("running").toBool() && o->property("repeat").toBool())
                    names << QStringLiteral("Timer %1 (%2 ms)").arg(nameOf(o)).arg(o->property("interval").toInt());
            } else if (o->inherits("QQuickAbstractAnimation")) {
                if (o->property("running").toBool() && !o->property("paused").toBool())
                    names << QStringLiteral("Animation %1 (loops %2)").arg(nameOf(o)).arg(o->property("loops").toInt());
            } else if (auto *t = qobject_cast<QTimer *>(o)) {
                // A C++ timer has no name of its own: its owner's class says
                // whose it is.
                if (t->isActive() && !t->isSingleShot() && t->interval() < 60000)
                    names << QStringLiteral("QTimer of %1 (%2 ms)")
                                 .arg(t->objectName().isEmpty() && t->parent()
                                          ? QString::fromLatin1(t->parent()->metaObject()->className())
                                          : nameOf(o))
                                 .arg(t->interval());
            }
        }
        names.sort();
        return names;
    }

    QObject *namedTimer(const QString &name) const
    {
        for (QObject *o : everything())
            if (qstrcmp(o->metaObject()->className(), "QQmlTimer") == 0 && o->objectName() == name)
                return o;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        // The default layout and a CPU and memory monitor (sysstats) on its
        // first bar: what is sampled while somebody looks.
        {
            QFile in(TEST_SOURCE "/core/host/default-layout.json");
            QVERIFY(in.open(QIODevice::ReadOnly));
            QJsonObject layout = QJsonDocument::fromJson(in.readAll()).object();
            QJsonArray surfaces = layout.value("surfaces").toArray();
            QJsonObject bar = surfaces.at(0).toObject();
            QJsonObject slotMap = bar.value("slots").toObject();
            QJsonArray end = slotMap.value("end").toArray();
            end.prepend(QJsonObject{{"id", "sysmon"}, {"plugin", "ushellnt.widget.sysmon"}, {"size", "2x1"}});
            slotMap.insert("end", end);
            bar.insert("slots", slotMap);
            surfaces.replace(0, bar);
            layout.insert("surfaces", surfaces);
            QFile out(m_dir.filePath("layout.json"));
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(QJsonDocument(layout).toJson());
        }
        Host::Options o;
        // The mock takes the services at priority 1000: no real windows,
        // tray, audio or power provider is started by this test.
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->surfaces().isEmpty(), TestTime::ms(10000));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Started, settled (welcome toasts, first reads, the trial of nothing),
    // then left alone: what still wakes up on its own is named and counted.
    void nothingRepeatsAtRest()
    {
        QTest::qWait(TestTime::ms(8000));
        const QStringList names = awake();
        qInfo().noquote() << "awake at rest:" << (names.isEmpty() ? QStringLiteral("nothing") : names.join(QStringLiteral(", ")));
        QStringList unexpected;
        for (const QString &n : names)
            if (!allowed().contains(n))
                unexpected << n;
        QVERIFY2(names.size() <= kBudget && unexpected.isEmpty(),
                 qPrintable(QStringLiteral("%1 repeating timer(s) or running animation(s) at rest, budget %2; not allowed: %3")
                                .arg(names.size()).arg(kBudget).arg(unexpected.join(QStringLiteral("; ")))));
    }

    // Locked: the providers that sample for what the user sees (sysstats'
    // CPU and memory for the default layout's monitor) are told nobody
    // looks; unlocked, told again what was asked.
    void lockedSessionStopsSampling()
    {
        ServiceRegistry *services = m_host->services();
        QTRY_VERIFY_WITH_TIMEOUT(!services->interestSent("sysstats", 1).isEmpty(), TestTime::ms(20000));
        const QStringList before = services->interestSent("sysstats", 1);
        m_host->systemEvents()->simulate(SystemEvents::Locked);
        QTRY_VERIFY(services->away());
        QTRY_VERIFY(services->interestSent("sysstats", 1).isEmpty());
        // Back from sleep onto the lock screen: still away.
        m_host->systemEvents()->simulate(SystemEvents::Resumed);
        QTest::qWait(100);
        QVERIFY(services->away());
        m_host->systemEvents()->simulate(SystemEvents::Unlocked);
        QTRY_VERIFY(!services->away());
        QTRY_COMPARE(services->interestSent("sysstats", 1), before);
        // A remote session closed (RDP), then back.
        m_host->systemEvents()->simulate(SystemEvents::Disconnected);
        QTRY_VERIFY(services->interestSent("sysstats", 1).isEmpty());
        m_host->systemEvents()->simulate(SystemEvents::Connected);
        QTRY_COMPARE(services->interestSent("sysstats", 1), before);
    }

    // Plugged in or out: told (an event, not a poll), no resync of the bars.
    void powerChangeLaysNothingOut()
    {
        QSignalSpy happened(m_host->systemEvents(), &SystemEvents::happened);
        QSignalSpy resync(m_host->systemEvents(), &SystemEvents::resync);
        QTest::qWait(m_host->systemEvents()->settle() + 200); // the reconnect's resync is over
        resync.clear();
        happened.clear();
        m_host->systemEvents()->simulate(SystemEvents::PowerChanged);
        QCOMPARE(happened.count(), 1);
        QCOMPARE(happened.first().first().value<SystemEvents::Event>(), SystemEvents::PowerChanged);
        QTest::qWait(m_host->systemEvents()->settle() + 200);
        QCOMPARE(resync.count(), 0);
    }

    // The clock: none while nobody sees the bars, then a tick on the next
    // minute (or second), not a free-running one (docs/power.md).
    void clockStopsWhileUnseenAndTicksOnTheMinute()
    {
        QObject *tick = namedTimer(QStringLiteral("clockTick"));
        if (!tick)
            QSKIP("the default layout has no clock");
        QTRY_VERIFY(tick->property("running").toBool());
        m_host->systemEvents()->simulate(SystemEvents::Locked);
        QTRY_VERIFY(!tick->property("running").toBool());
        m_host->systemEvents()->simulate(SystemEvents::Unlocked);
        QTRY_VERIFY(tick->property("running").toBool());
        const int interval = tick->property("interval").toInt();
        const int now = QTime::currentTime().msecsSinceStartOfDay();
        const int period = interval <= 1000 ? 1000 : 60000; // seconds shown, or not
        QVERIFY2(interval > 0 && interval <= period, qPrintable(QString::number(interval)));
        // It fires on the boundary: now + interval is a whole minute (second),
        // give or take the time this test took.
        const int off = (now + interval) % period;
        QVERIFY2(off < 500 || off > period - 500, qPrintable(QStringLiteral("%1 ms off the boundary").arg(off)));
        QVERIFY(!tick->property("repeat").toBool());
    }

    // On battery or with energy saver: the sampling providers are told
    // "saving" next to what was asked, Shell.powerSaving says so and the
    // widgets' downloads go half as often; on mains again, as before.
    void powerSavingSlowsPolling()
    {
        ServiceRegistry *services = m_host->services();
        QTRY_VERIFY_WITH_TIMEOUT(!services->interestSent("sysstats", 1).isEmpty(), TestTime::ms(20000));
        const QStringList before = services->interestSent("sysstats", 1);
        QVERIFY(!before.contains(QStringLiteral("saving")));
        Shell *shell = m_host->surfaces().first()->engine()->singletonInstance<Shell *>("UShellNT", "Shell");
        QVERIFY(shell);
        QObject *calendar = namedTimer(QStringLiteral("calendarRefresh"));
        const int calendarBefore = calendar ? calendar->property("interval").toInt() : 0;

        m_host->systemEvents()->setPowerSaving(true);
        QTRY_VERIFY(services->interestSent("sysstats", 1).contains(QStringLiteral("saving")));
        for (const QString &g : before)
            QVERIFY(services->interestSent("sysstats", 1).contains(g)); // still what was asked
        QVERIFY(shell->powerSaving());
        if (calendar)
            QTRY_COMPARE(calendar->property("interval").toInt(), 2 * calendarBefore);
        // Nothing new repeats for it.
        QStringList unexpected;
        const QStringList names = awake();
        for (const QString &n : names)
            if (!allowed().contains(n))
                unexpected << n;
        QVERIFY2(unexpected.isEmpty(), qPrintable(unexpected.join(QStringLiteral("; "))));

        // Locked meanwhile: nothing at all, "saving" alone wakes nobody.
        m_host->systemEvents()->simulate(SystemEvents::Locked);
        QTRY_VERIFY(services->interestSent("sysstats", 1).isEmpty());
        m_host->systemEvents()->simulate(SystemEvents::Unlocked);
        QTRY_VERIFY(services->interestSent("sysstats", 1).contains(QStringLiteral("saving")));

        m_host->systemEvents()->setPowerSaving(false);
        QTRY_COMPARE(services->interestSent("sysstats", 1), before);
        QVERIFY(!shell->powerSaving());
        if (calendar)
            QTRY_COMPARE(calendar->property("interval").toInt(), calendarBefore);
    }

    // An app's indeterminate progress slides only while its bar's window
    // is shown: hidden (a mode, a full-screen app), it stops, and goes on
    // when the bar is back. Last: it gives a window progress, then takes it
    // away again.
    void progressSlidesOnlyWhenShown()
    {
        Surface *bar = nullptr;
        QQmlEngine *engine = nullptr;
        for (Surface *s : m_host->surfaces()) {
            QQuickItem *root = s->rootObject();
            if (!root)
                continue;
            const QList<QQuickItem *> items = TestItems::findChildren<QQuickItem *>(root);
            for (QQuickItem *i : items) {
                QQmlContext *c = qmlContext(i);
                if (c && c->baseUrl().fileName() == QLatin1String("Apps.qml")) {
                    bar = s;
                    engine = qmlEngine(i);
                    break;
                }
            }
            if (bar)
                break;
        }
        if (!bar)
            QSKIP("the default layout has no apps widget");
        QObject *windows = m_host->services()->get(engine, QStringLiteral("windows"), 1);
        QVERIFY(windows);
        auto launch = [&](const QString &what) {
            QJSValue f = engine->evaluate(QStringLiteral("(function(s) { s.launch('%1') })").arg(what));
            const QJSValue r = f.call({engine->newQObject(windows)});
            return !r.isError();
        };
        QVERIFY(launch(QStringLiteral("mock:progress:1:indeterminate:0")));

        // The fill that slides, and its endless animation.
        QObject *slide = nullptr;
        QQuickItem *fill = nullptr;
        auto find = [&] {
            const QList<QQuickItem *> items = TestItems::findChildren<QQuickItem *>(bar->rootObject());
            for (QQuickItem *i : items) {
                if (i->objectName() != QLatin1String("progressFill") || !i->property("sliding").toBool() || !i->isVisible())
                    continue;
                const QList<QObject *> kids = TestItems::findChildren<QObject *>(i);
                for (QObject *o : kids)
                    if (o->inherits("QQuickAbstractAnimation") && o->property("loops").toInt() == -1) {
                        fill = i;
                        slide = o;
                        return true;
                    }
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(find(), TestTime::ms(5000));
        QVERIFY(fill->property("windowShown").toBool());
        QTRY_VERIFY(slide->property("running").toBool());

        bar->hide();
        QTRY_VERIFY(!fill->property("windowShown").toBool());
        QTRY_VERIFY(!slide->property("running").toBool());
        bar->show();
        QTRY_VERIFY(fill->property("windowShown").toBool());
        QTRY_VERIFY(slide->property("running").toBool());

        QVERIFY(launch(QStringLiteral("mock:progress:1:none:0")));
        QTRY_VERIFY(!slide->property("running").toBool());
    }
};

QTEST_MAIN(TestIdle)
#include "tst_idle.moc"
