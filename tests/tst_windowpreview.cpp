// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// WindowPreview (core/host/windowpreview.h) with a painter of the test's
// own in place of Windows' desktop composition: which picture is asked for,
// where it is put (proportions, clip, scale, opacity) and that it is given
// back when the item hides, its window closes, or the other window goes.

#include "windowpreview.h"

#include "testtime.h"

#include <QGuiApplication>
#include <QHash>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

// Never on the user's desktop, also when run by hand rather than by ctest.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    return true;
}();

class FakePainter : public WindowPreview::Painter
{
public:
    struct Picture {
        quint64 windowId = 0;
        QRect source, target;
        qreal opacity = -1;
        bool visible = false;
        int updates = 0;
    };
    QHash<quintptr, Picture> pictures;
    QHash<quint64, QSize> windows; // those there are
    int attached = 0;

    quintptr attach(QQuickWindow *, quint64 windowId) override
    {
        if (!windows.contains(windowId))
            return 0;
        pictures.insert(quintptr(++attached), Picture{windowId});
        return quintptr(attached);
    }
    void detach(quintptr picture) override { pictures.remove(picture); }
    QSize sourceSize(quintptr picture) override { return windows.value(pictures.value(picture).windowId); }
    bool update(quintptr picture, const QRect &source, const QRect &target, qreal opacity, bool visible) override
    {
        Picture &p = pictures[picture];
        p.source = source;
        p.target = target;
        p.opacity = opacity;
        p.visible = visible;
        ++p.updates;
        return true;
    }
    Picture only() const { return pictures.size() == 1 ? *pictures.cbegin() : Picture{}; }
};

class TestWindowPreview : public QObject
{
    Q_OBJECT

    FakePainter m_painter;

private slots:
    void init()
    {
        m_painter = FakePainter();
        m_painter.windows = {{7, QSize(1640, 1020)}, {8, QSize(300, 900)}, {9, QSize(80, 40)}};
        WindowPreview::setPainter(&m_painter);
    }
    void cleanup() { WindowPreview::setPainter(nullptr); }

    void fitted_data()
    {
        QTest::addColumn<QSizeF>("source");
        QTest::addColumn<QRectF>("place");
        QTest::newRow("same shape") << QSizeF(1640, 1020) << QRectF(10, 20, 164, 102);
        QTest::newRow("wide") << QSizeF(1640, 510) << QRectF(10, 45.5, 164, 51);
        QTest::newRow("tall") << QSizeF(510, 1020) << QRectF(66.5, 20, 51, 102);
        QTest::newRow("smaller is not enlarged") << QSizeF(64, 32) << QRectF(60, 55, 64, 32);
        QTest::newRow("nothing") << QSizeF(0, 30) << QRectF();
    }
    void fitted()
    {
        QFETCH(QSizeF, source);
        QFETCH(QRectF, place);
        QCOMPARE(WindowPreview::fitted(source, QRectF(10, 20, 164, 102)), place);
    }

    void followsTheItem()
    {
        QQuickWindow window;
        window.resize(400, 300);
        auto *card = new QQuickItem(window.contentItem());
        card->setSize(QSizeF(200, 150));
        auto *preview = new WindowPreview(card);
        preview->setPosition(QPointF(10, 20));
        preview->setSize(QSizeF(164, 102));
        QSignalSpy showing(preview, &WindowPreview::showingChanged);
        preview->setWindowId(7);
        QCOMPARE(m_painter.attached, 0); // no window on the screen yet
        window.show();
        QTRY_VERIFY(preview->showing());
        const qreal dpr = window.effectiveDevicePixelRatio();
        const auto px = [dpr](const QRectF &r) { return QRectF(r.topLeft() * dpr, r.size() * dpr).toRect(); };
        QCOMPARE(m_painter.only().windowId, quint64(7));
        QCOMPARE(m_painter.only().target, px(QRectF(10, 20, 164, 102)));
        QCOMPARE(m_painter.only().source, QRect(0, 0, 1640, 1020));
        QCOMPARE(m_painter.only().opacity, 1.0);

        // Whatever is above it moves, fades or grows: the picture with it.
        card->setPosition(QPointF(50, 60));
        QTRY_COMPARE(m_painter.only().target, px(QRectF(60, 80, 164, 102)));
        card->setOpacity(0.5);
        QTRY_COMPARE(m_painter.only().opacity, 0.5);
        card->setTransformOrigin(QQuickItem::TopLeft);
        card->setScale(0.5);
        QTRY_COMPARE(m_painter.only().target, px(QRectF(55, 70, 82, 51)));
        card->setScale(1);
        card->setOpacity(1);
        card->setPosition(QPointF(0, 0));

        // Cut where what it is in is cut: half of it, from the same half.
        card->setClip(true);
        card->setSize(QSizeF(10 + 82, 150));
        QTRY_COMPARE(m_painter.only().target, px(QRectF(10, 20, 82, 102)));
        QCOMPARE(m_painter.only().source, QRect(0, 0, 820, 1020));
        card->setClip(false);

        // Another window: its picture alone, in its own proportions.
        preview->setWindowId(8);
        QTRY_COMPARE(m_painter.only().windowId, quint64(8));
        QTRY_COMPARE(m_painter.only().target.height(), qRound(102 * dpr));
        QCOMPARE(m_painter.only().target.width(), qRound(34 * dpr));
        QCOMPARE(m_painter.pictures.size(), 1);
        QVERIFY(showing.size() >= 3); // on, off with the id, on
    }

    void givenBack()
    {
        QQuickWindow window;
        window.resize(400, 300);
        auto *preview = new WindowPreview(window.contentItem());
        preview->setSize(QSizeF(164, 102));
        preview->setWindowId(7);
        window.show();
        QTRY_VERIFY(preview->showing());

        // Hidden: not drawn.
        preview->setVisible(false);
        QTRY_VERIFY(!m_painter.only().visible);
        QVERIFY(!preview->showing());
        preview->setVisible(true);
        QTRY_VERIFY(preview->showing());

        // Our window closed: given back, and there again with it.
        window.hide();
        QTRY_VERIFY(m_painter.pictures.isEmpty());
        QVERIFY(!preview->showing());
        window.show();
        QTRY_VERIFY(preview->showing());

        // It resized with nothing moving here: seen within a moment.
        m_painter.windows[7] = QSize(1640, 510);
        const qreal dpr = window.effectiveDevicePixelRatio();
        QTRY_COMPARE_WITH_TIMEOUT(m_painter.only().target.height(), qRound(51 * dpr), TestTime::ms(3000));

        // It went.
        m_painter.windows.remove(7);
        QTRY_VERIFY_WITH_TIMEOUT(!preview->showing(), TestTime::ms(3000));
        QVERIFY(m_painter.pictures.isEmpty());

        // The item goes with its picture.
        preview->setWindowId(9);
        QTRY_VERIFY(preview->showing());
        delete preview;
        QVERIFY(m_painter.pictures.isEmpty());
    }

    // Asked for once, not on every frame, where there is none.
    void noPicture()
    {
        QQuickWindow window;
        window.resize(400, 300);
        auto *preview = new WindowPreview(window.contentItem());
        preview->setSize(QSizeF(164, 102));
        preview->setWindowId(1234);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(100);
        QVERIFY(!preview->showing());
        QCOMPARE(m_painter.attached, 0);
        preview->setWindowId(9);
        QTRY_VERIFY(preview->showing());
        QCOMPARE(m_painter.only().target.size(), QSize(80, 40)); // not enlarged
    }

    // Windows' own painter off the "windows" platform: nothing, no crash.
    void platformsOwn()
    {
        WindowPreview::setPainter(nullptr);
        QQuickWindow window;
        window.resize(100, 100);
        auto *preview = new WindowPreview(window.contentItem());
        preview->setSize(QSizeF(50, 50));
        preview->setWindowId(quint64(window.winId()));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(50);
        QVERIFY(!preview->showing());
    }
};

QTEST_MAIN(TestWindowPreview)
#include "tst_windowpreview.moc"
