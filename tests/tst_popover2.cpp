// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Popover placement, VM run 18 (Qt 6.8.3 on Windows): a card opened from a
// bar at the bottom of its monitor sits wholly above the bar, one from a
// bar at the top wholly below it, both inside the monitor; a card taller
// than the room is kept to it - its implicit size too, which Qt 6.8 sizes
// a Popup.Window's window from - and scrolls, also when it grows while
// open. Each case for both popup types: Popup.Window (the shell's) and
// Popup.Item (what Qt falls back to where a platform has no popup windows).

#include "host.h"
#include "testtime.h"
#include "theme.h"

#include <memory>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include "surface.h"
#include "testitems.h"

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

class TestPopover2 : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Host *m_host = nullptr;

    static void write(const QString &path, const QByteArray &bytes)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }
    static QQuickItem *named(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        const QList<QQuickItem *> children = root->childItems();
        for (QQuickItem *child : children)
            if (QQuickItem *found = named(child, name))
                return found;
        return nullptr;
    }

    // A 400 x 40 "bar" on the left monitor (1920 x 1080) at `barY`, with an
    // anchor in it and a popover of `rows` 40 px rows of popup type `type`
    // ("Window" or "Item").
    QQuickWindow *scene(int barY, int rows, const char *type)
    {
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        component.setData(QByteArray("import QtQuick\n"
                                     "import QtQuick.Controls\n"
                                     "import UShellNT.Theme\n"
                                     "Window {\n"
                                     "    id: win\n"
                                     "    property int rows: ")
                              + QByteArray::number(rows)
                              + QByteArray("\n"
                                           "    x: 100; y: ")
                              + QByteArray::number(barY)
                              + QByteArray("; width: 400; height: 40\n"
                                           "    flags: Qt.FramelessWindowHint\n"
                                           "    visible: true\n"
                                           "    Rectangle { id: anchor; objectName: \"anchor\"; x: 180; width: 40; height: 40 }\n"
                                           "    Popover {\n"
                                           "        objectName: \"pop\"\n"
                                           "        prewarmAfter: 0\n"
                                           "        popupType: Popup.")
                              + QByteArray(type)
                              + QByteArray("\n"
                                           "        content: Component {\n"
                                           "            Column {\n"
                                           "                Repeater {\n"
                                           "                    model: win.rows\n"
                                           "                    delegate: Rectangle {\n"
                                           "                        required property int index\n"
                                           "                        objectName: \"row\" + index\n"
                                           "                        width: 200\n"
                                           "                        height: 40\n"
                                           "                        color: \"transparent\"\n"
                                           "                    }\n"
                                           "                }\n"
                                           "            }\n"
                                           "        }\n"
                                           "    }\n"
                                           "}\n"),
                          QUrl(QStringLiteral("qrc:/tst_popover2/Scene.qml")));
        QObject *made = component.create();
        if (!made)
            qWarning() << component.errors();
        auto *window = qobject_cast<QQuickWindow *>(made);
        if (!window)
            delete made;
        return window;
    }
    static bool openNear(QObject *pop, QQuickItem *anchor)
    {
        return QMetaObject::invokeMethod(pop, "openNear", Q_ARG(QVariant, QVariant::fromValue<QObject *>(anchor)),
                                         Q_ARG(QVariant, QVariant()));
    }
    static QRect area(QQuickItem *anchor)
    {
        QScreen *s = QGuiApplication::screenAt(anchor->mapToGlobal(QPointF(20, 20)).toPoint());
        return s ? s->availableGeometry() : QRect();
    }
    // The card on the monitor: its background's rectangle in global
    // coordinates (the same for both popup types).
    static QRectF cardRect(QObject *pop)
    {
        auto *card = pop->property("background").value<QQuickItem *>();
        if (!card)
            return {};
        return QRectF(card->mapToGlobal(QPointF(0, 0)), card->size());
    }
    static QString where(QObject *pop, QQuickItem *anchor)
    {
        const QRectF r = cardRect(pop);
        const QPointF a = anchor->mapToGlobal(QPointF(0, 0));
        return QStringLiteral("card %1,%2 %3x%4; anchor at %5,%6; height %7 natural %8")
            .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()).arg(a.x()).arg(a.y())
            .arg(pop->property("height").toDouble()).arg(pop->property("naturalHeight").toDouble());
    }

private slots:
    void initTestCase()
    {
        QCOMPARE(QGuiApplication::screens().size(), 2);
        QVERIFY(m_dir.isValid());
        qputenv("XDG_CONFIG_HOME", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config/ushellnt").toLocal8Bit());
        write(m_dir.filePath("layout.json"),
              "{ \"theme\": \"ushellnt.theme.liquid\", \"surfaces\": ["
              " { \"plugin\": \"ushellnt.dock\", \"edge\": \"bottom\", \"screens\": { \"name\": \"right\" } } ] }");
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = m_dir.filePath("layout.json");
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QVERIFY(!m_host->surfaces().isEmpty());
    }
    void cleanupTestCase() { delete m_host; }

    // A widget at the very end of a full-width bottom bar is nearer the
    // screen's side than its bottom: the card still opens above it, the
    // bar's own edge (its root's), inside the screen - it opened beside
    // the clock, out past the dock, in the Store build (2026-12-19).
    void opensFromTheBarsOwnEdge()
    {
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        component.setData("import QtQuick\n"
                          "import QtQuick.Controls\n"
                          "import UShellNT.Theme\n"
                          "Window {\n"
                          "    x: 0; y: 1040; width: 1920; height: 40\n"
                          "    flags: Qt.FramelessWindowHint\n"
                          "    visible: true\n"
                          "    Item {\n"
                          "        property string edge: \"bottom\"\n"
                          "        anchors.fill: parent\n"
                          "        Rectangle { objectName: \"anchor\"; x: 1900; width: 20; height: 40 }\n"
                          "        Popover {\n"
                          "            objectName: \"pop\"\n"
                          "            prewarmAfter: 0\n"
                          "            popupType: Popup.Window\n"
                          "            content: Component { Rectangle { implicitWidth: 280; implicitHeight: 300; color: \"transparent\" } }\n"
                          "        }\n"
                          "    }\n"
                          "}\n",
                          QUrl(QStringLiteral("qrc:/tst_popover2/Corner.qml")));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(window, qPrintable(component.errorString()));
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window.get(), QStringLiteral("pop"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor));
        QTRY_VERIFY(pop->property("opened").toBool());
        QCOMPARE(pop->property("edge").toString(), QString("bottom"));
        const QRect screen = window->screen()->geometry();
        QTRY_VERIFY2(cardRect(pop).bottom() <= 1040 + 0.5 && cardRect(pop).right() <= screen.right() + 1.5,
                     qPrintable(where(pop, anchor)));
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }
    // With a card open, one click on another button of the bar closes the
    // card and presses that button. Windows gives the click to the card's
    // window (a popup has the mouse captured), so in 0.1.0.4 it only closed
    // the calendar and the Control Center needed a second one. Sent here both
    // ways: to the bar, whose release Qt then gives to the card (what Windows
    // does), and to the card's window at a place outside it.
    void clickPastTheCard_data()
    {
        QTest::addColumn<QString>("on");         // the button clicked
        QTest::addColumn<bool>("openerCloses");
        QTest::addColumn<bool>("captured");      // to the card's window, or to the bar
        QTest::addColumn<int>("opener");         // clicks each button heard
        QTest::addColumn<int>("other");
        QTest::newRow("another button") << "other" << true << true << 0 << 1;
        QTest::newRow("its own button only closes it") << "opener" << true << true << 0 << 0;
        QTest::newRow("its own button, a card that came with the pointer") << "opener" << false << true << 1 << 0;
        QTest::newRow("another button, sent to the bar: once") << "other" << true << false << 0 << 1;
        QTest::newRow("its own button, sent to the bar") << "opener" << true << false << 0 << 0;
    }
    void clickPastTheCard()
    {
        QFETCH(QString, on);
        QFETCH(bool, openerCloses);
        QFETCH(bool, captured);
        QFETCH(int, opener);
        QFETCH(int, other);
        QQmlEngine *engine = m_host->surfaces().first()->engine();
        QQmlComponent component(engine);
        component.setData(QByteArray("import QtQuick\n"
                                     "import QtQuick.Controls\n"
                                     "import UShellNT.Theme\n"
                                     "Window {\n"
                                     "    id: win\n"
                                     "    property int openerTaps: 0\n"
                                     "    property int otherTaps: 0\n"
                                     "    x: 100; y: 0; width: 800; height: 40\n"
                                     "    flags: Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus\n"
                                     "    visible: true\n"
                                     "    Rectangle { objectName: \"opener\"; x: 180; width: 40; height: 40; TapHandler { onTapped: win.openerTaps++ } }\n"
                                     "    Rectangle { objectName: \"other\"; x: 700; width: 40; height: 40; TapHandler { onTapped: win.otherTaps++ } }\n"
                                     "    Popover {\n"
                                     "        objectName: \"pop\"\n"
                                     "        prewarmAfter: 0\n"
                                     "        popupType: Popup.Window\n"
                                     "        openerCloses: ")
                              + (openerCloses ? "true" : "false")
                              + QByteArray("\n"
                                           "        content: Component { Rectangle { implicitWidth: 200; implicitHeight: 200; color: \"transparent\" } }\n"
                                           "    }\n"
                                           "}\n"),
                          QUrl(QStringLiteral("qrc:/tst_popover2/Past.qml")));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(window, qPrintable(component.errorString()));
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window.get(), QStringLiteral("pop"));
        QQuickItem *opens = named(window->contentItem(), QStringLiteral("opener"));
        QQuickItem *clicked = named(window->contentItem(), on);
        QVERIFY(pop && opens && clicked);

        // Twice: the second opening passes its click on as the first did.
        for (int turn = 1; turn <= 2; ++turn) {
            QVERIFY(openNear(pop, opens));
            QTRY_VERIFY(pop->property("opened").toBool());
            auto *card = pop->property("background").value<QQuickItem *>();
            QVERIFY(card && card->window() && card->window() != window.get());
            QWindow *to = captured ? static_cast<QWindow *>(card->window()) : window.get();
            const QPoint at = to->mapFromGlobal(clicked->mapToGlobal(QPointF(20, 20))).toPoint();
            QTest::mousePress(to, Qt::LeftButton, {}, at);
            QTest::mouseRelease(to, Qt::LeftButton, {}, at);
            QTRY_VERIFY(!pop->property("visible").toBool());
            QTRY_COMPARE(window->property("openerTaps").toInt(), opener * turn);
            QTRY_COMPARE(window->property("otherTaps").toInt(), other * turn);
            QTest::qWait(50); // and no second one after it
            QCOMPARE(window->property("openerTaps").toInt(), opener * turn);
            QCOMPARE(window->property("otherTaps").toInt(), other * turn);
        }
    }
    void opensAwayFromTheBar_data()
    {
        QTest::addColumn<QByteArray>("type");
        QTest::addColumn<int>("barY");
        QTest::addColumn<bool>("above");
        QTest::newRow("window, bottom bar") << QByteArray("Window") << 1040 << true;
        QTest::newRow("window, top bar") << QByteArray("Window") << 0 << false;
        QTest::newRow("item, bottom bar") << QByteArray("Item") << 1040 << true;
        QTest::newRow("item, top bar") << QByteArray("Item") << 0 << false;
    }
    // Five rows: fits on either side; wholly on the far side of the bar
    // from the monitor's edge, inside the monitor.
    void opensAwayFromTheBar()
    {
        QFETCH(QByteArray, type);
        QFETCH(int, barY);
        QFETCH(bool, above);
        std::unique_ptr<QQuickWindow> window(scene(barY, 5, type.constData()));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("pop"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor));
        QTRY_VERIFY(pop->property("opened").toBool());
        QCOMPARE(pop->property("edge").toString(), above ? QString("bottom") : QString("top"));
        QVERIFY(!pop->property("scrolls").toBool());
        const QRect free = area(anchor);
        const double anchorTop = anchor->mapToGlobal(QPointF(0, 0)).y();
        QTRY_VERIFY2(above ? cardRect(pop).bottom() <= anchorTop + 0.5
                           : cardRect(pop).top() >= anchorTop + anchor->height() - 0.5,
                     qPrintable(where(pop, anchor)));
        const QRectF card = cardRect(pop);
        QVERIFY2(card.top() >= free.top() - 0.5 && card.bottom() <= free.top() + free.height() + 0.5,
                 qPrintable(where(pop, anchor)));
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void tallIsKeptToTheRoom_data()
    {
        QTest::addColumn<QByteArray>("type");
        QTest::newRow("window") << QByteArray("Window");
        QTest::newRow("item") << QByteArray("Item");
    }
    // 60 rows (2400 px) from a bar at the bottom: implicit size and size
    // kept to the room above the bar, the card scrolls; grown while open
    // (rows added), still kept to it.
    void tallIsKeptToTheRoom()
    {
        QFETCH(QByteArray, type);
        std::unique_ptr<QQuickWindow> window(scene(1040, 10, type.constData()));
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        QObject *pop = TestItems::findChild<QObject *>(window, QStringLiteral("pop"));
        QQuickItem *anchor = named(window->contentItem(), QStringLiteral("anchor"));
        QVERIFY(pop && anchor);
        QVERIFY(openNear(pop, anchor));
        QTRY_VERIFY(pop->property("opened").toBool());
        const QRect free = area(anchor);
        const double room = anchor->mapToGlobal(QPointF(0, 0)).y() - 6 - (free.top() + 8);
        QVERIFY(!pop->property("scrolls").toBool()); // 400 px: fits

        window->setProperty("rows", 60); // grows while open
        QTRY_VERIFY(pop->property("naturalHeight").toDouble() > room);
        QTRY_VERIFY2(pop->property("height").toDouble() <= room + 0.5, qPrintable(where(pop, anchor)));
        QVERIFY2(pop->property("implicitHeight").toDouble() <= room + 0.5, qPrintable(where(pop, anchor)));
        QTRY_VERIFY(pop->property("scrolls").toBool());
        QTRY_VERIFY2(cardRect(pop).bottom() <= anchor->mapToGlobal(QPointF(0, 0)).y() + 0.5, qPrintable(where(pop, anchor)));
        QVERIFY2(cardRect(pop).top() >= free.top() - 0.5, qPrintable(where(pop, anchor)));

        // Shrunk again: no longer scrolls, the whole card shown.
        window->setProperty("rows", 5);
        QTRY_VERIFY(!pop->property("scrolls").toBool());
        QTRY_COMPARE(pop->property("height").toDouble(), pop->property("naturalHeight").toDouble());
        QMetaObject::invokeMethod(pop, "close");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }
};

QTEST_MAIN(TestPopover2)
#include "tst_popover2.moc"
