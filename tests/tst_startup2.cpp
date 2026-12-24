// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The start's timing (docs/lightness.md, "Cold start"; core/host/
// startuptimeline.h): the providers the bars ask for while they are made
// start only once the first frame is out, one after another
// (ServiceRegistry::holdStarts); a provider no bar asks for never starts
// until asked; the widget of a provider still asleep stays on the bar in
// its "not available" look; and `ushellnt msg startup` gives the phases
// in their order. tst_startup has the rest of the start's order.

#include "host.h"
#include "serviceregistry.h"
#include "startuptimeline.h"
#include "surface.h"
#include "testtime.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRemoteObjectReplica>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestStartup2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (!root)
            return nullptr;
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }

    // The volume widget on the bar: the item with the widget's own
    // "audio" handle and its "ready" flag.
    QQuickItem *volumeWidget() const
    {
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *i = find(s->contentItem(), [](QQuickItem *i) {
                    return i->property("audio").isValid() && i->property("ready").isValid();
                }))
                return i;
        return nullptr;
    }

    // `slotsJson`: the dock's slots. A plain string: moc reads the word
    // "slots" in a raw string literal as Qt's.
    QString layout(const QByteArray &slotsJson)
    {
        const QString path = m_dir.filePath("layout.json");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QString();
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": " + slotsJson + " } ] }");
        return path;
    }

    // The volume (audio/1, from the mock) and the clock (no service).
    QString volumeLayout()
    {
        return layout("{ \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" },"
                      "            { \"plugin\": \"ushellnt.widget.clock\" } ] }");
    }

    // The clock alone: no service, so no provider.
    QString clockLayout()
    {
        return layout("{ \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] }");
    }

    void start(const QString &path, bool atOnce = false)
    {
        QVERIFY(!path.isEmpty());
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = path;
        o.startProvidersAtOnce = atOnce;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }

    QRemoteObjectReplica *replica(const char *name) const
    {
        if (!m_host->services()->inUse(QString::fromLatin1(name), 1) || m_host->surfaces().isEmpty())
            return nullptr;
        QObject *proxy = m_host->services()->get(m_host->surfaces().first()->engine(), QString::fromLatin1(name), 1);
        return proxy ? qobject_cast<QRemoteObjectReplica *>(proxy->property("replica").value<QObject *>()) : nullptr;
    }

    QJsonObject startupJson()
    {
        bool ok = false;
        const QString answer = m_host->command({QStringLiteral("startup")}, &ok);
        if (!ok)
            return {};
        return QJsonDocument::fromJson(answer.toUtf8()).object();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
    }

    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_MOCK_START_DELAY_MS");
        qunsetenv("USHELLNT_PROVIDER_START_GAP_MS");
    }

    // The mock sleeps 3 s before it offers anything. The provider the bar
    // asked for while it was made is not even started inside start(): it
    // waits for the first frame. The bar is shown and draws, the volume
    // widget is on it in its "not available" look, and once the mock
    // answers the widget is ready.
    void barBeforeSlowProvider()
    {
        qputenv("USHELLNT_MOCK_START_DELAY_MS", QByteArray::number(qMin(TestTime::ms(3000), 10000)));
        start(volumeLayout());
        QVERIFY(!m_host->surfaces().isEmpty());
        QVERIFY2(m_host->services()->inUse(QStringLiteral("audio"), 1), "the volume widget asked for audio/1 while the bar was made");
        QCOMPARE(m_host->services()->running(), 0);
        QCOMPARE(m_host->services()->pendingStarts(), QStringList{QStringLiteral("test.mock")});
        QVERIFY(m_host->services()->holdingStarts());

        bool drawn = false;
        QObject frames; // the connections go with it
        for (Surface *s : m_host->surfaces())
            connect(s, &QQuickWindow::frameSwapped, &frames, [&drawn] { drawn = true; }, Qt::QueuedConnection);
        for (Surface *s : m_host->surfaces())
            QTRY_VERIFY2_WITH_TIMEOUT(s->isVisible(), qPrintable(s->title() + " is not shown"), TestTime::ms(3000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->firstFrameOut(), TestTime::ms(Host::kFirstFrameWaitMs + 4000));

        // The placeholder: the widget is there, not ready.
        QQuickItem *volume = volumeWidget();
        QVERIFY2(volume, "the volume widget is not on the bar while its provider sleeps");
        QVERIFY(volume->isVisible());
        QCOMPARE(volume->property("ready").toBool(), false);
        QRemoteObjectReplica *audio = replica("audio");
        QVERIFY(audio);
        QVERIFY2(audio->state() != QRemoteObjectReplica::Valid, "the provider answered before the bar drew: slow it more");

        // Once the first frame is out, it starts ...
        QVERIFY(!m_host->services()->holdingStarts());
        QTRY_COMPARE_WITH_TIMEOUT(m_host->services()->running(), 1, TestTime::ms(3000));
        QVERIFY(m_host->services()->pendingStarts().isEmpty());
        // ... and answers, and the widget fills in.
        QTRY_VERIFY_WITH_TIMEOUT(audio->state() == QRemoteObjectReplica::Valid, TestTime::ms(20000));
        QTRY_VERIFY_WITH_TIMEOUT(volumeWidget() && volumeWidget()->property("ready").toBool(), TestTime::ms(10000));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(10000));
    }

    // With nothing on the bars that needs a service, no provider runs - and
    // none is waiting. One starts when something asks for its service,
    // after the first frame at once.
    void providerOnlyWhenAsked()
    {
        start(clockLayout());
        QCOMPARE(m_host->services()->running(), 0);
        QVERIFY(m_host->services()->pendingStarts().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(m_host->firstFrameOut(), TestTime::ms(Host::kFirstFrameWaitMs + 4000));
        QTest::qWait(TestTime::ms(500));
        QCOMPARE(m_host->services()->running(), 0);
        QVERIFY(!m_host->services()->inUse(QStringLiteral("power"), 1));

        QObject *power = m_host->services()->get(m_host->surfaces().first()->engine(), QStringLiteral("power"), 1);
        QVERIFY(power);
        QVERIFY(m_host->services()->pendingStarts().isEmpty()); // started at once, not held
        QTRY_COMPARE_WITH_TIMEOUT(m_host->services()->running(), 1, TestTime::ms(3000));
    }

    // The way it was (Host::Options::startProvidersAtOnce): started the
    // moment the bar asked, inside start().
    void atOnceWhenAsked()
    {
        start(volumeLayout(), true);
        QVERIFY(!m_host->services()->holdingStarts());
        QVERIFY(m_host->services()->pendingStarts().isEmpty());
        QCOMPARE(m_host->services()->running(), 1);
    }

    // `ushellnt msg startup`: every phase of this host's start, in order,
    // each at or after the one before, once the services answer; "line"
    // the log's one line.
    void startupPhasesInOrder()
    {
        start(volumeLayout());
        // Inside start(): the bars are made, nothing drew yet.
        QJsonObject early = startupJson();
        QCOMPARE(early.value(QStringLiteral("complete")).toBool(), false);
        QStringList earlyPhases;
        for (const QJsonValue &v : early.value(QStringLiteral("phases")).toArray())
            earlyPhases << v.toObject().value(QStringLiteral("phase")).toString();
        QVERIFY2(earlyPhases.contains(QStringLiteral("bars")), qPrintable(earlyPhases.join(QStringLiteral(", "))));
        QVERIFY(!earlyPhases.contains(QStringLiteral("first frame")));

        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable() && StartupTimeline::complete(), TestTime::ms(20000));
        const QJsonObject done = startupJson();
        QCOMPARE(done.value(QStringLiteral("complete")).toBool(), true);
        const QJsonArray phases = done.value(QStringLiteral("phases")).toArray();
        QStringList names;
        qint64 previous = -1;
        for (const QJsonValue &v : phases) {
            const QJsonObject p = v.toObject();
            names << p.value(QStringLiteral("phase")).toString();
            const qint64 ms = p.value(QStringLiteral("ms")).toInteger();
            QVERIFY2(ms >= previous, qPrintable(names.join(QStringLiteral(", "))));
            QVERIFY(p.value(QStringLiteral("step")).toInteger() >= 0);
            previous = ms;
        }
        // No main() in a test program: from the host's start on.
        const QStringList expected = {QStringLiteral("host"),  QStringLiteral("plugins"),     QStringLiteral("layout"),
                                      QStringLiteral("theme"), QStringLiteral("engine"),      QStringLiteral("bars"),
                                      QStringLiteral("first frame"), QStringLiteral("providers started"),
                                      QStringLiteral("services answer")};
        QCOMPARE(names, expected);

        bool ok = false;
        const QString line = m_host->command({QStringLiteral("startup"), QStringLiteral("line")}, &ok);
        QVERIFY(ok);
        QVERIFY2(line.startsWith(QStringLiteral("startup: ")), qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("first frame +")), qPrintable(line));
        m_host->command({QStringLiteral("startup"), QStringLiteral("nonsense")}, &ok);
        QVERIFY(!ok);
    }

    // A second host in the same process (as in these tests) begins its own
    // timeline: nothing of the first one's first frame is left.
    void secondHostNewTimeline()
    {
        start(clockLayout());
        QTRY_VERIFY_WITH_TIMEOUT(m_host->firstFrameOut(), TestTime::ms(Host::kFirstFrameWaitMs + 4000));
        QVERIFY(StartupTimeline::at(StartupTimeline::kFirstFrame) >= 0);
        delete m_host;
        m_host = nullptr;
        start(clockLayout());
        QCOMPARE(StartupTimeline::at(StartupTimeline::kFirstFrame), qint64(-1));
        QVERIFY(StartupTimeline::at(StartupTimeline::kBars) >= 0);
    }
};

QTEST_MAIN(TestStartup2)
#include "tst_startup2.moc"
