// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell's search (docs/design/2026-12/11-search.svg, A): what Windows'
// index is asked (query.h), what a browser is started with (websearch.h),
// the list's groups and bold letters (rank.js); then the search itself with
// the mock's apps and windows and the real files provider, which looks in a
// made-up folder instead of the index (USHELLNT_FILES_FAKE) and writes down
// what it would open (USHELLNT_FILES_OPENED). Nothing is opened, no browser
// starts, no index is asked.

#include "barfocus.h"
#include "caller.h"
#include "host.h"
#include "notices.h"
#include "panels.h"
#include "query.h"
#include "serviceregistry.h"
#include "shell.h"
#include "shellstate.h"
#include "surface.h"
#include "testitems.h"
#include "testtime.h"
#include "websearch.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

const QString kSearch = QStringLiteral("ushellnt.panel.palette");

class TestSearch : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QJSEngine m_js;

    QString js(const QString &code)
    {
        const QJSValue v = m_js.evaluate(QStringLiteral("JSON.stringify(%1)").arg(code));
        return v.isError() ? QStringLiteral("error: ") + v.toString() : v.toString();
    }
    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(data);
    }
    QString file(const QString &name) const { return QDir::toNativeSeparators(QDir(m_dir.filePath("home")).absoluteFilePath(name)); }
    void make(const QString &name, int daysAgo)
    {
        write(m_dir.filePath("home/" + name), "x");
        QFile f(m_dir.filePath("home/" + name));
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo), QFileDevice::FileModificationTime));
    }
    Shell *shell()
    {
        Surface *s = m_host->surfaces().value(0);
        return s ? s->engine()->singletonInstance<Shell *>("UShellNT", "Shell") : nullptr;
    }
    QQuickView *window() { return m_host->panels()->window(kSearch); }
    QQuickItem *search() { return window() ? window()->rootObject() : nullptr; }
    bool open()
    {
        if (!m_host->panels()->open(kSearch))
            return false;
        return QTest::qWaitFor([&] { return search() && window()->isVisible(); }, TestTime::ms(10000));
    }
    QQuickItem *field() { return TestItems::findChild<QQuickItem *>(search(), "query"); }
    void type(const QString &text)
    {
        QVERIFY(field());
        field()->setProperty("text", text);
    }
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) { QTest::keyClick(window(), key, modifiers); }
    // Each row as "section|heading|key"; the files' folder left out.
    QStringList rows()
    {
        QStringList out;
        for (const QVariant &v : search()->property("results").value<QJSValue>().toVariant().toList()) {
            const QVariantMap r = v.toMap();
            QString key = r.value("item").toMap().value("key").toString();
            key.replace(file(QString()) + "\\", QString());
            out << r.value("section").toString() + "|" + r.value("head").toString() + "|" + key.replace('\\', '/');
        }
        return out;
    }
    QStringList keys()
    {
        QStringList out;
        for (const QString &r : rows())
            out << r.section('|', 2);
        return out;
    }
    QString current() { return keys().value(TestItems::findChild<QQuickItem *>(search(), "results")->property("currentIndex").toInt()); }
    QStringList opened()
    {
        QFile f(m_dir.filePath("opened.log"));
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
    }
    QVariantMap lastNotice() { return shell()->notices().value(0).toMap(); }

private slots:
    void initTestCase()
    {
        QFile rank(TEST_SOURCE "/plugins/ushellnt.panel.palette/rank.js");
        QVERIFY(rank.open(QIODevice::ReadOnly));
        const QJSValue loaded = m_js.evaluate(QString::fromUtf8(rank.readAll()).replace(".pragma library", ""), rank.fileName());
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // --- the parts on their own ---

    void theQuestionToTheIndex()
    {
        using namespace FilesQuery;
        QCOMPARE(sql("par", 20),
                 QString("SELECT TOP 20 System.ItemUrl FROM SystemIndex WHERE SCOPE='file:' AND "
                         "(System.FileName LIKE 'par%' OR (CONTAINS(System.FileName, '\"par*\"'))) ORDER BY System.DateModified DESC"));
        // Every word on its own, in any order.
        QVERIFY(sql("para gru", 20).contains("CONTAINS(System.FileName, '\"para*\"') AND CONTAINS(System.FileName, '\"gru*\"')"));
        // What means something in the statement means itself, or is gone.
        QVERIFY(sql("o'brien", 5).contains("LIKE 'o''brien%'"));
        QVERIFY(sql("100%_[a]", 5).contains("LIKE '100[%][_][[]a]%'"));
        const QString nasty = sql(QString::fromUtf8("x\" OR \"1*') DROP\n--"), 5);
        QVERIFY2(!nasty.contains('\n') && nasty.count('"') % 2 == 0, qPrintable(nasty));
        QCOMPARE(words(QString::fromUtf8("x\" OR \"1*') DROP--")), (QStringList{"x", "OR", "1", "DROP"}));
        // Outside the strings no quote of the text is left: they pair up.
        QCOMPARE(QString(sql("'", 5)).count('\'') % 2, 0);
        // Nothing to look for is no question; only signs: the plain one.
        QVERIFY(sql("", 5).isEmpty());
        QVERIFY(sql(" \t\r\n", 5).isEmpty());
        QVERIFY(!sql("--", 5).contains("CONTAINS"));
        QVERIFY(!sql("par", 5, true).contains("CONTAINS"));
        QVERIFY(sql("a", 0).contains("TOP 1 ") && sql("a", 100000).contains("TOP 60 "));
        QVERIFY(sql(QString(5000, 'a'), 5).size() < 1000);
        QCOMPARE(words("a b c d e f g h i j k").size(), qsizetype(kMaxWords));
        // The index's addresses.
        QCOMPARE(pathOf("file:C:/Users/Ann/Bills/a 100%.pdf"), QString("C:\\Users\\Ann\\Bills\\a 100%.pdf"));
        QCOMPARE(pathOf("file:///C:/a.txt"), QString("C:\\a.txt"));
        QCOMPARE(pathOf("mapi://x"), QString());
        // What programs keep for themselves is nothing to find.
        QVERIFY(isProgramData("C:\\Users\\Ann\\AppData\\Local\\Packages") && isProgramData("c:\\programdata\\x"));
        QVERIFY(!isProgramData("C:\\Users\\Ann\\Documents\\AppData\\a.txt") && !isProgramData("D:\\ProgramData2\\a.txt"));
    }

    void theWebInTheUsersBrowser()
    {
        using namespace WebSearch;
        QCOMPARE(arguments("C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", "pancakes"), QStringList{"? pancakes"});
        QCOMPARE(arguments("C:/Program Files/Google/Chrome/Application/chrome.exe", " a  b\n"), QStringList{"? a b"});
        QCOMPARE(arguments("C:\\Program Files\\Mozilla Firefox\\firefox.exe", "a b"), (QStringList{"-search", "a b"}));
        // One argument that is never a switch, whatever is typed.
        QCOMPARE(arguments("msedge.exe", "--headless"), QStringList{"? --headless"});
        QVERIFY(arguments("C:\\Apps\\other.exe", "a").isEmpty());
        QVERIFY(arguments("msedge.exe", "  ").isEmpty());
        QCOMPARE(address("a&b=c d#e").toString(QUrl::FullyEncoded), QString("https://duckduckgo.com/?q=a%26b%3Dc%20d%23e"));
    }

    void theLettersThatMatched()
    {
        QCOMPARE(js("marked('Paint', 'pa')"), QString("\"<b>Pa</b>int\""));
        QCOMPARE(js("marked('Visual Studio Code', 'vsc')"), QString("\"<b>V</b>isual <b>S</b>tudio <b>C</b>ode\""));
        QCOMPARE(js(QString::fromUtf8("marked('Żółw', 'zolw')")), QString::fromUtf8("\"<b>Żółw</b>\""));
        QCOMPARE(js(QString::fromUtf8("marked('Müller', 'mueller')")), QString::fromUtf8("\"<b>Müller</b>\""));
        QCOMPARE(js("marked('receipt-december.pdf', 'dec rec')"), QString("\"<b>rec</b>eipt-<b>dec</b>ember.pdf\""));
        // A name is text, never markup.
        QCOMPARE(js("marked('<img src=x>&co', 'co')"), QString("\"&lt;img src=x&gt;&amp;<b>co</b>\""));
        QCOMPARE(js("marked('Reload', 'xyz')"), QString("\"Reload\"")); // found by a keyword
        QCOMPARE(js("marked('Paint', '')"), QString("\"Paint\""));
    }

    void theGroups()
    {
        m_js.evaluate("var got = [{ item: { key: 'a', section: 'apps' }, score: 9, match: 100 }, { item: { key: 'c' }, score: 8, match: 80 },"
                      " { item: { key: 'w', section: 'windows' }, score: 7, match: 80 }, { item: { key: 'b', section: 'apps' }, score: 6, match: 80 }];"
                      "var found = [1, 2, 3, 4, 5, 6, 7].map(i => ({ item: { key: 'f' + i, section: 'files' }, score: 0, match: 60 }))");
        // The best on its own, then the groups, always in one order; the
        // files under it even when they are all there is.
        QCOMPARE(js("arrange(got, found).map(r => r.section + (r.head ? '!' : '') + r.item.key).join(' ')"),
                 QString("\"besta apps!b windows!w files!f1 filesf2 filesf3 filesf4 filesf5 commands!c\""));
        QCOMPARE(js("arrange([], found.slice(0, 1)).map(r => r.section + '!' + r.head)"), QString("[\"files!files\"]"));
        // Chance hits stop at the group's size, good ones of the commands do not.
        m_js.evaluate("var many = m => [0, 1, 2, 3, 4, 5, 6, 7, 8].map(i => ({ item: { key: 'k' + i }, score: 9 - i, match: m }))");
        QCOMPARE(js("arrange(many(30), []).length"), QString("6"));
        QCOMPARE(js("arrange(many(100), []).length"), QString("9"));
        // Letters with gaps only while nothing answers properly.
        QCOMPARE(js("arrange(many(100).slice(0, 2).concat(many(30).slice(2, 4)), []).length"), QString("2"));
        // Lately used first, whatever the count.
        QCOMPARE(js("recent([{ key: 'a' }, { key: 'b' }, { key: 'j', always: true }, { key: 'n' }, { key: 'w', remember: false }],"
                    " { a: { n: 9, t: 1 }, b: { n: 1, t: 2 }, w: { n: 5, t: 3 } }, 8).map(r => r.item.key + r.head)"),
                 QString("[\"j\",\"brecent\",\"a\"]"));
        QCOMPARE(js("nameMatches('receipt-december.pdf', 'dec rec')"), QString("true"));
        QCOMPARE(js("nameMatches('receipt.pdf', 'ceipt')"), QString("false"));
        QCOMPARE(js(QString::fromUtf8("nameMatches('Żółw.png', 'zol')")), QString("true"));
    }

    // --- the search itself ---

    void startTheHost()
    {
#ifndef Q_OS_WIN
        QSKIP("the files provider asks Windows' index: Windows only");
#endif
        make("Documents/Bills/receipt-december.pdf", 1);
        make("Documents/Bills/receipt-november.pdf", 30);
        make("Documents/calculus notes.txt", 2);
        make("Documents/old/receipt list.docx", 400);
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_REMOTES_FAKE", m_dir.filePath("nowhere").toLocal8Bit());
        qputenv("USHELLNT_LAUNCH_FAKE", "1"); // links are only written down, even outside ctest
        qputenv("USHELLNT_FILES_FAKE", m_dir.filePath("home").toLocal8Bit());
        qputenv("USHELLNT_FILES_OPENED", m_dir.filePath("opened.log").toLocal8Bit());
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        write(m_dir.filePath("layout.json"),
              "{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"start\": [ { \"plugin\": \"ushellnt.widget.activeapp\" },"
              " { \"plugin\": \"ushellnt.widget.apps\", \"settings\": { \"showSearch\": true } } ] } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY(!m_host->surfaces().isEmpty() && shell());
        m_host->notices()->setTimeout(60000);
        // Nobody searched yet: no files provider runs (docs/lightness.md).
        for (const QString &line : m_host->services()->status())
            QVERIFY2(!line.contains("files/1"), qPrintable(line));
    }

    void filesUnderTheRest()
    {
        if (!m_host)
            QSKIP("Windows only");
        // Opened for the first time by the lens: made inside the bar
        // widget's click, which has no permission for files itself.
        QObject *lens = TestItems::findChild<QObject *>(m_host->surfaces().value(0)->contentItem(), "searchGlyph");
        QVERIFY(lens);
        QMetaObject::invokeMethod(lens, "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(search() && window()->isVisible(), TestTime::ms(10000));
        type("calc");
        // The app first and at once; the file comes under it, the web last.
        QTRY_VERIFY_WITH_TIMEOUT(rows().contains("files|files|file:Documents/calculus notes.txt"), TestTime::ms(20000));
        QCOMPARE(rows().value(0).section('|', 0, 0), QString("best"));
        QVERIFY2(keys().value(0).startsWith("app:"), qPrintable(rows().join("\n")));
        QCOMPARE(current(), keys().value(0));
        QCOMPARE(rows().last(), QString("web|line|web"));

        // Only files answer: the newest first, a word in any place counts.
        type("receipt");
        QTRY_VERIFY(rows().contains("files||file:Documents/old/receipt list.docx"));
        const int first = int(keys().indexOf("file:Documents/Bills/receipt-december.pdf"));
        QVERIFY(first >= 0);
        QCOMPARE(keys().value(first + 1), QString("file:Documents/Bills/receipt-november.pdf"));
        type("dec rec");
        QTRY_COMPARE(keys(), (QStringList{"file:Documents/Bills/receipt-december.pdf", "web"}));
        // One letter asks for no files.
        type("r");
        QTRY_COMPARE(search()->property("query").toString(), QString("r"));
        QTest::qWait(TestTime::ms(300));
        QVERIFY(!rows().join("\n").contains("file:"));
    }

    // Moved to a result: it stays the chosen one when the list changes.
    void theChoiceStays()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("receipt");
        QTRY_VERIFY(keys().contains("file:Documents/Bills/receipt-november.pdf"));
        while (current() != "file:Documents/Bills/receipt-november.pdf" && current() != "web")
            press(Qt::Key_Down);
        QCOMPARE(current(), QString("file:Documents/Bills/receipt-november.pdf"));
        QMetaObject::invokeMethod(search(), "rebuild");
        search()->setProperty("searchPass", search()->property("searchPass").toInt() + 1);
        QTest::qWait(TestTime::ms(100));
        QCOMPARE(current(), QString("file:Documents/Bills/receipt-november.pdf"));
        type("receipts"); // typed on: the first one again
        QTRY_COMPARE(TestItems::findChild<QQuickItem *>(search(), "results")->property("currentIndex").toInt(), 0);
    }

    void theFirstSign()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("?calc");
        QTRY_COMPARE(keys(), QStringList{"file:Documents/calculus notes.txt"});
        type("=12*7");
        QTRY_VERIFY2(keys().size() == 1 && keys().first().startsWith("plugin:ushellnt.command.calc:"), qPrintable(rows().join("\n")));
        type(">undo");
        QTRY_VERIFY(keys().contains("cmd:undo"));
        for (const QString &r : rows())
            QVERIFY2(r.startsWith("commands|"), qPrintable(r));
        type(">"); // all of them
        QTRY_VERIFY(keys().size() > 20);
        type("? ");
        QTRY_VERIFY(keys().isEmpty());
        type("nothing is called this");
        QTRY_COMPARE(keys(), QStringList{"web"});
    }

    void openedAndRecent()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("receipt dec");
        QTRY_VERIFY(keys().value(0) == "file:Documents/Bills/receipt-december.pdf");
        press(Qt::Key_Return);
        QTRY_COMPARE(opened(), QStringList{"open\t" + file("Documents/Bills/receipt-december.pdf")});
        QTRY_VERIFY(!window() || !window()->isVisible());
        // With nothing typed it waits there, found with no index asked.
        QVERIFY(open());
        QTRY_COMPARE(rows(), QStringList{"recent|recent|file:Documents/Bills/receipt-december.pdf"});
        // The file went meanwhile: said, and forgotten.
        QVERIFY(QFile::remove(file("Documents/Bills/receipt-december.pdf")));
        press(Qt::Key_Return);
        QTRY_COMPARE(lastNotice().value("title").toString(), QString("receipt-december.pdf"));
        QCOMPARE(opened().size(), 1);
        make("Documents/Bills/receipt-december.pdf", 1);
        QVERIFY(open());
        QTRY_VERIFY(rows().isEmpty());

        // Clear forgets everything.
        type("receipt dec");
        QTRY_VERIFY(keys().value(0) == "file:Documents/Bills/receipt-december.pdf");
        press(Qt::Key_Return);
        QVERIFY(open());
        QTRY_COMPARE(rows().size(), 1);
        QObject *clear = TestItems::findChild<QObject *>(search(), "clearRecent");
        QVERIFY(clear);
        QMetaObject::invokeMethod(clear, "clicked");
        QTRY_VERIFY(rows().isEmpty());
        QCOMPARE(shell()->state("palette", "files", "").toString(), QString("{}"));
    }

    void actionsBesideTheResult()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("receipt nov");
        QTRY_VERIFY(keys().value(0) == "file:Documents/Bills/receipt-november.pdf");
        const qsizetype before = opened().size();
        press(Qt::Key_Tab);
        QCOMPARE(search()->property("actionIndex").toInt(), 0);
        QVERIFY(field()->hasActiveFocus()); // the keyboard stays in the field
        press(Qt::Key_Tab);
        QCOMPARE(search()->property("actionIndex").toInt(), 1);
        press(Qt::Key_Left);
        QCOMPARE(search()->property("actionIndex").toInt(), 0);
        press(Qt::Key_Escape); // back to the result, not away
        QCOMPARE(search()->property("actionIndex").toInt(), -1);
        QVERIFY(window()->isVisible());
        press(Qt::Key_Tab);
        press(Qt::Key_Return);
        QTRY_COMPARE(opened().value(before), "reveal\t" + file("Documents/Bills/receipt-november.pdf"));

        QVERIFY(open());
        type("receipt nov");
        QTRY_VERIFY(keys().value(0) == "file:Documents/Bills/receipt-november.pdf");
        QObject *copy = nullptr;
        QTRY_VERIFY((copy = TestItems::findChild<QObject *>(search(), "action:copy")));
        QMetaObject::invokeMethod(copy, "clicked");
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), file("Documents/Bills/receipt-november.pdf"));

        // A window: closed from here, the search stays.
        QVERIFY(open());
        type(">"); // the commands have none
        QTRY_VERIFY(keys().size() > 20);
        QVERIFY(!TestItems::findChild<QObject *>(search(), "action:close"));
        // So Tab goes on to the list, where a letter goes back to typing.
        press(Qt::Key_Tab);
        QCOMPARE(search()->property("actionIndex").toInt(), -1);
        QObject *list = TestItems::findChild<QObject *>(search(), "results");
        QTRY_VERIFY(list->property("activeFocus").toBool());
        press(Qt::Key_U);
        QVERIFY(field()->hasActiveFocus());
        QCOMPARE(field()->property("text").toString(), QString(">u"));
    }

    void thePreview()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("calculus");
        QTRY_VERIFY(keys().contains("file:Documents/calculus notes.txt"));
        while (current() != "file:Documents/calculus notes.txt" && current() != "web")
            press(Qt::Key_Down);
        press(Qt::Key_Right);
        QVERIFY(search()->property("preview").toBool());
        const auto described = [this] { return search()->property("described").value<QJSValue>().toVariant().toMap(); };
        QTRY_COMPARE(described().value("path").toString(), file("Documents/calculus notes.txt"));
        QCOMPARE(described().value("size").toLongLong(), 1LL);
        QVERIFY(!described().value("type").toString().isEmpty());
        QVERIFY(described().value("folder").toString().contains(QString::fromUtf8(" › Documents")));
        press(Qt::Key_Left);
        QVERIFY(!search()->property("preview").toBool());
        press(Qt::Key_Right);
        press(Qt::Key_Escape); // the preview first, then the text, then the search
        QVERIFY(!search()->property("preview").toBool());
        QCOMPARE(field()->property("text").toString(), QString("calculus"));
        press(Qt::Key_Escape);
        QCOMPARE(field()->property("text").toString(), QString());
        press(Qt::Key_Escape);
        QTRY_VERIFY(!window() || !window()->isVisible());
    }

    // Another app in front although the search is open: asked for again.
    void theKeyboardIsItsOwn()
    {
        if (!m_host)
            QSKIP("Windows only");
        m_host->panels()->close(kSearch);
        const auto back = qScopeGuard([] { BarFocus::setForeignForegroundForTest(-1); });
        BarFocus::setForeignForegroundForTest(1);
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("another app kept the keyboard from .* - asked for again")); // fails when it is not said
        QVERIFY(open());
        QTest::qWait(TestTime::ms(200));
        BarFocus::setForeignForegroundForTest(0);
        QTest::qWait(1100); // the later looks find it in order
        QVERIFY(window()->isVisible());
    }

    // Settings, "Start & search".
    void itsSwitches()
    {
        if (!m_host)
            QSKIP("Windows only");
        QVERIFY(open());
        type("receipt nov");
        QTRY_COMPARE(keys(), (QStringList{"file:Documents/Bills/receipt-november.pdf", "web"}));
        shell()->setState("search", "web", false);
        QTRY_COMPARE(keys(), QStringList{"file:Documents/Bills/receipt-november.pdf"});
        shell()->setState("search", "files", false);
        QTRY_VERIFY(keys().isEmpty());
        QObject *nothing = TestItems::findChild<QObject *>(search(), "nothing");
        QVERIFY(nothing);
        type("?receipt");
        QTRY_VERIFY(nothing->property("text").toString().contains("Settings"));
        shell()->setState("search", "files", true);
        QTRY_VERIFY(keys().contains("file:Documents/Bills/receipt-november.pdf"));
        // Not kept, not shown.
        shell()->setState("search", "recent", false);
        press(Qt::Key_Return);
        QVERIFY(open());
        QTRY_VERIFY(rows().isEmpty());
        QCOMPARE(shell()->state("palette", "files", "{}").toString(), QString("{}"));
        shell()->setState("search", "recent", true);
        shell()->setState("search", "web", true);

        // The Start button, the lens on the bar and the one on the dock.
        m_host->panels()->close(kSearch);
        QQuickItem *bar = m_host->surfaces().value(0)->contentItem();
        QObject *lens = TestItems::findChild<QObject *>(bar, "searchGlyph");
        QVERIFY(lens && lens->property("visible").toBool());
        QMetaObject::invokeMethod(lens, "clicked");
        QTRY_VERIFY(window() && window()->isVisible());
        QMetaObject::invokeMethod(lens, "clicked");
        QTRY_VERIFY(!window() || !window()->isVisible());
        QVERIFY(TestItems::findChild<QObject *>(bar, "searchButton")->property("visible").toBool());
        shell()->setState("search", "startButton", true);
        QMetaObject::invokeMethod(TestItems::findChild<QObject *>(bar, "startGlyph"), "clicked");
        QTRY_VERIFY(window() && window()->isVisible());
        m_host->panels()->close(kSearch);
        shell()->setState("search", "startButton", false);
    }

    // The web is asked only when it is chosen, with what was typed.
    void theWebOnEnterOnly()
    {
        if (!m_host)
            QSKIP("Windows only");
        const qsizetype before = Caller::launched().size();
        QVERIFY(open());
        type("nothing is called this");
        QTRY_COMPARE(keys(), QStringList{"web"});
        QCOMPARE(Caller::launched().size(), before);
        press(Qt::Key_Return);
        QTRY_VERIFY2(Caller::launched().size() == before + 1, qPrintable(Caller::launched().join("\n")));
        QVERIFY2(QUrl::fromPercentEncoding(Caller::launched().last().toUtf8()).contains("nothing is called this"),
                 qPrintable(Caller::launched().last()));
    }

    // The service stops answering: said, not a list that stays empty.
    void theIndexIsOff()
    {
        if (!m_host)
            QSKIP("Windows only");
        delete m_host;
        m_host = nullptr;
        qputenv("USHELLNT_FILES_FAKE", "off");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY(!m_host->surfaces().isEmpty() && shell());
        QVERIFY(open());
        type("?receipt");
        QTRY_VERIFY_WITH_TIMEOUT(TestItems::findChild<QObject *>(search(), "nothing")->property("text").toString().contains("Windows Search"),
                                 TestTime::ms(20000));
    }
};

QTEST_MAIN(TestSearch)
#include "tst_search.moc"
