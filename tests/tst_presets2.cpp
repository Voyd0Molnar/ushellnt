// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The keys as a preset part (Presets: "shortcuts"): saved with the
// desktop, applied on trial and put back, a key the shell would refuse
// left out and named, the administrator's policy winning. The bars' menu
// of scratchpads is tst_scratchpads' barMenu.

#include "host.h"
#include "layouteditor.h"
#include "presets.h"
#include "shell.h"
#include "shortcuts.h"
#include "surface.h"
#include "testtime.h"
#include "trial.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QTemporaryDir>
#include <QTest>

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

class TestPresets2 : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QJsonObject layout() const { return LayoutEditor::instance()->json(); }
    QJsonObject own() const { return layout().value("shortcuts").toObject(); }
    QString presetsDir() const { return m_dir.filePath("config/ushellnt/presets"); }
    void writePreset(const QString &id, const QJsonObject &parts)
    {
        QDir().mkpath(presetsDir());
        QFile f(QDir(presetsDir()).filePath(id + ".json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{"name", id}, {"parts", parts}}).toJson());
    }
    QJsonObject readPreset(const QString &id) const
    {
        QFile f(QDir(presetsDir()).filePath(id + ".json"));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }
    // Every key back to its default, no part from a preset, nothing on trial.
    void clean()
    {
        if (Trial::instance() && Trial::instance()->active())
            Trial::instance()->keep();
        LayoutEditor::instance()->setForced({});
        LayoutEditor::instance()->setValues(QJsonObject{{"shortcuts", QJsonValue(QJsonValue::Null)},
                                                        {"paletteKey", QJsonValue(QJsonValue::Null)},
                                                        {"controlCenterKey", QJsonValue(QJsonValue::Null)},
                                                        {"presets", QJsonValue(QJsonValue::Null)}});
        QVERIFY(own().isEmpty());
    }

private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit()); // no user presets
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit()); // Windows too
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": "
                "{ \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ], "
                "\"scratchpads\": [ { \"name\": \"notes\", \"title\": \"Notes\", \"key\": \"Ctrl+Alt+Shift+F10\" } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTest::qWait(TestTime::ms(200));
    }
    void cleanupTestCase()
    {
        delete m_host;
    }
    void init()
    {
        clean();
    }

    void isAPart()
    {
        QVERIFY(Presets::parts().contains("shortcuts"));
        QCOMPARE(Presets::partOf("shortcuts"), QString("shortcuts"));
        QCOMPARE(Presets::partOf("paletteKey"), QString("shortcuts"));
        // None of the built-in presets carries keys: "Use all" on one never
        // touches the user's.
        for (const QVariant &v : Presets::list())
            if (v.toMap()["builtIn"].toBool())
                QVERIFY2(!v.toMap()["parts"].toStringList().contains("shortcuts"), qPrintable(v.toMap()["id"].toString()));
    }

    // Saving with the part keeps the user's own keys; by default only when
    // there are any.
    void saveStoresOwnKeys()
    {
        QCOMPARE(msg({"preset", "save", "No keys"}), QString("saved as preset no-keys"));
        QVERIFY(!readPreset("no-keys")["parts"].toObject().contains("shortcuts"));

        bool ok = false;
        msg({"shortcut", "palette", "Ctrl+Alt+Shift+F7"}, &ok);
        QVERIFY(ok);
        // An older top-level key is folded in.
        LayoutEditor::instance()->setValues(QJsonObject{{"controlCenterKey", "Ctrl+Alt+Shift+F6"}});
        QCOMPARE(Presets::ownShortcuts(layout()).size(), 2);

        const QString answer = msg({"preset", "save", "Keys one", "--parts", "bars,look,shortcuts"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        const QJsonObject saved = readPreset("keys-one")["parts"].toObject()["shortcuts"].toObject()["shortcuts"].toObject();
        QCOMPARE(saved["palette"].toString(), QString("Ctrl+Alt+Shift+F7"));
        QCOMPARE(saved["controlCenter"].toString(), QString("Ctrl+Alt+Shift+F6"));
        QCOMPARE(layout()["presets"].toObject()["shortcuts"].toString(), QString("keys-one"));

        // Without parts named: bars, look and (changed) keys.
        QCOMPARE(msg({"preset", "save", "Default parts"}), QString("saved as preset default-parts"));
        QVERIFY(readPreset("default-parts")["parts"].toObject().contains("shortcuts"));

        // The gallery says how many keys a preset sets.
        for (const QVariant &v : Presets::list())
            if (v.toMap()["id"].toString() == "keys-one")
                QCOMPARE(v.toMap()["shortcutCount"].toInt(), 2);
    }

    // Applying the part replaces the user's keys (a key it leaves out goes
    // back to its default, the older top-level keys go).
    void applyReplaces()
    {
        writePreset("keyset", {{"shortcuts", QJsonObject{{"shortcuts", QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}}}}});
        bool ok = false;
        msg({"shortcut", "palette", "Ctrl+Alt+Shift+F7"}, &ok);
        QVERIFY(ok);
        LayoutEditor::instance()->setValues(QJsonObject{{"paletteKey", "Ctrl+Alt+Shift+F5"}});

        const QString answer = msg({"preset", "keyset", "shortcuts"}, &ok);
        QVERIFY2(ok && answer.startsWith("trying"), qPrintable(answer));
        QVERIFY(Trial::instance()->active());
        QCOMPARE(own(), (QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}));
        QVERIFY(!layout().contains("paletteKey"));
        QCOMPARE(Shortcuts::effective(layout(), "keySheet"), QString("Ctrl+Alt+Shift+F8"));
        QCOMPARE(Shortcuts::effective(layout(), "palette"), QString("Alt+Space")); // the default
        QCOMPARE(layout()["presets"].toObject()["shortcuts"].toString(), QString("keyset"));
        QCOMPARE(msg({"preset", "keep"}), QString("keep"));
        QCOMPARE(own(), (QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}));
    }

    // On trial and not kept: the user's own keys come back.
    void trialEndRestores()
    {
        writePreset("keyset", {{"shortcuts", QJsonObject{{"shortcuts", QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}}}}});
        bool ok = false;
        msg({"shortcut", "palette", "Ctrl+Alt+Shift+F7"}, &ok);
        QVERIFY(ok);
        const QJsonObject mine = own();

        QVERIFY(msg({"preset", "keyset", "--parts", "shortcuts"}).startsWith("trying"));
        QCOMPARE(own(), (QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}));
        QCOMPARE(msg({"preset", "back"}), QString("back"));
        QCOMPARE(own(), mine);

        // The countdown running out does the same.
        QVERIFY(msg({"preset", "keyset", "shortcuts"}).startsWith("trying"));
        QVERIFY(Trial::instance()->active());
        Trial::instance()->revert();
        QCOMPARE(own(), mine);
        QCOMPARE(Shortcuts::effective(layout(), "palette"), QString("Ctrl+Alt+Shift+F7"));
    }

    // A key the shell would refuse is left out and named; the rest comes in.
    void refusedKeyLeftOut()
    {
        writePreset("odd-keys", {{"shortcuts", QJsonObject{{"shortcuts", QJsonObject{
                                    {"palette", "Ctrl+Alt+Shift+F7"},
                                    {"keySheet", "Win+X"},                  // Windows'
                                    {"controlCenter", "Ctrl+Alt+Shift+F10"}, // the scratchpad's
                                    {"kioskExit", "Ctrl+Alt+Shift+F9"}}}}}}); // not one the user changes
        QStringList refused;
        const QJsonObject kept = Presets::checkShortcuts(
            readPreset("odd-keys")["parts"].toObject()["shortcuts"].toObject()["shortcuts"].toObject(), layout(), &refused);
        QCOMPARE(kept, (QJsonObject{{"palette", "Ctrl+Alt+Shift+F7"}}));
        QCOMPARE(refused.size(), 3);
        QVERIFY(refused.join('\n').contains("keySheet Win+X: windows"));
        QVERIFY(refused.join('\n').contains("controlCenter Ctrl+Alt+Shift+F10: taken"));
        QVERIFY(refused.join('\n').contains("kioskExit Ctrl+Alt+Shift+F9: fixed"));

        bool ok = false;
        const QString answer = msg({"preset", "odd-keys", "shortcuts"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.contains("key left out: keySheet"), qPrintable(answer));
        QCOMPARE(own(), (QJsonObject{{"palette", "Ctrl+Alt+Shift+F7"}}));
        msg({"preset", "back"});
    }

    // The administrator's policy sets the keys: a preset leaves them alone
    // and says so; its other parts still come in.
    void policyWins()
    {
        writePreset("keyset", {{"shortcuts", QJsonObject{{"shortcuts", QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}}}}});
        writePreset("look-and-keys", {{"look", QJsonObject{{"theme", "ushellnt.theme.gloss"}}},
                                      {"shortcuts", QJsonObject{{"shortcuts", QJsonObject{{"keySheet", "Ctrl+Alt+Shift+F8"}}}}}});
        const QJsonObject fixed{{"palette", "Ctrl+Alt+Shift+F11"}};
        LayoutEditor::instance()->setForced(QJsonObject{{"shortcuts", fixed}});

        bool ok = true;
        QString answer = msg({"preset", "keyset", "shortcuts"}, &ok);
        QVERIFY(!ok);
        QVERIFY2(answer.startsWith("policy:"), qPrintable(answer));
        QVERIFY(!Trial::instance()->active());

        answer = msg({"preset", "look-and-keys"}, &ok);
        QVERIFY2(ok, qPrintable(answer));
        QVERIFY2(answer.contains("administrator's policy"), qPrintable(answer));
        QCOMPARE(layout()["theme"].toString(), QString("ushellnt.theme.gloss"));
        QCOMPARE(own(), fixed);                                          // the administrator's
        QVERIFY(!layout()["presets"].toObject().contains("shortcuts")); // not "from the preset"
        msg({"preset", "back"});
        LayoutEditor::instance()->setForced({});
    }
};

QTEST_MAIN(TestPresets2)
#include "tst_presets2.moc"
