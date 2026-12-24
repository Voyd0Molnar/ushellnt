// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The symbols plugin's table and search (symbols.js) in a bare QJSEngine:
// ids, names and characters are sound, names in several languages find
// them, and app names, half-typed words and words that say little by
// themselves find nothing.

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QSet>
#include <QTest>

class TestCommandSymbols : public QObject
{
    Q_OBJECT

    QJSEngine m_js;

    QJSValue eval(const QString &code)
    {
        const QJSValue v = m_js.evaluate(code);
        if (v.isError())
            qWarning().noquote() << code << "->" << v.toString();
        return v;
    }
    QJSValue find(const QString &query, const QString &language)
    {
        m_js.globalObject().setProperty("QUERY", query);
        m_js.globalObject().setProperty("LANGUAGE", language);
        return eval("find(QUERY, LANGUAGE)");
    }
    // The characters found, one after another.
    QString characters(const QString &query)
    {
        const QJSValue r = find(query, "en");
        QString out;
        for (int i = 0; i < r.property("length").toInt(); ++i)
            out += r.property(i).property("character").toString();
        return out;
    }

private slots:
    void initTestCase()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.command.symbols/symbols.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString code = QString::fromUtf8(f.readAll()).replace(".pragma library", "");
        QVERIFY(!eval(code).isError());
    }

    void table()
    {
        const QJSValue all = eval("all()");
        const int count = all.property("length").toInt();
        QVERIFY(count >= 55);
        QSet<QString> ids;
        for (int i = 0; i < count; ++i) {
            const QJSValue entry = all.property(i);
            const QString character = entry.property(0).toString();
            QVERIFY(character.size() >= 1 && character.size() <= 2);
            QCOMPARE(entry.property(1).property("length").toInt(), 5);
            for (int n = 0; n < 5; ++n)
                QVERIFY(!entry.property(1).property(n).toString().isEmpty());
            QString id = entry.property(1).property(0).toString();
            id.replace(' ', '-');
            QVERIFY2(!ids.contains(id), qPrintable(id));
            ids.insert(id);
        }
    }

    void found_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("expected");
        QTest::newRow("em dash") << "em dash" << QStringLiteral("\u2014");
        QTest::newRow("capitals") << "Em Dash" << QStringLiteral("\u2014");
        QTest::newRow("degree") << "degree" << QStringLiteral("\u00B0");
        QTest::newRow("arrow") << "arrow" << QStringLiteral("\u2192\u2190\u2191\u2193\u2194\u21D2");
        QTest::newRow("not equal") << "not equal" << QStringLiteral("\u2260");
        QTest::newRow("begun words") << "not eq" << QStringLiteral("\u2260");
        QTest::newRow("Polish without marks") << "myslnik" << QStringLiteral("\u2013\u2014");
        QTest::newRow("Polish with marks") << QString::fromUtf8("stopień") << QStringLiteral("\u00B0");
        QTest::newRow("German") << "ungefahr" << QStringLiteral("\u2248");
        QTest::newRow("Danish without marks") << "hojre pil" << QStringLiteral("\u2192");
        QTest::newRow("Russian") << QString::fromUtf8("многоточие") << QStringLiteral("\u2026");
    }
    void found()
    {
        QFETCH(QString, query);
        QFETCH(QString, expected);
        QCOMPARE(characters(query), expected);
    }

    void names()
    {
        const QJSValue pl = find("degree", "pl").property(0);
        QCOMPARE(pl.property("name").toString(), QString::fromUtf8("stopień"));
        QCOMPARE(pl.property("id").toString(), QStringLiteral("symbol:degree"));
        QCOMPARE(find("degree", "fr").property(0).property("name").toString(), QStringLiteral("degree"));
        QCOMPARE(find("thin space", "en").property(0).property("shown").toString(), QStringLiteral("[ ]"));
    }

    void nothing_data()
    {
        QTest::addColumn<QString>("query");
        for (const char *query : {"", "em", "pi", "notepad", "calc", "word", "excel", "code", "paint", "edge",
                                  "store", "terminal", "mail", "photos", "settings", "files", "microsoft",
                                  "signal", "hello", "infin", "sto", "not", "one", "sign", "right", "check",
                                  "degree celsius now", "2 + 3", "..."})
            QTest::newRow(query[0] ? query : "empty") << QString::fromLatin1(query);
    }
    void nothing()
    {
        QFETCH(QString, query);
        QCOMPARE(characters(query), QString());
    }

    void atMostSix()
    {
        QCOMPARE(find("quotation", "en").property("length").toInt(), 6);
    }
};

QTEST_GUILESS_MAIN(TestCommandSymbols)
#include "tst_command_symbols.moc"
