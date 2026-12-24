// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell's keyboard shortcuts (core/host/shortcuts.h, docs/shortcuts.md):
// the table's defaults never meet each other nor Windows' own keys, nor a
// key AltGr types with; a key the user chooses is checked the same way,
// kept in the layout, and registered again at once; a key another program
// holds is said once, in one notice for all; the keys sheet (`msg keys`)
// lists every shortcut in effect; the Keyboard shortcuts panel opens.
// Offscreen, with a temporary state folder: no key is ever registered for
// real (GlobalHotkey listens for nothing offscreen; "taken" is the test's
// own say, GlobalHotkey::setTakenForTest).

#include "host.h"
#include "hotkey.h"
#include "manifest.h"
#include "notices.h"
#include "panels.h"
#include "shortcuts.h"
#include "testtime.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest;
// never the real taskbar either.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
    qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
    return true;
}();

class TestShortcuts : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QTemporaryDir m_state;
    QString m_layoutPath;

    QString command(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    QJsonObject savedLayout() const
    {
        QFile f(m_layoutPath);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }
    int takenNotices() const
    {
        int n = 0;
        for (const QVariant &v : m_host->notices()->history())
            n += v.toMap().value(QStringLiteral("title")).toString() == QLatin1String("Some keys are taken");
        return n;
    }
    QString takenBody() const
    {
        for (const QVariant &v : m_host->notices()->history())
            if (v.toMap().value(QStringLiteral("title")).toString() == QLatin1String("Some keys are taken"))
                return v.toMap().value(QStringLiteral("body")).toString();
        return {};
    }

private slots:
    // The table on its own: no host needed.
    void defaultsNeverConflict()
    {
        QVERIFY2(Shortcuts::defaultConflicts().isEmpty(), qPrintable(Shortcuts::defaultConflicts().join(QStringLiteral("; "))));
        QSet<QString> ids;
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            const QString id = QLatin1String(e.id);
            QVERIFY2(!ids.contains(id), qPrintable(QStringLiteral("twice: ") + id));
            ids.insert(id);
            QVERIFY(Shortcuts::find(id) == &e);
        }
        QVERIFY(Shortcuts::find(QStringLiteral("palette")));
        QVERIFY(!Shortcuts::find(QStringLiteral("nothing")));
    }

    void defaultsAreNotWindowsKeys()
    {
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            const QString keys = Shortcuts::normalise(QString::fromUtf8(e.keys));
            if (keys.isEmpty())
                continue; // a range ("Win+1 … Win+0") or a pair ("Tab / Shift+Tab")
            if (!e.replacesWindows)
                QVERIFY2(Shortcuts::reservedBy(keys).isEmpty(), qPrintable(QLatin1String(e.id) + QStringLiteral(": ") + Shortcuts::reservedBy(keys)));
            if (e.scope == Shortcuts::Scope::Global) {
                QVERIFY2(Shortcuts::altGrTypes(keys).isEmpty(), qPrintable(QLatin1String(e.id) + QStringLiteral(" types ") + Shortcuts::altGrTypes(keys)));
                if (e.rebindable)
                    QVERIFY2(Shortcuts::refuse(QLatin1String(e.id), keys, {}).isEmpty(), e.id);
            }
        }
        // The keys the shell had before (still read from older layouts): one the
        // Magnifier owns, one the German "@".
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Ctrl+Alt+Space")).isEmpty());
        QVERIFY(!Shortcuts::altGrTypes(QStringLiteral("Ctrl+Alt+Q")).isEmpty());
        // Win+L, Win+R, Win+X: never ours.
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Win+L")).isEmpty());
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Win+R")).isEmpty());
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Win+X")).isEmpty());
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Ctrl+Shift+Esc")).isEmpty());
        QVERIFY(!Shortcuts::reservedBy(QStringLiteral("Alt+Tab")).isEmpty());
    }

    void keysAreWrittenOneWay()
    {
        QCOMPARE(Shortcuts::normalise(QStringLiteral("shift+alt+ctrl+space")), QStringLiteral("Ctrl+Alt+Shift+Space"));
        QCOMPARE(Shortcuts::normalise(QStringLiteral(" Ctrl + Alt + p ")), QStringLiteral("Ctrl+Alt+P"));
        QCOMPARE(Shortcuts::normalise(QStringLiteral("win+t")), QStringLiteral("Win+T"));
        QCOMPARE(Shortcuts::normalise(QStringLiteral("Ctrl+Alt")), QString());
        QCOMPARE(Shortcuts::normalise(QStringLiteral("Win+1 … Win+0")), QString());
        QCOMPARE(Shortcuts::normalise(QString()), QString());
    }

    void refusalsSayWhy()
    {
        const QHash<QString, QString> none;
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Q"), none), QStringLiteral("altgr"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+O"), none), QStringLiteral("altgr")); // the Polish "Ó"
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Space"), none), QStringLiteral("windows"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Win+K"), none), QStringLiteral("windows"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+K"), none), QStringLiteral("needsCtrlAlt"));
        // Alt+Space is the search's own default and nobody else's.
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Alt+Space"), none), QString());
        QCOMPARE(Shortcuts::refuse(QStringLiteral("controlCenter"), QStringLiteral("Alt+Space"), none), QStringLiteral("windows"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), Shortcuts::spare(QStringLiteral("palette")), none), QString());
        QVERIFY(Shortcuts::spare(QStringLiteral("controlCenter")).isEmpty());
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+Left"), none), QStringLiteral("unsupported"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("nonsense+"), none), QStringLiteral("notAKey"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("kioskExit"), QStringLiteral("Ctrl+Alt+Shift+J"), none), QStringLiteral("fixed"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QString(), none), QString()); // none: allowed
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("F13"), none), QString());
        QString detail;
        const QHash<QString, QString> others{{QStringLiteral("Ctrl+Alt+Shift+H"), QStringLiteral("the keys sheet")}};
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("ctrl+alt+shift+h"), others, &detail), QStringLiteral("taken"));
        QCOMPARE(detail, QStringLiteral("the keys sheet"));
        QCOMPARE(Shortcuts::refuse(QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+J"), others), QString());
    }

    void olderLayoutKeysAreStillRead()
    {
        QJsonObject layout{{QStringLiteral("paletteKey"), QStringLiteral("Ctrl+Alt+Shift+P")}};
        QCOMPARE(Shortcuts::effective(layout, QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+P"));
        layout.insert(QStringLiteral("shortcuts"), QJsonObject{{QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+Y")}});
        QCOMPARE(Shortcuts::effective(layout, QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+Y"));
        layout.insert(QStringLiteral("shortcuts"), QJsonObject{{QStringLiteral("palette"), QString()}});
        QCOMPARE(Shortcuts::effective(layout, QStringLiteral("palette")), QString());
        QCOMPARE(Shortcuts::effective(QJsonObject(), QStringLiteral("controlCenter")), QStringLiteral("Ctrl+Alt+Shift+Q"));
    }

    // The host: a key "another program" holds from the start.
    void startTheHost()
    {
        QVERIFY(m_dir.isValid());
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        GlobalHotkey::setTakenForTest({QStringLiteral("Ctrl+Alt+Shift+Q"), QStringLiteral("Ctrl+Alt+Shift+H")});
        m_layoutPath = m_dir.filePath(QStringLiteral("layout.json"));
        QFile f(m_layoutPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"paletteKey\": \"Ctrl+Alt+Shift+P\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_layoutPath;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(m_host->notices());
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+P")); // the older key
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("controlCenter")), QStringLiteral("Ctrl+Alt+Shift+Q"));
        QCOMPARE(m_host->globalKeyState(QStringLiteral("controlCenter")), QStringLiteral("taken"));
        QCOMPARE(m_host->globalKeyState(QStringLiteral("palette")), QStringLiteral("off")); // offscreen: never registered
    }

    void takenKeysAreSaidOnce()
    {
        QTRY_VERIFY_WITH_TIMEOUT(takenNotices() == 1, TestTime::ms(8000));
        QVERIFY(takenBody().contains(QStringLiteral("Ctrl+Alt+Shift+Q")));
        QVERIFY(takenBody().contains(QStringLiteral("Ctrl+Alt+Shift+H")));
        // Set to another key and back: the same key is not said again.
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("controlCenter"), QStringLiteral("Ctrl+Alt+Shift+J")}), QStringLiteral("Ctrl+Alt+Shift+J"));
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("controlCenter"), QStringLiteral("default")}), QStringLiteral("Ctrl+Alt+Shift+Q"));
        QTest::qWait(TestTime::ms(3000));
        QCOMPARE(takenNotices(), 1);
        QStringList tsv = command({QStringLiteral("shortcuts"), QStringLiteral("tsv")}).split(QLatin1Char('\n'));
        bool found = false;
        for (const QString &line : std::as_const(tsv))
            if (line.startsWith(QStringLiteral("controlCenter\t"))) {
                found = true;
                QCOMPARE(line.section(QLatin1Char('\t'), 7, 7), QStringLiteral("taken"));
            }
        QVERIFY(found);
    }

    void rebindingIsKeptAndTakesEffect()
    {
        bool ok = false;
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("palette"), QStringLiteral("ctrl+alt+shift+y")}, &ok), QStringLiteral("Ctrl+Alt+Shift+Y"));
        QVERIFY(ok);
        // Registered again at once, no restart.
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+Y"));
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("palette")}), QStringLiteral("Ctrl+Alt+Shift+Y"));
        // Kept in the layout, the older key gone.
        QTRY_VERIFY_WITH_TIMEOUT(savedLayout().value(QStringLiteral("shortcuts")).toObject().value(QStringLiteral("palette")).toString()
                                     == QLatin1String("Ctrl+Alt+Shift+Y"),
                                 TestTime::ms(5000));
        QVERIFY(!savedLayout().contains(QStringLiteral("paletteKey")));
        // One undo step.
        command({QStringLiteral("undo")}, &ok);
        QVERIFY(ok);
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+P"));
        command({QStringLiteral("redo")}, &ok);
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+Y"));
        // None: no key at all.
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("keySheet"), QStringLiteral("none")}), QStringLiteral("none"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("keySheet")), QString());
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("keySheet"), QStringLiteral("default")}), QStringLiteral("Ctrl+Alt+Shift+H"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("keySheet")), QStringLiteral("Ctrl+Alt+Shift+H"));
    }

    void refusedKeysLeaveItAsItWas()
    {
        bool ok = true;
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+H")}, &ok).startsWith(QStringLiteral("taken")));
        QVERIFY(!ok);
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Q")}, &ok).startsWith(QStringLiteral("altgr")));
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("palette"), QStringLiteral("Win+S")}, &ok).startsWith(QStringLiteral("windows")));
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("kioskExit"), QStringLiteral("Ctrl+Alt+Shift+J")}, &ok).startsWith(QStringLiteral("fixed")));
        QVERIFY(!command({QStringLiteral("shortcut"), QStringLiteral("nothing"), QStringLiteral("Ctrl+Alt+Shift+J")}, &ok).isEmpty());
        QVERIFY(!ok);
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+Y"));
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("check"), QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+G")}, &ok), QStringLiteral("ok"));
        QVERIFY(ok);
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("check"), QStringLiteral("palette"), QStringLiteral("Ctrl+K")}, &ok).startsWith(QStringLiteral("needsCtrlAlt")));
        QVERIFY(!ok);
    }

    void pausedWhileThePanelWaits()
    {
        QCOMPARE(command({QStringLiteral("shortcuts"), QStringLiteral("pause")}), QStringLiteral("paused"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QString());
        QCOMPARE(m_host->globalKeyState(QStringLiteral("palette")), QStringLiteral("paused"));
        QCOMPARE(command({QStringLiteral("shortcuts"), QStringLiteral("resume")}), QStringLiteral("listening"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("palette")), QStringLiteral("Ctrl+Alt+Shift+Y"));
    }

    void theKeysSheetListsEveryShortcut()
    {
        const QString tsv = command({QStringLiteral("keys"), QStringLiteral("tsv")});
        const bool windows = currentPlatform() == QLatin1String("windows");
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            if (QLatin1String(e.id) == QLatin1String("kioskExit"))
                continue; // only in kiosk mode
            if (e.replacesWindows && !windows)
                continue; // only where the shell replaces Windows' taskbar
            QVERIFY2(tsv.contains(QString::fromUtf8(e.what)), e.id);
        }
        if (windows) {
            QVERIFY(tsv.contains(QStringLiteral("\tCtrl+Alt+Shift+Y\t")));
            QVERIFY(!tsv.contains(QStringLiteral("\tCtrl+Alt+Space\t")));
        } else {
            QVERIFY(tsv.contains(QStringLiteral("ushellnt msg palette")));
        }
        // The plain text has the same, grouped.
        const QString text = command({QStringLiteral("shortcuts")});
        QVERIFY(text.contains(QStringLiteral("In panels")));
        QVERIFY(text.contains(QStringLiteral("In a bar")));
    }

    void thePanelOpens()
    {
        QCOMPARE(command({QStringLiteral("shortcuts"), QStringLiteral("edit")}), QStringLiteral("open"));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->panels()->isOpen(QStringLiteral("ushellnt.panel.keys")), TestTime::ms(5000));
        QQuickView *view = m_host->panels()->window(QStringLiteral("ushellnt.panel.keys"));
        QVERIFY(view);
        QTRY_VERIFY_WITH_TIMEOUT(view->rootObject() && TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:palette")), TestTime::ms(5000));
        QVERIFY(TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:controlCenter")));
        QVERIFY(TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:keySheet")));
        QVERIFY(!TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:kioskExit"))); // not the user's to change
        QObject *palette = TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:palette"));
        QCOMPARE(palette->property("text").toString(), QStringLiteral("Ctrl+Alt+Shift+Y"));
        QObject *taken = TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("taken:controlCenter"));
        QVERIFY(taken);
        QVERIFY(taken->property("visible").toBool() || !view->isVisible());

        // "None" works while the new keys are waited for, too: it was grey
        // just then, and a click on it did nothing.
        QObject *none = TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("none:palette"));
        QVERIFY(none && none->property("enabled").toBool());
        QMetaObject::invokeMethod(palette, "clicked");
        QTRY_COMPARE(view->rootObject()->property("capturing").toString(), QStringLiteral("palette"));
        QVERIFY(none->property("enabled").toBool());
        QMetaObject::invokeMethod(none, "clicked");
        QTRY_COMPARE(view->rootObject()->property("capturing").toString(), QString());
        QTRY_VERIFY(!TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("none:palette"))->property("enabled").toBool());
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("palette"), QStringLiteral("Ctrl+Alt+Shift+Y")}),
                 QStringLiteral("Ctrl+Alt+Shift+Y"));
    }

    // The search's own key is another program's: its spare one works and is
    // what is shown everywhere; keys the user chose are never swapped.
    void theSearchHasASpareKey()
    {
        const auto line = [this] {
            for (const QString &l : command({QStringLiteral("shortcuts"), QStringLiteral("tsv")}).split(QLatin1Char('\n')))
                if (l.startsWith(QStringLiteral("palette\t")))
                    return l.split(QLatin1Char('\t'));
            return QStringList();
        };
        const QString id = QStringLiteral("palette"), def = QStringLiteral("default");
        QCOMPARE(command({QStringLiteral("shortcut"), id, def}), QStringLiteral("Alt+Space"));
        QCOMPARE(m_host->globalKeyNow(id), QStringLiteral("Alt+Space"));
        QCOMPARE(line().size(), 8);

        command({QStringLiteral("shortcut"), id, QStringLiteral("Ctrl+Alt+Shift+Y")});
        GlobalHotkey::setTakenForTest({QStringLiteral("Alt+Space")});
        command({QStringLiteral("shortcut"), id, def});
        QCOMPARE(m_host->globalKeyNow(id), QStringLiteral("Ctrl+Alt+Shift+Space"));
        QVERIFY(m_host->globalKeyState(id) != QStringLiteral("taken"));
        QCOMPARE(line().value(4), QStringLiteral("Ctrl+Alt+Shift+Space"));
        QCOMPARE(line().value(5), QStringLiteral("Alt+Space"));
        QCOMPARE(line().value(8), QStringLiteral("spare"));
        QTRY_VERIFY_WITH_TIMEOUT(takenBody().contains(QStringLiteral("Alt+Space")) && takenBody().contains(QStringLiteral("Ctrl+Alt+Shift+Space")),
                                 TestTime::ms(8000));

        // Chosen by the user and taken: left as it is, and said so.
        GlobalHotkey::setTakenForTest({QStringLiteral("Ctrl+Alt+Shift+Y")});
        command({QStringLiteral("shortcut"), id, QStringLiteral("Ctrl+Alt+Shift+Y")});
        QCOMPARE(m_host->globalKeyNow(id), QStringLiteral("Ctrl+Alt+Shift+Y"));
        QCOMPARE(m_host->globalKeyState(id), QStringLiteral("taken"));
        command({QStringLiteral("shortcut"), id, def}); // free again
        QCOMPARE(m_host->globalKeyNow(id), QStringLiteral("Alt+Space"));
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        GlobalHotkey::setTakenForTest({});
    }
};

QTEST_MAIN(TestShortcuts)
#include "tst_shortcuts.moc"
