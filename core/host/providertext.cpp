// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "providertext.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <iterator>

namespace ProviderText {

namespace {

// Codes are "<provider>.<what>"; a provider may add codes, never change what
// one says (an older shell shows the English text for a code it doesn't know).
const Entry kTable[] = {
    // audio/1 apps: name
    {"audio.system", QT_TRANSLATE_NOOP("ProviderText", "System sounds"), false},
    {"audio.app", QT_TRANSLATE_NOOP("ProviderText", "App %1"), false}, // %1: process id
    // brightness/1 displays: name
    {"brightness.monitor", QT_TRANSLATE_NOOP("ProviderText", "Monitor"), false},
    {"brightness.builtin", QT_TRANSLATE_NOOP("ProviderText", "Built-in display"), false},
    // security/1 checks: detail
    {"security.antivirus.upToDate", QT_TRANSLATE_NOOP("ProviderText", "%1, up to date"), false},
    {"security.antivirus.outOfDate", QT_TRANSLATE_NOOP("ProviderText", "%1, out of date"), false},
    {"security.antivirus.off", QT_TRANSLATE_NOOP("ProviderText", "%1 is off"), false},
    {"security.antivirus.noAnswer", QT_TRANSLATE_NOOP("ProviderText", "Security Center did not answer"), false},
    {"security.antivirus.clamav", QT_TRANSLATE_NOOP("ProviderText", "ClamAV is running"), false},
    {"security.antivirus.none", QT_TRANSLATE_NOOP("ProviderText", "none running (most Linux desktops have none)"), false},
    {"security.firewall.noAnswer", QT_TRANSLATE_NOOP("ProviderText", "no answer"), false},
    {"security.firewall.allOn", QT_TRANSLATE_NOOP("ProviderText", "on for every network"), false},
    {"security.firewall.off", QT_TRANSLATE_NOOP("ProviderText", "off"), false},
    {"security.firewall.offFor", QT_TRANSLATE_NOOP("ProviderText", "off for %1 networks"), false}, // %1: a list
    {"security.firewall.domain", QT_TRANSLATE_NOOP("ProviderText", "domain"), false},
    {"security.firewall.private", QT_TRANSLATE_NOOP("ProviderText", "private"), false},
    {"security.firewall.public", QT_TRANSLATE_NOOP("ProviderText", "public"), false},
    {"security.firewall.unitOn", QT_TRANSLATE_NOOP("ProviderText", "%1 is on"), false}, // %1: a service
    {"security.firewall.none", QT_TRANSLATE_NOOP("ProviderText", "no firewall service is on"), false},
    {"security.encryption.on", QT_TRANSLATE_NOOP("ProviderText", "BitLocker on %1"), false}, // %1: a drive
    {"security.encryption.encrypting", QT_TRANSLATE_NOOP("ProviderText", "BitLocker is encrypting %1"), false},
    {"security.encryption.suspended", QT_TRANSLATE_NOOP("ProviderText", "BitLocker suspended on %1"), false},
    {"security.encryption.decrypting", QT_TRANSLATE_NOOP("ProviderText", "BitLocker is decrypting %1"), false},
    {"security.encryption.notEncrypted", QT_TRANSLATE_NOOP("ProviderText", "%1 is not encrypted"), false},
    {"security.encryption.noBitLocker", QT_TRANSLATE_NOOP("ProviderText", "no BitLocker on this Windows"), false},
    {"security.encryption.cannotTell", QT_TRANSLATE_NOOP("ProviderText", "cannot tell"), false},
    {"security.encryption.luks", QT_TRANSLATE_NOOP("ProviderText", "encrypted (LUKS) under /"), false},
    {"security.encryption.rootPlain", QT_TRANSLATE_NOOP("ProviderText", "/ is not encrypted"), false},
    {"security.updates.noAnswer", QT_TRANSLATE_NOOP("ProviderText", "Windows Update did not answer"), false},
    {"security.updates.upToDate", QT_TRANSLATE_NOOP("ProviderText", "up to date"), false},
    {"security.updates.waiting", QT_TRANSLATE_N_NOOP("ProviderText", "%n update(s) waiting"), true},
    {"security.updates.cannotAsk", QT_TRANSLATE_NOOP("ProviderText", "cannot ask this system"), false},
    {"security.updates.asking", QT_TRANSLATE_NOOP("ProviderText", "asking…"), false},
    // aiusage/1 usage: detail, model
    {"aiusage.notHost", QT_TRANSLATE_NOOP("ProviderText", "%1 is not one of the plugin's network hosts"), false},
    {"aiusage.tooManyPages", QT_TRANSLATE_NOOP("ProviderText", "the report went on for more than %1 pages"), false},
    {"aiusage.keyRefused", QT_TRANSLATE_NOOP("ProviderText", "the key was refused (HTTP %1) - it must be an organisation's admin key"), false},
    {"aiusage.wait", QT_TRANSLATE_NOOP("ProviderText", "the service asked to wait (HTTP 429); trying again later"), false},
    {"aiusage.unreachable", QT_TRANSLATE_NOOP("ProviderText", "could not reach %1"), false},
    {"aiusage.http", QT_TRANSLATE_NOOP("ProviderText", "the service answered HTTP %1"), false},
    {"aiusage.unreadable", QT_TRANSLATE_NOOP("ProviderText", "the service's answer could not be read"), false},
    {"aiusage.tooBig", QT_TRANSLATE_NOOP("ProviderText", "the service's answer was too big"), false},
    {"aiusage.notUpdated", QT_TRANSLATE_NOOP("ProviderText", "not updated: %1"), false}, // %1: one of the above
    {"aiusage.otherCosts", QT_TRANSLATE_NOOP("ProviderText", "other costs"), false},
    {"aiusage.codexTooOld", QT_TRANSLATE_NOOP("ProviderText", "some sessions are from a Codex version too old to count - update Codex"), false},
    // machine/1 rebootReasons (a string list: recognised by fromEnglish)
    {"machine.componentServicing", QT_TRANSLATE_NOOP("ProviderText", "Component servicing"), false},
    {"machine.anUpdate", QT_TRANSLATE_NOOP("ProviderText", "An update"), false},
    {"machine.packages", QT_TRANSLATE_NOOP("ProviderText", "Packages: %1"), false},
    {"machine.kernel", QT_TRANSLATE_NOOP("ProviderText", "Kernel updated"), false},
    // processes/1 failed(pid, action, reason) (a string: recognised by fromEnglish)
    {"processes.unreadable", QT_TRANSLATE_NOOP("ProviderText", "the program's file is not readable"), false},
};

// What providers sent in English before they sent codes, where it differs
// from the table's text (a count spelt out instead of "%n ...(s)").
struct Alias
{
    const char *id;
    const char *english; // %1 is the count for a plural code
};
const Alias kAliases[] = {
    {"security.updates.waiting", "1 update waiting"},
    {"security.updates.waiting", "%1 updates waiting"},
};

const Entry *find(const QString &id)
{
    for (const Entry &e : kTable)
        if (id == QLatin1String(e.id))
            return &e;
    return nullptr;
}

bool inScope(const char *id, const QString &scope)
{
    return scope.isEmpty() || QString::fromLatin1(id).startsWith(scope + u'.');
}

QString argText(const QVariant &arg)
{
    if (arg.typeId() == QMetaType::QVariantMap) {
        const QVariantMap m = arg.toMap();
        return text(m.value(QStringLiteral("id")).toString(), m.value(QStringLiteral("args")).toList(),
                    m.value(QStringLiteral("text")).toString());
    }
    if (arg.typeId() == QMetaType::QVariantList || arg.typeId() == QMetaType::QStringList) {
        QStringList parts;
        for (const QVariant &v : arg.toList())
            parts << argText(v);
        return parts.join(QStringLiteral(", "));
    }
    return arg.toString();
}

// %1..%9 in one pass, so an argument's own "%2" stays as it is.
QString substitute(const QString &format, const QStringList &args)
{
    QString out;
    out.reserve(format.size());
    for (qsizetype i = 0; i < format.size(); ++i) {
        const QChar c = format.at(i);
        if (c == u'%' && i + 1 < format.size() && format.at(i + 1) >= u'1' && format.at(i + 1) <= u'9') {
            const int n = format.at(i + 1).digitValue() - 1;
            if (n < args.size()) {
                out += args.at(n);
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}

// The English text as a pattern: %1.. match anything.
QRegularExpression patternOf(const char *english)
{
    // The markers out first, each piece between them escaped: escape()
    // makes "%1" "\%1", and a marker replaced after it left "\(.+?)" - a
    // literal bracket and an unbalanced one, a pattern that never matched
    // ("off for public networks" stayed English).
    static const QRegularExpression marker(QStringLiteral("%[1-9]"));
    const QStringList pieces = QString::fromUtf8(english).split(marker);
    QStringList escaped;
    for (const QString &piece : pieces)
        escaped << QRegularExpression::escape(piece);
    return QRegularExpression(u'^' + escaped.join(QStringLiteral("(.+?)")) + u'$');
}

} // namespace

QList<Entry> table()
{
    return QList<Entry>(std::begin(kTable), std::end(kTable));
}

QString text(const QString &id, const QVariantList &args, const QString &fallback)
{
    const Entry *e = find(id);
    if (!e)
        return fallback;
    QStringList texts;
    for (const QVariant &a : args)
        texts << argText(a);
    if (e->plural) {
        const int n = args.isEmpty() ? 0 : args.first().toInt();
        if (!texts.isEmpty())
            texts.removeFirst(); // the count is %n, the rest %1..
        const QString translated = QCoreApplication::translate("ProviderText", e->source, nullptr, n);
        // No translator (not even English's plural forms): "3 update(s)
        // waiting" would be worse than the provider's own English.
        if (!fallback.isEmpty() && translated == QString::fromUtf8(e->source).replace(QStringLiteral("%n"), QString::number(n)))
            return fallback;
        return substitute(translated, texts);
    }
    return substitute(QCoreApplication::translate("ProviderText", e->source), texts);
}

QString fromEnglish(const QString &english, const QString &scope)
{
    if (english.isEmpty())
        return english;
    for (const Alias &a : kAliases) {
        if (!inScope(a.id, scope))
            continue;
        const QRegularExpressionMatch m = patternOf(a.english).match(english);
        if (m.hasMatch())
            return text(QString::fromLatin1(a.id), m.lastCapturedIndex() >= 1 ? QVariantList{m.captured(1).toInt()}
                                                                               : QVariantList{1},
                        english);
    }
    for (const Entry &e : kTable) {
        if (e.plural || !inScope(e.id, scope))
            continue;
        const QRegularExpressionMatch m = patternOf(e.source).match(english);
        if (!m.hasMatch())
            continue;
        QVariantList args; // each recognised too: "off for public networks"
        for (int i = 1; i <= m.lastCapturedIndex(); ++i) {
            QStringList parts = m.captured(i).split(QStringLiteral(", "));
            for (QString &part : parts)
                part = fromEnglish(part, scope);
            args << parts.join(QStringLiteral(", "));
        }
        return text(QString::fromLatin1(e.id), args, english);
    }
    return english;
}

QString field(const QVariantMap &entry, const QString &field, const QString &scope)
{
    const QString english = entry.value(field).toString();
    const QString id = entry.value(field + QStringLiteral("Id")).toString();
    if (!id.isEmpty())
        return text(id, entry.value(field + QStringLiteral("Args")).toList(), english);
    return fromEnglish(english, scope);
}

} // namespace ProviderText
