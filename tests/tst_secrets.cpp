// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The secrets store: each plugin its own (by the manifest the core hands
// it), nothing for a plugin without the "secrets" permission, a value never
// read back into QML, and none of it in an exported layout. On the fake
// store (USHELLNT_SECRETS_FAKE): never the user's Credential Manager.

#include "host.h"
#include "layoutio.h"
#include "secrets.h"
#include "secretstore.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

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

class TestSecrets : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    static QJsonObject manifest(const char *id, bool secrets)
    {
        return QJsonObject{{"id", QString::fromLatin1(id)},
                           {"permissions", QJsonObject{{"secrets", secrets}}}};
    }
    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *f = find(c, name))
                return f;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        // Never the real store, also when run by hand.
        qputenv("USHELLNT_SECRETS_FAKE", m_dir.filePath("secrets.json").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal
        // as Qt's. The widget carries a key in its settings, as an old
        // layout might: an export drops it.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": [ "
                "{ \"plugin\": \"ushellnt.widget.aiusage\", \"settings\": { \"apiKey\": \"sk-legacy-0000111122223333\" } }, "
                "{ \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // Names that could reach into another plugin's are refused.
    void names()
    {
        QVERIFY(Secrets::validName("ushellnt.aiusage"));
        QVERIFY(Secrets::validName("openaiAdminKey"));
        QVERIFY(!Secrets::validName("a/b"));
        QVERIFY(!Secrets::validName(".."));
        QVERIFY(!Secrets::validName(""));
        QVERIFY(!Secrets::validName("key with space"));
        QVERIFY(!Secrets::write("me.one", "../me.two/key", "x"));
        QVERIFY(!Secrets::write("me.one/../me.two", "key", "x"));
        QVERIFY(!Secrets::write("me.one", "key", QString())); // nothing to keep
        QVERIFY(!Secrets::write("me.one", "key", QString(Secrets::kMaxLength + 1, 'x')));
    }

    // Each plugin reads only its own; without the permission, nothing.
    void isolation()
    {
        const Secrets::Store one(manifest("me.one", true));
        const Secrets::Store two(manifest("me.two", true));
        const Secrets::Store none(manifest("me.none", false));
        QVERIFY(one.allowed());
        QVERIFY(!none.allowed());
        QVERIFY(one.write("token", "one-secret-value-123456"));
        QVERIFY(two.write("token", "two-secret-value-654321"));
        QCOMPARE(one.read("token"), QString("one-secret-value-123456"));
        QCOMPARE(two.read("token"), QString("two-secret-value-654321"));
        QVERIFY(!none.write("token", "x"));
        QVERIFY(none.read("token").isEmpty());
        // A plugin claiming no id, or a bad one, gets nothing.
        QVERIFY(!Secrets::Store(QJsonObject{{"permissions", QJsonObject{{"secrets", true}}}}).allowed());
        QVERIFY(Secrets::Store(manifest("me/one", true)).read("token").isEmpty());

        QCOMPARE(Secrets::names("me.one"), QStringList{"token"});
        QVERIFY(one.remove("token"));
        QVERIFY(one.read("token").isEmpty());
        QCOMPARE(two.read("token"), QString("two-secret-value-654321"));
        QVERIFY(one.remove("token")); // gone already: still fine
        QCOMPARE(Secrets::forget("me.two"), 1);
        QVERIFY(two.read("token").isEmpty());
    }

    void hints()
    {
        QCOMPARE(Secrets::hint(QString()), QString());
        QCOMPARE(Secrets::hint("short"), QString(4, QChar(0x2022)));
        QCOMPARE(Secrets::hint("sk-admin-abcdefgh3fA9"), QString(4, QChar(0x2022)) + "3fA9");
    }

    // The file store cut short (a power cut, a sync tool): nothing written
    // over it - one new secret would replace every other one in it - and
    // nothing removed from it; once it reads again, writing works again.
    void brokenFileNotWrittenOver()
    {
        const QString file = m_dir.filePath("secrets.json");
        QFile::remove(file);
        QVERIFY(Secrets::write("me.keep", "token", "first-secret-value"));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray good = f.readAll();
        f.close();
        const QByteArray cut = good.left(good.size() / 2);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(cut);
        f.close();
        QVERIFY(!Secrets::write("me.other", "token", "second-secret-value"));
        QVERIFY(!Secrets::remove("me.keep", "token"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), cut); // left as it was
        f.close();
        QVERIFY(!QFile::exists(file + ".lock")); // the lock given back
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(good);
        f.close();
        QVERIFY(Secrets::write("me.other", "token", "second-secret-value"));
        QCOMPARE(Secrets::read("me.keep", "token"), QString("first-secret-value"));
        QVERIFY(Secrets::remove("me.other", "token"));
        QVERIFY(Secrets::remove("me.keep", "token"));
    }

    // The QML side: only a plugin's declared secret settings, the value
    // never back, only its hint.
    void qmlStore()
    {
        SecretStore store;
        QCOMPARE(store.where(), QString("a test file"));
        const QVariantList fields = store.fields("ushellnt.aiusage");
        QCOMPARE(fields.size(), 2);
        QCOMPARE(fields.at(0).toMap().value("key").toString(), QString("openaiAdminKey"));
        QCOMPARE(fields.at(1).toMap().value("key").toString(), QString("anthropicAdminKey"));
        QVERIFY(!fields.at(0).toMap().value("set").toBool());

        QSignalSpy changed(&store, &SecretStore::changed);
        QVERIFY(store.set("ushellnt.aiusage", "openaiAdminKey", "  sk-admin-test-key-77778888  "));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(Secrets::read("ushellnt.aiusage", "openaiAdminKey"), QString("sk-admin-test-key-77778888"));
        const QVariantMap field = store.fields("ushellnt.aiusage").at(0).toMap();
        QVERIFY(field.value("set").toBool());
        QCOMPARE(field.value("hint").toString(), QString(4, QChar(0x2022)) + "8888");
        for (const QVariant &v : store.fields("ushellnt.aiusage"))
            for (const QVariant &x : v.toMap())
                QVERIFY(!x.toString().contains("sk-admin-test"));

        // Not a secret setting of it; a plugin that may keep none; unknown.
        QVERIFY(!store.set("ushellnt.aiusage", "somethingElse", "x"));
        QVERIFY(!store.set("ushellnt.widget.clock", "openaiAdminKey", "x"));
        QVERIFY(!store.set("no.such.plugin", "openaiAdminKey", "x"));
        QVERIFY(store.fields("ushellnt.widget.clock").isEmpty());

        // The AI usage widget's settings page offers its provider's keys.
        const QVariantList keepers = store.keepersFor("ushellnt.widget.aiusage");
        QCOMPARE(keepers.size(), 1);
        QCOMPARE(keepers.at(0).toMap().value("id").toString(), QString("ushellnt.aiusage"));
        QVERIFY(store.keepersFor("ushellnt.widget.clock").isEmpty());

        QVERIFY(store.forget("ushellnt.aiusage", "openaiAdminKey"));
        QVERIFY(Secrets::read("ushellnt.aiusage", "openaiAdminKey").isEmpty());
        QCOMPARE(changed.count(), 2);
    }

    // The form: typed into a hidden field, saved, then only the hint.
    void form()
    {
        QQmlEngine *engine = qmlEngine(m_host->surfaces().first()->contentItem());
        QQmlComponent c(engine);
        c.setData("import UShellNT\nSecretsForm { plugin: \"ushellnt.aiusage\" }", QUrl());
        std::unique_ptr<QObject> object(c.create());
        QVERIFY2(object, qPrintable(c.errorString()));
        auto *form = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(form);
        QCOMPARE(form->property("fields").toList().size(), 2);
        QQuickItem *row = find(form, "secret:anthropicAdminKey");
        QVERIFY(row);
        QQuickItem *input = find(row, "input");
        QVERIFY(input);
        QCOMPARE(input->property("echoMode").toInt(), 2); // TextInput.Password
        QVariant ok;
        QVERIFY(QMetaObject::invokeMethod(form, "save", Q_RETURN_ARG(QVariant, ok),
                                          Q_ARG(QVariant, QVariant(QStringLiteral("anthropicAdminKey"))),
                                          Q_ARG(QVariant, QVariant(QStringLiteral("sk-ant-admin-form-5555")))));
        QVERIFY(ok.toBool());
        QTRY_VERIFY(find(row, "hint") && find(row, "hint")->isVisible());
        QCOMPARE(find(row, "hint")->property("text").toString(),
                 QString("Set: %1").arg(QString(4, QChar(0x2022)) + "5555"));
        QVERIFY(!QJsonDocument::fromVariant(form->property("fields")).toJson().contains("sk-ant-admin-form"));
        QVERIFY(QMetaObject::invokeMethod(form, "remove", Q_RETURN_ARG(QVariant, ok),
                                          Q_ARG(QVariant, QVariant(QStringLiteral("anthropicAdminKey")))));
        QVERIFY(ok.toBool());
        QVERIFY(Secrets::read("ushellnt.aiusage", "anthropicAdminKey").isEmpty());
    }

    // An exported layout carries no key: the store's are never in the
    // layout, and an old one in a widget's settings is dropped (Redact).
    void exportCarriesNoKey()
    {
        QVERIFY(Secrets::write("ushellnt.aiusage", "openaiAdminKey", "sk-admin-export-9999aaaa"));
        const QString path = m_dir.filePath("export.json");
        QString error;
        QStringList leftOut;
        QVERIFY2(LayoutIO::exportTo(path, &error, &leftOut), qPrintable(error));
        const QByteArray text = read(path);
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains("sk-admin-export"));
        QVERIFY(!text.contains("sk-legacy"));
        QVERIFY2(leftOut.join('\n').contains("apiKey"), qPrintable(leftOut.join('\n')));
        // The store keeps it all the same.
        QCOMPARE(Secrets::read("ushellnt.aiusage", "openaiAdminKey"), QString("sk-admin-export-9999aaaa"));
        QVERIFY(Secrets::remove("ushellnt.aiusage", "openaiAdminKey"));
    }

    // Off Windows the store's file is the user's alone (the fake's too: the
    // same code writes it).
    void fileIsPrivate()
    {
#ifndef Q_OS_WIN
        QVERIFY(Secrets::write("me.one", "token", "value-for-permissions"));
        const QFile::Permissions p = QFile::permissions(m_dir.filePath("secrets.json"));
        QVERIFY(p & QFile::ReadOwner);
        QVERIFY(!(p & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
        QVERIFY(Secrets::remove("me.one", "token"));
#else
        QSKIP("Windows keeps them in Credential Manager");
#endif
    }
};

QTEST_MAIN(TestSecrets)
#include "tst_secrets.moc"
