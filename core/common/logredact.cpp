// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "logredact.h"

#include <QDir>
#include <QList>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSysInfo>

namespace LogRedact {

namespace {

using RX = QRegularExpression;
constexpr auto kCase = QRegularExpression::CaseInsensitiveOption;

const QString kRemoved = QStringLiteral("<removed>");

// A name is a whole word: not inside another, and not one of ours already
// ("<user>", "%USERPROFILE%") - a report cleans lines that were cleaned
// when they were logged, and must not wrap them again.
RX wholeWord(const QString &word)
{
    return RX(QStringLiteral("(?<![A-Za-z0-9_<%])") + RX::escape(word) + QStringLiteral("(?![A-Za-z0-9_>%])"), kCase);
}

// The home folder in any spelling: either slash, doubled backslashes (JSON),
// any case (Windows does not care); and as a whole folder ("C:\Users\anna2"
// is not under "C:\Users\anna").
RX homePattern(const QString &home)
{
    const QStringList parts = QDir::cleanPath(QDir::fromNativeSeparators(home)).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList escaped;
    for (const QString &p : parts)
        escaped << RX::escape(p);
    const QString sep = QStringLiteral("[\\\\/]+");
    QString pattern = escaped.join(sep);
    if (home.startsWith(QLatin1Char('/')) || home.startsWith(QLatin1Char('\\')))
        pattern.prepend(sep);
    return RX(pattern + QStringLiteral("(?![A-Za-z0-9_])"), kCase);
}

struct Compiled {
    QList<RX> homes;
    RX user;
    RX machine;
    bool hasUser = false;
    bool hasMachine = false;

    explicit Compiled(const Context &c)
    {
        for (const QString &h : c.homes)
            homes << homePattern(h);
        hasUser = c.user.size() >= 3;
        if (hasUser)
            user = wholeWord(c.user);
        hasMachine = c.machine.size() >= 3 && c.machine.compare(QLatin1String("localhost"), Qt::CaseInsensitive) != 0;
        if (hasMachine)
            machine = wholeWord(c.machine);
    }
};

// Only scheme and host stay; the rest of a web address may be a secret
// (a calendar's private .ics link, a token in the query).
QString webAddresses(const QString &in)
{
    static const RX url(QStringLiteral("\\b((?:https?|wss?|ftps?|webcals?|smb)://)(?:[^/\\s?#@\"'<>]*@)?([^/\\s?#:\"'<>]+)(:\\d+)?([^\\s\"'<>)\\]]*)"),
                        kCase);
    QString out;
    qsizetype last = 0;
    for (auto it = url.globalMatch(in); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += QStringView(in).mid(last, m.capturedStart() - last);
        out += m.captured(1) + m.captured(2) + m.captured(3);
        const QString rest = m.captured(4);
        if (rest == QLatin1String("/"))
            out += rest; // "https://host/" - or cleaned already: "https://host/<removed>"
        else if (!rest.isEmpty())
            out += QStringLiteral("/") + kRemoved;
        last = m.capturedEnd();
    }
    out += QStringView(in).mid(last);
    return out;
}

QString ipAddresses(const QString &in)
{
    static const RX ip(QStringLiteral("(?<![0-9A-Za-z.])(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})(?![0-9A-Za-z]|\\.[0-9])"));
    QString out;
    qsizetype last = 0;
    for (auto it = ip.globalMatch(in); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        int parts[4];
        bool valid = true;
        bool zero = true;
        for (int i = 0; i < 4; ++i) {
            parts[i] = m.captured(i + 1).toInt();
            valid = valid && parts[i] <= 255;
            zero = zero && parts[i] == 0;
        }
        if (!valid || zero || parts[0] == 127)
            continue; // not an address, or this computer's own
        out += QStringView(in).mid(last, m.capturedStart() - last);
        out += QStringLiteral("<ip>");
        last = m.capturedEnd();
    }
    out += QStringView(in).mid(last);
    return out;
}

QString redact(QString s, const Compiled &c)
{
    // Secrets by their name: the name stays, so the line still reads.
    static const RX authorization(QStringLiteral("(\\bauthorization\"?\\s*[:=]\\s*\"?)[^\"\\r\\n]*"), kCase);
    static const RX bearer(QStringLiteral("(\\bbearer\\s+)[A-Za-z0-9._~+/=-]+"), kCase);
    static const RX kiosk(QStringLiteral("(\\bkiosk\\s+(?:off|on|code|unlock)\\s+)[^\\s\"]+"), kCase);
    static const RX named(QStringLiteral("(\\b(?:[A-Za-z0-9_.-]*?(?:api[_-]?key|access[_-]?key|private[_-]?key|client[_-]?secret|"
                                         "secret|token|password|passwd|pwd|credentials?)|key|auth)\"?\\s*[:=]\\s*\"?)"
                                         "([^\\s\"',;&<>]+)"),
                          kCase);
    s.replace(authorization, QStringLiteral("\\1") + kRemoved);
    s.replace(bearer, QStringLiteral("\\1") + kRemoved);
    s.replace(kiosk, QStringLiteral("\\1") + kRemoved);
    s.replace(named, QStringLiteral("\\1") + kRemoved);

    s = webAddresses(s);
    static const RX mail(QStringLiteral("[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,}"));
    s.replace(mail, QStringLiteral("<e-mail>"));

    // Secrets by their shape.
    static const QList<RX> shapes{
        RX(QStringLiteral("\\bsk-[A-Za-z0-9_-]{16,}")),
        RX(QStringLiteral("\\bgh[pousr]_[A-Za-z0-9]{20,}")),
        RX(QStringLiteral("\\bgithub_pat_[A-Za-z0-9_]{20,}")),
        RX(QStringLiteral("\\bxox[abprs]-[A-Za-z0-9-]{10,}")),
        RX(QStringLiteral("\\bAIza[0-9A-Za-z_-]{30,}")),
        RX(QStringLiteral("\\beyJ[A-Za-z0-9_-]{8,}\\.[A-Za-z0-9_-]{8,}\\.[A-Za-z0-9_-]{8,}")),
        RX(QStringLiteral("(?<![0-9A-Za-z])[0-9a-fA-F]{40,}(?![0-9A-Za-z])")),
        RX(QStringLiteral("(?<![A-Za-z0-9_-])(?=[A-Za-z0-9_-]*[0-9])(?=[A-Za-z0-9_-]*[a-z])(?=[A-Za-z0-9_-]*[A-Z])"
                          "[A-Za-z0-9_-]{40,}(?![A-Za-z0-9_-])")),
    };
    for (const RX &shape : shapes)
        s.replace(shape, kRemoved);

    // Who and where.
    for (const RX &home : c.homes)
        s.replace(home, QStringLiteral("%USERPROFILE%"));
    if (c.hasUser)
        s.replace(c.user, QStringLiteral("<user>"));
    if (c.hasMachine)
        s.replace(c.machine, QStringLiteral("<machine>"));

    s = ipAddresses(s);
    static const RX mac(QStringLiteral("(?<![0-9A-Fa-f:-])(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:-])"));
    s.replace(mac, QStringLiteral("<mac>"));
    return s;
}

} // namespace

const Context &current()
{
    static const Context context = [] {
        Context c;
        for (const QString &h : {QDir::homePath(), qEnvironmentVariable("USERPROFILE"), qEnvironmentVariable("HOME")}) {
            const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(h));
            // Not a home that is a drive or the root (a service account's):
            // every path would contain it.
            if (h.isEmpty() || clean.size() < 4 || c.homes.contains(clean, Qt::CaseInsensitive))
                continue;
            c.homes << clean;
        }
        c.user = qEnvironmentVariable("USERNAME");
        if (c.user.isEmpty())
            c.user = qEnvironmentVariable("USER");
        if (c.user.isEmpty() && !c.homes.isEmpty())
            c.user = c.homes.first().section(QLatin1Char('/'), -1);
        c.machine = qEnvironmentVariable("COMPUTERNAME");
        if (c.machine.isEmpty())
            c.machine = QSysInfo::machineHostName();
        return c;
    }();
    return context;
}

QString text(const QString &in, const Context &context)
{
    if (in.isEmpty())
        return in;
    if (&context == &current()) {
        static const Compiled compiled(current());
        return redact(in, compiled);
    }
    return redact(in, Compiled(context));
}

QString capped(const QString &line)
{
    if (line.size() <= kLineMax)
        return line;
    return line.left(kLineMax) + QStringLiteral(" ... (cut: %1 characters)").arg(line.size() - kLineMax);
}

void hideDebugUnlessAsked()
{
    if (qEnvironmentVariableIsEmpty("USHELLNT_DEBUG") && qEnvironmentVariableIsEmpty("QT_LOGGING_RULES"))
        QLoggingCategory::setFilterRules(QStringLiteral("*.debug=false"));
}

} // namespace LogRedact
