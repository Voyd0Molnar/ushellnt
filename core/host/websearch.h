// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// "Search the web" from the shell's search: in the user's own browser, with
// the search engine they chose there. The browser is started with what it
// takes for that; one the shell does not know gets an address instead.
// Plain Qt Core, so tst_search checks it on its own.

#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

namespace WebSearch {

// What is searched for: one line, not too long for a command line.
inline QString tidy(const QString &text)
{
    return text.simplified().left(500);
}

// The arguments that make this browser search for `text`, or empty when the
// shell does not know how. Chromium's browsers search for what follows "? ";
// Firefox and its kin have -search. The text is one argument and never the
// first letters of one, so it cannot be read as a switch.
inline QStringList arguments(const QString &browserExe, const QString &text)
{
    const QString what = tidy(text);
    if (what.isEmpty())
        return {};
    const QString exe = QFileInfo(QString(browserExe).replace(QLatin1Char('\\'), QLatin1Char('/'))).completeBaseName().toLower();
    static const QStringList chromium{QStringLiteral("msedge"),  QStringLiteral("chrome"),  QStringLiteral("chromium"),
                                      QStringLiteral("brave"),   QStringLiteral("vivaldi"), QStringLiteral("opera"),
                                      QStringLiteral("thorium")};
    static const QStringList gecko{QStringLiteral("firefox"), QStringLiteral("librewolf"), QStringLiteral("waterfox"),
                                   QStringLiteral("floorp"),  QStringLiteral("zen")};
    if (chromium.contains(exe))
        return {QStringLiteral("? ") + what};
    if (gecko.contains(exe))
        return {QStringLiteral("-search"), what};
    return {};
}

// For any other browser: an address, with an engine that keeps no profile.
inline QUrl address(const QString &text)
{
    QUrl url(QStringLiteral("https://duckduckgo.com/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), QString::fromLatin1(QUrl::toPercentEncoding(tidy(text))));
    url.setQuery(query);
    return url;
}

} // namespace WebSearch
