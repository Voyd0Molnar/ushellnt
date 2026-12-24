// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "yasbimport.h"

#include "layoutio.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSet>

Q_LOGGING_CATEGORY(lcYasb, "ushellnt.yasb")

namespace YasbImport {

namespace {

// ---------------------------------------------------------------- YAML --

// The lines of the file and where the reader is; each block node is read
// at the indentation of its first line.
class Reader
{
public:
    explicit Reader(const QByteArray &text)
    {
        QString s = QString::fromUtf8(text);
        if (s.startsWith(QChar(0xFEFF)))
            s.remove(0, 1);
        s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        s.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        m_lines = s.split(QLatin1Char('\n'));
    }

    QJsonValue document()
    {
        // Directives and one leading "---" are allowed; a second document is not.
        skipBlank();
        while (m_pos < m_lines.size() && m_lines[m_pos].startsWith(QLatin1Char('%'))) {
            ++m_pos;
            skipBlank();
        }
        if (m_pos < m_lines.size() && isMarker(m_lines[m_pos], QLatin1String("---"))) {
            const QString rest = stripComment(m_lines[m_pos].mid(3)).trimmed();
            if (!rest.isEmpty())
                return failAt(m_pos, QStringLiteral("a value on the \"---\" line is not supported"));
            ++m_pos;
        }
        skipBlank();
        if (m_pos >= m_lines.size())
            return QJsonValue(QJsonValue::Null);
        const QJsonValue v = block(0);
        if (!m_error.isEmpty())
            return QJsonValue(QJsonValue::Undefined);
        skipBlank();
        if (m_pos < m_lines.size()) {
            if (isMarker(m_lines[m_pos], QLatin1String("...")))
                return v;
            if (isMarker(m_lines[m_pos], QLatin1String("---")))
                return failAt(m_pos, QStringLiteral("several documents in one file are not supported"));
            return failAt(m_pos, QStringLiteral("this line is indented less than the block it belongs to, or not at all"));
        }
        return v;
    }

    QString error() const { return m_error; }

private:
    QStringList m_lines;
    int m_pos = 0;
    QString m_error;

    static bool isMarker(const QString &line, QLatin1String marker)
    {
        return line.startsWith(marker) && (line.size() == 3 || line.at(3).isSpace());
    }

    QJsonValue failAt(int line, const QString &why)
    {
        if (m_error.isEmpty())
            m_error = QStringLiteral("line %1: %2").arg(line + 1).arg(why);
        return QJsonValue(QJsonValue::Undefined);
    }
    bool failed() const { return !m_error.isEmpty(); }

    static int indentOf(const QString &line)
    {
        int i = 0;
        while (i < line.size() && line.at(i) == QLatin1Char(' '))
            ++i;
        return i;
    }

    // A comment starts with '#' at the start or after a blank, outside quotes.
    static QString stripComment(const QString &text)
    {
        QChar quote;
        for (int i = 0; i < text.size(); ++i) {
            const QChar c = text.at(i);
            if (!quote.isNull()) {
                if (c == quote) {
                    if (quote == QLatin1Char('\'') && i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\''))
                        ++i; // '' inside single quotes
                    else
                        quote = QChar();
                } else if (quote == QLatin1Char('"') && c == QLatin1Char('\\')) {
                    ++i;
                }
                continue;
            }
            if ((c == QLatin1Char('"') || c == QLatin1Char('\'')) && (i == 0 || text.at(i - 1).isSpace()
                                                                        || QStringLiteral("[{,:-").contains(text.at(i - 1))))
                quote = c;
            else if (c == QLatin1Char('#') && (i == 0 || text.at(i - 1).isSpace()))
                return text.left(i);
        }
        return text;
    }

    bool blankAt(int i) const
    {
        const QString t = stripComment(m_lines[i]).trimmed();
        return t.isEmpty();
    }
    void skipBlank()
    {
        while (m_pos < m_lines.size() && blankAt(m_pos))
            ++m_pos;
    }

    // Where the ": " of a "key: value" line is (outside quotes and
    // brackets), or -1.
    static int keyColon(const QString &text)
    {
        QChar quote;
        int depth = 0;
        for (int i = 0; i < text.size(); ++i) {
            const QChar c = text.at(i);
            if (!quote.isNull()) {
                if (c == quote)
                    quote = QChar();
                else if (quote == QLatin1Char('"') && c == QLatin1Char('\\'))
                    ++i;
                continue;
            }
            if ((c == QLatin1Char('"') || c == QLatin1Char('\'')) && i == 0)
                quote = c;
            else if (c == QLatin1Char('[') || c == QLatin1Char('{'))
                ++depth;
            else if (c == QLatin1Char(']') || c == QLatin1Char('}'))
                --depth;
            else if (c == QLatin1Char(':') && depth == 0 && (i + 1 == text.size() || text.at(i + 1).isSpace()))
                return i;
        }
        return -1;
    }

    static bool isSeqItem(const QString &text)
    {
        return text == QLatin1String("-") || text.startsWith(QLatin1String("- "));
    }

    // A refused construct at the start of a value: &anchor, *alias, !tag.
    bool refused(const QString &value, int line)
    {
        if (value.startsWith(QLatin1Char('&')) || value.startsWith(QLatin1Char('*')) || value.startsWith(QLatin1Char('!'))) {
            failAt(line, QStringLiteral("anchors, aliases and tags (&, *, !) are not supported - write the values out in full"));
            return true;
        }
        return false;
    }

    QJsonValue block(int minIndent)
    {
        skipBlank();
        if (m_pos >= m_lines.size())
            return QJsonValue(QJsonValue::Null);
        const QString &line = m_lines[m_pos];
        if (line.contains(QLatin1Char('\t')) && line.left(indentOf(line) + 1).contains(QLatin1Char('\t')))
            return failAt(m_pos, QStringLiteral("tabs are not allowed for indentation"));
        const int ind = indentOf(line);
        if (ind < minIndent)
            return QJsonValue(QJsonValue::Null);
        const QString text = stripComment(line).trimmed();
        if (isSeqItem(text))
            return sequence(ind);
        if (keyColon(text) > 0 || text.startsWith(QLatin1String("? ")))
            return mapping(ind);
        if (refused(text, m_pos))
            return QJsonValue(QJsonValue::Undefined);
        const int at = m_pos++;
        return inlineValue(text, at);
    }

    QJsonValue mapping(int ind)
    {
        QJsonObject map;
        while (!failed()) {
            skipBlank();
            if (m_pos >= m_lines.size())
                break;
            const QString &line = m_lines[m_pos];
            const int i = indentOf(line);
            if (i < ind)
                break;
            if (i > ind)
                return failAt(m_pos, QStringLiteral("this line is indented more than the keys around it"));
            if (i == 0 && (isMarker(line, QLatin1String("---")) || isMarker(line, QLatin1String("..."))))
                break; // the end of the document (the caller says whether another follows)
            const QString text = stripComment(line).trimmed();
            if (isSeqItem(text))
                break; // a sequence at the same indentation ends the mapping
            if (text.startsWith(QLatin1String("? ")))
                return failAt(m_pos, QStringLiteral("complex keys (\"? \") are not supported"));
            const int colon = keyColon(text);
            if (colon <= 0)
                return failAt(m_pos, QStringLiteral("expected \"key: value\""));
            const int at = m_pos;
            const QString keyText = text.left(colon).trimmed();
            if (keyText == QLatin1String("<<"))
                return failAt(at, QStringLiteral("merge keys (<<) are not supported - write the values out in full"));
            if (refused(keyText, at))
                return QJsonValue(QJsonValue::Undefined);
            const QString key = scalarText(keyText, at);
            const QString value = text.mid(colon + 1).trimmed();
            ++m_pos;
            map.insert(key, valueAfterKey(value, ind, at));
        }
        return failed() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(map);
    }

    // The value of "key:" (or "- "): on the same line, a block scalar, or
    // the block under it.
    QJsonValue valueAfterKey(const QString &value, int ind, int at)
    {
        if (value.isEmpty()) {
            skipBlank();
            if (m_pos >= m_lines.size())
                return QJsonValue(QJsonValue::Null);
            const QString &next = m_lines[m_pos];
            const int i = indentOf(next);
            if (i > ind)
                return block(i);
            if (i == ind && isSeqItem(stripComment(next).trimmed()))
                return sequence(ind); // "key:\n- a\n- b"
            return QJsonValue(QJsonValue::Null);
        }
        if (refused(value, at))
            return QJsonValue(QJsonValue::Undefined);
        if (value.startsWith(QLatin1Char('|')) || value.startsWith(QLatin1Char('>')))
            return blockScalar(value, ind, at);
        return inlineValue(value, at);
    }

    QJsonValue sequence(int ind)
    {
        QJsonArray list;
        while (!failed()) {
            skipBlank();
            if (m_pos >= m_lines.size())
                break;
            const QString &line = m_lines[m_pos];
            const int i = indentOf(line);
            if (i < ind)
                break;
            if (i > ind)
                return failAt(m_pos, QStringLiteral("this line is indented more than the items around it"));
            const QString text = stripComment(line).trimmed();
            if (!isSeqItem(text))
                break;
            const int at = m_pos;
            QString rest = line.mid(ind + 1);
            const int pad = indentOf(rest);
            const QString content = stripComment(rest).trimmed();
            if (content.isEmpty()) {
                ++m_pos;
                list.append(valueAfterKey(QString(), ind, at));
                continue;
            }
            if (isSeqItem(content) || keyColon(content) > 0) {
                // "- key: value" or "- - x": the rest of the line is the first
                // line of a block one column right of the dash.
                m_lines[m_pos] = QString(ind + 1 + pad, QLatin1Char(' ')) + rest.mid(pad);
                list.append(block(ind + 1 + pad));
                continue;
            }
            ++m_pos;
            list.append(valueAfterKey(content, ind, at));
        }
        return failed() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(list);
    }

    // | and >, with a chomping indicator (- or +) and an indentation digit.
    QJsonValue blockScalar(const QString &header, int parentIndent, int at)
    {
        const bool folded = header.startsWith(QLatin1Char('>'));
        char chomp = 'c';
        int explicitIndent = 0;
        for (int i = 1; i < header.size(); ++i) {
            const QChar c = header.at(i);
            if (c == QLatin1Char('-'))
                chomp = 's';
            else if (c == QLatin1Char('+'))
                chomp = 'k';
            else if (c.isDigit())
                explicitIndent = c.digitValue();
            else if (!c.isSpace())
                return failAt(at, QStringLiteral("unexpected \"%1\" after a block scalar's | or >").arg(c));
        }
        int contentIndent = explicitIndent > 0 ? parentIndent + explicitIndent : -1;
        QStringList lines;
        while (m_pos < m_lines.size()) {
            const QString &line = m_lines[m_pos];
            if (line.trimmed().isEmpty()) {
                lines.append(QString());
                ++m_pos;
                continue;
            }
            const int i = indentOf(line);
            if (contentIndent < 0)
                contentIndent = i;
            if (i < contentIndent || i <= parentIndent)
                break;
            lines.append(line.mid(contentIndent));
            ++m_pos;
        }
        // Blank lines after the text belong to the chomping, not the text.
        int trailing = 0;
        while (!lines.isEmpty() && lines.constLast().isEmpty()) {
            lines.removeLast();
            ++trailing;
        }
        QString text;
        for (int i = 0; i < lines.size(); ++i) {
            const QString &l = lines.at(i);
            if (i == 0 || !folded) {
                if (i > 0)
                    text += QLatin1Char('\n');
                text += l;
                continue;
            }
            // Folded: lines joined with a blank; an empty line is a line
            // break; more-indented lines keep theirs.
            const QString &prev = lines.at(i - 1);
            if (l.isEmpty()) {
                text += QLatin1Char('\n');
                continue;
            }
            if (!prev.isEmpty())
                text += l.at(0).isSpace() || prev.at(0).isSpace() ? QLatin1Char('\n') : QLatin1Char(' ');
            text += l;
        }
        if (chomp == 'c' && !lines.isEmpty())
            text += QLatin1Char('\n');
        else if (chomp == 'k')
            text += QString(trailing + (lines.isEmpty() ? 0 : 1), QLatin1Char('\n'));
        return text;
    }

    // A value on one line: flow [ ] / { } (which may go on over the next
    // lines until it is closed) or a scalar.
    QJsonValue inlineValue(QString text, int at)
    {
        if (text.startsWith(QLatin1Char('[')) || text.startsWith(QLatin1Char('{'))) {
            while (!balanced(text) && m_pos < m_lines.size())
                text += QLatin1Char(' ') + stripComment(m_lines[m_pos++]).trimmed();
            int i = 0;
            const QJsonValue v = flow(text, &i, at);
            if (failed())
                return QJsonValue(QJsonValue::Undefined);
            skipSpaces(text, &i);
            if (i < text.size())
                return failAt(at, QStringLiteral("unexpected \"%1\" after a closed [ ] or { }").arg(text.mid(i, 10)));
            return v;
        }
        if (text.startsWith(QLatin1Char('"')) || text.startsWith(QLatin1Char('\''))) {
            int i = 0;
            const QString s = quoted(text, &i, at);
            if (failed())
                return QJsonValue(QJsonValue::Undefined);
            if (!text.mid(i).trimmed().isEmpty())
                return failAt(at, QStringLiteral("unexpected text after a quoted value"));
            return s;
        }
        return plain(text);
    }

    static bool balanced(const QString &text)
    {
        int depth = 0;
        QChar quote;
        for (int i = 0; i < text.size(); ++i) {
            const QChar c = text.at(i);
            if (!quote.isNull()) {
                if (c == quote)
                    quote = QChar();
                else if (quote == QLatin1Char('"') && c == QLatin1Char('\\'))
                    ++i;
                continue;
            }
            if (c == QLatin1Char('"') || c == QLatin1Char('\''))
                quote = c;
            else if (c == QLatin1Char('[') || c == QLatin1Char('{'))
                ++depth;
            else if (c == QLatin1Char(']') || c == QLatin1Char('}'))
                --depth;
        }
        return depth <= 0;
    }

    static void skipSpaces(const QString &t, int *i)
    {
        while (*i < t.size() && t.at(*i).isSpace())
            ++*i;
    }

    QJsonValue flow(const QString &t, int *i, int at)
    {
        skipSpaces(t, i);
        if (*i >= t.size())
            return failAt(at, QStringLiteral("a [ ] or { } is not closed"));
        const QChar c = t.at(*i);
        if (c == QLatin1Char('[')) {
            ++*i;
            QJsonArray list;
            for (;;) {
                skipSpaces(t, i);
                if (*i >= t.size())
                    return failAt(at, QStringLiteral("a [ ] is not closed"));
                if (t.at(*i) == QLatin1Char(']')) {
                    ++*i;
                    return list;
                }
                list.append(flow(t, i, at));
                if (failed())
                    return QJsonValue(QJsonValue::Undefined);
                skipSpaces(t, i);
                if (*i < t.size() && t.at(*i) == QLatin1Char(','))
                    ++*i;
                else if (*i < t.size() && t.at(*i) != QLatin1Char(']'))
                    return failAt(at, QStringLiteral("expected \",\" or \"]\""));
            }
        }
        if (c == QLatin1Char('{')) {
            ++*i;
            QJsonObject map;
            for (;;) {
                skipSpaces(t, i);
                if (*i >= t.size())
                    return failAt(at, QStringLiteral("a { } is not closed"));
                if (t.at(*i) == QLatin1Char('}')) {
                    ++*i;
                    return map;
                }
                QString key;
                if (t.at(*i) == QLatin1Char('"') || t.at(*i) == QLatin1Char('\'')) {
                    key = quoted(t, i, at);
                } else {
                    const int start = *i;
                    while (*i < t.size() && t.at(*i) != QLatin1Char(':') && t.at(*i) != QLatin1Char(',') && t.at(*i) != QLatin1Char('}'))
                        ++*i;
                    key = t.mid(start, *i - start).trimmed();
                }
                if (failed())
                    return QJsonValue(QJsonValue::Undefined);
                if (refused(key, at))
                    return QJsonValue(QJsonValue::Undefined);
                skipSpaces(t, i);
                QJsonValue value(QJsonValue::Null);
                if (*i < t.size() && t.at(*i) == QLatin1Char(':')) {
                    ++*i;
                    skipSpaces(t, i);
                    if (*i < t.size() && t.at(*i) != QLatin1Char(',') && t.at(*i) != QLatin1Char('}'))
                        value = flow(t, i, at);
                }
                if (failed())
                    return QJsonValue(QJsonValue::Undefined);
                map.insert(key, value);
                skipSpaces(t, i);
                if (*i < t.size() && t.at(*i) == QLatin1Char(','))
                    ++*i;
                else if (*i < t.size() && t.at(*i) != QLatin1Char('}'))
                    return failAt(at, QStringLiteral("expected \",\" or \"}\""));
            }
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\''))
            return quoted(t, i, at);
        const int start = *i;
        while (*i < t.size() && t.at(*i) != QLatin1Char(',') && t.at(*i) != QLatin1Char(']') && t.at(*i) != QLatin1Char('}'))
            ++*i;
        const QString word = t.mid(start, *i - start).trimmed();
        if (refused(word, at))
            return QJsonValue(QJsonValue::Undefined);
        return plain(word);
    }

    QString quoted(const QString &t, int *i, int at)
    {
        const QChar q = t.at(*i);
        ++*i;
        QString out;
        while (*i < t.size()) {
            const QChar c = t.at(*i);
            if (c == q) {
                if (q == QLatin1Char('\'') && *i + 1 < t.size() && t.at(*i + 1) == QLatin1Char('\'')) {
                    out += q;
                    *i += 2;
                    continue;
                }
                ++*i;
                return out;
            }
            if (q == QLatin1Char('"') && c == QLatin1Char('\\') && *i + 1 < t.size()) {
                const QChar e = t.at(*i + 1);
                *i += 2;
                switch (e.unicode()) {
                case 'n': out += QLatin1Char('\n'); break;
                case 't': out += QLatin1Char('\t'); break;
                case 'r': out += QLatin1Char('\r'); break;
                case '0': out += QChar(0); break;
                case '"': out += QLatin1Char('"'); break;
                case '\\': out += QLatin1Char('\\'); break;
                case '/': out += QLatin1Char('/'); break;
                case ' ': out += QLatin1Char(' '); break;
                case 'x':
                case 'u':
                case 'U': {
                    const int n = e == QLatin1Char('x') ? 2 : e == QLatin1Char('u') ? 4 : 8;
                    bool ok = false;
                    const uint code = t.mid(*i, n).toUInt(&ok, 16);
                    if (!ok || t.mid(*i, n).size() != n) {
                        failAt(at, QStringLiteral("a broken \\%1 escape").arg(e));
                        return QString();
                    }
                    *i += n;
                    const char32_t cp = char32_t(code);
                    out += QString::fromUcs4(&cp, 1);
                    break;
                }
                default:
                    out += QLatin1Char('\\');
                    out += e;
                }
                continue;
            }
            out += c;
            ++*i;
        }
        failAt(at, QStringLiteral("a quoted value is not closed (quotes do not go over lines here)"));
        return QString();
    }

    // A key: quoted or plain, always text.
    QString scalarText(const QString &text, int at)
    {
        if (text.startsWith(QLatin1Char('"')) || text.startsWith(QLatin1Char('\''))) {
            int i = 0;
            return quoted(text, &i, at);
        }
        return text;
    }

    static QJsonValue plain(const QString &text)
    {
        static const QRegularExpression integer(QStringLiteral("^[-+]?[0-9]+$"));
        static const QRegularExpression real(QStringLiteral("^[-+]?([0-9]+\\.[0-9]*|\\.[0-9]+|[0-9]+)([eE][-+]?[0-9]+)?$"));
        const QString t = text.trimmed();
        if (t.isEmpty() || t == QLatin1String("~") || t == QLatin1String("null") || t == QLatin1String("Null") || t == QLatin1String("NULL"))
            return QJsonValue(QJsonValue::Null);
        if (t == QLatin1String("true") || t == QLatin1String("True") || t == QLatin1String("TRUE"))
            return true;
        if (t == QLatin1String("false") || t == QLatin1String("False") || t == QLatin1String("FALSE"))
            return false;
        if (integer.match(t).hasMatch()) {
            bool ok = false;
            const qlonglong n = t.toLongLong(&ok);
            if (ok)
                return double(n);
        }
        if (t.startsWith(QLatin1String("0x"))) {
            bool ok = false;
            const qlonglong n = t.mid(2).toLongLong(&ok, 16);
            if (ok)
                return double(n);
        }
        if (real.match(t).hasMatch())
            return t.toDouble();
        return t;
    }
};

// ------------------------------------------------------------ Mapping --

struct Target
{
    const char *plugin;
    const char *size;
};

// YASB's widget module (the part after "yasb.") → ours.
Target targetFor(const QString &module)
{
    static const QHash<QString, Target> table = {
        {QStringLiteral("clock"), {"ushellnt.widget.clock", "1x1"}},
        {QStringLiteral("cpu"), {"ushellnt.widget.sysmon", "1x1"}},
        {QStringLiteral("memory"), {"ushellnt.widget.sysmon", "1x1"}},
        {QStringLiteral("traffic"), {"ushellnt.widget.sysmon", "1x1"}},
        {QStringLiteral("volume"), {"ushellnt.widget.volume", "1x1"}},
        {QStringLiteral("battery"), {"ushellnt.widget.battery", "1x1"}},
        {QStringLiteral("weather"), {"ushellnt.widget.weather", "1x1"}},
        {QStringLiteral("media"), {"ushellnt.widget.nowplaying", "2x1"}},
        {QStringLiteral("wifi"), {"ushellnt.widget.control", "1x1"}},
        {QStringLiteral("brightness"), {"ushellnt.widget.brightness", "1x1"}},
        {QStringLiteral("disk"), {"ushellnt.widget.disks", "1x1"}},
        {QStringLiteral("systray"), {"ushellnt.widget.tray", "2x1"}},
        {QStringLiteral("language"), {"ushellnt.widget.keyboard", "1x1"}},
        {QStringLiteral("taskbar"), {"ushellnt.widget.apps", "4x1"}},
        {QStringLiteral("apps"), {"ushellnt.widget.apps", "4x1"}},
        {QStringLiteral("komorebi"), {"ushellnt.widget.workspaces", "2x1"}},
        {QStringLiteral("glazewm"), {"ushellnt.widget.workspaces", "2x1"}},
        {QStringLiteral("windows_desktops"), {"ushellnt.widget.workspaces", "2x1"}},
        {QStringLiteral("vpn"), {"ushellnt.widget.vpn", "1x1"}},
    };
    return table.value(module, Target{nullptr, nullptr});
}

QString moduleOf(const QString &type)
{
    // "yasb.clock.ClockWidget" → "clock"; "yasb.komorebi.workspaces.WorkspaceWidget" → "komorebi".
    const QStringList parts = type.split(QLatin1Char('.'));
    if (parts.size() >= 2 && parts.first() == QLatin1String("yasb"))
        return parts.at(1).toLower();
    return QString();
}

QVariantMap entry(const QString &name, const QString &type, const QString &plugin, const QString &note)
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("type"), type},
            {QStringLiteral("plugin"), plugin},
            {QStringLiteral("note"), note},
            {QStringLiteral("mapped"), !plugin.isEmpty()}};
}

// The options of a YASB widget that have an obvious meaning for ours.
QJsonObject settingsFor(const QString &module, const QString &type, const QJsonObject &options, QStringList *notes)
{
    QJsonObject s;
    if (module == QLatin1String("clock")) {
        const QString label = options.value(QStringLiteral("label")).toString();
        if (label.contains(QLatin1String("%I")) || label.contains(QLatin1String("%p")) || label.contains(QLatin1String("%l"))) {
            s.insert(QStringLiteral("format"), QStringLiteral("12h"));
            notes->append(QCoreApplication::translate("YasbImport", "12-hour"));
        } else if (label.contains(QLatin1String("%H"))) {
            s.insert(QStringLiteral("format"), QStringLiteral("24h"));
            notes->append(QCoreApplication::translate("YasbImport", "24-hour"));
        }
        if (label.contains(QLatin1String("%S")) || label.contains(QLatin1String("%X")) || label.contains(QLatin1String("%T"))) {
            s.insert(QStringLiteral("showSeconds"), true);
            notes->append(QCoreApplication::translate("YasbImport", "with seconds"));
        }
        const QJsonArray zones = options.value(QStringLiteral("timezones")).toArray();
        for (const QJsonValue &z : zones) {
            const QString zone = z.toString().trimmed();
            if (!zone.isEmpty()) {
                s.insert(QStringLiteral("timeZone"), zone);
                notes->append(QCoreApplication::translate("YasbImport", "time zone %1").arg(zone));
                break;
            }
        }
    } else if (module == QLatin1String("traffic")) {
        s.insert(QStringLiteral("showNetwork"), true);
        notes->append(QCoreApplication::translate("YasbImport", "network speed"));
    } else if (module == QLatin1String("weather")) {
        const QString place = options.value(QStringLiteral("location")).toString().trimmed();
        if (!place.isEmpty() && place != QLatin1String("auto")) {
            s.insert(QStringLiteral("city"), place);
            notes->append(place);
        }
        const QString units = options.value(QStringLiteral("units")).toString();
        if (units == QLatin1String("metric") || units == QLatin1String("imperial"))
            s.insert(QStringLiteral("units"), units);
        if (options.contains(QStringLiteral("api_key")))
            notes->append(QCoreApplication::translate("YasbImport", "its API key not taken (ours needs none)"));
    } else if (module == QLatin1String("volume") || module == QLatin1String("battery") || module == QLatin1String("brightness")) {
        const QString label = options.value(QStringLiteral("label")).toString();
        if (label.contains(QLatin1String("{volume}")) || label.contains(QLatin1String("{percent}"))
            || label.contains(QLatin1String("{level}")) || label.contains(QLatin1String("{brightness}")))
            s.insert(QStringLiteral("showPercent"), true);
    } else if (module == QLatin1String("taskbar")) {
        s.insert(QStringLiteral("style"), QStringLiteral("taskbar"));
        notes->append(QCoreApplication::translate("YasbImport", "as a taskbar"));
    } else if (module == QLatin1String("disk")) {
        const QString volume = options.value(QStringLiteral("volume_label")).toString().trimmed();
        if (volume.size() == 1 && volume.at(0).isLetter())
            s.insert(QStringLiteral("mountPoint"), volume.toUpper() + QStringLiteral(":\\"));
    } else if (module == QLatin1String("wifi")) {
        notes->append(QCoreApplication::translate("YasbImport", "Wi-Fi is in the Control Center"));
    } else if (module == QLatin1String("komorebi") && !type.contains(QLatin1String("workspace"), Qt::CaseInsensitive)) {
        // komorebi's active layout or stack: no counterpart (handled by the caller)
    }
    return s;
}

// A plain colour from CSS: #rgb, #rrggbb, #rrggbbaa, rgb(), rgba().
QColor cssColour(const QString &value)
{
    const QString v = value.trimmed().toLower();
    static const QRegularExpression hex(QStringLiteral("^#([0-9a-f]{3}|[0-9a-f]{6}|[0-9a-f]{8})$"));
    if (hex.match(v).hasMatch()) {
        if (v.size() == 9) // CSS puts the alpha last, Qt first
            return QColor::fromString(QStringLiteral("#") + v.mid(7, 2) + v.mid(1, 6));
        return QColor::fromString(v);
    }
    static const QRegularExpression rgb(QStringLiteral("^rgba?\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*(?:,\\s*([0-9.]+%?)\\s*)?\\)$"));
    const auto m = rgb.match(v);
    if (m.hasMatch()) {
        QColor c(qBound(0, m.captured(1).toInt(), 255), qBound(0, m.captured(2).toInt(), 255), qBound(0, m.captured(3).toInt(), 255));
        if (!m.captured(4).isEmpty()) {
            QString a = m.captured(4);
            const bool percent = a.endsWith(QLatin1Char('%'));
            double alpha = percent ? a.chopped(1).toDouble() / 100.0 : a.toDouble();
            c.setAlphaF(float(qBound(0.0, alpha, 1.0)));
        }
        return c;
    }
    return QColor();
}

// The bar's background and text colour from styles.css: the rule for the
// bar's class (".yasb-bar" unless the bar names another), when they are
// plain colours. Gradients, variables and images are skipped.
QJsonObject schemeFrom(const QByteArray &css, const QString &barClass, QStringList *notes)
{
    if (css.isEmpty())
        return {};
    QString text = QString::fromUtf8(css);
    static const QRegularExpression comments(QStringLiteral("/\\*.*?\\*/"), QRegularExpression::DotMatchesEverythingOption);
    text.remove(comments);
    const QRegularExpression rule(QStringLiteral("(^|[\\s,}])\\.%1\\s*\\{([^}]*)\\}").arg(QRegularExpression::escape(barClass)));
    const auto m = rule.match(text);
    if (!m.hasMatch())
        return {};
    const QString body = m.captured(2);
    static const QRegularExpression bgRe(QStringLiteral("(?:^|;)\\s*background(?:-color)?\\s*:\\s*([^;]+)"));
    static const QRegularExpression fgRe(QStringLiteral("(?:^|;)\\s*color\\s*:\\s*([^;]+)"));
    const auto bgm = bgRe.match(body);
    const auto fgm = fgRe.match(body);
    const QColor bg = bgm.hasMatch() ? cssColour(bgm.captured(1).remove(QLatin1String("!important"))) : QColor();
    const QColor fg = fgm.hasMatch() ? cssColour(fgm.captured(1).remove(QLatin1String("!important"))) : QColor();
    if (!bg.isValid()) {
        if (bgm.hasMatch())
            notes->append(QCoreApplication::translate("YasbImport", "The bar's background in styles.css is not a plain colour: the theme's colours stay."));
        return {};
    }
    QJsonObject set{{QStringLiteral("surface"), bg.name(QColor::HexArgb)},
                    {QStringLiteral("background"), QColor(bg.red(), bg.green(), bg.blue()).name()}};
    if (fg.isValid())
        set.insert(QStringLiteral("text"), fg.name(QColor::HexArgb));
    const bool dark = bg.lightnessF() < 0.5;
    notes->append(QCoreApplication::translate("YasbImport", "The bar's colours come from styles.css."));
    return {{QStringLiteral("name"), QStringLiteral("From YASB")},
            {QStringLiteral("source"), QStringLiteral("styles.css of a YASB configuration")},
            {dark ? QStringLiteral("dark") : QStringLiteral("light"), set}};
}

QString idFrom(const QString &name, QSet<QString> *used)
{
    QString base;
    for (const QChar c : name.toLower())
        base += c.isLetterOrNumber() && c.unicode() < 128 ? c : QLatin1Char('-');
    while (base.contains(QLatin1String("--")))
        base.replace(QLatin1String("--"), QLatin1String("-"));
    base = QStringLiteral("yasb-") + base;
    if (base.endsWith(QLatin1Char('-')))
        base.chop(1);
    QString id = base;
    for (int n = 2; used->contains(id); ++n)
        id = QStringLiteral("%1-%2").arg(base).arg(n);
    used->insert(id);
    return id;
}

} // namespace

QJsonValue parseYaml(const QByteArray &text, QString *error)
{
    Reader reader(text);
    const QJsonValue v = reader.document();
    if (error)
        *error = reader.error();
    return reader.error().isEmpty() ? v : QJsonValue(QJsonValue::Undefined);
}

int Result::mappedCount() const
{
    int n = 0;
    for (const QVariant &w : widgets)
        n += w.toMap().value(QStringLiteral("mapped")).toBool();
    return n;
}

int Result::unmappedCount() const
{
    return int(widgets.size()) - mappedCount();
}

QStringList Result::summary() const
{
    QStringList mapped, unmapped;
    for (const QVariant &v : widgets) {
        const QVariantMap w = v.toMap();
        const QString note = w.value(QStringLiteral("note")).toString();
        const QString line = w.value(QStringLiteral("mapped")).toBool()
                                 ? QStringLiteral("%1 -> %2").arg(w.value(QStringLiteral("name")).toString(), w.value(QStringLiteral("plugin")).toString())
                                 : w.value(QStringLiteral("name")).toString();
        (w.value(QStringLiteral("mapped")).toBool() ? mapped : unmapped)
            .append(note.isEmpty() ? line : QStringLiteral("%1 (%2)").arg(line, note));
    }
    QStringList out;
    if (!mapped.isEmpty())
        out << QStringLiteral("mapped: ") + mapped.join(QStringLiteral("; "));
    if (!unmapped.isEmpty())
        out << QStringLiteral("no counterpart, not imported: ") + unmapped.join(QStringLiteral("; "));
    out << notes;
    return out;
}

bool convert(const QJsonObject &config, const QByteArray &css, Result *out, QString *error)
{
    Result r;
    const QJsonObject bars = config.value(QStringLiteral("bars")).toObject();
    const QJsonObject widgets = config.value(QStringLiteral("widgets")).toObject();
    if (bars.isEmpty()) {
        if (error)
            *error = QStringLiteral("no bars in it (\"bars:\") - is it YASB's config.yaml?");
        return false;
    }
    if (config.contains(QStringLiteral("komorebi")) || config.contains(QStringLiteral("whkd")))
        r.notes << QCoreApplication::translate("YasbImport", "The commands that start komorebi or whkd are not imported and not run.");

    QSet<QString> used;
    QString barClass;
    // Bars in the file's order (QJsonObject sorts its keys: YASB names them,
    // so the order only matters for which edge comes first).
    for (auto it = bars.begin(); it != bars.end(); ++it) {
        const QJsonObject bar = it.value().toObject();
        const QString barName = it.key();
        if (bar.contains(QStringLiteral("enabled")) && !bar.value(QStringLiteral("enabled")).toBool(true)) {
            r.notes << QCoreApplication::translate("YasbImport", "The bar “%1” is turned off in YASB: left out.").arg(barName);
            continue;
        }
        if (barClass.isEmpty())
            barClass = bar.value(QStringLiteral("class_name")).toString(QStringLiteral("yasb-bar"));
        const QString position = bar.value(QStringLiteral("alignment")).toObject().value(QStringLiteral("position")).toString(QStringLiteral("top")).toLower();
        const bool bottom = position == QLatin1String("bottom");
        const QJsonObject flags = bar.value(QStringLiteral("window_flags")).toObject();
        const QString mode = flags.contains(QStringLiteral("windows_app_bar")) && !flags.value(QStringLiteral("windows_app_bar")).toBool()
                                 ? QStringLiteral("overlay")
                                 : QStringLiteral("reserve");
        const QJsonValue h = bar.value(QStringLiteral("dimensions")).toObject().value(QStringLiteral("height"));
        const int height = h.isDouble() ? h.toInt() : h.toString().remove(QLatin1String("px")).trimmed().toInt();

        QJsonObject settings;
        if (bottom)
            settings.insert(QStringLiteral("style"), QStringLiteral("bar")); // along the whole edge, as YASB's
        if (height > 0)
            settings.insert(QStringLiteral("height"), qBound(16, height, bottom ? 128 : 64));

        // The slots, and the screens it is on: one bar of ours per named screen.
        QJsonObject slotMap;
        const QJsonObject yw = bar.value(QStringLiteral("widgets")).toObject();
        const QList<QPair<QString, QString>> sides = {{QStringLiteral("left"), QStringLiteral("start")},
                                                      {QStringLiteral("center"), QStringLiteral("center")},
                                                      {QStringLiteral("right"), QStringLiteral("end")}};
        QString sysmonId; // cpu, memory and traffic share one sysmon per bar
        int sysmonSlot = -1;
        QString sysmonSide;
        for (const auto &side : sides) {
            QJsonArray list;
            for (const QJsonValue &v : yw.value(side.first).toArray()) {
                const QString name = v.toString();
                if (name.isEmpty())
                    continue;
                const QJsonObject def = widgets.value(name).toObject();
                const QString type = def.value(QStringLiteral("type")).toString();
                const QString module = moduleOf(type);
                if (def.isEmpty()) {
                    r.widgets << entry(name, QString(), QString(), QCoreApplication::translate("YasbImport", "not defined under “widgets”"));
                    continue;
                }
                if (module == QLatin1String("custom")) {
                    r.widgets << entry(name, type, QString(), QCoreApplication::translate("YasbImport", "a custom widget: not imported, its commands not run"));
                    continue;
                }
                const bool komorebiOther = module == QLatin1String("komorebi") && !type.contains(QLatin1String("workspace"), Qt::CaseInsensitive);
                const Target t = komorebiOther ? Target{nullptr, nullptr} : targetFor(module);
                if (!t.plugin) {
                    const QString why = module == QLatin1String("power_menu") ? QCoreApplication::translate("YasbImport", "no counterpart: the power options are in Start")
                                        : module == QLatin1String("active_window") ? QCoreApplication::translate("YasbImport", "no counterpart: the open windows are on the apps widget")
                                        : module == QLatin1String("home") ? QCoreApplication::translate("YasbImport", "no counterpart: Start is on the apps widget")
                                                                           : QCoreApplication::translate("YasbImport", "no counterpart");
                    r.widgets << entry(name, type, QString(), why);
                    continue;
                }
                QStringList notes;
                const QJsonObject s = settingsFor(module, type, def.value(QStringLiteral("options")).toObject(), &notes);
                const QString plugin = QString::fromLatin1(t.plugin);
                if (plugin == QLatin1String("ushellnt.widget.sysmon") && !sysmonId.isEmpty()) {
                    // Into the gauges already on this bar.
                    QJsonArray target = slotMap.value(sysmonSide).toArray();
                    if (sysmonSide == side.second)
                        target = list;
                    QJsonObject w = target.at(sysmonSlot).toObject();
                    QJsonObject ws = w.value(QStringLiteral("settings")).toObject();
                    for (auto k = s.begin(); k != s.end(); ++k)
                        ws.insert(k.key(), k.value());
                    if (!ws.isEmpty())
                        w.insert(QStringLiteral("settings"), ws);
                    target.replace(sysmonSlot, w);
                    if (sysmonSide == side.second)
                        list = target;
                    else
                        slotMap.insert(sysmonSide, target);
                    notes.prepend(QCoreApplication::translate("YasbImport", "in the same gauges"));
                    r.widgets << entry(name, type, plugin, notes.join(QStringLiteral(", ")));
                    continue;
                }
                QJsonObject w{{QStringLiteral("id"), idFrom(name, &used)},
                              {QStringLiteral("plugin"), plugin},
                              {QStringLiteral("size"), QString::fromLatin1(t.size)}};
                if (!s.isEmpty())
                    w.insert(QStringLiteral("settings"), s);
                if (plugin == QLatin1String("ushellnt.widget.sysmon")) {
                    sysmonId = w.value(QStringLiteral("id")).toString();
                    sysmonSlot = int(list.size());
                    sysmonSide = side.second;
                }
                list.append(w);
                r.widgets << entry(name, type, plugin, notes.join(QStringLiteral(", ")));
            }
            if (!list.isEmpty())
                slotMap.insert(side.second, list);
        }

        QJsonArray screens = bar.value(QStringLiteral("screens")).toArray();
        if (bar.value(QStringLiteral("screens")).isString())
            screens = QJsonArray{bar.value(QStringLiteral("screens"))};
        QStringList names;
        for (const QJsonValue &s : screens)
            if (!s.toString().trimmed().isEmpty())
                names << s.toString().trimmed();
        if (names.isEmpty() || names.contains(QStringLiteral("*")))
            names = QStringList{QStringLiteral("all")};
        else if (names.contains(QStringLiteral("primary"), Qt::CaseInsensitive))
            names = QStringList{QStringLiteral("primary")};
        for (const QString &screen : std::as_const(names)) {
            QJsonObject surface{{QStringLiteral("plugin"), bottom ? QStringLiteral("ushellnt.dock") : QStringLiteral("ushellnt.menubar")},
                                {QStringLiteral("edge"), bottom ? QStringLiteral("bottom") : QStringLiteral("top")},
                                {QStringLiteral("screens"), screen},
                                {QStringLiteral("mode"), mode},
                                {QStringLiteral("slots"), slotMap}};
            if (!settings.isEmpty())
                surface.insert(QStringLiteral("settings"), settings);
            r.surfaces.append(surface);
        }
        if (position != QLatin1String("top") && position != QLatin1String("bottom"))
            r.notes << QCoreApplication::translate("YasbImport", "The bar “%1” is on the %2 edge in YASB: ours is at the top.").arg(barName, position);
    }
    if (r.surfaces.isEmpty()) {
        if (error)
            *error = QStringLiteral("every bar in it is turned off");
        return false;
    }
    r.scheme = schemeFrom(css, barClass.isEmpty() ? QStringLiteral("yasb-bar") : barClass, &r.notes);
    if (out)
        *out = r;
    return true;
}

bool importFile(const QString &path, bool trial, Result *out, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("cannot read %1").arg(QDir::toNativeSeparators(path)));
    if (f.size() > 4 * 1024 * 1024)
        return fail(QStringLiteral("%1 is too big for a YASB configuration").arg(QDir::toNativeSeparators(path)));
    QString why;
    const QJsonValue doc = parseYaml(f.readAll(), &why);
    if (!why.isEmpty())
        return fail(QStringLiteral("%1, %2").arg(QFileInfo(path).fileName(), why));
    if (!doc.isObject())
        return fail(QStringLiteral("%1 is not a YASB configuration").arg(QDir::toNativeSeparators(path)));
    QByteArray css;
    QFile styles(QFileInfo(path).dir().filePath(QStringLiteral("styles.css")));
    if (styles.size() < 4 * 1024 * 1024 && styles.open(QIODevice::ReadOnly))
        css = styles.readAll();
    Result r;
    if (!convert(doc.toObject(), css, &r, &why))
        return fail(why);

    QJsonObject values{{QStringLiteral("surfaces"), r.surfaces}};
    if (!r.scheme.isEmpty()) {
        const QString name = LayoutIO::addColors(QStringLiteral("from-yasb"), QJsonDocument(r.scheme).toJson(QJsonDocument::Indented));
        if (!name.isEmpty())
            values.insert(QStringLiteral("colors"), name);
    }
    if (!LayoutIO::apply(values, QCoreApplication::translate("YasbImport", "Bars from YASB"), trial, &why))
        return fail(why);
    qCInfo(lcYasb).noquote() << "bars imported from" << path << "-" << r.mappedCount() << "widget(s) mapped,"
                             << r.unmappedCount() << "without a counterpart";
    if (out)
        *out = r;
    return true;
}

QString defaultFolder()
{
    const QString own = qEnvironmentVariable("YASB_CONFIG_HOME");
    if (!own.isEmpty())
        return own;
    return QDir(QDir::homePath()).filePath(QStringLiteral(".config/yasb"));
}

} // namespace YasbImport
