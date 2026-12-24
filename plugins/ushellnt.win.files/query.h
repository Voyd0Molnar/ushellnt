// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// What is asked of Windows' index (Windows Search SQL), made from what the
// user typed. The index knows no parameters ("?"): the text goes into the
// statement, so every character that means something there is taken out or
// written so that it means itself. Plain Qt Core, so tst_search checks it on
// its own.

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace FilesQuery {

constexpr int kMaxText = 128;
constexpr int kMaxWords = 8;
constexpr int kMaxLimit = 60;

// The typed text on one line, no control characters, one space between words.
inline QString tidy(const QString &text)
{
    QString out;
    for (const QChar c : text.left(kMaxText))
        out += c.category() == QChar::Other_Control || c.category() == QChar::Other_Format ? QLatin1Char(' ') : c;
    return out.simplified();
}

// Its words as CONTAINS takes them: what the index's word breaker makes
// words of. Letters and digits stay, everything else parts words
// ("paragon-gr" is "paragon" and "gr"), so no quote, star or bracket is left.
inline QStringList words(const QString &text)
{
    static const QRegularExpression apart(QStringLiteral("[^\\p{L}\\p{M}\\p{N}]+"));
    return tidy(text).split(apart, Qt::SkipEmptyParts).mid(0, kMaxWords);
}

// `text` inside a LIKE pattern, meaning itself: % _ [ are written [%] [_] [[].
inline QString likeLiteral(const QString &text)
{
    QString out;
    for (const QChar c : text) {
        if (c == QLatin1Char('%') || c == QLatin1Char('_') || c == QLatin1Char('['))
            out += QLatin1Char('[') + QString(c) + QLatin1Char(']');
        else if (c == QLatin1Char('\''))
            out += QLatin1String("''"); // a quote inside a string
        else
            out += c;
    }
    return out;
}

// The statement, or empty when there is nothing to look for. `simple`: only
// the start of the name (for a text the index refuses in CONTAINS).
inline QString sql(const QString &text, int limit, bool simple = false)
{
    const QString whole = tidy(text);
    if (whole.isEmpty())
        return QString();
    QString where = QStringLiteral("System.FileName LIKE '%1%'").arg(likeLiteral(whole));
    const QStringList each = simple ? QStringList() : words(text);
    if (!each.isEmpty()) {
        QStringList all;
        for (const QString &w : each)
            all << QStringLiteral("CONTAINS(System.FileName, '\"%1*\"')").arg(w);
        where = QStringLiteral("(%1 OR (%2))").arg(where, all.join(QStringLiteral(" AND ")));
    }
    return QStringLiteral("SELECT TOP %1 System.ItemUrl FROM SystemIndex WHERE SCOPE='file:' AND %2 "
                          "ORDER BY System.DateModified DESC")
        .arg(qBound(1, limit, kMaxLimit))
        .arg(where);
}

// What programs keep for themselves, not files anyone looks for by name:
// AppData in a user's folder and ProgramData. The index has some of it.
inline bool isProgramData(const QString &path)
{
    static const QRegularExpression inside(QStringLiteral("^[a-z]:\\\\(users\\\\[^\\\\]+\\\\appdata|programdata)(\\\\|$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    return inside.match(path).hasMatch();
}

// "file:C:/Users/Ann/Bills/a.pdf" -> "C:\Users\Ann\Bills\a.pdf"; empty for
// anything that is not a file's address. The index writes the path as it is,
// with no %20.
inline QString pathOf(const QString &itemUrl)
{
    if (!itemUrl.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        return QString();
    QString path = itemUrl.mid(5);
    if (path.startsWith(QLatin1String("///")))
        path = path.mid(3);
    path.replace(QLatin1Char('/'), QLatin1Char('\\'));
    return path;
}

} // namespace FilesQuery
