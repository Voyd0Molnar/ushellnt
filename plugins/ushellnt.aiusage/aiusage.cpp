// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of aiusage/1.0 and 1.1: tokens used this month per AI service and
// model - Claude Code and Codex from their local logs, the OpenAI and
// Anthropic APIs with the user's admin key (apiusage.cpp) - and the plan's
// limits Codex writes into its logs.
//
// Sources:
//   claude-code  the local logs Claude Code keeps, one JSON line per message
//                in <config>/projects/**/*.jsonl, <config> being
//                $CLAUDE_CONFIG_DIR, ~/.claude or ~/.config/claude (the same
//                on Windows, under the user's profile). Only the counts are
//                taken from an answer's line: the message id, the model, the
//                "usage" object and the time. The line is not parsed as a
//                whole, so the prompt and the answer are never read into
//                anything. The same answer can be written more than once
//                (once per part, again in a resumed session): it counts once,
//                by its id. Logs are read where they grew since the last time,
//                on a thread of their own, on start, every five minutes and on
//                refresh(). No cost and no limit: the logs have neither.
//   codex        Codex CLI (and the Codex app, which writes the same) keeps
//                one JSON line per event in <home>/sessions/YYYY/MM/DD/
//                rollout-*.jsonl and <home>/archived_sessions, <home> being
//                $CODEX_HOME or ~/.codex. Each answer has a
//                "token_usage_record" line with its response_id and "usage"
//                (input_tokens counts the cached ones too: they are taken
//                off); the model comes from the turn's "turn_context" line
//                before it. Only those lines are looked at, and of them only
//                the id, the counts, the model and the time. A forked or
//                resumed session copies records: an answer counts once, by its
//                response_id. Read the same way as Claude Code's logs. Older
//                Codex versions that write no "token_usage_record" are not
//                counted: their "token_count" events ("info": {
//                "total_token_usage", "last_token_usage" }) carry no answer's
//                id to count each once by (a resumed session copies them), so
//                counting them would count twice. A log of this month with
//                such events and no record at all is from one of them: a row
//                "codex:" in state "error" says the version is too old
//                (detailId "aiusage.codexTooOld"); its limits still count.
//                Codex also writes the plan's limits as it last heard them,
//                "rate_limits": { "primary": { "used_percent",
//                "window_minutes", "resets_at" (unix seconds; older versions
//                "resets_in_seconds" from the line's time) }, "secondary":
//                ... } - the five hours and the week. The newest such line
//                of any log wins; a window that has started again since
//                counts as 0 % used. TODO(verify in the VM against a real
//                Codex log): the key names, taken from Codex's own
//                RateLimitSnapshot.
//   API keys     the OpenAI and Anthropic APIs, with an organisation's admin
//                key from the core's secrets store: apiusage.cpp. Only
//                there are network calls.
//
// USHELLNT_AIUSAGE_FAKE names a folder that stands in for tests: it is read
// as the Claude Code projects folder. USHELLNT_AIUSAGE_CODEX_FAKE does the
// same for the Codex home; with only the first set, Codex is not read.

#include <ushellnt/provider.h>
#include <ushellnt/pace.h>

#include "apiusage.h"
#include "rep_aiusage_1_0_source.h"
#include "rep_aiusage_1_1_source.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRemoteObjectHostBase>
#include <QThread>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace {

// One answer's counts.
struct Answer
{
    QString service; // "claude-code" or "codex"
    QString model;
    qint64 input = 0, output = 0, cacheRead = 0, cacheWrite = 0;
    QDateTime at;
};

// The same answer written twice: a part written while the answer was still
// coming can carry smaller counts than the last one, so keep the largest.
void merge(QHash<QByteArray, Answer> &into, const QByteArray &id, const Answer &a)
{
    auto it = into.find(id);
    if (it == into.end()) {
        into.insert(id, a);
        return;
    }
    it->input = qMax(it->input, a.input);
    it->output = qMax(it->output, a.output);
    it->cacheRead = qMax(it->cacheRead, a.cacheRead);
    it->cacheWrite = qMax(it->cacheWrite, a.cacheWrite);
    it->at = qMax(it->at, a.at);
}

// One of a plan's limits, as Codex last heard it.
struct Limit
{
    double usedPercent = 0;
    int windowMinutes = 0;
    QDateTime resetsAt;
};

// What was read from one log file so far.
struct LogFile
{
    QDateTime modified;
    qint64 offset = 0; // read up to here; the logs only grow
    QHash<QByteArray, Answer> answers; // by message id
    QString model; // Codex: the model of the turn read last
    QDateTime limitsAt; // Codex: the newest "rate_limits" in it
    QList<Limit> limits;
    bool codex = false;
    bool records = false;     // Codex: a "token_usage_record" in it
    bool usageEvents = false; // Codex: a "token_count" event with counts in it
};

// The services read from local logs: the folders to search and the names.
struct Source
{
    QString service, name;
    QStringList folders;
};

QStringList claudeProjectFolders()
{
    const QString fake = qEnvironmentVariable("USHELLNT_AIUSAGE_FAKE");
    if (!fake.isEmpty())
        return {fake};
    QStringList configs;
    if (!qEnvironmentVariableIsEmpty("CLAUDE_CONFIG_DIR"))
        configs << qEnvironmentVariable("CLAUDE_CONFIG_DIR");
    configs << QDir::homePath() + QStringLiteral("/.claude") << QDir::homePath() + QStringLiteral("/.config/claude");
    QStringList folders;
    for (const QString &c : std::as_const(configs)) {
        const QString p = QDir(c).absoluteFilePath(QStringLiteral("projects"));
        if (QFileInfo(p).isDir() && !folders.contains(p))
            folders << p;
    }
    return folders;
}

QStringList codexFolders()
{
    QString home = qEnvironmentVariable("USHELLNT_AIUSAGE_CODEX_FAKE");
    if (home.isEmpty() && !qEnvironmentVariableIsEmpty("USHELLNT_AIUSAGE_FAKE"))
        return {}; // a test of the Claude logs: not the user's Codex
    if (home.isEmpty())
        home = qEnvironmentVariable("CODEX_HOME");
    if (home.isEmpty())
        home = QDir::homePath() + QStringLiteral("/.codex");
    QStringList folders;
    for (const char *sub : {"sessions", "archived_sessions"}) {
        const QString p = QDir(home).absoluteFilePath(QLatin1String(sub));
        if (QFileInfo(p).isDir())
            folders << p;
    }
    return folders;
}

// The value of a JSON string that starts right after the opening quote at
// `from`, unescaped only as far as ids, model names and times need.
QByteArray stringAt(const QByteArray &line, qsizetype from)
{
    QByteArray out;
    for (qsizetype i = from; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"')
            return out;
        if (c == '\\' && i + 1 < line.size())
            ++i;
        out.append(line[i]);
    }
    return QByteArray(); // not closed: a line cut short
}

// The first `"key":"value"` at or after `from`: the value, or empty.
QByteArray stringField(const QByteArray &line, const QByteArray &key, qsizetype from, bool last = false)
{
    const QByteArray needle = '"' + key + "\":\"";
    const qsizetype at = last ? line.lastIndexOf(needle) : line.indexOf(needle, from);
    return at < 0 || at < from ? QByteArray() : stringAt(line, at + needle.size());
}

// The JSON object that starts at `from` ('{'), as text, or empty.
QByteArray objectAt(const QByteArray &line, qsizetype from)
{
    if (from < 0 || from >= line.size() || line[from] != '{')
        return QByteArray();
    int depth = 0;
    bool inString = false;
    for (qsizetype i = from; i < line.size(); ++i) {
        const char c = line[i];
        if (inString) {
            if (c == '\\')
                ++i;
            else if (c == '"')
                inString = false;
        } else if (c == '"') {
            inString = true;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}' && --depth == 0) {
            return line.mid(from, i - from + 1);
        }
    }
    return QByteArray();
}

// One line of a Claude Code log: an answer's id and counts, when it is one.
// Its keys come in a known order: "message":{"id", ..., "model", "content",
// ..., "usage":{...}}, ..., "timestamp" last. Only those are looked at.
bool readAnswer(const QByteArray &line, QByteArray *id, Answer *a)
{
    if (!line.contains("\"type\":\"assistant\""))
        return false;
    const qsizetype message = line.indexOf("\"message\":{");
    if (message < 0)
        return false;
    *id = stringField(line, "id", message);
    a->service = QStringLiteral("claude-code");
    a->model = QString::fromUtf8(stringField(line, "model", message));
    const qsizetype usageKey = line.indexOf("\"usage\":", message);
    if (id->isEmpty() || a->model.isEmpty() || a->model.startsWith(u'<') || usageKey < 0) // "<synthetic>": no model ran
        return false;
    qsizetype brace = usageKey + 8;
    while (brace < line.size() && line[brace] == ' ')
        ++brace;
    const QJsonObject usage = QJsonDocument::fromJson(objectAt(line, brace)).object();
    a->input = usage.value(QLatin1String("input_tokens")).toInteger();
    a->output = usage.value(QLatin1String("output_tokens")).toInteger();
    a->cacheRead = usage.value(QLatin1String("cache_read_input_tokens")).toInteger();
    a->cacheWrite = usage.value(QLatin1String("cache_creation_input_tokens")).toInteger();
    a->at = QDateTime::fromString(QString::fromLatin1(stringField(line, "timestamp", 0, true)), Qt::ISODateWithMs);
    return a->at.isValid() && (a->input || a->output || a->cacheRead || a->cacheWrite);
}

// One line of a Codex rollout log. A "turn_context" line sets *model (its
// first "model" key is the turn's own; strings inside it are escaped, so a
// quoted "model" in instructions cannot match). A "token_usage_record" line
// is an answer: its response_id and the counts of its "usage".
bool readCodexLine(const QByteArray &line, QString *model, QByteArray *id, Answer *a)
{
    if (line.contains("\"type\":\"turn_context\"")) {
        const qsizetype payload = line.indexOf("\"payload\":{");
        const QByteArray m = payload < 0 ? QByteArray() : stringField(line, "model", payload);
        if (!m.isEmpty())
            *model = QString::fromUtf8(m);
        return false;
    }
    if (!line.contains("\"type\":\"token_usage_record\""))
        return false;
    *id = stringField(line, "response_id", 0);
    const qsizetype usageKey = line.indexOf("\"usage\":");
    if (id->isEmpty() || usageKey < 0)
        return false;
    qsizetype brace = usageKey + 8;
    while (brace < line.size() && line[brace] == ' ')
        ++brace;
    const QJsonObject usage = QJsonDocument::fromJson(objectAt(line, brace)).object();
    a->service = QStringLiteral("codex");
    a->model = model->isEmpty() ? QStringLiteral("unknown") : *model;
    a->cacheRead = usage.value(QLatin1String("cached_input_tokens")).toInteger();
    a->input = qMax<qint64>(0, usage.value(QLatin1String("input_tokens")).toInteger() - a->cacheRead);
    a->output = usage.value(QLatin1String("output_tokens")).toInteger();
    a->cacheWrite = usage.value(QLatin1String("cache_write_input_tokens")).toInteger();
    a->at = QDateTime::fromString(QString::fromLatin1(stringField(line, "timestamp", 0)), Qt::ISODateWithMs);
    return a->at.isValid() && (a->input || a->output || a->cacheRead || a->cacheWrite);
}

// What a window is called: "5 hours", "week", ... (the widget names it in
// the UI language from windowMinutes; this is for anything else).
QString windowName(int minutes)
{
    if (minutes <= 0)
        return QStringLiteral("limit");
    if (minutes % 10080 == 0)
        return minutes == 10080 ? QStringLiteral("week") : QStringLiteral("%1 weeks").arg(minutes / 10080);
    if (minutes % 1440 == 0)
        return minutes == 1440 ? QStringLiteral("day") : QStringLiteral("%1 days").arg(minutes / 1440);
    if (minutes % 60 == 0)
        return minutes == 60 ? QStringLiteral("hour") : QStringLiteral("%1 hours").arg(minutes / 60);
    return QStringLiteral("%1 minutes").arg(minutes);
}

// A Codex line's "rate_limits" object, when it has one: the line's time
// and the windows in it. Only that object is parsed (an escaped
// "rate_limits" inside a prompt's text cannot match the needle).
bool readRateLimits(const QByteArray &line, QDateTime *at, QList<Limit> *out)
{
    const qsizetype key = line.indexOf("\"rate_limits\":");
    if (key < 0)
        return false;
    qsizetype brace = key + 14;
    while (brace < line.size() && line[brace] == ' ')
        ++brace;
    const QJsonObject limits = QJsonDocument::fromJson(objectAt(line, brace)).object();
    if (limits.isEmpty())
        return false;
    *at = QDateTime::fromString(QString::fromLatin1(stringField(line, "timestamp", 0)), Qt::ISODateWithMs);
    if (!at->isValid())
        return false;
    out->clear();
    for (const char *name : {"primary", "secondary"}) {
        const QJsonObject w = limits.value(QLatin1String(name)).toObject();
        if (!w.contains(QLatin1String("used_percent")))
            continue;
        Limit l;
        l.usedPercent = qBound(0.0, w.value(QLatin1String("used_percent")).toDouble(), 100.0);
        l.windowMinutes = w.value(QLatin1String("window_minutes")).toInt();
        const QJsonValue resetsAt = w.value(QLatin1String("resets_at"));
        if (resetsAt.isDouble())
            l.resetsAt = QDateTime::fromSecsSinceEpoch(qint64(resetsAt.toDouble()), QTimeZone::utc());
        else if (resetsAt.isString())
            l.resetsAt = QDateTime::fromString(resetsAt.toString(), Qt::ISODateWithMs);
        else if (w.contains(QLatin1String("resets_in_seconds")))
            l.resetsAt = at->addSecs(qint64(w.value(QLatin1String("resets_in_seconds")).toDouble()));
        out->append(l);
    }
    return !out->isEmpty();
}

// The limits as aiusage/1.1 has them, the fullest first; a window that
// started again since counts as unused.
QVariantList limitList(const QList<Limit> &limits)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QVariantList out;
    for (const Limit &l : limits) {
        const bool over = l.resetsAt.isValid() && l.resetsAt <= now;
        out.append(QVariantMap{{QStringLiteral("name"), windowName(l.windowMinutes)},
                               {QStringLiteral("kind"), QStringLiteral("percent")},
                               {QStringLiteral("limit"), 100.0},
                               {QStringLiteral("used"), over ? 0.0 : l.usedPercent},
                               {QStringLiteral("windowMinutes"), l.windowMinutes},
                               {QStringLiteral("resetsAt"), over ? QDateTime() : l.resetsAt}});
    }
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        return x.value(QStringLiteral("used")).toDouble() / x.value(QStringLiteral("limit")).toDouble()
               > y.value(QStringLiteral("used")).toDouble() / y.value(QStringLiteral("limit")).toDouble();
    });
    return out;
}

// A row's 1.0 keys and limitPercent from its 1.1 "limits": the fullest one.
void fillFullest(QVariantMap &row)
{
    const QVariantList limits = row.value(QStringLiteral("limits")).toList();
    if (limits.isEmpty())
        return;
    const QVariantMap l = limits.first().toMap();
    const QString kind = l.value(QStringLiteral("kind")).toString();
    const double limit = l.value(QStringLiteral("limit")).toDouble();
    const double used = l.value(QStringLiteral("used")).toDouble();
    row.insert(QStringLiteral("limit"), limit);
    row.insert(QStringLiteral("used"), used);
    row.insert(QStringLiteral("unit"), kind == QLatin1String("cost") ? QStringLiteral("usd") : kind);
    row.insert(QStringLiteral("resetsAt"), l.value(QStringLiteral("resetsAt")));
    row.insert(QStringLiteral("limitPercent"), limit > 0 ? qBound(0.0, 100.0 * used / limit, 100.0) : -1.0);
}

// A row of the logs with nothing counted yet.
QVariantMap logRow(const QString &service, const QString &name, const QString &model)
{
    return QVariantMap{
        {QStringLiteral("id"), service + u':' + model},
        {QStringLiteral("service"), service},
        {QStringLiteral("name"), name},
        {QStringLiteral("model"), model},
        {QStringLiteral("inputTokens"), qint64(0)},
        {QStringLiteral("outputTokens"), qint64(0)},
        {QStringLiteral("cacheReadTokens"), qint64(0)},
        {QStringLiteral("cacheWriteTokens"), qint64(0)},
        {QStringLiteral("requests"), 0},
        {QStringLiteral("cost"), -1.0},
        {QStringLiteral("lastUsed"), QDateTime()},
        {QStringLiteral("limit"), 0.0},
        {QStringLiteral("used"), 0.0},
        {QStringLiteral("unit"), QString()},
        {QStringLiteral("resetsAt"), QDateTime()},
        {QStringLiteral("state"), QStringLiteral("ok")},
        {QStringLiteral("detail"), QString()},
        {QStringLiteral("spent"), -1.0},
        {QStringLiteral("currency"), QString()},
        {QStringLiteral("limits"), QVariantList()},
        {QStringLiteral("limitPercent"), -1.0},
        {QStringLiteral("source"), QStringLiteral("logs")},
    };
}

// The month's rows, made on the reading thread.
struct Result
{
    QString month;
    QVariantList rows;
};

// Reads the logs; one at a time, on its own thread.
class Reader
{
public:
    Result read()
    {
        const QDate today = QDate::currentDate();
        const QDateTime monthStart(QDate(today.year(), today.month(), 1), QTime(0, 0));
        const QString month = today.toString(QStringLiteral("yyyy-MM"));
        if (month != m_month) { // a new month: start again
            m_files.clear();
            m_month = month;
        }
        QSet<QString> seen;
        const QList<Source> sources{
            {QStringLiteral("claude-code"), QStringLiteral("Claude Code"), claudeProjectFolders()},
            {QStringLiteral("codex"), QStringLiteral("Codex"), codexFolders()},
        };
        QHash<QString, QString> names;
        for (const Source &source : sources) {
            names.insert(source.service, source.name);
            for (const QString &folder : source.folders) {
                QDirIterator it(folder, {QStringLiteral("*.jsonl")}, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QFileInfo fi = it.nextFileInfo();
                    if (fi.lastModified() < monthStart)
                        continue; // nothing of this month in it
                    seen.insert(fi.absoluteFilePath());
                    readFile(fi, monthStart, source.service == QLatin1String("codex"));
                }
            }
        }
        for (auto it = m_files.begin(); it != m_files.end();) // gone since
            it = seen.contains(it.key()) ? std::next(it) : m_files.erase(it);

        // Each answer once, then per service and model.
        QHash<QByteArray, Answer> answers;
        for (const LogFile &f : std::as_const(m_files))
            for (auto a = f.answers.cbegin(); a != f.answers.cend(); ++a)
                merge(answers, a.value().service.toLatin1() + ':' + a.key(), a.value());
        struct Totals
        {
            qint64 input = 0, output = 0, cacheRead = 0, cacheWrite = 0;
            int requests = 0;
            QDateTime last;
        };
        QHash<QPair<QString, QString>, Totals> perModel; // by service, model
        for (const Answer &a : std::as_const(answers)) {
            if (a.at.toLocalTime() < monthStart)
                continue;
            Totals &t = perModel[{a.service, a.model}];
            t.input += a.input;
            t.output += a.output;
            t.cacheRead += a.cacheRead;
            t.cacheWrite += a.cacheWrite;
            ++t.requests;
            if (!t.last.isValid() || a.at > t.last)
                t.last = a.at;
        }
        QList<QPair<QPair<QString, QString>, Totals>> sorted;
        for (auto it = perModel.cbegin(); it != perModel.cend(); ++it)
            sorted.append({it.key(), it.value()});
        const auto weight = [](const Totals &t) { return t.input + t.output + t.cacheRead + t.cacheWrite; };
        std::sort(sorted.begin(), sorted.end(), [&](const auto &a, const auto &b) {
            return weight(a.second) != weight(b.second) ? weight(a.second) > weight(b.second) : a.first < b.first;
        });
        Result r;
        r.month = month;
        for (const auto &[key, t] : std::as_const(sorted)) {
            QVariantMap row = logRow(key.first, names.value(key.first), key.second);
            row.insert(QStringLiteral("inputTokens"), t.input);
            row.insert(QStringLiteral("outputTokens"), t.output);
            row.insert(QStringLiteral("cacheReadTokens"), t.cacheRead);
            row.insert(QStringLiteral("cacheWriteTokens"), t.cacheWrite);
            row.insert(QStringLiteral("requests"), t.requests);
            row.insert(QStringLiteral("lastUsed"), t.last);
            r.rows.append(row);
        }

        // Codex logs from a version that writes no "token_usage_record":
        // nothing of them can be counted once each, so the card says why.
        const bool tooOld = std::any_of(m_files.cbegin(), m_files.cend(), [](const LogFile &f) {
            return f.codex && f.usageEvents && !f.records;
        });
        if (tooOld) {
            QVariantMap row = logRow(QStringLiteral("codex"), names.value(QStringLiteral("codex")), QString());
            row.insert(QStringLiteral("state"), QStringLiteral("error"));
            row.insert(QStringLiteral("detail"),
                       QStringLiteral("some sessions are from a Codex version too old to count - update Codex"));
            // The shell says it in the user's language (core/host/providertext.h).
            row.insert(QStringLiteral("detailId"), QStringLiteral("aiusage.codexTooOld"));
            row.insert(QStringLiteral("detailArgs"), QVariantList());
            r.rows.append(row);
        }

        // Codex's plan: the newest limits of any of its logs, on each of
        // its rows.
        QDateTime newest;
        QList<Limit> limits;
        for (const LogFile &f : std::as_const(m_files))
            if (!f.limits.isEmpty() && (!newest.isValid() || f.limitsAt > newest)) {
                newest = f.limitsAt;
                limits = f.limits;
            }
        if (!limits.isEmpty()) {
            const QVariantList list = limitList(limits);
            for (QVariant &v : r.rows) {
                QVariantMap row = v.toMap();
                if (row.value(QStringLiteral("service")).toString() != QLatin1String("codex"))
                    continue;
                row.insert(QStringLiteral("limits"), list);
                fillFullest(row);
                v = row;
            }
        }
        return r;
    }

private:
    void readFile(const QFileInfo &fi, const QDateTime &monthStart, bool codex)
    {
        LogFile &log = m_files[fi.absoluteFilePath()];
        if (log.modified == fi.lastModified() && log.offset == fi.size())
            return; // unchanged
        if (fi.size() < log.offset) // rewritten, not grown: from the start
            log = LogFile();
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly) || !f.seek(log.offset))
            return;
        // Whole lines only: a line still being written is read next time.
        while (!f.atEnd()) {
            const qint64 start = f.pos();
            const QByteArray line = f.readLine();
            if (!line.endsWith('\n')) {
                f.seek(start);
                break;
            }
            QByteArray id;
            Answer a;
            log.codex = codex;
            if (codex && line.contains("\"type\":\"token_usage_record\""))
                log.records = true;
            else if (codex && line.contains("\"type\":\"token_count\"") && line.contains("\"info\":{"))
                log.usageEvents = true; // an older Codex's counts (see the top)
            const bool answer = codex ? readCodexLine(line, &log.model, &id, &a) : readAnswer(line, &id, &a);
            QDateTime limitsAt;
            QList<Limit> limits;
            if (codex && readRateLimits(line, &limitsAt, &limits) && limitsAt >= log.limitsAt) {
                log.limitsAt = limitsAt;
                log.limits = limits;
            }
            if (answer && a.at.toLocalTime() >= monthStart)
                merge(log.answers, id, a);
        }
        log.offset = f.pos();
        log.modified = fi.lastModified();
    }

    QString m_month;
    QHash<QString, LogFile> m_files;
};

class AiUsage : public AiUsageV1_1SimpleSource
{
public:
    explicit AiUsage(const QJsonObject &manifest)
        : m_api(manifest)
    {
        // Every 5 min; none while nobody sees the session, every 10 on
        // battery (docs/power.md).
        UShellNT::pace(m_timer, 5 * 60 * 1000, [this] {
            readLogs();
            m_api.refresh(false);
        });
        m_timer.start();
        QObject::connect(&m_api, &ApiUsage::changed, this, [this] { publish(); });
        readLogs();
        m_api.refresh(false);
    }
    ~AiUsage() override
    {
        if (m_thread) {
            m_thread->wait();
            delete m_thread;
        }
    }

    // A consumer asks (the card opening, a key saved).
    void refresh() override
    {
        readLogs();
        m_api.refresh(true);
    }

private:
    void readLogs()
    {
        if (m_thread) { // reading now: once more when done
            m_again = true;
            return;
        }
        auto result = std::make_shared<Result>();
        Reader *reader = &m_reader;
        m_thread = QThread::create([reader, result] { *result = reader->read(); });
        QObject::connect(m_thread, &QThread::finished, this, [this, result] {
            m_thread->deleteLater();
            m_thread = nullptr;
            if (result->month != month())
                setMonth(result->month);
            m_logRows = result->rows;
            publish();
            setUpdatedAt(QDateTime::currentDateTimeUtc());
            if (m_again) {
                m_again = false;
                readLogs();
            }
        });
        m_thread->start(QThread::LowPriority);
    }

    // The logs' rows and the services', the most used first.
    void publish()
    {
        QVariantList rows = m_logRows + m_api.rows();
        const auto weight = [](const QVariant &v) {
            const QVariantMap r = v.toMap();
            return r.value(QStringLiteral("inputTokens")).toLongLong() + r.value(QStringLiteral("outputTokens")).toLongLong()
                   + r.value(QStringLiteral("cacheReadTokens")).toLongLong()
                   + r.value(QStringLiteral("cacheWriteTokens")).toLongLong();
        };
        std::stable_sort(rows.begin(), rows.end(), [&](const QVariant &a, const QVariant &b) { return weight(a) > weight(b); });
        if (rows != usage())
            setUsage(rows);
    }

    ApiUsage m_api;
    QVariantList m_logRows;
    Reader m_reader; // only touched by the reading thread, one at a time
    QThread *m_thread = nullptr;
    bool m_again = false;
    QTimer m_timer;
};

} // namespace

class AiUsagePlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &manifest) override
    {
        // The manifest the core gave: its id is the one the secrets store
        // keeps this plugin's keys under.
        m_usage = std::make_unique<AiUsage>(manifest);
        return host->enableRemoting<AiUsageV1_0SourceAPI>(m_usage.get())
               && host->enableRemoting<AiUsageV1_1SourceAPI>(m_usage.get());
    }

private:
    std::unique_ptr<AiUsage> m_usage;
};

#include "aiusage.moc"
