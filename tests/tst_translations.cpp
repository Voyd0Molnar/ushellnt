// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell's language (core/host/translations.h): Windows' display
// language unless the layout's "language" says another, the core's and the
// official plugins' words from i18n/ushellnt_<lang>.ts, a plugin's own
// translation from its folder, and all of it again at once when the
// language changes. Windows' display language is Danish here
// (USHELLNT_LANGUAGE=da, set by tests/CMakeLists.txt), which the made-up
// plugin has no translation for.

#include "host.h"
#include "layouteditor.h"
#include "manifest.h"
#include "surface.h"
#include "testtime.h"
#include "translations.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    if (qEnvironmentVariableIsEmpty("USHELLNT_LANGUAGE"))
        qputenv("USHELLNT_LANGUAGE", "da");
    return true;
}();

class TestTranslations : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    static QQuickItem *find(QQuickItem *root, const QString &name)
    {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    // The made-up widget's text on any bar ("" while it is not there).
    QString hello() const
    {
        if (!m_host)
            return QString();
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *item = find(s->contentItem(), QStringLiteral("hello")))
                return item->property("text").toString();
        return QString();
    }
    // A string in QML, as a plugin's file would say it (the context is the
    // file's name).
    static QString inQml(QQmlEngine &engine, const QByteArray &expression)
    {
        QQmlComponent c(&engine);
        c.setData("import QtQml\nQtObject { property string t: " + expression + " }\n", QUrl());
        std::unique_ptr<QObject> o(c.create());
        return o ? o->property("t").toString() : c.errorString();
    }

private slots:
    void cleanupTestCase()
    {
        delete m_host;
        Translations::apply(QStringLiteral("en"));
    }

    // A setting, or Windows' display language, to one of en, pl, de, da, ru.
    void resolvesTheLanguage()
    {
        QCOMPARE(Translations::available(), QStringList({"en", "pl", "de", "da", "ru"}));
        QCOMPARE(Translations::resolve("pl"), QString("pl"));
        QCOMPARE(Translations::resolve("pl-PL"), QString("pl"));
        QCOMPARE(Translations::resolve("RU"), QString("ru"));
        // Not one the shell has, nothing or "system": Windows' display
        // language - the first of the user's preferred UI languages there is.
        QCOMPARE(Translations::resolve("", {"de-AT", "en-US"}), QString("de"));
        QCOMPARE(Translations::resolve("system", {"fr-FR", "ru-RU"}), QString("ru"));
        QCOMPARE(Translations::resolve("xx", {"pl_PL"}), QString("pl"));
        QCOMPARE(Translations::resolve("", {"fr-FR", "es-ES"}), QString("en"));
        // Here, as the tests set it.
        QCOMPARE(Translations::resolve(""), QString("da"));
    }

    // A manifest's {"en": …, "pl": …} in the language in effect.
    void manifestTextsFollow()
    {
        Translations::apply(QStringLiteral("pl"));
        QCOMPARE(Translations::language(), QString("pl"));
        QCOMPARE(Translations::text(QJsonObject{{"en", "Sound"}, {"pl", "Dźwięk"}}), QString("Dźwięk"));
        QCOMPARE(Translations::text(QJsonObject{{"en", "Sound"}}), QString("Sound"));
        QCOMPARE(Translations::text(QJsonObject{{"de", "Ton"}}), QString("Ton")); // the first there is
        QCOMPARE(Translations::text(QJsonValue(QStringLiteral("Plain"))), QString("Plain"));
        Manifest clock;
        QString error;
        QVERIFY2(Manifest::read(TEST_SOURCE "/plugins/ushellnt.widget.clock", &clock, &error), qPrintable(error));
        QCOMPARE(clock.name(), QString("Zegar"));
        Translations::apply(QStringLiteral("en"));
        QCOMPARE(clock.name(), QString("Clock"));
    }

    // The core's and the official plugins' words, from the .qm compiled
    // into the shell; English keeps its plural forms.
    void shellWordsInPolish()
    {
#ifndef USHELLNT_HAVE_TRANSLATIONS
        QSKIP("built without Qt's Linguist tools: English only");
#else
        QVERIFY(QFile::exists(":/i18n/ushellnt_pl.qm"));
        QQmlEngine engine;
        Translations::apply(QStringLiteral("pl"));
        // C++ (Shell's trial texts) and QML (the welcome panel, a widget).
        QCOMPARE(QCoreApplication::translate("Shell", "Bar on every screen"), QString("Pasek na każdym ekranie"));
        QCOMPARE(inQml(engine, "qsTranslate(\"Welcome\", \"Language\")"), QString("Język"));
        QCOMPARE(inQml(engine, "qsTranslate(\"SysMon\", \"RAM\")"), QString("RAM"));
        QCOMPARE(inQml(engine, "qsTranslate(\"WidgetSlot\", \"%n more widget(s)\", \"\", 5)"), QString("5 kolejnych widżetów"));
        QCOMPARE(inQml(engine, "qsTranslate(\"WidgetSlot\", \"%n more widget(s)\", \"\", 2)"), QString("2 kolejne widżety"));
        QCOMPARE(inQml(engine, "qsTranslate(\"weather\", \"Partly cloudy\")"), QString("Częściowe zachmurzenie"));

        Translations::apply(QStringLiteral("en"));
        QCOMPARE(QCoreApplication::translate("Shell", "Bar on every screen"), QString("Bar on every screen"));
        QCOMPARE(inQml(engine, "qsTranslate(\"WidgetSlot\", \"%n more widget(s)\", \"\", 1)"), QString("1 more widget"));
        QCOMPARE(inQml(engine, "qsTranslate(\"WidgetSlot\", \"%n more widget(s)\", \"\", 3)"), QString("3 more widgets"));
#endif
    }

    // A running shell: the layout's "language", a plugin's own .qm from its
    // folder, and a change shown at once (Language.set, one undo step).
    void shellFollowsTheLayout()
    {
        // A widget of someone else's, translated to Polish only.
        const QString folder = m_dir.filePath("plugins/org.example.hello");
        QVERIFY(QDir().mkpath(folder + "/i18n"));
        QFile manifest(folder + "/plugin.json");
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write("{ \"manifest\": 1, \"id\": \"org.example.hello\", \"name\": { \"en\": \"Hello\", \"pl\": \"Powitanie\" }, "
                       "\"description\": \"Made up.\", \"version\": \"1.0.0\", \"api\": \"^0.1\", \"license\": \"MIT\", "
                       "\"authors\": [\"someone\"], \"kind\": \"widget\", \"entry\": { \"qml\": \"W.qml\" } }");
        manifest.close();
        QFile qml(folder + "/W.qml");
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write("import QtQuick\nText { objectName: \"hello\"; text: qsTr(\"Hello\") }\n");
        qml.close();
#ifdef USHELLNT_HAVE_TRANSLATIONS
        QVERIFY(QFile::copy(TEST_PLUGIN_QM, folder + "/i18n/example_pl.qm"));
#endif

        QFile layout(m_dir.filePath("layout.json"));
        QVERIFY(layout.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        layout.write("{ \"language\": \"pl\", \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", "
                     "\"sl" "ots\": { \"end\": [ { \"plugin\": \"org.example.hello\" } ] } } ] }");
        layout.close();
        Host::Options o;
        o.pluginRoots = {m_dir.filePath("plugins"), TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = layout.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QCOMPARE(Translations::language(), QString("pl"));
        QTRY_VERIFY_WITH_TIMEOUT(!hello().isEmpty(), TestTime::ms(20000));
#ifdef USHELLNT_HAVE_TRANSLATIONS
        QCOMPARE(hello(), QString("Cześć"));
#endif

        Translations language;
        QCOMPARE(language.setting(), QString("pl"));
        QCOMPARE(language.set("xx"), QString("unknown"));
        // English: the widget says it again, no restart.
        QCOMPARE(language.set("en"), QString());
        QCOMPARE(LayoutEditor::instance()->json().value("language").toString(), QString("en"));
        QTRY_COMPARE(Translations::language(), QString("en"));
        QTRY_COMPARE(hello(), QString("Hello"));
        // As Windows (Danish here): the key goes; no Danish for the widget.
        QCOMPARE(language.set("system"), QString());
        QVERIFY(!LayoutEditor::instance()->json().contains("language"));
        QCOMPARE(language.setting(), QString());
        QTRY_COMPARE(Translations::language(), QString("da"));
        QTRY_COMPARE(hello(), QString("Hello"));
        // Undo: English again.
        QVERIFY(LayoutEditor::instance()->undo());
        QTRY_COMPARE(Translations::language(), QString("en"));
        // Polish once more, from the command line's side.
        bool ok = false;
        QCOMPARE(m_host->command({"language", "pl"}, &ok), QString("pl"));
        QVERIFY(ok);
        QTRY_COMPARE(Translations::language(), QString("pl"));
#ifdef USHELLNT_HAVE_TRANSLATIONS
        QTRY_COMPARE(hello(), QString("Cześć"));
#endif
        const QString list = m_host->command({"language"}, &ok);
        QVERIFY2(list.contains("* pl - Polski") && list.contains("system (da)"), qPrintable(list));
    }
};

QTEST_MAIN(TestTranslations)
#include "tst_translations.moc"
