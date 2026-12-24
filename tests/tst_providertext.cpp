// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A provider's words in the user's language (core/host/providertext.h):
// codes with their arguments, the English texts of frozen fields recognised,
// and every code translated in i18n/ushellnt_pl.ts - read here by a small
// translator of the test's own, so no compiled .qm is needed.

#include "providertext.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTest>
#include <QTranslator>
#include <QXmlStreamReader>

namespace {

// The "ProviderText" context of a .ts file, with Polish plural forms.
class TsTranslator : public QTranslator
{
public:
    QHash<QString, QStringList> texts; // source -> its form(s)

    bool read(const QString &path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        QXmlStreamReader xml(&f);
        QString context, source;
        QStringList forms;
        bool numerus = false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement()) {
                if (xml.name() == QLatin1String("name")) {
                    context = xml.readElementText();
                } else if (xml.name() == QLatin1String("message")) {
                    forms.clear();
                    numerus = xml.attributes().value(QLatin1String("numerus")) == QLatin1String("yes");
                } else if (xml.name() == QLatin1String("source")) {
                    source = xml.readElementText();
                } else if (xml.name() == QLatin1String("numerusform")) {
                    forms << xml.readElementText();
                } else if (xml.name() == QLatin1String("translation") && !numerus
                           && xml.attributes().value(QLatin1String("type")).isEmpty()) {
                    const QString t = xml.readElementText();
                    if (!t.isEmpty())
                        forms << t;
                }
            } else if (xml.isEndElement() && xml.name() == QLatin1String("message")
                       && context == QLatin1String("ProviderText") && !forms.isEmpty()) {
                texts.insert(source, forms);
            }
        }
        return !xml.hasError();
    }

    bool isEmpty() const override { return texts.isEmpty(); }

    QString translate(const char *context, const char *sourceText, const char *, int n) const override
    {
        if (qstrcmp(context, "ProviderText") != 0)
            return QString();
        const QStringList forms = texts.value(QString::fromUtf8(sourceText));
        if (forms.isEmpty())
            return QString();
        if (forms.size() == 1 || n < 0)
            return forms.first();
        // Polish: 1; 2-4 (not 12-14); the rest.
        const int i = n == 1 ? 0 : (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) ? 1 : 2;
        return QString(forms.value(i, forms.last())).replace(QStringLiteral("%n"), QString::number(n));
    }
};

} // namespace

class TestProviderText : public QObject
{
    Q_OBJECT

private slots:
    // English (no translator): the codes say what the providers always said.
    void codesInEnglish()
    {
        QCOMPARE(ProviderText::text("audio.system", {}), QString("System sounds"));
        QCOMPARE(ProviderText::text("audio.app", {1234}), QString("App 1234"));
        QCOMPARE(ProviderText::text("security.encryption.on", {"C:"}), QString("BitLocker on C:"));
        // An argument's own "%2" stays as it is.
        QCOMPARE(ProviderText::text("aiusage.unreachable", {"a%2b"}), QString("could not reach a%2b"));
        // An unknown code: the provider's English.
        QCOMPARE(ProviderText::text("audio.someday", {}, "Later"), QString("Later"));
        // Nested: a code as an argument; a list of codes joined.
        const QVariantMap why{{"id", "aiusage.http"}, {"args", QVariantList{503}}, {"text", "x"}};
        QCOMPARE(ProviderText::text("aiusage.notUpdated", {why}), QString("not updated: the service answered HTTP 503"));
        const QVariantList nets{QVariantMap{{"id", "security.firewall.domain"}}, QVariantMap{{"id", "security.firewall.public"}}};
        QCOMPARE(ProviderText::text("security.firewall.offFor", {QVariant(nets)}), QString("off for domain, public networks"));
        // A plural with no translator at all: the provider's own English, not "3 update(s)".
        QCOMPARE(ProviderText::text("security.updates.waiting", {3}, "3 updates waiting"), QString("3 updates waiting"));
    }

    // A map's field: by its code, else its English recognised, else as sent.
    void fields()
    {
        QCOMPARE(ProviderText::field({{"name", "System sounds"}, {"nameId", "audio.system"}}, "name"), QString("System sounds"));
        QCOMPARE(ProviderText::field({{"name", "Speakers"}}, "name", "audio"), QString("Speakers"));
        QCOMPARE(ProviderText::field({{"detail", "Defender, up to date"}}, "detail", "security"), QString("Defender, up to date"));
        // An older provider's spelt-out count.
        QCOMPARE(ProviderText::field({{"detail", "1 update waiting"}}, "detail", "security"), QString("1 update waiting"));
    }

    void translatedToPolish()
    {
        TsTranslator pl;
        QVERIFY(pl.read(TEST_SOURCE "/i18n/ushellnt_pl.ts"));
        QVERIFY(QCoreApplication::installTranslator(&pl));

        // The volume mixer's row for Windows' own sounds.
        QCOMPARE(ProviderText::field({{"name", "System sounds"}, {"nameId", "audio.system"}, {"nameArgs", QVariantList{0}}},
                                     "name", "audio"),
                 QString("Dźwięki systemowe"));
        // An older audio provider (no code): its English recognised.
        QCOMPARE(ProviderText::field({{"name", "System sounds"}}, "name", "audio"), QString("Dźwięki systemowe"));
        QCOMPARE(ProviderText::text("audio.app", {1234}), QString("Aplikacja 1234"));
        // Plural forms.
        QCOMPARE(ProviderText::text("security.updates.waiting", {1}, "1 update waiting"), QString("1 aktualizacja czeka"));
        QCOMPARE(ProviderText::text("security.updates.waiting", {3}, "3 updates waiting"), QString("3 aktualizacje czekają"));
        QCOMPARE(ProviderText::text("security.updates.waiting", {12}, "12 updates waiting"), QString("12 aktualizacji czeka"));
        // English recognised with its arguments, those recognised too.
        QCOMPARE(ProviderText::fromEnglish("off for public networks", "security"), QString("wyłączona dla sieci: publiczna"));
        QCOMPARE(ProviderText::fromEnglish("Packages: linux, mesa", "machine"), QString("Pakiety: linux, mesa"));
        // Outside its scope a text is left alone.
        QCOMPARE(ProviderText::fromEnglish("System sounds", "brightness"), QString("System sounds"));
        // Anything else as sent (Windows' own messages are in the user's language already).
        QCOMPARE(ProviderText::fromEnglish("Access is denied.", "processes"), QString("Access is denied."));
        QCOMPARE(ProviderText::fromEnglish("the program's file is not readable", "processes"),
                 QString("nie można odczytać pliku programu"));

        // Every code has its Polish.
        QStringList missing;
        for (const ProviderText::Entry &e : ProviderText::table())
            if (!pl.texts.contains(QString::fromUtf8(e.source)))
                missing << QString::fromLatin1(e.id);
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(", ")));

        QCoreApplication::removeTranslator(&pl);
    }

    // Codes are unique and each provider's start with its name.
    void table()
    {
        QSet<QString> seen;
        for (const ProviderText::Entry &e : ProviderText::table()) {
            const QString id = QString::fromLatin1(e.id);
            QVERIFY2(!seen.contains(id), qPrintable(id));
            seen.insert(id);
            QVERIFY2(id.contains(QLatin1Char('.')), qPrintable(id));
            QCOMPARE(e.plural, QByteArray(e.source).contains("%n"));
        }
    }
};

QTEST_GUILESS_MAIN(TestProviderText)
#include "tst_providertext.moc"
