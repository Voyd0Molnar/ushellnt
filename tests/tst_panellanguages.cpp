// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Every panel in every language of the shell, in the look it has in the
// product: no text ends past its window (or past the edge of the view it is
// in) and none is shortened with an ellipsis. German and Russian are up to
// half as long again as English, so what fits in English says little.
// Only sizes are looked at; whether a text is translated is
// tools/check-translations.py's and tools/check-manifests.py's work.

#include "host.h"
#include "panels.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    // The product's own style (core/host/main.cpp): its buttons are wider
    // than Basic's.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "FluentWinUI3");
    qputenv("USHELLNT_KIOSK_DRYRUN", "1");
    qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
    return true;
}();

class TestPanelLanguages : public QObject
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
    static void texts(QQuickItem *in, QList<QQuickItem *> *out)
    {
        if (!in->isVisible() || in->opacity() == 0)
            return;
        if (in->inherits("QQuickText") && !in->property("text").toString().trimmed().isEmpty())
            out->append(in);
        const auto children = in->childItems();
        for (QQuickItem *c : children)
            texts(c, out);
    }
    // What is wrong with one text, or nothing.
    static QString wrong(QQuickItem *text, QQuickItem *root)
    {
        const QRectF box = text->mapRectToItem(root, QRectF(0, 0, text->width(), text->height()));
        const qreal right = box.left() + qMin(box.width(), qMax(text->property("contentWidth").toReal(), 1.0));
        qreal edge = root->width();
        for (QQuickItem *p = text->parentItem(); p && p != root; p = p->parentItem()) {
            if (p->clip())
                edge = qMin(edge, p->mapRectToItem(root, QRectF(0, 0, p->width(), p->height())).right());
        }
        if (right > edge + 1)
            return QStringLiteral("ends at %1 of %2").arg(right).arg(edge);
        // One character is an icon from the symbols' font.
        if (text->property("truncated").toBool() && text->property("text").toString().size() > 2)
            return QStringLiteral("shortened");
        return {};
    }

    struct Page { QString panel; QStringList open; };
    static QList<Page> pages()
    {
        QList<Page> out;
        for (const char *p : {"home", "look", "bars", "dock", "start", "widgets", "keys", "windows", "plugins", "about"})
            out.append({"ushellnt.panel.settings", {"settings", p}});
        for (const char *p : {"look", "start", "missing", "keys", "about"})
            out.append({"ushellnt.panel.welcome", {"welcome", p}});
        for (const char *p : {"presets", "plugins", "fonts", "kiosk", "keys", "tasks", "getapps", "control"})
            out.append({QStringLiteral("ushellnt.panel.") + p, {"panel", QStringLiteral("ushellnt.panel.") + p, "open"}});
        return out;
    }
    // Every text shown, once their places are the same twice in a row.
    static bool settled(QQuickItem *root, QList<QQuickItem *> *all)
    {
        const auto sum = [&] {
            all->clear();
            texts(root, all);
            qreal s = 0;
            for (QQuickItem *t : std::as_const(*all))
                s += t->width() + t->mapToItem(root, QPointF()).x() + t->mapToItem(root, QPointF()).y();
            return s;
        };
        const qreal before = sum();
        QTest::qWait(60);
        return qFuzzyCompare(before, sum()) && !all->isEmpty();
    }
    // The words shown, without those that change by themselves (a number in them).
    static QSet<QString> words(const QList<QQuickItem *> &all)
    {
        static const QRegularExpression digit(QStringLiteral("\\d"));
        QSet<QString> out;
        for (QQuickItem *t : all) {
            const QString text = t->property("text").toString().trimmed();
            if (text.size() > 2 && !text.contains(digit))
                out.insert(text);
        }
        return out;
    }

private slots:
    void initTestCase()
    {
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_CONFIG_DIR", m_dir.filePath("config").toLocal8Bit());
        qputenv("USHELLNT_MACHINE_DIR", m_dir.filePath("machine").toLocal8Bit());
        qputenv("USHELLNT_POLICY_FILE", m_dir.filePath("policy.json").toLocal8Bit());
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        // A copy: changing the language writes it into the layout.
        o.layoutPath = m_dir.filePath("layout.json");
        QVERIFY(QFile::copy(TEST_SOURCE "/core/host/default-layout.json", o.layoutPath));
        QVERIFY(QFile::setPermissions(o.layoutPath, QFile::ReadOwner | QFile::WriteOwner));
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
    }
    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
    }

    void nothingCutOff_data()
    {
        QTest::addColumn<QString>("language");
        for (const char *l : {"en", "pl", "de", "da", "ru"})
            QTest::newRow(l) << QString::fromLatin1(l);
    }
    void nothingCutOff()
    {
        QFETCH(QString, language);
        bool ok = false;
        msg({"language", language}, &ok);
        QVERIFY(ok);
        auto back = qScopeGuard([this] { msg({"language", "system"}); });

        QStringList problems;
        for (const Page &page : pages()) {
            const QString what = page.open.join(QLatin1Char(' '));
            const QString answer = msg(page.open, &ok);
            QVERIFY2(ok, qPrintable(what + ": " + answer));
            QTRY_VERIFY2_WITH_TIMEOUT(m_host->panels()->isOpen(page.panel), qPrintable(what), TestTime::ms(5000));
            QQuickItem *root = m_host->panels()->window(page.panel)->rootObject();
            QVERIFY2(root, qPrintable(what));
            QList<QQuickItem *> all;
            // The processes come, go and change places by themselves, on a
            // busy machine without a pause: judged as they are then.
            const bool quiet = QTest::qWaitFor([&] { return settled(root, &all); }, TestTime::ms(5000));
            QVERIFY2(quiet || page.panel.endsWith(".tasks"), qPrintable(what + " never settles"));
            for (QQuickItem *t : std::as_const(all)) {
                const QString w = wrong(t, root);
                if (!w.isEmpty())
                    problems << QStringLiteral("%1 | %2 | %3").arg(what, t->property("text").toString().left(70), w);
            }
            m_host->panels()->close(page.panel);
            QTRY_VERIFY(!m_host->panels()->isOpen(page.panel));
        }
        problems.removeDuplicates();
        for (const QString &p : std::as_const(problems))
            qInfo().noquote() << "CUT" << language << "|" << p;
        QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("%1 texts are cut off, the first: %2").arg(problems.size()).arg(problems.value(0))));
    }

    // A window that is open while the language changes says the same as one
    // opened after it: its title bar and everything in it.
    void openWindowsFollow()
    {
        auto back = qScopeGuard([this] { msg({"language", "system"}); });
        QStringList stale;
        for (const Page &page : pages()) {
            if (page.panel.endsWith(".tasks") || page.panel.endsWith(".getapps"))
                continue; // lists that change by themselves
            const QString what = page.open.join(QLatin1Char(' '));
            QList<QQuickItem *> all;
            const auto open = [&] {
                bool ok = false;
                msg(page.open, &ok);
                return ok && QTest::qWaitFor([&] { return m_host->panels()->isOpen(page.panel); }, TestTime::ms(5000))
                    && QTest::qWaitFor([&] { return settled(m_host->panels()->window(page.panel)->rootObject(), &all); }, TestTime::ms(5000));
            };
            msg({"language", "pl"});
            QVERIFY2(open(), qPrintable(what));
            msg({"language", "de"});
            QTRY_VERIFY2_WITH_TIMEOUT(settled(m_host->panels()->window(page.panel)->rootObject(), &all), qPrintable(what), TestTime::ms(5000));
            const QSet<QString> followed = words(all);
            const QString title = m_host->panels()->window(page.panel)->title();
            m_host->panels()->close(page.panel);
            QTRY_VERIFY(!m_host->panels()->isOpen(page.panel));
            QVERIFY2(open(), qPrintable(what));
            const QSet<QString> fresh = words(all);
            if (title != m_host->panels()->window(page.panel)->title())
                stale << QStringLiteral("%1 | title | %2").arg(what, title);
            for (const QString &text : followed - fresh)
                stale << QStringLiteral("%1 | %2").arg(what, text.left(90));
            m_host->panels()->close(page.panel);
            QTRY_VERIFY(!m_host->panels()->isOpen(page.panel));
        }
        for (const QString &s : std::as_const(stale))
            qInfo().noquote() << "STALE" << s;
        QVERIFY2(stale.isEmpty(), qPrintable(QStringLiteral("%1 texts stayed, the first: %2").arg(stale.size()).arg(stale.value(0))));
    }
};

QTEST_MAIN(TestPanelLanguages)
#include "tst_panellanguages.moc"
