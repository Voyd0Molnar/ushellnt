// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Command plugins in the palette, second part (tst_palette has entries,
// search, background jobs with their notification, stopping a job from the
// palette and the "processes" permission):
//  - searchguard.js in a bare QJSEngine: an answer later than the budget is
//    dropped, five late or failing answers in a row pause the plugin, a good
//    answer clears the strikes, an answer that is no list counts as none;
//  - the calculator's parser (calc.js) in a bare QJSEngine: precedence,
//    parentheses, unary minus, percent and remainder, powers, functions,
//    unit conversion, and garbage refused without throwing;
//  - the palette with the calculator (plugins/ushellnt.command.calc) and a
//    plugin whose search is too slow on purpose (tests/commands2): the sum's
//    answer comes first and Enter copies it; the slow plugin's late answers
//    never show, and after five it is paused, says so, and is not asked
//    again.

#include "host.h"
#include "jobs.h"
#include "notices.h"
#include "panels.h"
#include "shell.h"
#include "surface.h"
#include "testtime.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJSValue>
#include <QMimeData>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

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

namespace {
const QString kPalette = QStringLiteral("ushellnt.panel.palette");
const QString kSlow = QStringLiteral("test.commands.slow");
const QString kCalcKey = QStringLiteral("plugin:ushellnt.command.calc:result");
}

class TestPalette2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QJSEngine m_guard; // searchguard.js
    QJSEngine m_calc;  // calc.js

    // A ".pragma library" script of the palette's as a plain script.
    static bool load(QJSEngine &engine, const QString &path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        const QString code = QString::fromUtf8(f.readAll()).replace(".pragma library", "");
        const QJSValue loaded = engine.evaluate(code, path);
        if (loaded.isError())
            qWarning().noquote() << path << loaded.toString();
        return !loaded.isError();
    }
    static QJSValue eval(QJSEngine &engine, const QString &code)
    {
        const QJSValue v = engine.evaluate(code);
        if (v.isError())
            qWarning().noquote() << code << "->" << v.toString();
        return v;
    }
    // calc.js's answer for `text`: { ok, text } (text empty when not ok).
    QPair<bool, QString> calc(const QString &text)
    {
        m_calc.globalObject().setProperty("INPUT", text);
        const QJSValue r = eval(m_calc, "answer(INPUT)");
        return {r.property("ok").toBool(), r.property("ok").toBool() ? r.property("text").toString() : QString()};
    }

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    static QQuickItem *find(QQuickItem *in, const std::function<bool(QQuickItem *)> &test)
    {
        if (test(in))
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = find(c, test))
                return found;
        return nullptr;
    }
    Shell *shell()
    {
        Surface *s = m_host->surfaces().value(0);
        return s ? s->engine()->singletonInstance<Shell *>("UShellNT", "Shell") : nullptr;
    }
    QQuickItem *palette()
    {
        QQuickView *w = m_host->panels()->window(kPalette);
        return w ? w->rootObject() : nullptr;
    }
    bool open()
    {
        if (!m_host->panels()->open(kPalette))
            return false;
        return QTest::qWaitFor([&] { return palette() && m_host->panels()->window(kPalette)->isVisible(); },
                               TestTime::ms(10000));
    }
    void type(const QString &text)
    {
        QQuickItem *field = find(palette(), [](QQuickItem *i) { return i->objectName() == "query"; });
        QVERIFY(field);
        field->setProperty("text", text);
    }
    QVariantList results() { return palette()->property("results").value<QJSValue>().toVariant().toList(); }
    QStringList keys()
    {
        QStringList out;
        for (const QVariant &r : results())
            out << r.toMap().value("item").toMap().value("key").toString();
        return out;
    }
    QVariantMap item(const QString &key)
    {
        for (const QVariant &r : results())
            if (r.toMap().value("item").toMap().value("key").toString() == key)
                return r.toMap().value("item").toMap();
        return {};
    }
    bool run(const QString &key)
    {
        const int index = int(keys().indexOf(key));
        if (index < 0)
            return false;
        QMetaObject::invokeMethod(palette(), "run", Q_ARG(QVariant, index));
        return true;
    }
    QVariantMap lastNotice() { return shell()->notices().value(0).toMap(); }
    bool slowPaused()
    {
        return palette()->property("searchState").value<QJSValue>().property("paused").property(kSlow).toBool();
    }
    int slowCalls()
    {
        const QJSValue sources = palette()->property("sources").value<QJSValue>();
        const int n = sources.property("length").toInt();
        for (int i = 0; i < n; ++i)
            if (sources.property(i).property("id").toString() == kSlow)
                return sources.property(i).property("object").property("calls").toInt();
        return -1;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(load(m_guard, TEST_SOURCE "/plugins/ushellnt.panel.palette/searchguard.js"));
        QVERIFY(load(m_calc, TEST_SOURCE "/plugins/ushellnt.command.calc/calc.js"));

        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_REMOTES_FAKE", m_dir.filePath("home").toLocal8Bit()); // no hosts
        qputenv("USHELLNT_LAUNCH_LOG", m_dir.filePath("launched.log").toLocal8Bit());
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/commands2", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY(!m_host->surfaces().isEmpty() && shell());
        QVERIFY(m_host->notices());
        m_host->notices()->setTimeout(60000); // stays while the test looks
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // --- searchguard.js ---

    // On time: shown, strikes cleared. Late: dropped, a strike. Throwing: a
    // strike. A list too long is cut, an answer that is no list is none.
    void guardBudget()
    {
        eval(m_guard, "var st = newState(); var t = 0; var clock = () => t;"
                      "function answer(ms, list) { return () => { t += ms; return list } }");
        // The first answer may take FIRST_BUDGET_MS (its code compiled).
        QCOMPARE(eval(m_guard, "ask(st, 'p', answer(FIRST_BUDGET_MS, [{ id: 'a' }]), clock).items.length").toInt(), 1);
        QCOMPARE(eval(m_guard, "st.strikes['p']").toInt(), 0);
        QVERIFY(eval(m_guard, "ask(st, 'q', answer(FIRST_BUDGET_MS + 1, [{ id: 'a' }]), clock).late").toBool());
        QCOMPARE(eval(m_guard, "ask(st, 'p', answer(10, [{ id: 'a' }]), clock).items.length").toInt(), 1);
        QCOMPARE(eval(m_guard, "st.strikes['p']").toInt(), 0);

        const QJSValue late = eval(m_guard, "ask(st, 'p', answer(80, [{ id: 'a' }]), clock)");
        QCOMPARE(late.property("items").property("length").toInt(), 0);
        QVERIFY(late.property("late").toBool());
        QCOMPARE(eval(m_guard, "st.strikes['p']").toInt(), 1);

        const QJSValue thrown = eval(m_guard, "ask(st, 'p', () => { throw new Error('boom') }, clock)");
        QCOMPARE(thrown.property("items").property("length").toInt(), 0);
        QVERIFY(thrown.property("failed").toString().contains("boom"));
        QCOMPARE(eval(m_guard, "st.strikes['p']").toInt(), 2);

        // A good answer: the strikes start again from nothing.
        QCOMPARE(eval(m_guard, "ask(st, 'p', answer(1, []), clock).items.length").toInt(), 0);
        QCOMPARE(eval(m_guard, "st.strikes['p']").toInt(), 0);

        QCOMPARE(eval(m_guard, "ask(st, 'p', answer(1, 'not a list'), clock).items.length").toInt(), 0);
        QCOMPARE(eval(m_guard, "var many = []; for (let i = 0; i < 40; ++i) many.push({ id: 'k' + i });"
                               "ask(st, 'p', answer(1, many), clock).items.length").toInt(),
                 eval(m_guard, "MAX_ITEMS").toInt());
        QCOMPARE(eval(m_guard, "ask(st, 'p', answer(BUDGET_MS, [{ id: 'edge' }]), clock).items.length").toInt(), 1);
    }

    // Five strikes in a row pause the plugin; it is not called again, and
    // another plugin is not touched.
    void guardPauses()
    {
        eval(m_guard, "var st2 = newState(); var t2 = 0; var calls = 0; var clock2 = () => t2;"
                      "function slow() { ++calls; t2 += 100; return [{ id: 'x' }] }");
        // The first answer is within its larger budget: not a strike.
        QCOMPARE(eval(m_guard, "ask(st2, 'slow', slow, clock2).items.length").toInt(), 1);
        for (int i = 1; i < 5; ++i) {
            const QJSValue r = eval(m_guard, "ask(st2, 'slow', slow, clock2)");
            QVERIFY(!r.property("pausedNow").toBool());
        }
        QVERIFY(!eval(m_guard, "isPaused(st2, 'slow')").toBool());
        QVERIFY(eval(m_guard, "ask(st2, 'slow', slow, clock2)").property("pausedNow").toBool());
        QVERIFY(eval(m_guard, "isPaused(st2, 'slow')").toBool());
        QCOMPARE(eval(m_guard, "calls").toInt(), 6);
        const QJSValue skipped = eval(m_guard, "ask(st2, 'slow', slow, clock2)");
        QVERIFY(skipped.property("skipped").toBool());
        QCOMPARE(eval(m_guard, "calls").toInt(), 6); // not asked
        QCOMPARE(eval(m_guard, "ask(st2, 'other', () => [{ id: 'y' }], clock2).items.length").toInt(), 1);
    }

    // --- calc.js ---

    void calcArithmetic_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("precedence") << "2 + 3 * 4" << "14";
        QTest::newRow("parentheses") << "(2 + 3) * 4" << "20";
        QTest::newRow("unary minus") << "-3 + 5" << "2";
        QTest::newRow("minus of a group") << "-(2 + 3)" << "-5";
        QTest::newRow("minus before a power") << "-2^2" << "-4";
        QTest::newRow("power of a negative") << "(-2)^2" << "4";
        QTest::newRow("power is right associative") << "2^3^2" << "512";
        QTest::newRow("negative exponent") << "2^-1" << "0.5";
        QTest::newRow("division") << "7 / 2" << "3.5";
        QTest::newRow("remainder") << "7 % 3" << "1";
        QTest::newRow("percent") << "50%" << "0.5";
        QTest::newRow("percent of") << "200 * 15%" << "30";
        QTest::newRow("percent then plus") << "50% + 1" << "1.5";
        QTest::newRow("times sign") << "6 × 7" << "42";
        QTest::newRow("x between numbers") << "6 x 7" << "42";
        QTest::newRow("divide sign") << "9 ÷ 3" << "3";
        QTest::newRow("unicode minus") << "5 − 2" << "3";
        QTest::newRow("no float noise") << "0.1 + 0.2" << "0.3";
        QTest::newRow("leading equals") << "= 1 + 1" << "2";
        QTest::newRow("function") << "sqrt(16) + 1" << "5";
        QTest::newRow("constant") << "2 * pi" << "6.28318530718";
        QTest::newRow("exponent notation") << "1e3 + 1" << "1001";
    }
    void calcArithmetic()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const auto [ok, text] = calc(input);
        QVERIFY2(ok, qPrintable(input));
        QCOMPARE(text, expected);
    }

    void calcUnits_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QTest::newRow("km to mi") << "10 km in mi" << "6.21371192237 mi";
        QTest::newRow("inches to cm") << "12 in to cm" << "30.48 cm";
        QTest::newRow("pounds to kg") << "2 lb in kg" << "0.90718474 kg";
        QTest::newRow("fahrenheit to celsius") << "212 f to c" << "100 c";
        QTest::newRow("celsius to fahrenheit") << "-40 c in f" << "-40 f";
        QTest::newRow("words for units") << "3 hours in minutes" << "180 min";
        QTest::newRow("binary data") << "1 gib in mb" << "1073.741824 mb";
        QTest::newRow("a sum as the amount") << "2 * 5 km in m" << "10000 m";
        QTest::newRow("speed") << "36 km/h in m/s" << "10 m/s";
    }
    void calcUnits()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const auto [ok, text] = calc(input);
        QVERIFY2(ok, qPrintable(input));
        QCOMPARE(text, expected);
    }

    // Not a sum: nothing, and never an exception out of answer().
    void calcRefuses_data()
    {
        QTest::addColumn<QString>("input");
        QTest::newRow("empty") << "";
        QTest::newRow("a word") << "firefox";
        QTest::newRow("a number alone") << "42";
        QTest::newRow("a signed number alone") << "-5";
        QTest::newRow("dangling operator") << "2 +";
        QTest::newRow("open parenthesis") << "((2 + 3)";
        QTest::newRow("closing too many") << "(2 + 3))";
        QTest::newRow("division by zero") << "1 / 0";
        QTest::newRow("remainder by zero") << "5 % 0";
        QTest::newRow("script") << "alert(1)";
        QTest::newRow("code") << "constructor.constructor('x')()";
        QTest::newRow("unknown unit") << "10 parsecs in m";
        QTest::newRow("a date") << "2027-03-01";
        QTest::newRow("days between two dates") << "2027-03-01 - 2026-12-24";
        QTest::newRow("units of two kinds") << "10 km in kg";
        QTest::newRow("symbols") << "2 & 3";
        QTest::newRow("far too long") << QString("1+").repeated(150) + "1";
        QTest::newRow("words around a sum") << "notes 2 + 2";
        QTest::newRow("an inherited name") << "constructor + 1";
        QTest::newRow("an inherited function") << "toString(1) + 1";
        QTest::newRow("the prototype") << "__proto__ * 2";
        QTest::newRow("an inherited unit name") << "1 constructor in m";
    }
    void calcRefuses()
    {
        QFETCH(QString, input);
        m_calc.globalObject().setProperty("INPUT", input);
        const QJSValue r = m_calc.evaluate("answer(INPUT)");
        QVERIFY2(!r.isError(), qPrintable(r.toString())); // it did not throw
        QVERIFY2(!r.property("ok").toBool(), qPrintable(input + " -> " + r.property("text").toString()));
        QVERIFY(!r.property("error").toString().isEmpty());
        QVERIFY(!m_calc.hasError());
    }

    // --- the palette ---

    // The calculator answers a sum first; Enter copies the answer and says so.
    void calculatorInThePalette()
    {
        QVERIFY(open());
        type("2 + 3 * 4");
        QTRY_COMPARE(keys().value(0), kCalcKey);
        QCOMPARE(item(kCalcKey).value("title").toString(), QString("= 14"));
        QVERIFY(run(kCalcKey));
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("Copied"));
        QCOMPARE(lastNotice().value("body").toString(), QString("14"));
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("14"));

        // Words that are no sum: no answer of the calculator's.
        QVERIFY(open());
        type("clock");
        QTest::qWait(TestTime::ms(300));
        QVERIFY(!keys().contains(kCalcKey));
        m_host->panels()->close(kPalette);
    }

    // The small plugins next to it: dates, colours, characters and the pages
    // of Windows' Settings, each where a user would look for it.
    void smallCommandPlugins()
    {
        const QString date = "plugin:ushellnt.command.dates:result";
        const QString rgb = "plugin:ushellnt.command.colors:color:rgb";
        const QString degree = "plugin:ushellnt.command.symbols:symbol:degree";
        QVERIFY(open());
        type("2027-03-01");
        QTRY_COMPARE(keys().value(0), date);
        QVERIFY(!keys().contains(kCalcKey));
        QVERIFY2(item(date).value("subtitle").toString().startsWith("2027-03-01"),
                 qPrintable(item(date).value("subtitle").toString()));

        type("#0a84ff");
        QTRY_VERIFY(keys().contains(rgb));
        QCOMPARE(item(rgb).value("title").toString(), QString("rgb(10, 132, 255)"));
        QVERIFY(!keys().contains(date));

        type("degree");
        QTRY_VERIFY(keys().contains(degree));
        QVERIFY(run(degree));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString(QChar(0x00B0)));

        // A page of Windows' Settings by its name; not opened here.
        QVERIFY(open());
        type("bluetooth");
#ifdef Q_OS_WIN
        QTRY_VERIFY(keys().contains("plugin:ushellnt.command.settings:bluetooth"));
#endif
        // Half a word that starts an app's name too: no characters, and a
        // page of Settings (Storage) ranks under any title it starts.
        type("sto");
        QTest::qWait(TestTime::ms(300));
        for (const QString &key : keys())
            QVERIFY2(!key.startsWith("plugin:ushellnt.command.symbols:"), qPrintable(key));
#ifdef Q_OS_WIN
        const QString storage = "plugin:ushellnt.command.settings:storage";
        QVERIFY(keys().contains(storage));
        QCOMPARE(item(storage).value("boost").toInt(), -25);
        for (const QVariant &r : results())
            if (r.toMap().value("item").toMap().value("key").toString() == storage)
                QVERIFY(r.toMap().value("score").toDouble() < 80);
#endif
        m_host->panels()->close(kPalette);
    }

    // "20 min tea": runs in the shell, listed and stopped like a job, ends in a notice.
    void timerFromThePalette()
    {
        const QString start = "plugin:ushellnt.command.timer:start";
        auto timers = [] {
            QVariantList out;
            for (const QVariant &j : Shell().jobs())
                if (j.toMap().contains("until"))
                    out << j;
            return out;
        };
        QVERIFY(open());
        type("20 min tea");
        QTRY_COMPARE(keys().value(0), start);
        QCOMPARE(item(start).value("title").toString(), QString::fromUtf8("tea · 20 min"));
        QVERIFY(run(start));
        QTRY_COMPARE(timers().size(), 1);
        // The user's own waiting: the shell does not look busy for it.
        QCOMPARE(Shell().work().value("busy").toBool(), false);
        // Listed in the palette, and stopped from it.
        QVERIFY(open());
        const QString stop = "job:" + timers().first().toMap().value("id").toString();
        QTRY_VERIFY(keys().contains(stop));
        QCOMPARE(item(stop).value("title").toString(), QString::fromUtf8("Stop: tea · 20 min"));
        const QTime until = timers().first().toMap().value("until").toDateTime().time();
        QCOMPARE(item(stop).value("subtitle").toString(), "Ends at " + QLocale().toString(until, QLocale::ShortFormat));
        QVERIFY(run(stop));
        QTRY_COMPARE(timers().size(), 0);

        // The end is a notification with the user's words.
        // An open palette lists it while it runs, no longer.
        QSignalSpy finished(Jobs::instance(), &Jobs::finished);
        QVERIFY(open());
        const int egg = Shell().startJob("egg", {{"timer", 1}});
        QVERIFY(egg > 0);
        QTRY_VERIFY(keys().contains("job:" + QString::number(egg)));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, TestTime::ms(5000));
        QCOMPARE(finished.first().at(1).toString(), QString("egg"));
        QTRY_VERIFY(!keys().contains("job:" + QString::number(egg)));
        const QVariantMap notice = Notices::instance()->history().value(0).toMap();
        QCOMPARE(notice.value("title").toString(), QString("egg"));
        QCOMPARE(notice.value("body").toString(), QString("Time is up"));
        QCOMPARE(timers().size(), 0);
        // Asleep past its hour: it ends with the wake; one still to come stays.
        QVERIFY(Shell().startJob("lunch", {{"timer", 1800}}) > 0);
        const int late = Shell().startJob("evening", {{"timer", 7200}});
        Jobs::instance()->afterSleep(QDateTime::currentDateTime().addSecs(3600));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, TestTime::ms(5000));
        QCOMPARE(finished.at(1).at(1).toString(), QString("lunch"));
        QCOMPARE(timers().size(), 1);
        Jobs::instance()->stop(late);
        // Nothing else runs under its name, and none is endless.
        QCOMPARE(Shell().startJob("no", {{"timer", 0}, {"script", "exit 0"}}), 0);
        QCOMPARE(Shell().startJob("no", {{"timer", 24 * 60 * 60 + 1}}), 0);
        QList<int> ids;
        for (int i = 0; i < Jobs::kMaxTimers; ++i)
            ids << Shell().startJob("many", {{"timer", 3600}});
        QVERIFY(!ids.contains(0));
        QCOMPARE(Shell().startJob("one too many", {{"timer", 3600}}), 0);
        for (int id : std::as_const(ids))
            Jobs::instance()->stop(id);
        QCOMPARE(timers().size(), 0);
        m_host->panels()->close(kPalette);
    }

    // The language changed while the palette is open: its entries and the
    // names of the plugins they come from follow.
    void languageFollows()
    {
        const QString plain = "plugin:ushellnt.command.clipboard:plain";
        bool ok = false;
        QVERIFY(open());
        type("clipboard");
        QTRY_VERIFY(keys().contains(plain));
        QCOMPARE(item(plain).value("kind").toString(), QString("Clipboard text"));
        m_host->command({"language", "pl"}, &ok);
        QVERIFY(ok);
        auto back = qScopeGuard([this] { bool done; m_host->command({"language", "en"}, &done); });
        QTRY_COMPARE(item(plain).value("kind").toString(), QString("Tekst w schowku"));
        QCOMPARE(item(plain).value("title").toString(), QString::fromUtf8("Schowek: zwyk\u0142y tekst"));
        m_host->panels()->close(kPalette);
    }

    // The clipboard here is the offscreen platform's own, never the user's.
    void clipboardText()
    {
        QCOMPARE(QGuiApplication::platformName(), QString("offscreen"));
        auto choose = [this](const QString &typed, const QString &id) {
            if (!open())
                return false;
            type(typed);
            const QString key = "plugin:ushellnt.command.clipboard:" + id;
            return QTest::qWaitFor([&] { return keys().contains(key); }, TestTime::ms(5000)) && run(key);
        };
        auto *rich = new QMimeData;
        rich->setHtml("<b>Za\u017c\u00f3\u0142\u0107</b> two");
        rich->setText(QString::fromUtf8("Zażółć two\nlines"));
        QGuiApplication::clipboard()->setMimeData(rich);
        QVERIFY(choose("plain text", "plain"));
        QTRY_VERIFY(!QGuiApplication::clipboard()->mimeData()->hasHtml());
        QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromUtf8("Zażółć two\nlines"));
        QVERIFY(choose("without accents", "accents"));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("Zazolc two\nlines"));
        QVERIFY(choose("uppercase", "capitals"));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QString("ZAZOLC TWO\nLINES"));
        // Counting changes nothing.
        QVERIFY(choose("count the words", "count"));
        QTest::qWait(TestTime::ms(200));
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("ZAZOLC TWO\nLINES"));

        // The versions, for a question to somebody.
        QVERIFY(open());
        type("version information");
        const QString versions = "plugin:ushellnt.command.system:copy-versions";
        QTRY_VERIFY(keys().contains(versions));
        QVERIFY(run(versions));
        QTRY_VERIFY2(QGuiApplication::clipboard()->text().startsWith(QString::fromUtf8("µShellNT ") + Shell().version()),
                     qPrintable(QGuiApplication::clipboard()->text()));
        QVERIFY(QGuiApplication::clipboard()->text().contains(QString("Qt ") + qVersion()));
        QVERIFY(!QGuiApplication::clipboard()->text().contains(QDir::home().dirName()));
        m_host->panels()->close(kPalette);
    }

    // A search over the budget never shows; five in a row pause the plugin,
    // with a notice, and it is not asked again - even for a quick query.
    void slowPluginPaused()
    {
        QVERIFY(open());
        QVERIFY(slowCalls() >= 0);
        // Asked once first (a quick answer): a plugin's first answer has a
        // larger budget (searchguard.js, FIRST_BUDGET_MS), the rest 50 ms.
        type("warm up");
        QTRY_VERIFY(slowCalls() >= 1);
        const int base = slowCalls();
        for (int i = 1; i <= 8 && !slowPaused(); ++i) {
            type(QStringLiteral("slow %1").arg(i));
            QTRY_VERIFY(slowCalls() >= base + i || slowPaused());
            QVERIFY(!keys().contains(QStringLiteral("plugin:%1:late").arg(kSlow)));
        }
        QTRY_VERIFY(slowPaused());
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("Slow search: search paused"));

        const int calls = slowCalls();
        type("fast one");
        QTest::qWait(TestTime::ms(300));
        QCOMPARE(slowCalls(), calls);
        QVERIFY(!keys().contains(QStringLiteral("plugin:%1:quick").arg(kSlow)));

        // The calculator, another plugin, still answers.
        type("6 * 7");
        QTRY_COMPARE(item(kCalcKey).value("title").toString(), QString("= 42"));
        m_host->panels()->close(kPalette);
    }
};

QTEST_MAIN(TestPalette2)
#include "tst_palette2.moc"
