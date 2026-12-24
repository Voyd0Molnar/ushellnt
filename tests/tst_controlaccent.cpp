// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The controls' accent is the theme's, in the style the shell ships with
// (FluentWinUI3, which keeps a palette of its own): in a window that is
// open and in one made later, after a colour scheme, back to the theme's
// own colours, and after an accent of the user's - all without a change
// between light and dark, which is all that style watches.

#include "host.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"

#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "FluentWinUI3");
    return true;
}();

class TestControlAccent : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<Host> m_host;

    static QString accent()
    {
        QColor c = QColor::fromString(Theme::instance()->colors().value(QStringLiteral("accent")).toString());
        c.setAlpha(255);
        return c.name();
    }
    // A window as the panels make them, with the button that shows the accent.
    std::unique_ptr<QObject> window()
    {
        QQmlComponent c(m_host->surfaces().constFirst()->engine());
        c.setData("import QtQuick\nimport QtQuick.Controls\n"
                  "Window { width: 200; height: 100; visible: true\n"
                  "  property color shown: button.palette.accent\n"
                  "  Button { id: button; anchors.centerIn: parent; text: \"Done\"; highlighted: true } }",
                  QUrl(QStringLiteral("qrc:/controlaccent.qml")));
        std::unique_ptr<QObject> w(c.create());
        if (!w)
            qWarning().noquote() << c.errorString();
        return w;
    }
    static QString shown(const std::unique_ptr<QObject> &w) { return w->property("shown").value<QColor>().name(); }

private slots:
    void initTestCase()
    {
        const QString layout = m_dir.filePath(QStringLiteral("layout.json"));
        QVERIFY(QFile::copy(QStringLiteral(TEST_SOURCE "/tests/panels-layout.json"), layout));
        QVERIFY(QFile::setPermissions(layout, QFile::ReadOwner | QFile::WriteOwner));
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = layout;
        m_host = std::make_unique<Host>(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(!m_host->surfaces().isEmpty());
    }
    void cleanupTestCase() { m_host.reset(); }

    void followsTheTheme()
    {
        const bool dark = Theme::instance()->dark();
        const QString own = accent();
        const auto open = window();
        QVERIFY(open);
        QCOMPARE(shown(open), own);

        bool ok = false;
        m_host->command({QStringLiteral("colors"), QStringLiteral("nord")}, &ok);
        QVERIFY(ok);
        QTRY_VERIFY_WITH_TIMEOUT(accent() != own, TestTime::ms(5000));
        const QString nord = accent();
        QTRY_COMPARE_WITH_TIMEOUT(shown(open), nord, TestTime::ms(5000));
        const auto inNord = window();
        QVERIFY(inNord);
        QCOMPARE(shown(inNord), nord);

        // Back to the theme's own colours.
        m_host->command({QStringLiteral("colors"), QStringLiteral("theme")}, &ok);
        QVERIFY(ok);
        QTRY_COMPARE_WITH_TIMEOUT(accent(), own, TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(shown(open), own, TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(shown(inNord), own, TestTime::ms(5000));
        const auto after = window();
        QVERIFY(after);
        QCOMPARE(shown(after), own);

        // An accent of the user's.
        Theme::instance()->setAccent(QColor(0xc0, 0x40, 0x20), false);
        QCOMPARE(accent(), QStringLiteral("#c04020"));
        QTRY_COMPARE_WITH_TIMEOUT(shown(open), accent(), TestTime::ms(5000));
        const auto withAccent = window();
        QVERIFY(withAccent);
        QCOMPARE(shown(withAccent), accent());
        QCOMPARE(Theme::instance()->dark(), dark); // never the style's own refresh
    }
};

QTEST_MAIN(TestControlAccent)
#include "tst_controlaccent.moc"
