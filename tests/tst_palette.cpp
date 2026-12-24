// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The command palette that learns (ROADMAP 0.5). Its ranking (rank.js) in
// a bare QJSEngine: the order of matches and of uses, uses fading with
// time, what record() keeps (old ones forgotten, aged past a total, capped).
// Then the palette itself with two command plugins (tests/commands): the
// uses read from the state dir and written back there, a plugin's entries
// and its search, background jobs ending in the shell's own notification
// (done, failed, stopped from the palette), a plugin without the
// "processes" permission refused, and `msg notify` / `msg jobs`.

#include "host.h"
#include "testtime.h"
#include "jobs.h"
#include "notices.h"
#include "panels.h"
#include "shell.h"
#include "surface.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

namespace {
const QString kPalette = QStringLiteral("ushellnt.panel.palette");
constexpr qint64 kDay = 86400000;
}

class TestPalette : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QJSEngine m_js;
    qint64 m_now = 0;

    // rank.js in the bare engine: the value of `code` as JSON text.
    QString js(const QString &code)
    {
        const QJSValue v = m_js.evaluate(QStringLiteral("JSON.stringify(%1)").arg(code));
        if (v.isError())
            qWarning().noquote() << code << "->" << v.toString();
        return v.toString();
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

    QString statePath() const { return m_dir.filePath("state/palette.ini"); }
    QJsonObject savedUses() const
    {
        QSettings ini(statePath(), QSettings::IniFormat);
        return QJsonDocument::fromJson(ini.value("uses").toString().toUtf8()).object();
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
    // The palette's window is there and showing. Closed, the window may be
    // gone, not hidden: "Undo" changes the bars, the QML is reloaded and the
    // kept panels are dropped (Panels::forgetKept) - the window pointer then
    // is null, which VM run 23 read through and crashed in persistence().
    bool shown()
    {
        QQuickView *w = m_host->panels()->window(kPalette);
        return w && w->isVisible();
    }
    bool open()
    {
        if (!m_host->panels()->open(kPalette))
            return false;
        return QTest::qWaitFor([&] { return palette() && shown(); }, TestTime::ms(10000));
    }
    void type(const QString &text)
    {
        QQuickItem *root = palette();
        QVERIFY(root);
        QQuickItem *field = find(root, [](QQuickItem *i) { return i->objectName() == "query"; });
        QVERIFY(field);
        field->setProperty("text", text);
    }
    QVariantList results()
    {
        QQuickItem *p = palette();
        return p ? p->property("results").value<QJSValue>().toVariant().toList() : QVariantList();
    }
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
        QQuickItem *root = palette();
        return root && QMetaObject::invokeMethod(root, "run", Q_ARG(QVariant, index));
    }
    QVariantMap lastNotice() { return shell()->notices().value(0).toMap(); }

private slots:
    void initTestCase()
    {
        // rank.js as a script of its own (".pragma library" is QML's).
        QFile rank(TEST_SOURCE "/plugins/ushellnt.panel.palette/rank.js");
        QVERIFY(rank.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(rank.readAll()).replace(".pragma library", "");
        const QJSValue loaded = m_js.evaluate(code, rank.fileName());
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        m_now = QDateTime::currentMSecsSinceEpoch();
        m_js.globalObject().setProperty("NOW", double(m_now));
        m_js.globalObject().setProperty("DAY", double(kDay));

        // The uses the palette finds in the state dir: edit 5 today, the
        // plugin's hello 4, undo 2, report 10 but 200 days ago.
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_REMOTES_FAKE", m_dir.filePath("home").toLocal8Bit()); // no hosts
        qputenv("USHELLNT_LAUNCH_LOG", m_dir.filePath("launched.log").toLocal8Bit());
        {
            QJsonObject uses{{"cmd:edit", QJsonObject{{"n", 5}, {"t", double(m_now - 1000)}}},
                             {"plugin:test.commands:hello", QJsonObject{{"n", 4}, {"t", double(m_now - 2000)}}},
                             {"cmd:undo", QJsonObject{{"n", 2}, {"t", double(m_now - 3000)}}},
                             {"cmd:report", QJsonObject{{"n", 10}, {"t", double(m_now - 200 * kDay)}}}};
            QDir().mkpath(m_dir.filePath("state"));
            QSettings ini(statePath(), QSettings::IniFormat);
            ini.setValue("uses", QString::fromUtf8(QJsonDocument(uses).toJson(QJsonDocument::Compact)));
        }

        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/commands", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY(!m_host->surfaces().isEmpty() && shell());
        QVERIFY(m_host->notices());
        QVERIFY(m_host->jobs());
        m_host->notices()->setTimeout(60000); // stays while the test looks
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }
    // Each case named in the log as it starts: VM run 19 crashed with no
    // word of where (failures.txt keeps only "a crash occurred").
    void init() { qInfo("palette: %s starts", QTest::currentTestFunction()); }

    // --- rank.js ---

    // Letters first, then uses; with nothing typed only what was used, most
    // used first; a plugin's answer to the query whatever its letters.
    void rankingOrder()
    {
        m_js.evaluate("var items = [{ key: 'a', title: 'Firefox' }, { key: 'b', title: 'Files' },"
                      " { key: 'c', title: 'Reload the layout', keywords: 'refresh' }]");
        auto order = [&](const QString &query, const QString &uses) {
            return js(QStringLiteral("rank(items, '%1', %2, NOW, 10).map(r => r.item.key)").arg(query, uses));
        };
        QCOMPARE(order("fi", "{}"), QString("[\"b\",\"a\"]"));                          // same match: by name
        QCOMPARE(order("fi", "{ a: { n: 3, t: NOW } }"), QString("[\"a\",\"b\"]"));     // used: first
        QCOMPARE(order("fix", "{}"), QString("[\"a\"]"));                              // letters in order only
        QCOMPARE(order("lay", "{}"), QString("[\"c\"]"));                              // a word start
        QCOMPARE(order("refr", "{}"), QString("[\"c\"]"));                             // a keyword
        QCOMPARE(order("", "{}"), QString("[]"));                                       // nothing used, nothing typed
        QCOMPARE(order("", "{ c: { n: 1, t: NOW }, a: { n: 4, t: NOW } }"), QString("[\"a\",\"c\"]"));
        // Found by a plugin's search: whatever its letters.
        QCOMPARE(js("rank(items.concat([{ key: 'd', title: '42', found: true }]), 'zz', {}, NOW, 10).map(r => r.item.key)"),
                 QString("[\"d\"]"));
        // Uses break a tie; a strong match beats a few uses of a weak one.
        QCOMPARE(order("f", "{ a: { n: 2, t: NOW } }"), QString("[\"a\",\"b\",\"c\"]")); // c by its keyword
        QCOMPARE(order("re", "{ a: { n: 2, t: NOW } }"), QString("[\"c\",\"a\"]"));
        // Items that ask not to be remembered do not rank by uses.
        QCOMPARE(js("rank([{ key: 'x', title: 'X', remember: false }], '', { x: { n: 9, t: NOW } }, NOW, 10).length"), QString("0"));
        QCOMPARE(js("rank([{ key: 'x', title: 'X', always: true }], '', {}, NOW, 10).length"), QString("1"));
    }

    // Uses fade smoothly: half after 30 days, never below the floor.
    void decay()
    {
        QCOMPARE(js("frecency({ n: 4, t: NOW }, NOW)"), QString("4"));
        QCOMPARE(js("frecency({ n: 4, t: NOW - 30 * DAY }, NOW)"), QString("2"));
        QCOMPARE(js("frecency({ n: 4, t: NOW - 60 * DAY }, NOW)"), QString("1"));
        QCOMPARE(js("frecency({ n: 4, t: NOW - 3000 * DAY }, NOW)"), QString("0.2"));
        QCOMPARE(js("frecency(undefined, NOW)"), QString("0"));
        QCOMPARE(js("frecency({ n: 3, t: NOW + DAY }, NOW)"), QString("3")); // a clock set back: not more than all
        // A habit of long ago gives way to one of today.
        QCOMPARE(js("rank([{ key: 'old', title: 'Old' }, { key: 'new', title: 'New' }], '',"
                    " { old: { n: 10, t: NOW - 120 * DAY }, new: { n: 2, t: NOW } }, NOW, 10).map(r => r.item.key)"),
                 QString("[\"new\",\"old\"]"));
    }

    // What record() keeps.
    void record()
    {
        // Counted and dated; the old object left alone.
        m_js.evaluate("var before = { a: { n: 2, t: NOW - DAY } }; var after = record(before, 'a', NOW)");
        QCOMPARE(js("after.a"), QString("{\"n\":3,\"t\":%1}").arg(m_now));
        QCOMPARE(js("before.a.n"), QString("2"));
        QCOMPARE(js("record({}, 'new', NOW)"), QString("{\"new\":{\"n\":1,\"t\":%1}}").arg(m_now));
        // Not used for half a year: forgotten.
        QCOMPARE(js("Object.keys(record({ old: { n: 50, t: NOW - 200 * DAY }, kept: { n: 1, t: NOW - 100 * DAY } }, 'x', NOW))"),
                 QString("[\"kept\",\"x\"]"));
        // Broken entries go too.
        QCOMPARE(js("Object.keys(record({ a: null, b: { n: 0, t: NOW }, c: { t: NOW } }, 'x', NOW))"), QString("[\"x\"]"));
        // Past 1000 uses together everything ages by 0.9; under 1 goes.
        QCOMPARE(js("record({ big: { n: 1000, t: NOW }, small: { n: 1, t: NOW } }, 'x', NOW)"),
                 QString("{\"big\":{\"n\":900,\"t\":%1},\"x\":{\"n\":1,\"t\":%1}}").arg(m_now));
        // Never more than 250; the least used go, the one just picked stays.
        m_js.evaluate("var many = {}; for (let i = 0; i < 300; ++i) many['k' + i] = { n: 1 + i % 50, t: NOW - i * 1000 }");
        m_js.evaluate("var capped = record(many, 'fresh', NOW)");
        QCOMPARE(js("Object.keys(capped).length"), QString("250"));
        QCOMPARE(js("capped.fresh.n"), QString("1"));
        QCOMPARE(js("capped.k49 !== undefined && capped.k0 === undefined"), QString("true")); // 50 uses kept, 1 use gone
        // Read back from text: an object whatever was saved.
        QCOMPARE(js("parse('not json')"), QString("{}"));
        QCOMPARE(js("parse('[1,2]')"), QString("{}"));
        QCOMPARE(js("parse('null')"), QString("{}"));
        QCOMPARE(js("parse('{\"a\":{\"n\":1,\"t\":2}}').a.n"), QString("1"));
    }

    // Typed without the language's own keyboard: case, accents and the
    // letters that do not come apart (ł ø æ ß) fold, both ways for the
    // German and Danish spellings (ü = u = ue, å = a = aa).
    void folding()
    {
        // fold(): the one-letter form, and the spelled-out one.
        QCOMPARE(js("fold('Żółw')"), QString("\"zolw\""));
        QCOMPARE(js("fold('Zażółć gęślą jaźń')"), QString("\"zazolc gesla jazn\""));
        QCOMPARE(js("fold('Łódź')"), QString("\"lodz\""));
        QCOMPARE(js("fold('Müller')"), QString("\"muller\""));
        QCOMPARE(js("fold('Müller', true)"), QString("\"mueller\""));
        QCOMPARE(js("fold('Straße')"), QString("\"strasse\""));
        QCOMPARE(js("fold('Øresund')"), QString("\"oresund\""));
        QCOMPARE(js("fold('Øresund', true)"), QString("\"oeresund\""));
        QCOMPARE(js("fold('Århus', true)"), QString("\"aarhus\""));
        QCOMPARE(js("fold('Ærø')"), QString("\"aero\""));
        QCOMPARE(js("fold('ЁЛКА')"), QString("\"елка\""));
        QCOMPARE(js("fold('Firefox')"), QString("\"firefox\""));

        // match(): what is typed finds the name in every language.
        auto finds = [&](const QString &typed, const QString &name) {
            return js(QStringLiteral("match('%1', '%2') > 0").arg(typed, name)) == QLatin1String("true");
        };
        QVERIFY(finds("zolw", "Żółw"));
        QVERIFY(finds("ushellnt", "Quit µShellNT")); // the name typed without its µ
        QVERIFY(finds("µshell", "Quit µShellNT"));
        QVERIFY(finds("a", "ąbc"));
        QVERIFY(finds("lodz", "Łódź"));
        QVERIFY(finds("ŻÓŁW", "żółw"));
        QVERIFY(finds("muller", "Müller"));
        QVERIFY(finds("mueller", "Müller"));
        QVERIFY(finds("strasse", "Straße"));
        QVERIFY(finds("aarhus", "Århus"));
        QVERIFY(finds("arhus", "Århus"));
        QVERIFY(finds("oresund", "Øresund"));
        QVERIFY(finds("oeresund", "Øresund"));
        QVERIFY(finds("елка", "Ёлка"));
        QVERIFY(finds("ёлка", "Елка"));
        QVERIFY(finds("FIRE", "firefox"));
        QVERIFY(!finds("zz", "Żółw"));
        QVERIFY(finds("note pad", "Notepad")); // spaces typed between the letters
        QVERIFY(finds("vs code", "Visual Studio Code"));
    }

    // The tiers: the start of the name, then a word's start, then the
    // words' initials, then anywhere, then the letters with gaps - each
    // above all of the next; equal scores always in the same order.
    void rankingTiers()
    {
        m_js.evaluate("var tiers = [{ key: 'gap', title: 'Vision Sector' }, { key: 'any', title: 'Advsc Tool' },"
                      " { key: 'ini', title: 'Visual Studio Code' }, { key: 'word', title: 'My vsc helper' },"
                      " { key: 'start', title: 'vscode' }]");
        QCOMPARE(js("rank(tiers, 'vsc', {}, NOW, 10).map(r => r.item.key)"),
                 QString("[\"start\",\"word\",\"ini\",\"any\",\"gap\"]"));
        // A letter run beats nothing: a long fuzzy match stays under a plain substring.
        QVERIFY(js("match('abcdefghij', 'axbxcxdxexfxgxhxixj') < match('xyz', 'oxyzo')") == QLatin1String("true"));
        // The same score: by name, then by key - not by the order they came in.
        m_js.evaluate("var twins = [{ key: 'b', title: 'Notes' }, { key: 'a', title: 'Notes' }, { key: 'c', title: 'Ants' }]");
        QCOMPARE(js("rank(twins, 'n', {}, NOW, 10).map(r => r.item.key)"), QString("[\"a\",\"b\",\"c\"]"));
        QCOMPARE(js("rank(twins.slice().reverse(), 'n', {}, NOW, 10).map(r => r.item.key)"), QString("[\"a\",\"b\",\"c\"]"));
        // More matches than the limit: the same first ones as a full sort.
        m_js.evaluate("var lots = []; for (let i = 0; i < 400; ++i) lots.push({ key: 'k' + i, title: 'Item ' + (i * 37 % 400) })");
        QCOMPARE(js("rank(lots, 'item', {}, NOW, 5).map(r => r.item.title)"),
                 QString("[\"Item 0\",\"Item 1\",\"Item 10\",\"Item 100\",\"Item 101\"]"));
        QCOMPARE(js("rank(lots, 'item 39', {}, NOW, 11).map(r => r.item.title)"),
                 QString("[\"Item 39\",\"Item 390\",\"Item 391\",\"Item 392\",\"Item 393\",\"Item 394\",\"Item 395\","
                         "\"Item 396\",\"Item 397\",\"Item 398\",\"Item 399\"]"));
    }

    // 5000 installed apps: every letter typed ranks them all in time (the
    // folded names made once, prepare()), and a pasted page is cut and
    // ranks at once. The budget is generous - the test VM is slow.
    void manyItems()
    {
        m_js.evaluate("var words = ['studio', 'office', 'player', 'Żółw', 'music', 'code', 'visual', 'edit', 'manager',"
                      " 'tools', 'photo', 'game', 'viewer', 'mail', 'Kalender', 'Bibliothek', 'sikkerhed', 'Проводник',"
                      " 'notes', 'browser'];"
                      " var apps = []; for (let i = 0; i < 5000; ++i) apps.push({ key: 'app:' + i,"
                      " title: words[i % 20] + ' ' + words[(i * 7) % 20] + ' ' + words[(i * 13) % 20] + ' ' + i });"
                      " prepare(apps)");
        for (const QString &typed : {QStringLiteral("e"), QStringLiteral("ed"), QStringLiteral("edit"), QStringLiteral("edit t"),
                                     QStringLiteral("zolw"), QStringLiteral("vs"), QStringLiteral("qqqq")}) {
            QElapsedTimer t;
            t.start();
            const QString count = js(QStringLiteral("rank(apps, '%1', {}, NOW, 50).length").arg(typed));
            QVERIFY2(t.elapsed() < TestTime::ms(400), qPrintable(QStringLiteral("'%1' took %2 ms").arg(typed).arg(t.elapsed())));
            QVERIFY(count.toInt() <= 50);
        }
        QCOMPARE(js("rank(apps, 'zolw', {}, NOW, 50)[0].item.title.indexOf('Żółw') >= 0"), QString("true"));
        // Ten thousand letters pasted: cut to MAX_QUERY, nothing matches, at once.
        QElapsedTimer t;
        t.start();
        QCOMPARE(js("rank(apps, 'x'.repeat(10000), {}, NOW, 50).length"), QString("0"));
        QVERIFY2(t.elapsed() < TestTime::ms(400), qPrintable(QStringLiteral("a pasted page took %1 ms").arg(t.elapsed())));
        QCOMPARE(js("foldQuery('x'.repeat(10000)).length"), QString("128"));
    }

    // --- the palette ---

    // The uses come from the state dir: with nothing typed the palette shows
    // them by frecency (report, 200 days old, last); the plugin's entry is
    // there once the plugins are made.
    void persistence()
    {
        QVERIFY(open());
        QTRY_COMPARE(keys(), (QStringList{"cmd:edit", "plugin:test.commands:hello", "cmd:undo", "cmd:report"}));

        // Picked: written back to <state>/palette.ini, counted, the
        // forgotten one (report, older than half a year) gone.
        type("undo the last");
        QTRY_VERIFY(keys().contains("cmd:undo"));
        QVERIFY(run("cmd:undo"));
        QTRY_VERIFY(!shown()); // closed
        QJsonObject saved = savedUses();
        QCOMPARE(saved.value("cmd:undo").toObject().value("n").toDouble(), 3.0);
        QVERIFY(saved.value("cmd:undo").toObject().value("t").toDouble() >= double(m_now));
        QCOMPARE(saved.value("cmd:edit").toObject().value("n").toDouble(), 5.0);
        QVERIFY(!saved.contains("cmd:report"));

        // Three more: undo (6) before edit (5) before hello (4).
        for (int i = 0; i < 3; ++i) {
            QVERIFY(open());
            QCOMPARE(palette()->property("query").toString(), QString()); // reopened empty
            QTRY_VERIFY(keys().contains("cmd:undo"));
            QVERIFY(run("cmd:undo"));
            QTRY_VERIFY(!shown());
        }
        QCOMPARE(savedUses().value("cmd:undo").toObject().value("n").toDouble(), 6.0);
        QVERIFY(open());
        QTRY_COMPARE(keys().mid(0, 3), (QStringList{"cmd:undo", "cmd:edit", "plugin:test.commands:hello"}));
        m_host->panels()->close(kPalette);
    }

    // A command plugin's entries: run at once, found by its words; its
    // search answers what is typed.
    void pluginEntries()
    {
        QVERIFY(open());
        type("greeting");
        QTRY_VERIFY(keys().contains("plugin:test.commands:hello"));
        const QVariantMap hello = item("plugin:test.commands:hello");
        QCOMPARE(hello.value("title").toString(), QString("Hello from a plugin"));
        QCOMPARE(hello.value("kind").toString(), QString("Test commands"));
        QVERIFY(run("plugin:test.commands:hello"));
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("Hello ran"));

        QVERIFY(open());
        type("=42");
        // What the palette had, named in a failure: VM runs 24, 26 and 28
        // saw no entry at all, and no warning of a late answer.
        const auto state = [this] {
            QQuickItem *p = palette();
            if (!p)
                return QString("no palette");
            QStringList ids;
            for (const QVariant &s : p->property("sources").value<QJSValue>().toVariant().toList())
                ids << s.toMap().value("id").toString();
            const QJSValue guard = p->property("searchState").value<QJSValue>();
            return QString("query \"%1\", %2 results (first keys %3), %4 items, search pass %5, sources [%6], "
                           "strikes %7, paused %8, shown %9")
                .arg(p->property("query").toString())
                .arg(results().size())
                .arg(keys().mid(0, 3).join(" "))
                .arg(p->property("items").value<QJSValue>().property("length").toInt())
                .arg(p->property("searchPass").toInt())
                .arg(ids.join(" "))
                .arg(QString::fromUtf8(QJsonDocument::fromVariant(guard.property("strikes").toVariant()).toJson(QJsonDocument::Compact)),
                     QString::fromUtf8(QJsonDocument::fromVariant(guard.property("paused").toVariant()).toJson(QJsonDocument::Compact)),
                     p->property("shown").toBool() ? QString("yes") : QString("no"));
        };
        // The bars rebuilt after persistence()'s undo may land now on a slow
        // machine and drop the kept palette (Panels::forgetKept; VM run 28:
        // "no palette" while waiting): opened and typed into again then.
        const bool echoed = QTest::qWaitFor([&] {
            if (!palette() || !shown()) {
                if (!open())
                    return false;
                type("=42");
            }
            return keys().value(0) == "plugin:test.commands:echo";
        }, TestTime::ms(15000));
        QVERIFY2(echoed, qPrintable(state()));
        QCOMPARE(item("plugin:test.commands:echo").value("title").toString(), QString("Echo 42"));
        QVERIFY(run("plugin:test.commands:echo"));
        QTRY_COMPARE(lastNotice().value("body").toString(), QString("42"));
        QVERIFY(!savedUses().contains("plugin:test.commands:echo")); // remember: false

        // A job's entry says it runs in the background.
        QVERIFY(open());
        type("test job");
        QTRY_VERIFY(keys().contains("plugin:test.commands:job-ok"));
        QVERIFY(item("plugin:test.commands:job-ok").value("subtitle").toString().contains("background"));
        m_host->panels()->close(kPalette);
    }

    // Background jobs: the palette hides, the job runs on, its end is a
    // notification of the shell's own - the last line when it worked, the
    // exit code and the last line when it did not.
    void jobNotification()
    {
        QVERIFY(open());
        type("test job that works");
        QTRY_VERIFY(keys().contains("plugin:test.commands:job-ok"));
        QVERIFY(run("plugin:test.commands:job-ok"));
        QTRY_VERIFY(!shown());
        QTRY_VERIFY_WITH_TIMEOUT(lastNotice().value("title").toString() == "Test job that works", TestTime::ms(30000));
        QCOMPARE(lastNotice().value("kind").toString(), QString("done"));
        QCOMPARE(lastNotice().value("body").toString(), QString("all done"));
        // Shown: the card with what it says.
        QVERIFY(m_host->notices()->isShowing());
        QQuickItem *card = m_host->notices()->window()->rootObject();
        QVERIFY(card);
        QCOMPARE(card->property("title").toString(), QString("Test job that works"));
        QCOMPARE(card->property("kind").toString(), QString("done"));
        QCOMPARE(shell()->jobs().size(), 0);

        QVERIFY(open());
        type("test job that fails");
        QTRY_VERIFY(keys().contains("plugin:test.commands:job-bad"));
        QVERIFY(run("plugin:test.commands:job-bad"));
        QTRY_VERIFY_WITH_TIMEOUT(lastNotice().value("title").toString() == "Test job that fails", TestTime::ms(30000));
        QCOMPARE(lastNotice().value("kind").toString(), QString("failed"));
        QCOMPARE(lastNotice().value("body").toString(), QString("Failed (exit code 3): broken"));
        QCOMPARE(card->property("kind").toString(), QString("failed"));

        // A click puts it away.
        QMetaObject::invokeMethod(card, "dismissed");
        QTRY_VERIFY(!m_host->notices()->isShowing());
    }

    // A running job is in the palette, even with nothing typed, and stops
    // from there; `msg jobs` lists it.
    void stopFromThePalette()
    {
        QVERIFY(open());
        type("test job that waits");
        QTRY_VERIFY(keys().contains("plugin:test.commands:job-long"));
        QVERIFY(run("plugin:test.commands:job-long"));
        QTRY_COMPARE(shell()->jobs().size(), 1);
        bool ok = false;
        QVERIFY(m_host->command({"jobs"}, &ok).contains("\tTest job that waits\t"));
        QVERIFY(ok);

        QVERIFY(open());
        QString stop;
        QTRY_VERIFY((stop = keys().filter(QRegularExpression("^job:\\d+$")).value(0)).size() > 0);
        QCOMPARE(item(stop).value("title").toString(), QString("Stop: Test job that waits"));
        QVERIFY(run(stop));
        QTRY_VERIFY_WITH_TIMEOUT(shell()->jobs().isEmpty(), TestTime::ms(10000));
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("Test job that waits"));
        QCOMPARE(lastNotice().value("body").toString(), QString("Stopped"));
        QVERIFY(!savedUses().contains(stop)); // a job's own entry is not learnt
    }

    // A plugin without the "processes" permission runs no programs: the
    // palette says so, and the core refuses too.
    void withoutPermission()
    {
        QVERIFY(open());
        type("plain job");
        QTRY_VERIFY(keys().contains("plugin:test.commands.plain:job"));
        QVERIFY(run("plugin:test.commands.plain:job"));
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("Plain job"));
        QCOMPARE(lastNotice().value("kind").toString(), QString("failed"));
        QVERIFY(lastNotice().value("body").toString().contains("processes"));
        QCOMPARE(shell()->jobs().size(), 0);

        QCOMPARE(shell()->startJob("Sneaky", {{"script", "echo 'no'"}, {"plugin", "test.commands.plain"}}), 0);
        QCOMPARE(shell()->startJob("Nobody", {{"script", "echo 'no'"}, {"plugin", "no.such.plugin"}}), 0);
        QCOMPARE(shell()->startJob("Nothing", {}), 0);
    }

    // Scripts tell the user something through `ushellnt msg notify`.
    void msgNotify()
    {
        bool ok = false;
        QCOMPARE(m_host->command({"notify", "Backup", "copied", "12", "files"}, &ok), QString("Backup"));
        QVERIFY(ok);
        QCOMPARE(lastNotice().value("title").toString(), QString("Backup"));
        QCOMPARE(lastNotice().value("body").toString(), QString("copied 12 files"));
        QCOMPARE(lastNotice().value("kind").toString(), QString("info"));
        m_host->command({"notify"}, &ok);
        QVERIFY(!ok);
        // The history stays short.
        for (int i = 0; i < Notices::kHistory + 5; ++i)
            shell()->notify(QStringLiteral("n%1").arg(i));
        QCOMPARE(shell()->notices().size(), Notices::kHistory);
        QCOMPARE(lastNotice().value("title").toString(), QStringLiteral("n%1").arg(Notices::kHistory + 4));
        QVERIFY(!shell()->notify("  "));
    }
};

QTEST_MAIN(TestPalette)
#include "tst_palette.moc"
