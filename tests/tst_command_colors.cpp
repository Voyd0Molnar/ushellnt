// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The colour notations of plugins/ushellnt.command.colors: colors.js in a
// bare QJSEngine - known pairs both ways, the round trip through hsl,
// refusals, half-typed text and ordinary words.

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QTest>

class TestCommandColors : public QObject
{
    Q_OBJECT

    QJSEngine m_js;

    QString run(const QString &code, const QString &input)
    {
        m_js.globalObject().setProperty("INPUT", input);
        const QJSValue r = m_js.evaluate(code);
        return r.isError() ? "error: " + r.toString() : r.toString();
    }
    // "#rrggbb rgb(...) hsl(...)" of what was typed, or "refused".
    QString all(const QString &input)
    {
        return run("(function () { const c = parse(INPUT); return c.ok"
                   " ? formats(c).map(f => f.text).join(' ') : 'refused' })()", input);
    }
    QString offered(const QString &input)
    {
        return run("offers(INPUT).map(f => f.id).join(' ')", input);
    }

private slots:
    void initTestCase()
    {
        QFile f(TEST_SOURCE "/plugins/ushellnt.command.colors/colors.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(f.readAll()).replace(".pragma library", "");
        const QJSValue r = m_js.evaluate(code);
        QVERIFY2(!r.isError(), qPrintable(r.toString()));
    }

    void pairs_data()
    {
        QTest::addColumn<QString>("hex");
        QTest::addColumn<QString>("rgb");
        QTest::addColumn<QString>("hsl");
        QTest::newRow("black") << "#000000" << "rgb(0, 0, 0)" << "hsl(0, 0%, 0%)";
        QTest::newRow("white") << "#ffffff" << "rgb(255, 255, 255)" << "hsl(0, 0%, 100%)";
        QTest::newRow("red") << "#ff0000" << "rgb(255, 0, 0)" << "hsl(0, 100%, 50%)";
        QTest::newRow("green") << "#00ff00" << "rgb(0, 255, 0)" << "hsl(120, 100%, 50%)";
        QTest::newRow("blue") << "#0000ff" << "rgb(0, 0, 255)" << "hsl(240, 100%, 50%)";
        QTest::newRow("grey") << "#808080" << "rgb(128, 128, 128)" << "hsl(0, 0%, 50%)";
    }
    void pairs()
    {
        QFETCH(QString, hex);
        QFETCH(QString, rgb);
        QFETCH(QString, hsl);
        const QString expected = hex + " " + rgb + " " + hsl;
        QCOMPARE(all(hex), expected);
        QCOMPARE(all(rgb), expected);
        QCOMPARE(all(hsl), expected);
    }

    // hsl is rounded, so this one does not come back exactly.
    void roundedPair()
    {
        QCOMPARE(all("#0a84ff"), "#0a84ff rgb(10, 132, 255) hsl(210, 100%, 52%)");
        QCOMPARE(all("rgb(10, 132, 255)"), "#0a84ff rgb(10, 132, 255) hsl(210, 100%, 52%)");
        QCOMPARE(all("hsl(210, 100%, 52%)"), "#0a85ff rgb(10, 133, 255) hsl(210, 100%, 52%)");
    }

    void spellings_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("hex");
        QTest::newRow("short") << "#0a8" << "#00aa88";
        QTest::newRow("upper case") << "#0A84FF" << "#0a84ff";
        QTest::newRow("spaces around") << "  #0a84ff " << "#0a84ff";
        QTest::newRow("rgb with spaces") << "rgb(10 132 255)" << "#0a84ff";
        QTest::newRow("rgb tight") << "RGB(10,132,255)" << "#0a84ff";
        QTest::newRow("rgb loose") << "rgb ( 10 , 132 , 255 )" << "#0a84ff";
        QTest::newRow("hsl with spaces") << "HSL(0 100% 50%)" << "#ff0000";
        QTest::newRow("full turn") << "hsl(360, 100%, 50%)" << "#ff0000";
    }
    void spellings()
    {
        QFETCH(QString, input);
        QFETCH(QString, hex);
        QCOMPARE(run("formats(parse(INPUT))[0].text", input), hex);
    }

    void roundTrip()
    {
        const QString worst = run(
            "(function () { let worst = 0; const v = [0, 1, 17, 64, 100, 127, 128, 200, 254, 255];"
            " for (const r of v) for (const g of v) for (const b of v) {"
            "   const c = parse(formats({ r: r, g: g, b: b })[2].text);"
            "   worst = Math.max(worst, Math.abs(c.r - r), Math.abs(c.g - g), Math.abs(c.b - b)) }"
            " return worst })()", QString());
        bool ok = false;
        const int n = worst.toInt(&ok);
        QVERIFY2(ok && n <= 3, qPrintable(worst));
    }

    void otherNotations()
    {
        QCOMPARE(offered("#0a84ff"), "rgb hsl");
        QCOMPARE(offered("#0a8"), "hex rgb hsl");
        QCOMPARE(offered("rgb(1, 2, 3)"), "hex hsl");
        QCOMPARE(offered("hsl(1, 2%, 3%)"), "hex rgb");
    }

    void refuses_data()
    {
        QTest::addColumn<QString>("input");
        const char *inputs[] = {
            // half typed
            "", "#", "#0", "#0a", "#0a84", "#0a84f", "rgb", "rgb(", "rgb(10, 132", "rgb(10, 132, 255",
            "hsl(210, 100%", "hsl(210, 100%, 52%",
            // words
            "add", "bad", "facade", "firefox", "rgb settings", "#hashtag",
            // no "#", bare numbers, alpha, names
            "0a84ff", "fff", "123456", "10, 132, 255", "#0a84ffff", "rgba(10, 132, 255, 0.5)",
            "rgb(10, 132, 255, 1)", "hsla(210, 100%, 52%, 1)", "red",
            // out of range or not whole
            "rgb(256, 0, 0)", "rgb(0, 0, 999)", "rgb(-1, 0, 0)", "rgb(1.5, 0, 0)", "hsl(361, 50%, 50%)",
            "hsl(0, 101%, 50%)", "hsl(0, 50%, 101%)",
            // not this syntax
            "# 0a84ff", "#ggg", "rgb(1, 2 3)", "rgb(50%, 0%, 0%)", "hsl(210, 100, 52)", "#0a84ff x",
        };
        int row = 0;
        for (const char *input : inputs)
            QTest::addRow("%d: %s", row++, input) << QString::fromLatin1(input);
    }
    void refuses()
    {
        QFETCH(QString, input);
        QCOMPARE(all(input), "refused");
        QCOMPARE(offered(input), "");
    }
};

QTEST_GUILESS_MAIN(TestCommandColors)
#include "tst_command_colors.moc"
