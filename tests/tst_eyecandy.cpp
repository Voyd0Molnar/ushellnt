// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The shell's motion and its blur, and that both give way when asked:
//
// - Theme.motion: every duration (fast, normal, slow, exit) is 0 when
//   Windows' animation effects are off, for every built-in theme; on, a
//   card goes quicker than it came.
// - Windows' own blur behind the popovers (Theme::systemBackdropFor): only
//   on Windows 11 22H2 and later, never with the layout's "backdrop":
//   "drawn", transparency effects off, high contrast or the energy saver.
//   The decision alone is tested here, not DWM.
// - colors.cardBlurred, the card over that blur: lighter, never so light
//   that the text drops below 4.5:1 over black or white.
// - Theme::blurBehind asks the window code (the applier) with the theme's
//   decision; without one nothing is ever blurred.
// - Nacre, the new theme: its text holds 4.5:1 on the glass over anything,
//   clear to tinted, light and dark.
// - In a dock (offscreen, the mock provider): magnify grows the icon under
//   the pointer by the dock's amount (1.3 by default) and its neighbours
//   less; off, nothing grows. An app started from its button hops until
//   its window is there. A popover grows out of its bar's edge and is
//   whole once open.

#include "host.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"
#include "theme.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
#include "testitems.h"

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

const char *const kThemes[] = {"ushellnt.theme.liquid", "ushellnt.theme.gloss", "ushellnt.theme.deckle",
                               "ushellnt.theme.jig", "ushellnt.theme.tallow", "ushellnt.theme.nacre"};

QJsonObject themeTokens(const QString &id)
{
    QFile f(QStringLiteral(TEST_SOURCE "/themes/%1/tokens.json").arg(id));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

// `top` drawn over an opaque `below` (source-over).
QColor over(const QColor &top, const QColor &below)
{
    const double a = top.alphaF();
    return QColor::fromRgbF(top.redF() * a + below.redF() * (1 - a), top.greenF() * a + below.greenF() * (1 - a),
                            top.blueF() * a + below.blueF() * (1 - a));
}

QColor token(const char *name)
{
    return QColor::fromString(Theme::instance()->colors().value(QString::fromLatin1(name)).toString());
}

} // namespace

class TestEyeCandy : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    Theme::SystemPrefs m_prefs;

    // A dock with the apps widget and a clock, on the mock provider, in
    // the Gloss theme.
    void start(const char *dockSettings, const char *afterApps = "")
    {
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        // Gloss: icons of 40 px in a 56 px shelf, room for 1.3 times.
        f.write(QByteArray("{ \"theme\": \"ushellnt.theme.gloss\", \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", "
                           "\"settings\": ") + dockSettings
                + ", \"sl" "ots\": { \"center\": [ { \"plugin\": \"ushellnt.widget.apps\", \"settings\": "
                  "{ \"screens\": \"all\" } }" + afterApps + " ], \"end\": [ { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
    }
    Surface *left() const
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen() && s->screen()->name() == "left")
                return s;
        return nullptr;
    }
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
    QQuickItem *named(const QString &name, QQuickItem *under = nullptr) const
    {
        QQuickItem *root = under;
        if (!root) {
            Surface *s = left();
            root = s ? s->contentItem() : nullptr;
        }
        return find(root, [&](QQuickItem *i) { return i->objectName() == name; });
    }
    static QPoint centre(QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_prefs = Theme::instance()->systemPrefs();
    }
    void cleanup()
    {
        delete m_host;
        m_host = nullptr;
        Theme::setBackdropApplier({});
        Theme::instance()->setSystemPrefs(m_prefs);
        Theme::instance()->setBackdropSetting("system");
        Theme::instance()->load(QString(), {});
        // A case that measured both modes leaves light behind: the host no
        // longer sets light itself where the platform has no colour scheme.
        Theme::instance()->setDark(false);
    }

    // Animations off: every motion token is 0, for every theme; on, a card
    // goes quicker than it came, and none is 0.
    void motionOffMeansNone()
    {
        Theme *t = Theme::instance();
        for (const char *id : kThemes) {
            const QJsonObject tokens = themeTokens(QString::fromLatin1(id));
            QVERIFY2(!tokens.isEmpty(), id);
            t->load(QString::fromLatin1(id), tokens);
            Theme::SystemPrefs p = m_prefs;
            p.reduceMotion = false;
            t->setSystemPrefs(p);
            const QVariantMap on = t->motion();
            for (const char *key : {"fast", "normal", "slow", "exit"})
                QVERIFY2(on.value(QString::fromLatin1(key)).toInt() > 0, qPrintable(QString("%1 %2").arg(id, key)));
            QVERIFY2(on.value("exit").toInt() <= on.value("fast").toInt(), id);

            p.reduceMotion = true;
            t->setSystemPrefs(p);
            const QVariantMap off = t->motion();
            QVERIFY2(!off.isEmpty(), id);
            for (auto it = off.begin(); it != off.end(); ++it)
                QVERIFY2(it.value().toInt() == 0, qPrintable(QString("%1 %2").arg(id, it.key())));
            QVERIFY(t->reduceMotion());
        }
    }

    // Windows' own blur: Windows 11 22H2 and later, and only when nothing
    // asks for solid; "drawn" keeps the shell's own card.
    void backdropDecision()
    {
        const Theme::SystemPrefs plain;
        QVERIFY(Theme::systemBackdropFor("system", Theme::kBackdropBuild, plain));
        QVERIFY(Theme::systemBackdropFor("system", 26100, plain));
        QVERIFY(Theme::systemBackdropFor("", 26100, plain)); // not in the layout: "system"
        QVERIFY(!Theme::systemBackdropFor("system", Theme::kBackdropBuild - 1, plain)); // Windows 11 21H2
        QVERIFY(!Theme::systemBackdropFor("system", 19045, plain));                     // Windows 10
        QVERIFY(!Theme::systemBackdropFor("system", 0, plain));                         // not Windows
        QVERIFY(!Theme::systemBackdropFor("drawn", 26100, plain));

        Theme::SystemPrefs p;
        p.reduceTransparency = true;
        QVERIFY(!Theme::systemBackdropFor("system", 26100, p));
        p = Theme::SystemPrefs();
        p.highContrast = true;
        QVERIFY(!Theme::systemBackdropFor("system", 26100, p));
        p = Theme::SystemPrefs();
        p.energySaver = true;
        QVERIFY(!Theme::systemBackdropFor("system", 26100, p));
        p = Theme::SystemPrefs();
        p.reduceMotion = true; // motion has nothing to do with it
        QVERIFY(Theme::systemBackdropFor("system", 26100, p));

        // The theme's own answer follows its setting and this machine.
        Theme *t = Theme::instance();
        t->setBackdropSetting("drawn");
        QCOMPARE(t->backdropSetting(), QString("drawn"));
        QVERIFY(!t->systemBackdrop());
        t->setBackdropSetting("anything else");
        QCOMPARE(t->backdropSetting(), QString("system"));
        QCOMPARE(t->systemBackdrop(), Theme::systemBackdropFor("system", Theme::windowsBuild(), t->systemPrefs()));
        QCOMPARE(t->backdropPossible(), Theme::windowsBuild() >= Theme::kBackdropBuild);
    }

    // The card over the blur: never more opaque than the card, and its text
    // keeps 4.5:1 over black and over white behind it.
    void blurredCardReads()
    {
        Theme *t = Theme::instance();
        for (const char *id : kThemes) {
            t->load(QString::fromLatin1(id), themeTokens(QString::fromLatin1(id)));
            for (const bool dark : {false, true}) {
                t->setDark(dark);
                const QString what = QString("%1 %2").arg(id, dark ? "dark" : "light");
                const QColor card = token("card");
                const QColor blurred = token("cardBlurred");
                QVERIFY2(blurred.isValid(), qPrintable(what));
                QVERIFY2(blurred.alphaF() <= card.alphaF() + 0.002, qPrintable(what));
                QColor text = token("text");
                text.setAlphaF(1);
                for (const QColor &behind : {QColor(Qt::black), QColor(Qt::white)})
                    QVERIFY2(Theme::contrast(text, over(blurred, behind)) >= 4.5 - 0.01,
                             qPrintable(what + " over " + behind.name()));
            }
        }
    }

    // blurBehind asks the window code with the theme's decision; with none
    // set, or no window, nothing is blurred.
    void blurBehindAsksTheWindowCode()
    {
        Theme *t = Theme::instance();
        QQuickWindow window;
        QVERIFY(!t->blurBehind(window.contentItem(), "popover")); // no applier: never
        QVERIFY(!t->blurBehind(nullptr, "popover"));

        int asked = 0;
        QString kind;
        bool wanted = false;
        Theme::setBackdropApplier([&](QQuickWindow *w, const QString &k, bool on) {
            ++asked;
            kind = k;
            wanted = on;
            return w == &window && on;
        });
        t->setBackdropSetting("system");
        const bool expected = t->systemBackdrop();
        QCOMPARE(t->blurBehind(window.contentItem(), "popover"), expected);
        QCOMPARE(asked, 1);
        QCOMPARE(kind, QString("popover"));
        QCOMPARE(wanted, expected);

        // "drawn": asked to take it away, and nothing is blurred.
        t->setBackdropSetting("drawn");
        QVERIFY(!t->blurBehind(window.contentItem(), "popover"));
        QCOMPARE(asked, 2);
        QVERIFY(!wanted);

        // An item in no window: the window code is not asked.
        QQuickItem loose;
        QVERIFY(!t->blurBehind(&loose, "popover"));
        QCOMPARE(asked, 2);
    }

    // Nacre's text on the glass: 4.5:1 over anything, clear to tinted.
    void nacreHolds()
    {
        Theme *t = Theme::instance();
        const QJsonObject tokens = themeTokens("ushellnt.theme.nacre");
        QVERIFY(!tokens.isEmpty());
        t->load("ushellnt.theme.nacre", tokens);
        for (const bool dark : {false, true}) {
            t->setDark(dark);
            for (const double tint : {0.0, 0.5, 1.0}) {
                t->setTint(tint);
                const QVariantMap plan = t->glassOver(0, 1, QColor(), 0);
                QVERIFY2(plan.value("contrast").toDouble() >= 4.5 - 0.01,
                         qPrintable(QString("%1 tint %2: %3").arg(dark ? "dark" : "light").arg(tint)
                                        .arg(plan.value("contrast").toDouble())));
            }
            // The accent stands off the card (3:1, WCAG's for parts of the interface).
            QColor accent = token("accent");
            accent.setAlphaF(1);
            QColor card = token("card");
            card.setAlphaF(1);
            QVERIFY2(Theme::contrast(accent, card) >= 3.0, dark ? "dark" : "light");
        }
        t->setTint(0.5);
    }

    // The wave: wherever the pointer is on the dock, the grown icons stand
    // beside each other, never over each other, the one pointed at stays
    // under the pointer, and the glass holds them all; the apps and the
    // stacks after them make one wave. Before, neighbours lay on each other.
    void waveMovesAside()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing magnifies");
        start("{}", ", { \"plugin\": \"ushellnt.widget.stacks\" }");
        QTRY_VERIFY(named("app:app.a") && named("app:app.b") && named("stack:downloads") && named("stack:recycleBin"));
        QTest::qWait(300);
        struct Icon { QString name; QRectF drawn; QRectF taken; };
        const auto sceneRect = [](QQuickItem *i) { return i->mapRectToScene(QRectF(0, 0, i->width(), i->height())); };
        const auto icons = [&] {
            QList<Icon> out;
            find(left()->contentItem(), [&](QQuickItem *i) {
                if (i->isVisible() && i->objectName().startsWith("app:"))
                    if (QQuickItem *face = named("face", i), *pointed = named("pointed", i); face && pointed)
                        out.append({i->objectName(), sceneRect(face), sceneRect(pointed)});
                if (i->isVisible() && i->objectName().startsWith("stack:"))
                    out.append({i->objectName(), sceneRect(i), sceneRect(i)});
                return false;
            });
            std::sort(out.begin(), out.end(), [](const Icon &a, const Icon &b) { return a.drawn.x() < b.drawn.x(); });
            return out;
        };
        const auto glass = [&] { return sceneRect(named("glassFill")); };
        const QList<Icon> rest = icons();
        QVERIFY(rest.size() >= 4);
        const QRectF shelf = glass();
        const qreal y = rest.first().drawn.center().y();

        QTest::mouseMove(left(), QPoint(int(rest.first().drawn.x()) - 4, int(y)));
        QTest::qWait(50);
        QTest::mouseMove(left(), QPoint(int(rest.first().drawn.x()) - 3, int(y)));
        QTRY_VERIFY(icons().first().drawn.width() > rest.first().drawn.width() * 1.2);
        QTest::qWait(200); // it has come in full
        qreal most = 0;
        for (int x = int(rest.first().drawn.x()) - 2; x <= int(rest.last().drawn.right()) + 2; x += 5) {
            QTest::mouseMove(left(), QPoint(x, int(y)));
            QCoreApplication::processEvents();
            const QList<Icon> now = icons();
            QCOMPARE(now.size(), rest.size());
            const QRectF g = glass();
            for (qsizetype i = 0; i < now.size(); ++i) {
                const QByteArray where = QString("pointer at %1, %2").arg(x).arg(now.at(i).name).toUtf8();
                QCOMPARE(now.at(i).name, rest.at(i).name);
                most = qMax(most, now.at(i).drawn.width() / rest.at(i).drawn.width());
                if (i > 0)
                    QVERIFY2(now.at(i).drawn.left() >= now.at(i - 1).drawn.right() - 0.5, where);
                // Between two apps there is no place that is neither's.
                if (i > 0 && now.at(i).name.startsWith("app:") && now.at(i - 1).name.startsWith("app:"))
                    QVERIFY2(now.at(i).taken.left() <= now.at(i - 1).taken.right() + 0.5, where);
                if (rest.at(i).taken.left() <= x && x <= rest.at(i).taken.right())
                    QVERIFY2(now.at(i).taken.left() <= x + 0.5 && now.at(i).taken.right() >= x - 0.5, where);
                // They stand on one line.
                QVERIFY2(qAbs(now.at(i).drawn.bottom() - rest.at(i).drawn.bottom()) < 0.5, where);
            }
            QVERIFY2(g.left() < now.first().drawn.left() && g.right() > now.last().drawn.right(), QByteArray::number(x));
            QVERIFY(g.width() > shelf.width());
        }
        QVERIFY2(qAbs(most - 1.4) < 0.02, QByteArray::number(most));

        QTest::mouseMove(left(), QPoint(2, 2)); // off the dock: as it was
        QTRY_COMPARE(glass(), shelf);
        const QList<Icon> after = icons();
        for (qsizetype i = 0; i < rest.size(); ++i)
            QCOMPARE(after.at(i).drawn, rest.at(i).drawn);
    }

    // The name of an icon stands over it, not on it, in the middle; the next
    // icon's comes at once and at the same height.
    void tipsStandClear()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing magnifies");
        start("{}", ", { \"plugin\": \"ushellnt.widget.stacks\" }");
        QTRY_VERIFY(named("app:app.a") && named("stack:downloads") && named("stack:recycleBin"));
        QTest::qWait(300);
        const auto tipOf = [this](const char *stack) {
            QQuickItem *b = named(QString::fromLatin1(stack));
            return b ? b->findChild<QObject *>("stackTip") : nullptr;
        };
        const auto card = [](QObject *tip) { // without the room for its shadow
            auto *parent = tip->property("parent").value<QQuickItem *>();
            const qreal room = tip->property("room").toReal();
            return parent->mapRectToScene(QRectF(tip->property("x").toReal(), tip->property("y").toReal(),
                                                 tip->property("width").toReal(), tip->property("height").toReal())
                                              .adjusted(room, room, -room, -room));
        };
        const auto drawn = [this](const char *stack) {
            QQuickItem *b = named(QString::fromLatin1(stack));
            return b->mapRectToScene(QRectF(0, 0, b->width(), b->height()));
        };
        QTest::mouseMove(left(), centre(named("stack:downloads")) + QPoint(1, 0));
        QTest::qWait(50);
        QTest::mouseMove(left(), centre(named("stack:downloads")));
        QVERIFY(tipOf("stack:downloads"));
        QVERIFY(!tipOf("stack:downloads")->property("visible").toBool()); // after a moment
        const auto tipState = [&](const char *stack) {
            QObject *t = tipOf(stack);
            QQuickItem *b = named(QString::fromLatin1(stack));
            return QString("visible %1, opened %2, delay %3, button hovered %4 at %5,%6, grown %7")
                .arg(t->property("visible").toBool()).arg(t->property("opened").toBool()).arg(t->property("delay").toInt())
                .arg(b->property("hovered").toBool()).arg(centre(b).x()).arg(centre(b).y()).arg(b->property("grown").toReal());
        };
        QTRY_VERIFY2(tipOf("stack:downloads")->property("opened").toBool(), qPrintable(tipState("stack:downloads")));
        QTest::qWait(250);
        const QRectF first = card(tipOf("stack:downloads"));
        const QRectF icon = drawn("stack:downloads");
        QVERIFY2(first.bottom() <= icon.top() - 7.5, qPrintable(QString("%1 %2").arg(first.bottom()).arg(icon.top())));
        QVERIFY2(qAbs(first.center().x() - icon.center().x()) <= 1.5,
                 qPrintable(QString("%1 %2").arg(first.center().x()).arg(icon.center().x())));

        QTest::mouseMove(left(), centre(named("stack:recycleBin")));
        QTRY_VERIFY_WITH_TIMEOUT(tipOf("stack:recycleBin")->property("visible").toBool(), 200); // at once
        QTRY_VERIFY(!tipOf("stack:downloads")->property("visible").toBool());
        QCOMPARE(card(tipOf("stack:recycleBin")).bottom(), first.bottom());
        QTest::mouseMove(left(), QPoint(2, 2));
        QTRY_VERIFY(!tipOf("stack:recycleBin")->property("visible").toBool());
    }

    // One right click in the dock, one menu: a stack's is its widget's (a
    // button with a handler in it took the click for itself), and beside an
    // icon, where the icon still takes the pointer, the app's alone.
    void oneMenuForARightClick()
    {
        start("{}", ", { \"id\": \"stacks\", \"plugin\": \"ushellnt.widget.stacks\" }");
        QTRY_VERIFY(named("app:app.a") && named("app:app.b") && named("stack:downloads") && named("stack:recycleBin"));
        QTest::qWait(300);
        const auto menus = [&] {
            QList<QObject *> open;
            for (QObject *o : TestItems::findChildren<QObject *>(left()->contentItem()))
                if (o->inherits("QQuickMenu") && o->property("visible").toBool())
                    open << o;
            return open;
        };
        const auto closeAll = [&] {
            for (QObject *m : menus())
                QMetaObject::invokeMethod(m, "close");
            return QTest::qWaitFor([&] { return menus().isEmpty(); }, TestTime::ms(3000));
        };
        for (const char *stack : {"stack:downloads", "stack:recycleBin"}) {
            QTest::mouseMove(left(), centre(named(stack)));
            QTest::qWait(300);
            QTest::mouseClick(left(), Qt::RightButton, {}, centre(named(stack)));
            QTRY_VERIFY2(!menus().isEmpty(), stack);
            QTest::qWait(200);
            QCOMPARE(menus().size(), 1);
            QCOMPARE(menus().first()->objectName(), QString("widgetMenu"));
            QVERIFY2(closeAll(), stack);
        }

        QQuickItem *app = named("app:app.a");
        QTest::mouseMove(left(), centre(app));
        QTest::qWait(300);
        app = named("app:app.a");
        const qreal out = app->property("reachOut").toReal();
        QVERIFY2(out > 1, QByteArray::number(out));
        const QPoint beside = app->mapToScene(QPointF(app->width() + out / 2, app->height() / 2)).toPoint();
        QTest::mouseClick(left(), Qt::RightButton, {}, beside);
        QTRY_VERIFY(!menus().isEmpty());
        QTest::qWait(200);
        QCOMPARE(menus().size(), 1);
        QVERIFY(!TestItems::findChild<QObject *>(menus().first(), "lockItem")); // the app's, not the bar's
        QVERIFY(closeAll());
    }

    // Magnify in a dock: the icon under the pointer grows by the dock's
    // amount (1.4 by default), its neighbours less; off, nothing grows.
    void magnifyByTheDocksAmount()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing magnifies");
        start("{}");
        QQuickItem *a = nullptr;
        QTRY_VERIFY((a = named("app:app.a")) && named("app:app.b") && a->width() > 0);
        QVERIFY(named("face", a) && named("face", named("app:app.b")));

        // The apps widget the buttons are in: its magnify and whether it
        // magnifies now, for the message when the icon did not grow.
        QQuickItem *apps = a->parentItem();
        while (apps && apps->metaObject()->indexOfProperty("magnifying") < 0)
            apps = apps->parentItem();
        QVERIFY(apps);
        // Into the window, then a pixel on: the first move into a window
        // may only enter it, and the hover handler's point follows a move.
        QTest::mouseMove(left(), centre(a) + QPoint(1, 0));
        QTest::qWait(50);
        // The buttons are a Repeater over a list: the windows/1 list coming
        // late makes them all again, and the ones found above are gone (VM
        // run 29: a crash here, under load). Found again for each look.
        a = named("app:app.a");
        QVERIFY(a);
        QTest::mouseMove(left(), centre(a));
        const auto faceOf = [this](const char *app) -> QQuickItem * {
            QQuickItem *button = named(QString::fromLatin1(app));
            return button ? named("face", button) : nullptr;
        };
        const auto scaleOf = [&](const char *app) {
            QQuickItem *face = faceOf(app);
            return face ? face->scale() : -1.0;
        };
        QVERIFY(faceOf("app:app.a"));
        QTRY_VERIFY2(qAbs(scaleOf("app:app.a") - 1.4) < 0.02, // the dock's 140 %, grown over the desktop
                     qPrintable(QString("face scale %1, apps magnify %2, magnifying %3")
                                .arg(scaleOf("app:app.a"))
                                .arg(apps->property("magnify").toDouble())
                                .arg(apps->property("magnifying").toBool() ? "yes" : "no")));
        QTRY_VERIFY(scaleOf("app:app.b") < scaleOf("app:app.a"));
        QVERIFY(scaleOf("app:app.b") >= 1.0);

        QTest::mouseMove(left(), QPoint(2, 2));
        QTRY_COMPARE(scaleOf("app:app.a"), 1.0);
        delete m_host;
        m_host = nullptr;

        start("{ \"magnification\": false }");
        QTRY_VERIFY((a = named("app:app.a")) && a->width() > 0);
        QTest::mouseMove(left(), centre(a));
        QTest::qWait(300);
        QTRY_VERIFY(faceOf("app:app.a"));
        QCOMPARE(scaleOf("app:app.a"), 1.0);
    }

    // Started from its button, an app's icon hops until its window is
    // there (the mock opens one at once), then rests.
    void launchHops()
    {
        if (Theme::instance()->reduceMotion())
            QSKIP("the system asks for reduced motion: nothing hops");
        start("{}");
        QQuickItem *p = nullptr;
        QTRY_VERIFY((p = named("app:app.p")) && p->width() > 0); // pinned, no window yet
        QVERIFY(!p->property("launching").toBool());
        QTest::mouseClick(left(), Qt::LeftButton, Qt::NoModifier, centre(p));
        QVERIFY(p->property("launching").toBool());
        // Its window came: it rests again, back in its place.
        QTRY_VERIFY_WITH_TIMEOUT(!named("app:app.p")->property("launching").toBool(), TestTime::ms(4000));
        QQuickItem *face = named("face", named("app:app.p"));
        QVERIFY(face);
        QTRY_COMPARE(face->property("hop").toReal(), 0.0);
    }

    // A popover grows out of its bar's edge (bottom: a dock at the
    // bottom) and is whole once open; unblurred offscreen, its card is the
    // theme's card.
    void popoverGrowsFromItsBar()
    {
        start("{}");
        QObject *card = nullptr;
        QTRY_VERIFY((card = TestItems::findChild<QObject *>(left()->contentItem(), "calendarCard")));
        QVERIFY(QMetaObject::invokeMethod(card, "open"));
        QTRY_VERIFY(card->property("opened").toBool());
        QCOMPARE(card->property("edge").toString(), QString("bottom"));
        QCOMPARE(card->property("transformOrigin").toInt(), int(QQuickItem::Bottom));
        QCOMPARE(card->property("scale").toReal(), 1.0);
        QCOMPARE(card->property("opacity").toReal(), 1.0);
        if (!Theme::instance()->systemBackdrop()) {
            QVERIFY(!card->property("blurred").toBool());
            auto *background = card->property("background").value<QQuickItem *>();
            QVERIFY(background);
            QCOMPARE(background->property("color").value<QColor>(), token("card"));
        }
        QVERIFY(QMetaObject::invokeMethod(card, "close"));
        QTRY_VERIFY(!card->property("visible").toBool());
    }
};

QTEST_MAIN(TestEyeCandy)
#include "tst_eyecandy.moc"
