// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The Windows' Settings pages of the palette (plugins/ushellnt.command.settings):
// pages.js in a bare QJSEngine, and every page has a title in the QML.

#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

class TestCommandSettings : public QObject
{
    Q_OBJECT

    static QString read(const QString &path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return QString();
        return QString::fromUtf8(f.readAll());
    }

private slots:
    void pages()
    {
        const QString dir = QStringLiteral(TEST_SOURCE "/plugins/ushellnt.command.settings/");
        QString code = read(dir + "pages.js");
        const QString qml = read(dir + "WindowsSettings.qml");
        QVERIFY(!code.isEmpty());
        QVERIFY(!qml.isEmpty());

        QJSEngine engine;
        const QJSValue loaded = engine.evaluate(code.replace(".pragma library", ""), dir + "pages.js");
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        const QJSValue list = engine.globalObject().property("PAGES");
        const int count = list.property("length").toInt();
        QVERIFY(count >= 30);

        const QRegularExpression address("^ms-settings:[a-z-]+$");
        QSet<QString> ids, uris;
        for (int i = 0; i < count; ++i) {
            const QJSValue page = list.property(i);
            const QString id = page.property("id").toString();
            const QString uri = page.property("uri").toString();
            QVERIFY2(!ids.contains(id), qPrintable(id));
            QVERIFY2(!uris.contains(uri), qPrintable(uri));
            ids.insert(id);
            uris.insert(uri);
            QVERIFY2(address.match(uri).hasMatch(), qPrintable(uri));
            QVERIFY2(page.property("keywords").isString()
                     && !page.property("keywords").toString().trimmed().isEmpty(), qPrintable(id));
            const QString title = QLatin1Char('"') + id + QLatin1String("\": qsTr(\"");
            QVERIFY2(qml.contains(title), qPrintable(id));
        }
    }
};

QTEST_GUILESS_MAIN(TestCommandSettings)
#include "tst_command_settings.moc"
