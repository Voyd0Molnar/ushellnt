// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// What a new user meets first: the welcome says nothing is missing while
// the services are only starting, the text in the bundled font has its
// ordinary weight on Windows' own screen driver (the offscreen one never
// showed it thin), and the programs carry their icon.

#include "fontfaces.h"
#include "host.h"
#include "panels.h"
#include "serviceregistry.h"
#include "testtime.h"
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QQmlEngineExtensionPlugin>
#include <QQuickView>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTest>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

class TestFirstStart : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    static QQuickItem *find(QQuickItem *in, const QString &name)
    {
        if (in->objectName() == name)
            return in;
        for (QQuickItem *c : in->childItems())
            if (QQuickItem *found = find(c, name))
                return found;
        return nullptr;
    }
    // How much ink a line of text takes: the thin face about half the ordinary one.
    static double ink(const QFont &font)
    {
        QImage image(900, 60, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter p(&image);
        p.setPen(Qt::black);
        p.setFont(font);
        p.drawText(QPoint(10, 40), QStringLiteral("Bars made of widgets, on top of Windows"));
        p.end();
        double sum = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                sum += 255 - qGray(image.pixel(x, y));
        return sum;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", m_dir.filePath("machine").toLocal8Bit());
        qputenv("USHELLNT_POLICY_FILE", m_dir.filePath("policy.json").toLocal8Bit());
    }
    void cleanupTestCase() { delete m_host; }

    void nameWithAllWeights()
    {
        const QStringList windows{"Inter", "Inter Variable", "Inter Variable Text", "Inter Variable Text Thin", "Segoe UI"};
        QCOMPARE(FontFaces::whole("Inter Variable", windows), QString("Inter Variable Text"));
        QCOMPARE(FontFaces::whole("inter variable", windows), QString("Inter Variable Text"));
        QCOMPARE(FontFaces::whole("Inter Variable Text", windows), QString("Inter Variable Text"));
        QCOMPARE(FontFaces::whole("Segoe UI", windows), QString("Segoe UI"));
        QCOMPARE(FontFaces::whole("Inter Variable", {"Inter Variable", "Segoe UI"}), QString("Inter Variable"));
        QCOMPARE(FontFaces::whole("", windows), QString());
    }

    // The themes that ask for the bundled font get its ordinary weight.
    void textIsNotThin()
    {
        QVERIFY(QFontDatabase::addApplicationFont(TEST_SOURCE "/assets/fonts/InterVariable.ttf") >= 0);
        for (const char *theme : {"deckle", "jig"}) {
            QFile f(QString(TEST_SOURCE "/themes/ushellnt.theme.%1/tokens.json").arg(theme));
            QVERIFY(f.open(QIODevice::ReadOnly));
            Theme::instance()->load(QString("ushellnt.theme.%1").arg(theme), QJsonDocument::fromJson(f.readAll()).object());
            const QString ui = Theme::instance()->fonts().value("ui").toString();
            QFont font(ui);
            font.setPixelSize(24);
            QFont ordinary = font; // the weight said on the font's own axis
            ordinary.setVariableAxis("wght", 400);
            QFont thin = font;
            thin.setVariableAxis("wght", 100);
            const double is = ink(font), wanted = ink(ordinary), least = ink(thin);
            qInfo("%s: \"%s\" ink %.0f, ordinary %.0f, thin %.0f", theme, qPrintable(ui), is, wanted, least);
            QVERIFY(wanted > 1.2 * least); // the measure tells them apart
            QVERIFY2(is > 0.93 * wanted && is < 1.07 * wanted, theme);
        }
        Theme::instance()->load(QString(), {});
    }

    // Asked right after the start: a service on its way is "starting", not missing.
    void startingIsNotMissing()
    {
        if (QGuiApplication::platformName() != QLatin1String("offscreen"))
            QSKIP("no windows of the shell on a real screen");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        const QString status = m_host->services()->status().join('\n');
        QVERIFY2(status.contains(": starting"), qPrintable(status)); // it is asked early enough
        bool ok = false;
        const QString missing = m_host->command({"missing"}, &ok);
        QVERIFY(ok);
        QVERIFY2(!missing.contains("not available"), qPrintable(missing));

        // The page follows by itself: what it says is what is so now.
        m_host->command({"welcome", "missing"}, &ok);
        QVERIFY(ok);
        const QString id = "ushellnt.panel.welcome";
        QTRY_VERIFY(m_host->panels()->isOpen(id) && m_host->panels()->window(id)->rootObject());
        QQuickItem *panel = m_host->panels()->window(id)->rootObject();
        QTRY_COMPARE(find(panel, "tabs")->property("currentIndex").toInt(), 2);
        panel->setProperty("missingText", "service apps/1.0 from ushellnt.win.apps: not available");
        QTRY_VERIFY_WITH_TIMEOUT(!panel->property("missingText").toString().contains("apps/1.0 from ushellnt.win.apps: not available"),
                                 TestTime::ms(6000));
        // Never "nothing" under rows that say what is missing.
        if (panel->property("needs").toList().size() > 0)
            QVERIFY2(!panel->property("missingText").toString().startsWith("nothing"),
                     qPrintable(panel->property("missingText").toString()));
    }

#ifdef Q_OS_WIN
    // Title bars, Alt+Tab and Task Manager: Qt takes the icon of this name.
    void programsHaveTheirIcon()
    {
        for (const char *name : {"ushellnt.exe", "ushellnt-guard.exe", "ushellnt-sandbox.exe", "ushellnt.com"}) {
            const QString file = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + '/' + name);
            HMODULE module = LoadLibraryExW(reinterpret_cast<const wchar_t *>(file.utf16()), nullptr,
                                            LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
            QVERIFY2(module, name);
            for (int size : {16, 32, 256}) {
                HANDLE icon = LoadImageW(module, L"IDI_ICON1", IMAGE_ICON, size, size, 0);
                QVERIFY2(icon, qPrintable(QString("%1 at %2").arg(name).arg(size)));
                DestroyIcon(static_cast<HICON>(icon));
            }
            FreeLibrary(module);
        }
    }
#endif
};

QTEST_MAIN(TestFirstStart)
#include "tst_firststart.moc"
