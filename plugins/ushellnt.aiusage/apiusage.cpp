// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "apiusage.h"

#include "hermetic.h"

#include <ushellnt/pace.h>

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>

// The services, their reports and what is taken from them.
//
// OpenAI (an organisation's admin key, sk-admin-...; an ordinary project key
// is refused with 401/403, and the row says so):
//   GET /v1/organization/usage/completions?start_time=<unix>&bucket_width=1d
//       &group_by=model&limit=31[&page=<next_page>]
//     data[].results[]: model, input_tokens (cached ones included: taken
//     off), input_cached_tokens, output_tokens, num_model_requests;
//     data[].start_time the bucket's day.
//   GET /v1/organization/costs?start_time=<unix>&bucket_width=1d
//       &group_by=line_item&limit=31[&page=<next_page>]
//     data[].results[]: amount { value, currency }, line_item.
//     TODO(verify in the VM against a real account): line_item is taken as
//     "<model>, <what>" (e.g. "gpt-4o-2024-08-06, input"); a cost whose
//     line item names no model of the usage report goes to a row of its
//     own ("other costs") rather than being lost.
//
// Anthropic (an organisation's Admin API key, sk-ant-admin...):
//   GET /v1/organizations/usage_report/messages?starting_at=<ISO>
//       &ending_at=<ISO>&bucket_width=1d&group_by[]=model&limit=31[&page=]
//     data[].results[]: model, uncached_input_tokens,
//     cache_read_input_tokens, cache_creation { ephemeral_5m_input_tokens,
//     ephemeral_1h_input_tokens }, output_tokens; no count of requests
//     (requests stays 0).
//   GET /v1/organizations/cost_report?starting_at=<ISO>&ending_at=<ISO>
//       &group_by[]=description&limit=31[&page=]
//     data[].results[]: currency, amount, model.
//     TODO(verify in the VM against a real account): amount is read as a
//     decimal string in the currency's smallest unit (cents), as the
//     Admin API's reference describes it; if a real report gives dollars,
//     drop the division by 100 in anthropicCosts().
//
// Both answer { data: [...], has_more, next_page }; at most 12 pages are
// read (a month of daily buckets is two at most).
//
// When: a service at most every fifteen minutes on the provider's own timer
// (paced by ushellnt/pace.h: none while nobody sees the session), none of
// those while the machine saves power (on battery, battery saver on:
// docs/power.md); a consumer's refresh() - the card opening, a key saved -
// still asks, at most once a minute.

namespace {

constexpr qint64 kEvery = 15 * 60 * 1000;     // a service on its own
constexpr qint64 kAskedEvery = 60 * 1000;     // a consumer's refresh()
constexpr int kMaxPages = 12;

} // namespace

struct ApiUsage::Service
{
    QString id, name, keyName, base, env;
};

namespace {

QList<QStringList> serviceTable()
{
    return {
        {QStringLiteral("openai"), QStringLiteral("OpenAI API"), QStringLiteral("openaiAdminKey"),
         QStringLiteral("https://api.openai.com"), QStringLiteral("USHELLNT_AIUSAGE_OPENAI_URL")},
        {QStringLiteral("anthropic"), QStringLiteral("Anthropic API"), QStringLiteral("anthropicAdminKey"),
         QStringLiteral("https://api.anthropic.com"), QStringLiteral("USHELLNT_AIUSAGE_ANTHROPIC_URL")},
    };
}

QString hashOf(const QString &key)
{
    return QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

QString iso(const QDateTime &t)
{
    return t.toUTC().toString(Qt::ISODate); // "2026-12-01T00:00:00Z"
}

QString enc(const QString &s)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(s));
}

// A day bucket's start: unix seconds (OpenAI) or ISO text (Anthropic).
QDateTime bucketStart(const QJsonObject &bucket)
{
    const QJsonValue unix = bucket.value(QStringLiteral("start_time"));
    if (unix.isDouble())
        return QDateTime::fromSecsSinceEpoch(qint64(unix.toDouble()), QTimeZone::utc());
    return QDateTime::fromString(bucket.value(QStringLiteral("starting_at")).toString(), Qt::ISODate);
}

qint64 num(const QJsonObject &o, const char *key)
{
    return qint64(o.value(QLatin1String(key)).toDouble());
}

void touch(ApiUsage::ModelUse &m, const QDateTime &day)
{
    if (day.isValid() && (!m.last.isValid() || day > m.last))
        m.last = day;
}

} // namespace

ApiUsage::ApiUsage(const QJsonObject &manifest, QObject *parent)
    : QObject(parent)
    , m_store(manifest)
    , m_net(new QNetworkAccessManager(this))
{
    for (const QJsonValue &h : manifest.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("network")).toArray())
        m_hosts << h.toString().toLower();
    m_net->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
}

ApiUsage::~ApiUsage() = default;

bool ApiUsage::allowed(const QUrl &url) const
{
    const QString host = url.host().toLower();
    for (const QString &t : qEnvironmentVariable("USHELLNT_NET_ALLOW").split(QLatin1Char(','), Qt::SkipEmptyParts))
        if (t.trimmed().toLower() == host)
            return url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http");
    // A hermetic test run (core/common/hermetic.h): the test's own servers only.
    if (Hermetic::on())
        return false;
    if (url.scheme() != QLatin1String("https"))
        return false;
    for (const QString &h : m_hosts) {
        if (h.startsWith(QLatin1String("*.")) ? host.endsWith(h.mid(1)) : h == host)
            return true;
    }
    return false;
}

void ApiUsage::refresh(bool asked)
{
    const QDate today = QDate::currentDate();
    const QDateTime monthStart(QDate(today.year(), today.month(), 1), QTime(0, 0));
    const QString month = today.toString(QStringLiteral("yyyy-MM"));
    m_monthStart = monthStart;
    bool changedNow = false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool saving = !asked && UShellNT::Pace::saving(); // the timer's turn, on battery: not now
    for (const QStringList &t : serviceTable()) {
        const Service s{t[0], t[1], t[2], t[3], t[4]};
        State &st = m_states[s.id];
        if (st.month != month) { // a new month: start again
            st = State();
            st.month = month;
            changedNow = true;
        }
        QString key = m_store.read(s.keyName);
        if (key.isEmpty()) {
            if (!st.keyHash.isEmpty() || !st.models.isEmpty() || !st.error.isEmpty()) { // the key was taken out
                st = State();
                st.month = month;
                changedNow = true;
            }
            continue;
        }
        const QString h = hashOf(key);
        const bool newKey = h != st.keyHash;
        const qint64 since = now - st.fetchedAt;
        if (!saving && !st.busy && (newKey || since >= kEvery || (asked && since >= kAskedEvery))) {
            if (newKey) { // another account: what was there is not its
                st.models.clear();
                st.error.clear();
                changedNow = true;
            }
            st.keyHash = h;
            fetch(s, key);
        }
        key.fill(QChar(0));
    }
    if (changedNow)
        emit changed();
}

void ApiUsage::fetch(const Service &s, const QString &key)
{
    State &st = m_states[s.id];
    st.busy = true;
    st.building.clear();
    st.buildingCurrency.clear();
    st.pages = 0;
    if (s.id == QLatin1String("openai"))
        openAiUsage(s, key, QString());
    else
        anthropicUsage(s, key, QString());
}

void ApiUsage::get(const Service &s, const QString &key, const QUrl &url,
                   const std::function<void(const QJsonObject &)> &done)
{
    if (!allowed(url)) {
        fail(s, "aiusage.notHost", QStringLiteral("%1 is not one of the plugin's network hosts").arg(url.host()), {url.host()});
        return;
    }
    State &st = m_states[s.id];
    if (++st.pages > kMaxPages) {
        fail(s, "aiusage.tooManyPages", QStringLiteral("the report went on for more than %1 pages").arg(kMaxPages), {kMaxPages});
        return;
    }
    QNetworkRequest request(url);
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("uShellNT"));
    request.setRawHeader("Accept", "application/json");
    if (s.id == QLatin1String("openai")) {
        request.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    } else {
        request.setRawHeader("x-api-key", key.toUtf8());
        request.setRawHeader("anthropic-version", "2023-06-01");
    }
    QNetworkReply *reply = m_net->get(request);
    // A page of a month's usage is a few hundred kilobytes: anything far
    // bigger is cut off (and read as an answer that could not be read).
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        constexpr qint64 kMaxPage = 8 * 1024 * 1024;
        if (received > kMaxPage || total > kMaxPage)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, s, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403) {
            fail(s, "aiusage.keyRefused", QStringLiteral("the key was refused (HTTP %1) - it must be an organisation's admin key").arg(status),
                 {status});
            return;
        }
        if (status == 429) {
            fail(s, "aiusage.wait", QStringLiteral("the service asked to wait (HTTP 429); trying again later"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError && status == 0) {
            fail(s, "aiusage.unreachable", QStringLiteral("could not reach %1").arg(reply->url().host()), {reply->url().host()});
            return;
        }
        if (status < 200 || status >= 300) {
            fail(s, "aiusage.http", QStringLiteral("the service answered HTTP %1").arg(status), {status});
            return;
        }
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            fail(s, "aiusage.tooBig", QStringLiteral("the service's answer was too big"));
            return;
        }
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject()) {
            fail(s, "aiusage.unreadable", QStringLiteral("the service's answer could not be read"));
            return;
        }
        done(doc.object());
    });
}

void ApiUsage::fail(const Service &s, const char *whyId, const QString &why, const QVariantList &whyArgs)
{
    State &st = m_states[s.id];
    st.busy = false;
    st.error = why;
    st.errorId = QLatin1String(whyId);
    st.errorArgs = whyArgs;
    st.fetchedAt = QDateTime::currentMSecsSinceEpoch(); // not again at once
    st.building.clear();
    emit changed();
}

void ApiUsage::finish(const Service &s)
{
    State &st = m_states[s.id];
    st.busy = false;
    st.error.clear();
    st.models = st.building;
    st.currency = st.buildingCurrency;
    st.building.clear();
    st.fetchedAt = QDateTime::currentMSecsSinceEpoch();
    emit changed();
}

// --- OpenAI ---------------------------------------------------------------

void ApiUsage::openAiUsage(const Service &s, const QString &key, const QString &page)
{
    QString query = QStringLiteral("start_time=%1&bucket_width=1d&group_by=model&limit=31")
                        .arg(m_monthStart.toUTC().toSecsSinceEpoch());
    if (!page.isEmpty())
        query += QStringLiteral("&page=") + enc(page);
    QUrl url(qEnvironmentVariable(s.env.toLatin1().constData(), s.base) + QStringLiteral("/v1/organization/usage/completions"));
    url.setQuery(query);
    get(s, key, url, [this, s, key](const QJsonObject &answer) {
        State &st = m_states[s.id];
        for (const QJsonValue &b : answer.value(QStringLiteral("data")).toArray()) {
            const QJsonObject bucket = b.toObject();
            const QDateTime day = bucketStart(bucket);
            for (const QJsonValue &r : bucket.value(QStringLiteral("results")).toArray()) {
                const QJsonObject o = r.toObject();
                const QString model = o.value(QStringLiteral("model")).toString(QStringLiteral("unknown"));
                ModelUse &m = st.building[model.isEmpty() ? QStringLiteral("unknown") : model];
                const qint64 cached = num(o, "input_cached_tokens");
                m.cacheRead += cached;
                m.input += qMax<qint64>(0, num(o, "input_tokens") - cached);
                m.output += num(o, "output_tokens");
                m.requests += int(num(o, "num_model_requests"));
                if (num(o, "input_tokens") || num(o, "output_tokens"))
                    touch(m, day);
            }
        }
        const QString next = answer.value(QStringLiteral("next_page")).toString();
        if (answer.value(QStringLiteral("has_more")).toBool() && !next.isEmpty())
            openAiUsage(s, key, next);
        else
            openAiCosts(s, key, QString());
    });
}

void ApiUsage::openAiCosts(const Service &s, const QString &key, const QString &page)
{
    QString query = QStringLiteral("start_time=%1&bucket_width=1d&group_by=line_item&limit=31")
                        .arg(m_monthStart.toUTC().toSecsSinceEpoch());
    if (!page.isEmpty())
        query += QStringLiteral("&page=") + enc(page);
    QUrl url(qEnvironmentVariable(s.env.toLatin1().constData(), s.base) + QStringLiteral("/v1/organization/costs"));
    url.setQuery(query);
    get(s, key, url, [this, s, key](const QJsonObject &answer) {
        State &st = m_states[s.id];
        for (const QJsonValue &b : answer.value(QStringLiteral("data")).toArray()) {
            for (const QJsonValue &r : b.toObject().value(QStringLiteral("results")).toArray()) {
                const QJsonObject o = r.toObject();
                const QJsonObject amount = o.value(QStringLiteral("amount")).toObject();
                const double value = amount.value(QStringLiteral("value")).toDouble();
                const QString currency = amount.value(QStringLiteral("currency")).toString().toUpper();
                if (!currency.isEmpty())
                    st.buildingCurrency = currency;
                // TODO(verify): "<model>, <what>"; anything else: other costs.
                const QString item = o.value(QStringLiteral("line_item")).toString();
                QString model = item.section(QLatin1Char(','), 0, 0).trimmed();
                if (!st.building.contains(model))
                    model.clear();
                ModelUse &m = st.building[model];
                m.spent = qMax(0.0, m.spent) + value;
            }
        }
        const QString next = answer.value(QStringLiteral("next_page")).toString();
        if (answer.value(QStringLiteral("has_more")).toBool() && !next.isEmpty())
            openAiCosts(s, key, next);
        else
            finish(s);
    });
}

// --- Anthropic ------------------------------------------------------------

void ApiUsage::anthropicUsage(const Service &s, const QString &key, const QString &page)
{
    QString query = QStringLiteral("starting_at=%1&ending_at=%2&bucket_width=1d&group_by%5B%5D=model&limit=31")
                        .arg(enc(iso(m_monthStart)), enc(iso(QDateTime::currentDateTimeUtc())));
    if (!page.isEmpty())
        query += QStringLiteral("&page=") + enc(page);
    QUrl url(qEnvironmentVariable(s.env.toLatin1().constData(), s.base)
             + QStringLiteral("/v1/organizations/usage_report/messages"));
    url.setQuery(query);
    get(s, key, url, [this, s, key](const QJsonObject &answer) {
        State &st = m_states[s.id];
        for (const QJsonValue &b : answer.value(QStringLiteral("data")).toArray()) {
            const QJsonObject bucket = b.toObject();
            const QDateTime day = bucketStart(bucket);
            for (const QJsonValue &r : bucket.value(QStringLiteral("results")).toArray()) {
                const QJsonObject o = r.toObject();
                QString model = o.value(QStringLiteral("model")).toString();
                if (model.isEmpty())
                    model = QStringLiteral("unknown");
                ModelUse &m = st.building[model];
                const QJsonObject creation = o.value(QStringLiteral("cache_creation")).toObject();
                m.input += num(o, "uncached_input_tokens");
                m.cacheRead += num(o, "cache_read_input_tokens");
                m.cacheWrite += num(creation, "ephemeral_5m_input_tokens") + num(creation, "ephemeral_1h_input_tokens");
                m.output += num(o, "output_tokens");
                if (num(o, "uncached_input_tokens") || num(o, "output_tokens"))
                    touch(m, day);
            }
        }
        const QString next = answer.value(QStringLiteral("next_page")).toString();
        if (answer.value(QStringLiteral("has_more")).toBool() && !next.isEmpty())
            anthropicUsage(s, key, next);
        else
            anthropicCosts(s, key, QString());
    });
}

void ApiUsage::anthropicCosts(const Service &s, const QString &key, const QString &page)
{
    QString query = QStringLiteral("starting_at=%1&ending_at=%2&group_by%5B%5D=description&limit=31")
                        .arg(enc(iso(m_monthStart)), enc(iso(QDateTime::currentDateTimeUtc())));
    if (!page.isEmpty())
        query += QStringLiteral("&page=") + enc(page);
    QUrl url(qEnvironmentVariable(s.env.toLatin1().constData(), s.base) + QStringLiteral("/v1/organizations/cost_report"));
    url.setQuery(query);
    get(s, key, url, [this, s, key](const QJsonObject &answer) {
        State &st = m_states[s.id];
        for (const QJsonValue &b : answer.value(QStringLiteral("data")).toArray()) {
            for (const QJsonValue &r : b.toObject().value(QStringLiteral("results")).toArray()) {
                const QJsonObject o = r.toObject();
                const QJsonValue a = o.value(QStringLiteral("amount"));
                // TODO(verify): the smallest unit (cents), as a decimal string.
                const double value = (a.isString() ? a.toString().toDouble() : a.toDouble()) / 100.0;
                const QString currency = o.value(QStringLiteral("currency")).toString().toUpper();
                if (!currency.isEmpty())
                    st.buildingCurrency = currency;
                QString model = o.value(QStringLiteral("model")).toString();
                if (!st.building.contains(model))
                    model.clear();
                ModelUse &m = st.building[model];
                m.spent = qMax(0.0, m.spent) + value;
            }
        }
        const QString next = answer.value(QStringLiteral("next_page")).toString();
        if (answer.value(QStringLiteral("has_more")).toBool() && !next.isEmpty())
            anthropicCosts(s, key, next);
        else
            finish(s);
    });
}

// --- rows -----------------------------------------------------------------

QVariantList ApiUsage::rows() const
{
    QVariantList out;
    for (const QStringList &t : serviceTable()) {
        const QString id = t[0], name = t[1];
        const auto it = m_states.constFind(id);
        if (it == m_states.cend() || it->keyHash.isEmpty())
            continue; // no key: no row, no request
        const State &st = *it;
        auto row = [&](const QString &model, const ModelUse &m) {
            const bool usd = st.currency == QLatin1String("USD");
            return QVariantMap{
                {QStringLiteral("id"), id + u':' + model},
                {QStringLiteral("service"), id},
                {QStringLiteral("name"), name},
                {QStringLiteral("model"), model},
                {QStringLiteral("inputTokens"), m.input},
                {QStringLiteral("outputTokens"), m.output},
                {QStringLiteral("cacheReadTokens"), m.cacheRead},
                {QStringLiteral("cacheWriteTokens"), m.cacheWrite},
                {QStringLiteral("requests"), m.requests},
                {QStringLiteral("cost"), usd && m.spent >= 0 ? m.spent : -1.0},
                {QStringLiteral("lastUsed"), m.last},
                {QStringLiteral("limit"), 0.0},
                {QStringLiteral("used"), 0.0},
                {QStringLiteral("unit"), QString()},
                {QStringLiteral("resetsAt"), QDateTime()},
                {QStringLiteral("state"), st.error.isEmpty() ? QStringLiteral("ok") : QStringLiteral("error")},
                {QStringLiteral("detail"), st.error.isEmpty() ? QString() : QStringLiteral("not updated: ") + st.error},
                // The shell says it in the user's language (core/host/providertext.h).
                {QStringLiteral("detailId"), st.error.isEmpty() ? QString() : QStringLiteral("aiusage.notUpdated")},
                {QStringLiteral("detailArgs"), st.error.isEmpty() ? QVariantList()
                                                                  : QVariantList{QVariantMap{{QStringLiteral("id"), st.errorId},
                                                                                             {QStringLiteral("args"), st.errorArgs},
                                                                                             {QStringLiteral("text"), st.error}}}},
                {QStringLiteral("modelId"), QString()},
                {QStringLiteral("spent"), m.spent},
                {QStringLiteral("currency"), m.spent >= 0 ? st.currency : QString()},
                {QStringLiteral("limits"), QVariantList()},
                {QStringLiteral("limitPercent"), -1.0}, // the reports tell no plan's limit
                {QStringLiteral("source"), QStringLiteral("api")},
            };
        };
        if (st.models.isEmpty()) {
            if (st.error.isEmpty())
                continue; // asked, nothing used this month (or still asking)
            QVariantMap r = row(QString(), ModelUse());
            r.insert(QStringLiteral("detail"), st.error);
            r.insert(QStringLiteral("detailId"), st.errorId);
            r.insert(QStringLiteral("detailArgs"), st.errorArgs);
            out.append(r);
            continue;
        }
        QStringList models = st.models.keys();
        std::sort(models.begin(), models.end());
        for (const QString &model : std::as_const(models)) {
            const ModelUse &m = st.models.value(model);
            if (model.isEmpty() && m.spent <= 0)
                continue;
            QVariantMap r = row(model.isEmpty() ? QStringLiteral("other costs") : model, m);
            if (model.isEmpty())
                r.insert(QStringLiteral("modelId"), QStringLiteral("aiusage.otherCosts")); // in the user's language
            out.append(r);
        }
    }
    return out;
}
