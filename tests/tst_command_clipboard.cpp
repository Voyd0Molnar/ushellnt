// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// plugins/ushellnt.command.clipboard: text.js in a bare QJSEngine.

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QTest>

class TestCommandClipboard : public QObject
{
    Q_OBJECT

    QJSEngine m_js;

    QJSValue call(const char *code, const QString &text)
    {
        m_js.globalObject().setProperty("INPUT", text);
        return m_js.evaluate(code);
    }

private slots:
    void initTestCase()
    {
        QFile f(TEST_SOURCE "/plugins/ushellnt.command.clipboard/text.js");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJSValue loaded = m_js.evaluate(QString::fromUtf8(f.readAll()).replace(".pragma library", ""));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
    }

    void changes()
    {
        const QString polish = QString::fromUtf8("Zażółć gęślą jaźń\nDRUGI wiersz");
        QCOMPARE(call("change('plain', INPUT)", polish).toString(), polish);
        QCOMPARE(call("change('capitals', INPUT)", polish).toString(), QString::fromUtf8("ZAŻÓŁĆ GĘŚLĄ JAŹŃ\nDRUGI WIERSZ"));
        QCOMPARE(call("change('small', INPUT)", polish).toString(), QString::fromUtf8("zażółć gęślą jaźń\ndrugi wiersz"));
        QCOMPARE(call("change('accents', INPUT)", polish).toString(), QString("Zazolc gesla jazn\nDRUGI wiersz"));
    }

    void accents()
    {
        QCOMPARE(call("withoutAccents(INPUT)", QString::fromUtf8("Größe Übung Ærø på Œuvre")).toString(), QString("Grosse Ubung AEro pa OEuvre"));
        // Letters of their own in Russian: they stay.
        const QString russian = QString::fromUtf8("Мой ёж");
        QCOMPARE(call("withoutAccents(INPUT)", russian).toString(), russian);
    }

    void counts()
    {
        const QJSValue n = call("count(INPUT)", QString::fromUtf8("  dwa słowa 🙂\n"));
        QCOMPARE(n.property("words").toInt(), 3);
        QCOMPARE(n.property("characters").toInt(), 14); // the smile is one
        QCOMPARE(call("count(INPUT)", " \n ").property("words").toInt(), 0);
    }
};

QTEST_GUILESS_MAIN(TestCommandClipboard)
#include "tst_command_clipboard.moc"
