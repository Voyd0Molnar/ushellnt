// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Deployment: what an administrator sets for a machine, on a running shell
// (USHELLNT_POLICY_FILE, USHELLNT_MACHINE_DIR, USHELLNT_CONFIG_DIR stand in
// for the registry, %ProgramData% and the user's folder). A user without a
// layout gets the policy's default layout, else the machine's; their first
// change makes it theirs. The policy's settings win and cannot be changed,
// and are never written to the user's file; the lock cannot be lifted; a
// plugin can be turned off; kiosk mode can come from the policy and then
// not be left with a code. Portable mode: a "portable" file next to the
// program puts the folders beside it. The administrative template
// (packaging/policy) names the same registry values policy.cpp reads.

#include "host.h"
#include "kiosk.h"
#include "layouteditor.h"
#include "panels.h"
#include "shell.h"
#include "shellstate.h"
#include "testtime.h"
#ifdef Q_OS_WIN
#  include "registrykey.h"
#endif

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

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
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    return true;
}();

class TestDeployment : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;

    QString path(const QString &name) const { return m_dir.filePath(name); }
    QString userLayout() const { return path("config/layout.json"); }
    static void write(const QString &file, const QJsonObject &o)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(o).toJson());
    }
    static QJsonObject read(const QString &file)
    {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    // A dock with a clock and this accent.
    static QJsonObject layout(const QString &accent)
    {
        QJsonObject slotsJson{{"end", QJsonArray{QJsonObject{{"plugin", "ushellnt.widget.clock"}}}}};
        return {{"accent", accent},
                {"surfaces", QJsonArray{QJsonObject{{"plugin", "ushellnt.dock"}, {"sl" "ots", slotsJson}}}}};
    }
    void start()
    {
        delete m_host;
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        m_host = new Host(o); // no layout given: the user's, the machine's or the built-in one
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    QString msg(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    // An item of the open Settings window by its object name.
    QQuickItem *inSettings(const QString &name)
    {
        QQuickView *w = m_host->panels()->window("ushellnt.panel.settings");
        const std::function<QQuickItem *(QQuickItem *)> find = [&](QQuickItem *in) -> QQuickItem * {
            if (!in || in->objectName() == name)
                return in;
            for (QQuickItem *c : in->childItems())
                if (QQuickItem *found = find(c))
                    return found;
            return nullptr;
        };
        return w ? find(w->rootObject()) : nullptr;
    }
    // Whether a row of it shows the policy's sentence instead of its own.
    bool saysOrganisation(const QString &row)
    {
        const std::function<bool(QQuickItem *)> says = [&](QQuickItem *in) {
            if (in->isVisible() && in->property("text").toString() == QLatin1String("Set by your organisation"))
                return true;
            for (QQuickItem *c : in->childItems())
                if (says(c))
                    return true;
            return false;
        };
        QQuickItem *item = inSettings(row);
        return item && says(item);
    }
    QJsonObject json() { return LayoutEditor::instance()->json(); }
    // A set as a sorted list: QCOMPARE then shows both sides.
    static QStringList sorted(const QSet<QString> &set)
    {
        QStringList out(set.cbegin(), set.cend());
        out.sort();
        return out;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", path("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", path("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", path("machine").toLocal8Bit());
        qputenv("USHELLNT_POLICY_FILE", path("policy.json").toLocal8Bit());
        write(path("machine/layout.json"), layout("#111111"));
        write(path("dept.json"), layout("#222222"));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    // No layout of the user's: the policy's default, else the machine's;
    // the first change is saved as the user's own, which then wins.
    void whichLayout()
    {
        write(path("policy.json"), {{"defaultLayout", path("dept.json")}});
        start();
        QCOMPARE(json().value("accent").toString(), QString("#222222"));
        QCOMPARE(LayoutEditor::instance()->savePath(), userLayout());
        QVERIFY(!QFile::exists(userLayout()));

        write(path("policy.json"), {});
        start();
        QCOMPARE(json().value("accent").toString(), QString("#111111"));
        QCOMPARE(msg({"policy"}), QString("no administrator's policy"));

        QVERIFY(LayoutEditor::instance()->setValues({{"accent", "#333333"}}));
        QCOMPARE(read(userLayout()).value("accent").toString(), QString("#333333"));
        start();
        QCOMPARE(json().value("accent").toString(), QString("#333333"));
    }

    // The policy's values win, cannot be changed and stay out of the
    // user's file; the lock stays; a plugin is turned off.
    void settingsLockAndPlugins()
    {
        write(path("policy.json"), {{"lockLayout", true},
                                    {"settings", QJsonObject{{"accent", "#ff0000"}, {"glassTint", 0.2}}},
                                    {"disablePlugins", QJsonArray{"ushellnt.panel.getapps"}}});
        start();
        QCOMPARE(json().value("accent").toString(), QString("#ff0000"));
        QCOMPARE(json().value("glassTint").toDouble(), 0.2);
        QVERIFY(json().value("locked").toBool());
        QVERIFY(!LayoutEditor::instance()->setValues({{"accent", "#00ff00"}}));
        QCOMPARE(json().value("accent").toString(), QString("#ff0000"));

        Shell shell;
        QVERIFY(!shell.canEdit());
        bool ok = true;
        QCOMPARE(msg({"layout", "unlock"}, &ok), QString("the layout is locked by the administrator's policy"));
        QVERIFY(!ok);
        QVERIFY(json().value("locked").toBool());
        ok = true;
        QCOMPARE(msg({"edit", "on"}, &ok), QString("the layout is locked by the administrator's policy"));
        QVERIFY(!ok);

        QVERIFY(!m_host->registry().find("ushellnt.panel.getapps"));
        QVERIFY(m_host->registry().find("ushellnt.panel.presets"));
        QVERIFY(!shell.openPanel("ushellnt.panel.getapps"));
        const QString policy = msg({"policy"});
        QVERIFY2(policy.contains("the layout is locked"), qPrintable(policy));
        QVERIFY(policy.contains("settings set: accent, glassTint"));
        QVERIFY(policy.contains("plugins turned off: ushellnt.panel.getapps"));

        // The user's own file: their accent, no lock, none of the policy's.
        const QJsonObject mine = read(userLayout());
        QCOMPARE(mine.value("accent").toString(), QString("#333333"));
        QVERIFY(!mine.contains("locked"));
        QVERIFY(!mine.contains("glassTint"));
    }

    // The Settings window under a policy: what it sets is shown and said,
    // not changed - and the user's again once the policy is gone.
    void settingsWindowFollowsThePolicy()
    {
        const QString theme = "ushellnt.theme.gloss", other = "theme:ushellnt.theme.liquid";
        write(path("policy.json"), {{"settings", QJsonObject{{"accent", "#ff0000"}, {"theme", theme}}}});
        start();
        QCOMPARE(msg({"settings", "look"}), QString("look"));
        QTRY_VERIFY(inSettings("accentRow"));
        QVERIFY(saysOrganisation("accentRow"));
        QVERIFY(!inSettings("accentChoice")->isEnabled());
        QCOMPARE(inSettings("accentChoice")->property("displayText").toString(), QString("#ff0000"));
        QVERIFY(inSettings("themeFixed")->isVisible());
        QVERIFY(!inSettings(other)->isEnabled());
        QVERIFY(inSettings(other)->opacity() < 1);
        QCOMPARE(inSettings("theme:" + theme)->opacity(), 1.0);
        // Only these two are set: the rest stays the user's.
        QVERIFY(inSettings("blurBehind")->isEnabled());
        QCOMPARE(msg({"settings", "bars"}), QString("bars"));
        QTRY_VERIFY(inSettings("lockRow"));
        QVERIFY(!saysOrganisation("lockRow"));
        QVERIFY(inSettings("lockBars")->isEnabled());
        QVERIFY(inSettings("arrangeBars")->isEnabled());
        // The bar of this layout is a dock: its settings are on its page.
        QCOMPARE(msg({"settings", "dock"}), QString("dock"));
        QTRY_VERIFY(inSettings("setting:surface/autoHide"));
        QVERIFY(!inSettings("setting:surface/autoHide")->property("fixed").toBool());

        // Locked, live: every choice about the bars is theirs.
        write(path("policy.json"), {{"lockLayout", true}});
        msg({"policy", "refresh"});
        QTRY_VERIFY(inSettings("setting:surface/autoHide") && inSettings("setting:surface/autoHide")->property("fixed").toBool());
        QCOMPARE(msg({"settings", "bars"}), QString("bars"));
        QTRY_VERIFY(saysOrganisation("lockRow"));
        QVERIFY(!inSettings("lockBars")->isEnabled());
        QVERIFY(inSettings("lockBars")->property("checked").toBool());
        QVERIFY(!inSettings("arrangeBars")->isEnabled());
        QCOMPARE(msg({"settings", "windows"}), QString("windows"));
        QTRY_VERIFY(inSettings("taskbarRow"));
        QVERIFY(saysOrganisation("taskbarRow"));

        // The policy gone: the user's own choices again.
        write(path("policy.json"), {});
        msg({"policy", "refresh"});
        QCOMPARE(msg({"settings", "look"}), QString("look"));
        QTRY_VERIFY(inSettings("accentRow") && !saysOrganisation("accentRow"));
        QVERIFY(inSettings("accentChoice")->isEnabled());
        QVERIFY(!inSettings("themeFixed")->isVisible());
        QVERIFY(inSettings(other)->isEnabled());

        // Locked by the user: the way out is named.
        bool ok = false;
        QCOMPARE(msg({"layout", "lock"}, &ok), QString("locked"));
        QVERIFY(msg({"edit", "on"}, &ok).contains("layout unlock"));
        QVERIFY(!ok);
        msg({"layout", "unlock"}, &ok);
        QVERIFY(ok);
        QCOMPARE(msg({"edit", "on"}, &ok), QString("editing"));
        msg({"edit", "off"});
        m_host->panels()->close("ushellnt.panel.settings");
    }

#ifdef Q_OS_WIN
    // Reading the registry makes no key; each kind of value is read as
    // policy.cpp expects it. A key of the test's own, taken away at the end.
    void registryOnlyRead()
    {
        const QString sub = QStringLiteral("Software\\uShellNT-test-%1").arg(QCoreApplication::applicationPid());
        const QString full = QStringLiteral("HKEY_CURRENT_USER\\") + sub;
        QVERIFY(!RegistryKey(full).exists());
        QVERIFY(!RegistryKey(full).value("LockLayout").isValid());
        QVERIFY2(!RegistryKey(full).exists(), "reading made the key");
        QVERIFY(!RegistryKey("HKEY_NOWHERE\\Software").exists());

        HKEY key = nullptr;
        const auto *name = reinterpret_cast<const wchar_t *>(sub.utf16());
        QCOMPARE(RegCreateKeyExW(HKEY_CURRENT_USER, name, 0, nullptr, REG_OPTION_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr),
                 LSTATUS(ERROR_SUCCESS));
        const auto set = [&](const wchar_t *n, DWORD type, const void *data, DWORD size) {
            return RegSetValueExW(key, n, 0, type, static_cast<const BYTE *>(data), size) == ERROR_SUCCESS;
        };
        const DWORD one = 1;
        const wchar_t text[] = L"C:\\a b.json", open[] = {L'a', L'b'}, list[] = L"one\0two\0"; // and the literal's own zero
        const bool written = set(L"Flag", REG_DWORD, &one, sizeof one) && set(L"Text", REG_SZ, text, sizeof text)
                             && set(L"Open", REG_SZ, open, sizeof open) && set(L"List", REG_MULTI_SZ, list, sizeof list)
                             && set(L"Empty", REG_SZ, nullptr, 0) && set(L"Raw", REG_BINARY, &one, sizeof one);
        RegCloseKey(key);
        QVariantMap got;
        {
            const RegistryKey r(full);
            for (const char *n : {"Flag", "Text", "Open", "List", "Empty", "Raw", "Absent"})
                got.insert(QLatin1String(n), r.value(QLatin1String(n)));
        }
        const LSTATUS gone = RegDeleteKeyW(HKEY_CURRENT_USER, name);
        QVERIFY(written);
        QCOMPARE(gone, LSTATUS(ERROR_SUCCESS));
        QCOMPARE(got.value("Flag"), QVariant(1));
        QCOMPARE(got.value("Text"), QVariant(QString("C:\\a b.json")));
        QCOMPARE(got.value("Open"), QVariant(QString("ab"))); // no closing zero
        QCOMPARE(got.value("List"), QVariant(QStringList{"one", "two"}));
        QCOMPARE(got.value("Empty").toString(), QString());
        QVERIFY(!got.value("Raw").isValid());
        QVERIFY(!got.value("Absent").isValid());
    }
#endif

    // Kiosk mode from the policy: on at the start, not left with a code.
    void kioskByPolicy()
    {
        write(path("policy.json"), {{"settings", QJsonObject{{"kiosk", QJsonObject{{"apps", QJsonArray{"app.k"}},
                                                                                  {"code", Kiosk::hash("1234")}}}}}});
        start();
        QVERIFY(Kiosk::instance()->active());
        QCOMPARE(Kiosk::instance()->apps(), QStringList{"app.k"});
        bool ok = true;
        QCOMPARE(msg({"kiosk", "off", "1234"}, &ok), QString("kiosk mode is set by the administrator's policy"));
        QVERIFY(!ok);
        QVERIFY(Kiosk::instance()->active());
        write(path("policy.json"), {});
        start();
        QVERIFY(!Kiosk::instance()->active());
    }

    // Portable: a "portable" file next to the program.
    void portable()
    {
        const QByteArray config = qgetenv("USHELLNT_CONFIG_DIR"), state = qgetenv("USHELLNT_STATE_DIR");
        qunsetenv("USHELLNT_CONFIG_DIR");
        qunsetenv("USHELLNT_STATE_DIR");
        QDir().mkpath(path("program"));
        QVERIFY(!ShellState::usePortable(path("program")));
        QVERIFY(qEnvironmentVariableIsEmpty("USHELLNT_CONFIG_DIR"));
        write(path("program/portable"), {});
        // Never from the Store package: its folder is read-only.
        qputenv("USHELLNT_PACKAGED", "1");
        QVERIFY(ShellState::packaged());
        QVERIFY(!ShellState::usePortable(path("program")));
        QVERIFY(qEnvironmentVariableIsEmpty("USHELLNT_CONFIG_DIR"));
        qputenv("USHELLNT_PACKAGED", "0");
        QVERIFY(!ShellState::packaged());
        QVERIFY(ShellState::usePortable(path("program")));
        qunsetenv("USHELLNT_PACKAGED");
        QVERIFY(ShellState::portable());
        QCOMPARE(ShellState::portableDir(), path("program/data"));
        QCOMPARE(ShellState::configDir(), path("program/data/config"));
        QCOMPARE(ShellState::dir(), path("program/data/state"));
        qputenv("USHELLNT_CONFIG_DIR", config);
        qputenv("USHELLNT_STATE_DIR", state);
    }

    // The ADMX names every value policy.cpp reads under
    // Software\Policies\uShellNT (HKLM and HKCU) and nothing else; its strings and
    // presentations are in every ADML, which give nothing it does not use.
    void admxMatchesPolicy()
    {
        QFile code(TEST_SOURCE "/core/host/policy.cpp");
        QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString source = QString::fromUtf8(code.readAll());
        // QSettings makes the key it looks into: an empty policy key, left
        // behind by a shell that only asked.
        QVERIFY(!source.contains("QSettings"));
        QSet<QString> read;
        static const QRegularExpression value(QStringLiteral("\\bs\\.value\\(QStringLiteral\\(\"(\\w+)\"\\)\\)"));
        for (auto it = value.globalMatch(source); it.hasNext();)
            read << it.next().captured(1);
        QVERIFY2(read.size() >= 9, "policy.cpp no longer reads s.value(QStringLiteral(\"...\")) - update this test");

        QFile admx(TEST_SOURCE "/packaging/policy/uShellNT.admx");
        QVERIFY(admx.open(QIODevice::ReadOnly));
        QSet<QString> named, strings, presentations, categories, supported;
        QHash<QString, QSet<QString>> elementsOf; // presentation -> element ids
        QString presentation;
        static const QRegularExpression ref(QStringLiteral("\\$\\((string|presentation)\\.(\\w+)\\)"));
        QXmlStreamReader x(&admx);
        while (!x.atEnd()) {
            if (x.readNext() != QXmlStreamReader::StartElement)
                continue;
            const auto a = x.attributes();
            for (const auto &attr : a) {
                const auto m = ref.match(attr.value().toString());
                if (m.hasMatch())
                    (m.captured(1) == QLatin1String("string") ? strings : presentations) << m.captured(2);
            }
            const QStringView n = x.name();
            if (n == QLatin1String("category"))
                categories << a.value("name").toString();
            else if (n == QLatin1String("definition"))
                supported << a.value("name").toString();
            else if (n == QLatin1String("parentCategory"))
                QVERIFY2(categories.contains(a.value("ref").toString()), qPrintable(a.value("ref").toString()));
            else if (n == QLatin1String("supportedOn") && a.hasAttribute("ref"))
                QVERIFY2(supported.contains(a.value("ref").toString()), qPrintable(a.value("ref").toString()));
            if (n == QLatin1String("policy")) {
                QCOMPARE(a.value("class").toString(), QString("Both")); // policy.cpp reads HKLM and HKCU
                QCOMPARE(a.value("key").toString(), QString("Software\\Policies\\uShellNT"));
                presentation = ref.match(a.value("presentation").toString()).captured(2);
                if (a.hasAttribute("valueName"))
                    named << a.value("valueName").toString();
            } else if (a.hasAttribute("valueName")) { // an element: text, multiText, boolean, decimal, enum
                QVERIFY2(!a.hasAttribute("key"), "an element under another key than the policy's");
                named << a.value("valueName").toString();
                QVERIFY2(!presentation.isEmpty(), qPrintable(a.value("id").toString() + " has no presentation"));
                elementsOf[presentation] << a.value("id").toString();
            }
        }
        QVERIFY2(!x.hasError(), qPrintable(x.errorString()));
        QCOMPARE(sorted(named), sorted(read));

        for (const QString &lang : {QStringLiteral("en-US"), QStringLiteral("pl-PL")}) {
            QFile adml(QStringLiteral(TEST_SOURCE "/packaging/policy/%1/uShellNT.adml").arg(lang));
            QVERIFY2(adml.open(QIODevice::ReadOnly), qPrintable(adml.fileName()));
            QSet<QString> ids, shown;
            QHash<QString, QSet<QString>> refs;
            QString current;
            QXmlStreamReader y(&adml);
            while (!y.atEnd()) {
                if (y.readNext() != QXmlStreamReader::StartElement)
                    continue;
                const auto a = y.attributes();
                if (y.name() == QLatin1String("string"))
                    ids << a.value("id").toString();
                else if (y.name() == QLatin1String("presentation"))
                    shown << (current = a.value("id").toString());
                else if (a.hasAttribute("refId"))
                    refs[current] << a.value("refId").toString();
            }
            QVERIFY2(!y.hasError(), qPrintable(lang + ": " + y.errorString()));
            QCOMPARE(sorted(ids), sorted(strings));
            QCOMPARE(sorted(shown), sorted(presentations));
            for (auto it = elementsOf.cbegin(); it != elementsOf.cend(); ++it)
                QCOMPARE(sorted(refs.value(it.key())), sorted(it.value()));
        }
    }
};

QTEST_MAIN(TestDeployment)
#include "tst_deployment.moc"
