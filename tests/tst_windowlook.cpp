// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// One look from the first frame: every panel's first frame is in the
// theme's colours (no white or grey window before its QML draws), in a
// light and in a dark theme; a framed window clears to the theme's
// background and follows a theme change; a window stays cloaked until its
// first frame is out (WindowLook).

#include "host.h"
#include "testtime.h"
#include "notices.h"
#include "osd.h"
#include "panels.h"
#include "serviceregistry.h"
#include "surface.h"
#include "theme.h"
#include "windowlook.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <functional>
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
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

namespace {

QColor token(const char *name)
{
    return QColor::fromString(Theme::instance()->colors().value(QString::fromLatin1(name)).toString());
}

bool near(const QColor &a, const QColor &b, int tolerance = 6)
{
    return qAbs(a.red() - b.red()) <= tolerance && qAbs(a.green() - b.green()) <= tolerance
           && qAbs(a.blue() - b.blue()) <= tolerance;
}

// What a frame is mostly made of: the most common colour among its opaque
// pixels, and the share of near-white / near-black opaque pixels.
struct Frame
{
    QColor dominant;
    double white = 0;
    double black = 0;
    int opaque = 0;
};

Frame look(const QImage &image)
{
    Frame f;
    QHash<QRgb, int> count;
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    int white = 0, black = 0;
    for (int y = 0; y < img.height(); y += 2) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); x += 2) {
            const QRgb p = line[x];
            if (qAlpha(p) < 250)
                continue;
            ++f.opaque;
            ++count[p & 0xffffff];
            if (qRed(p) > 0xe8 && qGreen(p) > 0xe8 && qBlue(p) > 0xe8)
                ++white;
            if (qRed(p) < 0x18 && qGreen(p) < 0x18 && qBlue(p) < 0x18)
                ++black;
        }
    }
    QRgb best = 0;
    int most = -1;
    for (auto it = count.cbegin(); it != count.cend(); ++it)
        if (it.value() > most) {
            most = it.value();
            best = it.key();
        }
    f.dominant = QColor::fromRgb(best);
    if (f.opaque) {
        f.white = double(white) / f.opaque;
        f.black = double(black) / f.opaque;
    }
    return f;
}

// The first frame of every QQuickWindow shown from now on: grabbed as the
// scene stands when that frame has been swapped.
class FirstFrames : public QObject
{
public:
    QHash<QQuickWindow *, QImage> frames;

    FirstFrames() { qApp->installEventFilter(this); }
    ~FirstFrames() override { qApp->removeEventFilter(this); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Show) {
            if (auto *w = qobject_cast<QQuickWindow *>(o); w && !m_hooked.contains(w)) {
                m_hooked.insert(w);
                QPointer<QQuickWindow> guard(w);
                auto *once = new QObject(w);
                connect(w, &QQuickWindow::frameSwapped, once, [this, guard, once] {
                    if (guard && !frames.contains(guard))
                        frames.insert(guard, guard->grabWindow());
                    once->deleteLater();
                }, Qt::QueuedConnection);
            }
        }
        return false;
    }

private:
    QSet<QQuickWindow *> m_hooked;
};

// The clear colour every QQuickWindow has when it is shown (the show event
// comes before the platform window is shown): what its first frame clears to.
class ShownColours : public QObject
{
public:
    QHash<QQuickWindow *, QColor> colours;
    QHash<QQuickWindow *, QString> kinds; // its class, to name it in a failure
    // Every window shown, also one gone since (a menu closed and destroyed
    // when the Control Center opened: VM run 28 counted two popups).
    QStringList ever;

    ShownColours() { qApp->installEventFilter(this); }
    ~ShownColours() override { qApp->removeEventFilter(this); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Show)
            if (auto *w = qobject_cast<QQuickWindow *>(o); w && !colours.contains(w)) {
                colours.insert(w, w->color());
                kinds.insert(w, QString::fromLatin1(w->metaObject()->className()) + " \"" + w->title() + "\"");
                ever.append(kinds.value(w));
                connect(w, &QObject::destroyed, this, [this, w] {
                    colours.remove(w);
                    kinds.remove(w);
                });
            }
        return false;
    }
};

QStringList panelIds()
{
    QStringList ids;
    const QDir plugins(TEST_SOURCE "/plugins");
    for (const QString &d : plugins.entryList({"ushellnt.panel.*"}, QDir::Dirs)) {
        QFile f(plugins.filePath(d + "/plugin.json"));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject j = QJsonDocument::fromJson(f.readAll()).object();
        if (j.value("kind").toString() == "panel")
            ids << j.value("id").toString();
    }
    return ids;
}

} // namespace

class TestWindowLook : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    // A case's own layout folder: removed after the host (which watches it)
    // is gone, not while it still watches (VM run 12: "Access is denied").
    std::unique_ptr<QTemporaryDir> m_layoutDir;

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (!root)
            return nullptr;
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    // The first item named `name` in any bar.
    QQuickItem *inBars(const QString &name)
    {
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *i = find(s->contentItem(), [&](QQuickItem *i) { return i->objectName() == name; }))
                return i;
        return nullptr;
    }
    // The bar item holding the popup `objectName` as a direct child, and that popup.
    QObject *popupIn(const QString &objectName)
    {
        for (Surface *s : m_host->surfaces()) {
            QQuickItem *holder = find(s->contentItem(), [&](QQuickItem *i) {
                return i->findChild<QObject *>(objectName, Qt::FindDirectChildrenOnly) != nullptr;
            });
            if (holder)
                return holder->findChild<QObject *>(objectName, Qt::FindDirectChildrenOnly);
        }
        return nullptr;
    }

    void start(const QString &layout = QStringLiteral(TEST_SOURCE "/tests/panels-layout.json"), bool mock = false)
    {
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        if (mock)
            o.pluginRoots.prepend(TEST_SOURCE "/tests/plugins");
        o.layoutPath = layout;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }

private slots:
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        m_layoutDir.reset();
        Theme::instance()->setDark(false);
    }

    // The clear colour itself: a framed window's is the theme's background,
    // a frameless card's transparent; the window is cloaked until a frame
    // is out, then shown by that frame (not by the timeout).
    void plainWindow()
    {
        for (const bool dark : {false, true}) {
            Theme::instance()->setDark(dark);
            QCOMPARE(Theme::instance()->dark(), dark);
            QQuickWindow framed;
            framed.resize(200, 120);
            WindowLook::prepare(&framed, true);
            QCOMPARE(framed.color(), token("background"));
            QVERIFY(framed.property("ushellntCloaked").toBool());
            FirstFrames first;
            framed.show();
            QTRY_COMPARE_WITH_TIMEOUT(framed.property("ushellntShownBy").toString(), QString("frame"), TestTime::ms(5000));
            QVERIFY(!framed.property("ushellntCloaked").toBool());
            QTRY_VERIFY(first.frames.contains(&framed));
            const Frame f = look(first.frames.value(&framed));
            QVERIFY(f.opaque > 0);
            QVERIFY2(near(f.dominant, token("background")),
                     qPrintable(f.dominant.name() + " is not " + token("background").name()));

            QQuickWindow card;
            card.resize(200, 120);
            WindowLook::prepare(&card, false);
            QCOMPARE(card.color().alpha(), 0);
        }
    }

    // A theme change while the window is open: its clear colour follows.
    void followsTheme()
    {
        Theme::instance()->setDark(false);
        QQuickWindow w;
        WindowLook::prepare(&w, true);
        const QColor light = token("background");
        QCOMPARE(w.color(), light);
        Theme::instance()->setDark(true);
        QVERIFY(token("background") != light);
        QCOMPARE(w.color(), token("background"));
    }

    // Every panel, light and dark: its first frame is the theme's, not a
    // white or black window; framed ones clear to the theme's background.
    void panelsFirstFrame_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void panelsFirstFrame()
    {
        QFETCH(bool, dark);
        start();
        Theme::instance()->setDark(dark);
        QCOMPARE(Theme::instance()->dark(), dark);
        const QStringList ids = panelIds();
        QVERIFY(ids.size() >= 5);
        // Panels that stand on the theme alone must open here; the others
        // (processes, apps) may lack their provider in a test.
        const QStringList must = {"ushellnt.panel.welcome", "ushellnt.panel.presets", "ushellnt.panel.plugins",
                                  "ushellnt.panel.fonts", "ushellnt.panel.palette", "ushellnt.panel.keys",
                                  "ushellnt.panel.settings"};
        QStringList opened;
        QStringList wrong;
        for (const QString &id : ids) {
            FirstFrames first;
            if (!m_host->panels()->open(id)) {
                QVERIFY2(!must.contains(id), qPrintable(id + " did not open"));
                qWarning("%s did not open here; not measured", qPrintable(id));
                continue;
            }
            QQuickView *w = m_host->panels()->window(id);
            QVERIFY(w);
            opened << id;
            const bool framed = w->property("ushellntFramed").toBool();
            QCOMPARE(w->color(), WindowLook::clearColour(framed));
            QTRY_VERIFY2_WITH_TIMEOUT(first.frames.contains(w), qPrintable(id + ": no first frame"), 5000);
            QTRY_COMPARE_WITH_TIMEOUT(w->property("ushellntShownBy").toString(), QString("frame"), TestTime::ms(5000));
            const Frame f = look(first.frames.value(w));
            QVERIFY2(f.opaque > 0, qPrintable(id + ": an empty first frame"));
            const QColor expected = framed ? token("background") : token("card");
            // Mostly the theme's own colour... (every panel measured before
            // the case fails, so one run names them all: VM run 19 cut the
            // name of the one that failed off the line)
            if (!(near(f.dominant, expected) || near(f.dominant, token("background"))
                  || near(f.dominant, token("card"))))
                wrong << id + ": first frame is mostly " + f.dominant.name(QColor::HexArgb) + " ("
                             + (framed ? "framed" : "unframed") + "), the theme's is " + expected.name()
                             + ", background " + token("background").name() + ", card "
                             + token("card").name(QColor::HexArgb);
            // ...and no white window in a dark theme (or black one in a light):
            // only text and small marks may be that bright or dark.
            if (dark && f.white >= 0.15)
                wrong << id + QString(": %1% white").arg(int(f.white * 100));
            if (!dark && f.black >= 0.15)
                wrong << id + QString(": %1% black").arg(int(f.black * 100));
            m_host->panels()->close(id);
            QTRY_VERIFY(!m_host->panels()->isOpen(id));
        }
        for (const QString &w : std::as_const(wrong))
            qWarning("%s", qPrintable(w));
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(QStringLiteral("; "))));
        QVERIFY(opened.size() >= must.size());

        // A kept panel opened again: cloaked again until its new frame.
        QVERIFY(m_host->panels()->open("ushellnt.panel.palette"));
        QQuickView *palette = m_host->panels()->window("ushellnt.panel.palette");
        QVERIFY(palette);
        QTRY_COMPARE_WITH_TIMEOUT(palette->property("ushellntShownBy").toString(), QString("frame"), TestTime::ms(5000));
        QVERIFY(!palette->property("ushellntCloaked").toBool());
    }

    // Every other kind of window the shell shows - the bars, a widget's
    // popover, an app's menu, the Control Center, a toast, the OSD - is
    // shown already clearing to the theme's background or to transparent
    // (never Qt's default white), and the first frame of each the shell
    // draws itself is no white window in a dark theme (no black one in a
    // light).
    void everyWindowInTheme_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void everyWindowInTheme()
    {
        QFETCH(bool, dark);
        Theme::instance()->setDark(dark);
        m_layoutDir = std::make_unique<QTemporaryDir>();
        QFile f(m_layoutDir->filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"settings\": { \"style\": \"taskbar\" } } ],"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.volume\" },"
                "            { \"plugin\": \"ushellnt.widget.control\" },"
                "            { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();

        ShownColours shown;
        FirstFrames first;
        start(f.fileName(), true);
        // The case runs in the mode it names (VM run 26: the dark one ran light).
        QCOMPARE(Theme::instance()->dark(), dark);
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QVERIFY(!m_host->surfaces().isEmpty());
        QStringList expected; // what must have been shown, to name a gap
        for (Surface *s : m_host->surfaces())
            expected << s->title();

        // The OSD (when this system has one by default) and a toast.
        // show() is a private slot: reach it the way the providers' signals do.
        QVERIFY(QMetaObject::invokeMethod(m_host->osd(), "show", Q_ARG(QString, QStringLiteral("volume")),
                                          Q_ARG(double, 0.5), Q_ARG(bool, false), Q_ARG(QString, QString())));
        m_host->notices()->post(QStringLiteral("One look"), QStringLiteral("The first frame in the theme's colours"));
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(shown.kinds.cbegin(), shown.kinds.cend(),
                                             [](const QString &k) { return k.contains("QQuickView"); }), 5000);

        // Two popovers.
        for (const char *name : {"calendarCard", "volumePopup"}) {
            QObject *popup = nullptr;
            QTRY_VERIFY2_WITH_TIMEOUT((popup = popupIn(QString::fromLatin1(name))), name, 10000);
            QMetaObject::invokeMethod(popup, "open");
            QTRY_VERIFY2(popup->property("visible").toBool(), name);
        }
        // An app's menu: a right click on the mock's app.a.
        // Looked up again at each use: the apps widget remakes its buttons
        // when windows/1 answers again, and a kept pointer is a freed item
        // (0xc0000409, VM run r233521).
        const auto appA = [this]() -> QQuickItem * {
            QQuickItem *b = inBars(QStringLiteral("app:app.a"));
            return b && b->width() > 0 ? b : nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(appA(), TestTime::ms(10000));
        QTest::qWait(300); // the dock centres itself
        // The popup windows shown so far (the two popovers, then the menu).
        const auto popupsShown = [&shown] {
            return int(std::count_if(shown.ever.cbegin(), shown.ever.cend(),
                                     [](const QString &k) { return k.contains("Popup"); }));
        };
        const auto kindsShown = [&shown] { return shown.ever.join(", "); };
        // Clicked where the button is now, again while it does not open: a
        // click outside an open popover only closes that popover, and two are
        // open (VM run 28, light: the menu never opened after two clicks).
        for (int tries = 0; tries < 4 && popupsShown() < 3; ++tries) {
            QQuickItem *button = appA();
            if (!button) {
                QTest::qWait(200);
                continue;
            }
            const QPoint at = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
            QTest::mouseClick(button->window(), Qt::RightButton, {}, at);
            (void)QTest::qWaitFor([&] { return popupsShown() >= 3; }, TestTime::ms(3000));
        }
        QVERIFY2(popupsShown() >= 3, qPrintable("the app's menu did not open; shown: " + kindsShown()));
        // The Control Center (the OSD stays away while it is open).
        QVERIFY(m_host->panels()->open(QStringLiteral("ushellnt.panel.control")));
        // Every window shown has drawn its first frame.
        QTest::qWait(1500);

        for (auto it = shown.colours.cbegin(); it != shown.colours.cend(); ++it) {
            QQuickWindow *w = it.key();
            const QColor c = it.value();
            const QString name = shown.kinds.value(w);
            QVERIFY2(c.alpha() == 0 || near(c, token("background")),
                     qPrintable(name + " is shown clearing to " + c.name(QColor::HexArgb) + ", not the theme's "
                                + token("background").name() + " or transparent"));
            // A menu's content is drawn by the Controls style (Windows 11's
            // on Windows, which follows the light/dark the host hands it;
            // Basic here, which the offscreen platform leaves light): only
            // its window's clear colour is the shell's.
            if (name.contains("Popup") || !first.frames.contains(w))
                continue;
            const Frame frame = look(first.frames.value(w));
            if (frame.opaque == 0)
                continue; // a card fading in: nothing drawn yet, nothing white either
            // What the frame was, to tell a window drawn before its content
            // from one in the wrong colours (VM run 12).
            const QImage &img = first.frames.value(w);
            const QString about = QString(" (%1x%2, format %3, %4 opaque samples, mostly %5, shown by \"%6\", window colour %7)")
                                      .arg(img.width()).arg(img.height()).arg(int(img.format())).arg(frame.opaque)
                                      .arg(frame.dominant.name(), w->property("ushellntShownBy").toString(),
                                           w->color().name(QColor::HexArgb));
            if (dark)
                QVERIFY2(frame.white < 0.15, qPrintable(name + QString(": first frame %1% white").arg(int(frame.white * 100)) + about));
            // Black is told from transparent only in a frame with an alpha
            // channel: Qt 6.8's offscreen backing store has none (format
            // RGB32), so a card clearing to transparent that fades in - the
            // OSD's first frame at opacity 0 - comes out black there (VM run
            // 26: "uShellNT OSD", 100% black, format 4, window colour
            // transparent). Such a frame says nothing about black.
            else if (img.hasAlphaChannel() || w->color().alpha() == 255)
                QVERIFY2(frame.black < 0.15, qPrintable(name + QString(": first frame %1% black").arg(int(frame.black * 100)) + about));
        }
        // The bars, the toast, the Control Center and at least the two
        // popovers and the app's menu were among them.
        QVERIFY2(popupsShown() >= 3, qPrintable(QString("%1 popup windows seen: %2").arg(popupsShown()).arg(kindsShown())));
        QStringList titles;
        for (QQuickWindow *w : shown.colours.keys())
            titles << w->title();
        for (const QString &t : std::as_const(expected))
            QVERIFY2(titles.contains(t), qPrintable(t + " was not seen being shown"));
        QVERIFY(shown.colours.contains(m_host->panels()->window(QStringLiteral("ushellnt.panel.control"))));
    }
};

QTEST_MAIN(TestWindowLook)
#include "tst_windowlook.moc"
