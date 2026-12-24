// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// AI usage: the real aiusage provider in its own process, reading made-up
// Claude Code logs (USHELLNT_AIUSAGE_FAKE) and Codex logs
// (USHELLNT_AIUSAGE_CODEX_FAKE) instead of the user's, and the widget in a
// dock.

#include "host.h"
#include "secretstore.h"
#include "serviceregistry.h"
#include "surface.h"
#include "testtime.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QQmlEngineExtensionPlugin>
#include <QQuickItem>
#include <QScreen>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <algorithm>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/core/host/tests/two-screens.json");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    return true;
}();

// Made-up OpenAI and Anthropic admin APIs on 127.0.0.1: their usage and
// cost reports for one key each, 401 for any other key. What was asked,
// and with which key, is kept for the test.
class FakeApis : public QTcpServer
{
public:
    struct Asked
    {
        QByteArray path, key;
    };
    QList<Asked> asked;
    static constexpr const char *kOpenAiKey = "sk-admin-test-openai-1111";
    static constexpr const char *kAnthropicKey = "sk-ant-admin-test-2222";

    FakeApis()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    const QByteArray request = socket->readAll();
                    const QByteArray path = request.split(' ').value(1);
                    QByteArray key;
                    for (const QByteArray &line : request.split('\n')) {
                        const QByteArray l = line.trimmed();
                        if (l.toLower().startsWith("authorization: bearer "))
                            key = l.mid(22);
                        else if (l.toLower().startsWith("x-api-key: "))
                            key = l.mid(11);
                    }
                    asked.append({path, key});
                    int status = 200;
                    const QByteArray body = answer(path, key, &status);
                    socket->write("HTTP/1.1 " + QByteArray::number(status) + (status == 200 ? " OK" : " Error")
                                  + "\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size())
                                  + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    int count(const QByteArray &path) const
    {
        return int(std::count_if(asked.begin(), asked.end(), [&](const Asked &a) { return a.path.startsWith(path); }));
    }

private:
    static QByteArray today()
    {
        const QDate d = QDate::currentDate();
        return QByteArray::number(QDateTime(QDate(d.year(), d.month(), 1), QTime(0, 0), QTimeZone::utc()).toSecsSinceEpoch());
    }
    static QByteArray answer(const QByteArray &path, const QByteArray &key, int *status)
    {
        if (path.startsWith("/v1/organization/")) {
            if (key != kOpenAiKey) {
                *status = 401;
                return "{\"error\":{\"message\":\"Invalid admin key\",\"type\":\"invalid_request_error\"}}";
            }
            if (path.startsWith("/v1/organization/usage/completions")) {
                if (!path.contains("page=p2"))
                    return "{\"object\":\"page\",\"data\":[{\"object\":\"bucket\",\"start_time\":" + today() +
                           ",\"end_time\":" + today() + ",\"results\":[{\"object\":\"organization.usage.completions.result\","
                           "\"input_tokens\":1000,\"output_tokens\":200,\"input_cached_tokens\":300,\"input_audio_tokens\":0,"
                           "\"output_audio_tokens\":0,\"num_model_requests\":5,\"project_id\":null,\"user_id\":null,"
                           "\"api_key_id\":null,\"model\":\"gpt-4o\",\"batch\":null}]}],\"has_more\":true,\"next_page\":\"p2\"}";
                return "{\"object\":\"page\",\"data\":[{\"object\":\"bucket\",\"start_time\":" + today() +
                       ",\"end_time\":" + today() + ",\"results\":[{\"object\":\"organization.usage.completions.result\","
                       "\"input_tokens\":50,\"output_tokens\":5,\"input_cached_tokens\":0,\"num_model_requests\":1,"
                       "\"model\":\"gpt-4o-mini\"}]}],\"has_more\":false,\"next_page\":null}";
            }
            if (path.startsWith("/v1/organization/costs"))
                return "{\"object\":\"page\",\"data\":[{\"object\":\"bucket\",\"start_time\":" + today() +
                       ",\"end_time\":" + today() + ",\"results\":["
                       "{\"object\":\"organization.costs.result\",\"amount\":{\"value\":1.25,\"currency\":\"usd\"},"
                       "\"line_item\":\"gpt-4o, input\",\"project_id\":null},"
                       "{\"object\":\"organization.costs.result\",\"amount\":{\"value\":0.5,\"currency\":\"usd\"},"
                       "\"line_item\":\"web search tool calls\",\"project_id\":null}]}],\"has_more\":false,\"next_page\":null}";
        }
        if (path.startsWith("/v1/organizations/")) {
            if (key != kAnthropicKey) {
                *status = 401;
                return "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}";
            }
            const QByteArray day = QDateTime(QDate::currentDate().addDays(1 - QDate::currentDate().day()), QTime(0, 0),
                                             QTimeZone::utc()).toString(Qt::ISODate).toLatin1();
            if (path.startsWith("/v1/organizations/usage_report/messages"))
                return "{\"data\":[{\"starting_at\":\"" + day + "\",\"ending_at\":\"" + day + "\",\"results\":[{"
                       "\"uncached_input_tokens\":400,\"cache_creation\":{\"ephemeral_1h_input_tokens\":25,"
                       "\"ephemeral_5m_input_tokens\":50},\"cache_read_input_tokens\":1000,\"output_tokens\":60,"
                       "\"server_tool_use\":{\"web_search_requests\":0},\"api_key_id\":null,\"workspace_id\":null,"
                       "\"model\":\"claude-opus-5-5\",\"service_tier\":null,\"context_window\":null}]}],"
                       "\"has_more\":false,\"next_page\":null}";
            if (path.startsWith("/v1/organizations/cost_report"))
                return "{\"data\":[{\"starting_at\":\"" + day + "\",\"ending_at\":\"" + day + "\",\"results\":[{"
                       "\"currency\":\"EUR\",\"amount\":\"250\",\"workspace_id\":null,\"description\":\"Claude Opus usage\","
                       "\"cost_type\":\"tokens\",\"model\":\"claude-opus-5-5\",\"token_type\":\"uncached_input_tokens\"}]}],"
                       "\"has_more\":false,\"next_page\":null}";
        }
        *status = 404;
        return "{}";
    }
};

class TestAiUsage : public QObject
{
    Q_OBJECT

    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    FakeApis m_apis;

    QString logs() const { return m_dir.filePath("projects"); }
    QString codex() const { return m_dir.filePath("codex"); }

    // Codex rollout lines, as Codex 0.171 writes them; text in them that
    // must never come out.
    static QByteArray stamp(const QDateTime &at) { return at.toUTC().toString(Qt::ISODateWithMs).toLatin1(); }
    static QByteArray codexTurn(const QByteArray &model, const QDateTime &at)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"ordinal\":9,\"type\":\"turn_context\",\"payload\":{\"turn_id\":\"t\","
               "\"cwd\":\"/home/user\",\"permission_profile\":{\"type\":\"x\"},\"model\":\"" + model +
               "\",\"collaboration_mode\":{\"mode\":\"default\",\"settings\":{\"model\":\"" + model +
               "\",\"developer_instructions\":\"SECRET \\\"model\\\":\\\"fake\\\"\"}},\"effort\":\"high\"}}\n";
    }
    static QByteArray codexMessage(const QDateTime &at)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"ordinal\":10,\"type\":\"response_item\",\"payload\":{\"type\":"
               "\"message\",\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"SECRET prompt "
               "\\\"type\\\":\\\"token_usage_record\\\"\"}]}}\n";
    }
    static QByteArray codexUsage(const QByteArray &id, const QDateTime &at, int in, int cached, int out)
    {
        const QByteArray usage = "{\"input_tokens\":" + QByteArray::number(in) + ",\"cached_input_tokens\":" +
                                 QByteArray::number(cached) + ",\"cache_write_input_tokens\":0,\"output_tokens\":" +
                                 QByteArray::number(out) + ",\"reasoning_output_tokens\":0,\"total_tokens\":" +
                                 QByteArray::number(in + out) + "}";
        return "{\"timestamp\":\"" + stamp(at) + "\",\"ordinal\":17,\"type\":\"token_usage_record\",\"payload\":{"
               "\"thread_id\":\"th\",\"turn_id\":\"t\",\"session_id\":\"s\",\"root_turn_id\":\"t\",\"response_id\":\"" + id +
               "\",\"usage\":" + usage + ",\"turn_token_usage\":{\"input_tokens\":999999},\"thread_token_usage\":{\"input_tokens\":999999}}}\n";
    }

    // An answer's line as Claude Code writes it, with a prompt-like text in
    // it that must never come out.
    static QByteArray answer(const QByteArray &id, const QByteArray &model, const QDateTime &at, int in, int out,
                             int cacheRead = 0, int cacheWrite = 0)
    {
        return "{\"parentUuid\":\"p\",\"isSidechain\":false,\"type\":\"assistant\",\"message\":{\"id\":\"" + id +
               "\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"" + model +
               "\",\"content\":[{\"type\":\"text\",\"text\":\"SECRET answer, \\\"model\\\":\\\"fake\\\"\"},"
               "{\"type\":\"tool_use\",\"input\":{\"model\":\"not-this\",\"timestamp\":\"2001-01-01T00:00:00Z\"}}],"
               "\"usage\":{\"input_tokens\":" + QByteArray::number(in) +
               ",\"cache_creation_input_tokens\":" + QByteArray::number(cacheWrite) +
               ",\"cache_read_input_tokens\":" + QByteArray::number(cacheRead) +
               ",\"output_tokens\":" + QByteArray::number(out) +
               ",\"service_tier\":\"standard\"}},\"requestId\":\"req\",\"uuid\":\"u\",\"timestamp\":\"" +
               at.toUTC().toString(Qt::ISODateWithMs).toLatin1() + "\"}\n";
    }
    static QByteArray prompt()
    {
        return "{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"SECRET prompt\"},\"timestamp\":\"" +
               QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toLatin1() + "\"}\n";
    }
    void append(const QString &file, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::Append));
        f.write(text);
    }

    Surface *left()
    {
        for (Surface *s : m_host->surfaces())
            if (s->screen()->name() == "left")
                return s;
        return nullptr;
    }
    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    QQuickItem *widget()
    {
        Surface *s = left();
        return s ? find(s->contentItem(), [](QQuickItem *i) { return i->property("countCache").isValid(); }) : nullptr;
    }
    // Why there is no widget, for the failure message: a tile that failed
    // to load says so.
    QByteArray noWidget()
    {
        Surface *s = left();
        if (!s)
            return "no bar on the left screen";
        QQuickItem *tile = find(s->contentItem(), [](QQuickItem *i) { return i->property("reason").isValid(); });
        return tile ? "the widget failed: " + tile->property("reason").toString().toUtf8()
                    : QByteArray("the widget did not load (yet)");
    }
    QObject *service()
    {
        QObject *proxy = m_host->services()->get(qmlEngine(left()->contentItem()), "aiusage", 1);
        return proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    }
    QVariantMap row(const QString &id)
    {
        QObject *s = service();
        for (const QVariant &v : s ? s->property("usage").toList() : QVariantList())
            if (v.toMap().value("id").toString() == id)
                return v.toMap();
        return {};
    }

private slots:
    void initTestCase()
    {
        QDir().mkpath(logs());
        qputenv("USHELLNT_AIUSAGE_FAKE", logs().toLocal8Bit());
        QDir().mkpath(codex() + "/sessions");
        qputenv("USHELLNT_AIUSAGE_CODEX_FAKE", codex().toLocal8Bit());
        // The services' APIs: the made-up ones, the keys in a fake store
        // (never the user's Credential Manager, also when run by hand).
        if (qEnvironmentVariableIsEmpty("USHELLNT_SECRETS_FAKE"))
            qputenv("USHELLNT_SECRETS_FAKE", m_dir.filePath("secrets.json").toLocal8Bit());
        QFile::remove(qEnvironmentVariable("USHELLNT_SECRETS_FAKE"));
        QVERIFY(m_apis.isListening());
        qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
        qputenv("USHELLNT_AIUSAGE_OPENAI_URL", m_apis.base().toLatin1());
        qputenv("USHELLNT_AIUSAGE_ANTHROPIC_URL", m_apis.base().toLatin1());
        QFile f(m_dir.filePath("layout.json"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": { \"end\": "
                "[ { \"plugin\": \"ushellnt.widget.aiusage\" }, { \"plugin\": \"ushellnt.widget.clock\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = f.fileName();
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->services()->allAvailable(), TestTime::ms(20000));
        QTRY_VERIFY(service());
        // A cold start in the Windows VM compiles the dock's and the
        // widgets' QML first: give it as long as the keyboard test does.
        QTRY_VERIFY2_WITH_TIMEOUT(widget(), noWidget().constData(), 60000);
    }
    void cleanupTestCase()
    {
        delete m_host;
    }

    // No logs: no room taken, and the month is this one.
    void nothingTakesNoRoom()
    {
        QVERIFY2(widget(), noWidget().constData());
        QTRY_VERIFY(service()->property("updatedAt").toDateTime().isValid());
        QCOMPARE(service()->property("month").toString(), QDate::currentDate().toString("yyyy-MM"));
        QVERIFY(!widget()->isVisible());
        QCOMPARE(widget()->implicitWidth(), 0.0);
    }

    // Answers of this month per model, each once; last month's and the
    // prompts left out; nothing of the text comes through.
    void countsThisMonthPerModel()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime lastMonth = QDateTime(QDate(now.date().year(), now.date().month(), 1), QTime(12, 0)).addMonths(-1);
        const QString a = logs() + "/-home-user-one/session-a.jsonl";
        append(a, prompt());
        append(a, answer("msg_1", "claude-opus-5-5", now, 100, 10, 1000, 50));
        // The same answer again, a later part with the full output count.
        append(a, answer("msg_1", "claude-opus-5-5", now, 100, 40, 1000, 50));
        append(a, answer("msg_2", "claude-sonnet-5-5", now, 7, 3));
        append(a, answer("msg_old", "claude-opus-5-5", lastMonth, 999999, 999999));
        append(a, "not json at all\n");
        append(a, answer("msg_s", "<synthetic>", now, 0, 0));
        // A resumed session copies msg_2; a subagent's log adds msg_3.
        const QString b = logs() + "/-home-user-two/session-b.jsonl";
        append(b, answer("msg_2", "claude-sonnet-5-5", now, 7, 3));
        append(b, answer("msg_3", "claude-opus-5-5", now, 1, 2));
        // A line still being written: not counted until it ends.
        append(logs() + "/-home-user-two/session-b/subagents/agent-1.jsonl", answer("msg_4", "claude-haiku-5-5", now, 5, 5).chopped(1));

        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(!row("claude-code:claude-opus-5-5").isEmpty());
        const QVariantMap opus = row("claude-code:claude-opus-5-5");
        QCOMPARE(opus.value("inputTokens").toLongLong(), 101);
        QCOMPARE(opus.value("outputTokens").toLongLong(), 42);
        QCOMPARE(opus.value("cacheReadTokens").toLongLong(), 1000);
        QCOMPARE(opus.value("cacheWriteTokens").toLongLong(), 50);
        QCOMPARE(opus.value("requests").toInt(), 2);
        QCOMPARE(opus.value("service").toString(), "claude-code");
        QCOMPARE(opus.value("name").toString(), "Claude Code");
        QCOMPARE(opus.value("cost").toDouble(), -1.0);
        QCOMPARE(opus.value("state").toString(), "ok");
        QVERIFY(opus.value("lastUsed").toDateTime().isValid());
        const QVariantMap sonnet = row("claude-code:claude-sonnet-5-5");
        QCOMPARE(sonnet.value("inputTokens").toLongLong(), 7);
        QCOMPARE(sonnet.value("requests").toInt(), 1);
        QVERIFY(row("claude-code:claude-haiku-5-5").isEmpty());
        QVERIFY(row("claude-code:<synthetic>").isEmpty());
        QVERIFY(row("claude-code:not-this").isEmpty());
        // The most used first.
        QCOMPARE(service()->property("usage").toList().value(0).toMap().value("id").toString(), "claude-code:claude-opus-5-5");
        QVERIFY(!QVariant(service()->property("usage")).toString().contains("SECRET"));
        for (const QVariant &v : service()->property("usage").toList())
            for (const QVariant &field : v.toMap())
                QVERIFY(!field.toString().contains("SECRET"));

        // The cut line ends: counted at the next read.
        append(logs() + "/-home-user-two/session-b/subagents/agent-1.jsonl", "\n");
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(!row("claude-code:claude-haiku-5-5").isEmpty());
        QCOMPARE(row("claude-code:claude-haiku-5-5").value("outputTokens").toLongLong(), 5);
    }

    // The widget: the month's tokens without the cache reads, the models in
    // the card.
    void widgetShowsTotalAndCard()
    {
        QQuickItem *w = widget();
        QVERIFY2(w, noWidget().constData());
        QTRY_VERIFY(w->isVisible());
        QVERIFY(w->implicitWidth() > 0);
        // 101+42+50 + 7+3 + 5+5 (cache reads not counted)
        QTRY_COMPARE(w->property("total").toDouble(), 213.0);
        QQuickItem *label = find(w, [](QQuickItem *i) { return i->objectName() == "aiusageLabel"; });
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), QString("AI 213"));
        QVERIFY(w->property("tip").toString().contains("claude-opus-5-5"));

        QTest::mouseClick(left(), Qt::LeftButton, {}, w->mapToScene(QPointF(w->width() / 2, w->height() / 2)).toPoint());
        QObject *card = TestItems::findChild<QObject *>(w, "aiusageCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto content = card->property("contentItem").value<QQuickItem *>();
        QTRY_VERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "usage:claude-code:claude-opus-5-5"; }));
        QVERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "usage:claude-code:claude-sonnet-5-5"; }));
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    // Codex: one row per model, the cached input taken off the input,
    // each response once (a forked session copies them), last month's and
    // a line still being written left out, archived sessions counted.
    void codexPerModel()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime lastMonth = QDateTime(QDate(now.date().year(), now.date().month(), 1), QTime(12, 0)).addMonths(-1);
        const QString day = now.toString("yyyy/MM/dd");
        const QString a = codex() + "/sessions/" + day + "/rollout-a.jsonl";
        append(a, "{\"timestamp\":\"" + stamp(now) + "\",\"type\":\"session_meta\",\"payload\":{\"id\":\"s\"}}\n");
        append(a, codexTurn("gpt-6.1", now));
        append(a, codexMessage(now));
        append(a, codexUsage("resp_1", now, 1000, 800, 20));
        append(a, codexUsage("resp_old", lastMonth, 999999, 0, 999999));
        append(a, codexTurn("gpt-6.1-mini", now));
        append(a, codexUsage("resp_2", now, 50, 0, 5));
        // A fork copies resp_1 and goes on.
        const QString b = codex() + "/archived_sessions/rollout-b.jsonl";
        append(b, codexTurn("gpt-6.1", now));
        append(b, codexUsage("resp_1", now, 1000, 800, 20));
        append(b, codexUsage("resp_3", now, 300, 100, 7));
        append(b, codexUsage("resp_4", now, 1, 0, 1).chopped(1));

        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(!row("codex:gpt-6.1").isEmpty());
        const QVariantMap big = row("codex:gpt-6.1");
        QCOMPARE(big.value("service").toString(), "codex");
        QCOMPARE(big.value("name").toString(), "Codex");
        QCOMPARE(big.value("inputTokens").toLongLong(), 200 + 200);
        QCOMPARE(big.value("cacheReadTokens").toLongLong(), 800 + 100);
        QCOMPARE(big.value("outputTokens").toLongLong(), 27);
        QCOMPARE(big.value("requests").toInt(), 2);
        const QVariantMap mini = row("codex:gpt-6.1-mini");
        QCOMPARE(mini.value("inputTokens").toLongLong(), 50);
        QCOMPARE(mini.value("outputTokens").toLongLong(), 5);
        QCOMPARE(mini.value("requests").toInt(), 1);
        QVERIFY(row("codex:fake").isEmpty());
        // Claude Code's rows stay as they were.
        QCOMPARE(row("claude-code:claude-opus-5-5").value("requests").toInt(), 2);
        for (const QVariant &v : service()->property("usage").toList())
            for (const QVariant &field : v.toMap())
                QVERIFY(!field.toString().contains("SECRET"));

        // The cut line ends: resp_4 counted, with the model of its turn.
        append(b, "\n");
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_COMPARE(row("codex:gpt-6.1").value("requests").toInt(), 3);
    }

    // Codex's plan limits (aiusage/1.1): the newest "rate_limits" of its
    // logs on each Codex row, in percent, the fullest first; the widget
    // shows the fullest as "AI 42%" and the card each window once.
    void codexLimits()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const QString file = codex() + "/sessions/" + now.toString("yyyy/MM/dd") + "/rollout-limits.jsonl";
        const qint64 inFiveHours = QDateTime::currentSecsSinceEpoch() + 4 * 3600;
        // An older snapshot (90 %) written after the newer one: the time wins.
        append(file, "{\"timestamp\":\"" + stamp(now.addSecs(-60)) + "\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                     "\"token_count\",\"info\":null,\"rate_limits\":{\"primary\":{\"used_percent\":42.0,"
                     "\"window_minutes\":300,\"resets_at\":" + QByteArray::number(inFiveHours) + "},\"secondary\":{"
                     "\"used_percent\":12.5,\"window_minutes\":10080,\"resets_in_seconds\":86400}}}}\n");
        append(file, "{\"timestamp\":\"" + stamp(now.addSecs(-3600)) + "\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                     "\"token_count\",\"info\":null,\"rate_limits\":{\"primary\":{\"used_percent\":90.0,"
                     "\"window_minutes\":300,\"resets_at\":" + QByteArray::number(inFiveHours) + "}}}}\n");
        // A prompt that mentions rate limits changes nothing.
        append(file, "{\"timestamp\":\"" + stamp(now) + "\",\"type\":\"response_item\",\"payload\":{\"type\":\"message\","
                     "\"content\":[{\"type\":\"input_text\",\"text\":\"SECRET \\\"rate_limits\\\":{\\\"primary\\\":"
                     "{\\\"used_percent\\\":99}}\"}]}}\n");

        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(!row("codex:gpt-6.1").value("limits").toList().isEmpty());
        const QVariantMap r = row("codex:gpt-6.1");
        const QVariantList limits = r.value("limits").toList();
        QCOMPARE(limits.size(), 2);
        const QVariantMap first = limits.at(0).toMap();
        QCOMPARE(first.value("kind").toString(), QString("percent"));
        QCOMPARE(first.value("used").toDouble(), 42.0);
        QCOMPARE(first.value("limit").toDouble(), 100.0);
        QCOMPARE(first.value("windowMinutes").toInt(), 300);
        QCOMPARE(first.value("name").toString(), QString("5 hours"));
        QCOMPARE(first.value("resetsAt").toDateTime().toSecsSinceEpoch(), inFiveHours);
        const QVariantMap week = limits.at(1).toMap();
        QCOMPARE(week.value("name").toString(), QString("week"));
        QCOMPARE(week.value("used").toDouble(), 12.5);
        QVERIFY(week.value("resetsAt").toDateTime().isValid());
        // 1.0's keys: the fullest.
        QCOMPARE(r.value("unit").toString(), QString("percent"));
        QCOMPARE(r.value("limit").toDouble(), 100.0);
        QCOMPARE(r.value("used").toDouble(), 42.0);
        // Every Codex row has them; Claude Code's none.
        QCOMPARE(row("codex:gpt-6.1-mini").value("limits").toList().size(), 2);
        QVERIFY(row("claude-code:claude-opus-5-5").value("limits").toList().isEmpty());
        QCOMPARE(row("claude-code:claude-opus-5-5").value("limit").toDouble(), 0.0);

        // The widget: the fullest limit instead of the tokens; the plan once.
        QQuickItem *w = widget();
        QVERIFY2(w, noWidget().constData());
        QQuickItem *label = find(w, [](QQuickItem *i) { return i->objectName() == "aiusageLabel"; });
        QVERIFY(label);
        QTRY_COMPARE(label->property("text").toString(), QString("AI 42%"));
        QCOMPARE(w->property("plans").toList().size(), 1);
        QTest::mouseClick(left(), Qt::LeftButton, {}, w->mapToScene(QPointF(w->width() / 2, w->height() / 2)).toPoint());
        QObject *card = TestItems::findChild<QObject *>(w, "aiusageCard");
        QVERIFY(card);
        QTRY_VERIFY(card->property("opened").toBool());
        auto content = card->property("contentItem").value<QQuickItem *>();
        QTRY_VERIFY(find(content, [](QQuickItem *i) { return i->objectName() == "plan:codex"; }));
        QQuickItem *limit = find(content, [](QQuickItem *i) { return i->objectName() == "limit:codex:0"; });
        QVERIFY(limit);
        QQuickItem *text = find(limit, [](QQuickItem *i) { return i->objectName() == "limitText"; });
        QVERIFY(text);
        QVERIFY2(text->property("text").toString().startsWith("42% of the 5 hours"), qPrintable(text->property("text").toString()));
        QMetaObject::invokeMethod(card, "close");
        QTRY_VERIFY(!card->property("visible").toBool());
        for (const QVariant &v : service()->property("usage").toList())
            QVERIFY(!QJsonDocument::fromVariant(v).toJson().contains("SECRET"));

        // A window that has started again since: 0 % used.
        append(file, "{\"timestamp\":\"" + stamp(now.addSecs(1)) + "\",\"type\":\"event_msg\",\"payload\":{\"type\":"
                     "\"token_count\",\"rate_limits\":{\"primary\":{\"used_percent\":70.0,\"window_minutes\":300,"
                     "\"resets_at\":" + QByteArray::number(QDateTime::currentSecsSinceEpoch() - 10) + "}}}}\n");
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_COMPARE(row("codex:gpt-6.1").value("limits").toList().size(), 1);
        QCOMPARE(row("codex:gpt-6.1").value("limits").toList().at(0).toMap().value("used").toDouble(), 0.0);
        QVERIFY(!row("codex:gpt-6.1").value("limits").toList().at(0).toMap().value("resetsAt").toDateTime().isValid());
    }

    // The services' APIs: nothing asked without a key; with one, the month's
    // usage per model (pages followed) and the cost in the account's
    // currency; the key goes only into its header, never into a row.
    void apiServices()
    {
        QCOMPARE(m_apis.asked.size(), 0); // no key yet: no request at all
        SecretStore store;
        QVERIFY(store.set("ushellnt.aiusage", "openaiAdminKey", FakeApis::kOpenAiKey));
        QVERIFY(store.set("ushellnt.aiusage", "anthropicAdminKey", FakeApis::kAnthropicKey));
        QMetaObject::invokeMethod(service(), "refresh");

        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:gpt-4o").isEmpty(), TestTime::ms(15000));
        const QVariantMap gpt = row("openai:gpt-4o");
        QCOMPARE(gpt.value("service").toString(), QString("openai"));
        QCOMPARE(gpt.value("name").toString(), QString("OpenAI API"));
        QCOMPARE(gpt.value("inputTokens").toLongLong(), 700); // the cached 300 taken off
        QCOMPARE(gpt.value("cacheReadTokens").toLongLong(), 300);
        QCOMPARE(gpt.value("outputTokens").toLongLong(), 200);
        QCOMPARE(gpt.value("requests").toInt(), 5);
        QCOMPARE(gpt.value("spent").toDouble(), 1.25);
        QCOMPARE(gpt.value("currency").toString(), QString("USD"));
        QCOMPARE(gpt.value("cost").toDouble(), 1.25);
        QCOMPARE(gpt.value("state").toString(), QString("ok"));
        QVERIFY(gpt.value("lastUsed").toDateTime().isValid());
        // The second page.
        QCOMPARE(row("openai:gpt-4o-mini").value("inputTokens").toLongLong(), 50);
        QCOMPARE(row("openai:gpt-4o-mini").value("spent").toDouble(), -1.0);
        // A cost no model is named for: a row of its own.
        QCOMPARE(row("openai:other costs").value("spent").toDouble(), 0.5);

        QTRY_VERIFY_WITH_TIMEOUT(!row("anthropic:claude-opus-5-5").isEmpty(), TestTime::ms(15000));
        const QVariantMap opus = row("anthropic:claude-opus-5-5");
        QCOMPARE(opus.value("inputTokens").toLongLong(), 400);
        QCOMPARE(opus.value("cacheReadTokens").toLongLong(), 1000);
        QCOMPARE(opus.value("cacheWriteTokens").toLongLong(), 75);
        QCOMPARE(opus.value("outputTokens").toLongLong(), 60);
        QCOMPARE(opus.value("requests").toInt(), 0); // the report does not say
        QCOMPARE(opus.value("spent").toDouble(), 2.5); // 250 cents
        QCOMPARE(opus.value("currency").toString(), QString("EUR"));
        QCOMPARE(opus.value("cost").toDouble(), -1.0); // 1.0's cost is US dollars only

        // Each key only in its own service's header; never in a row.
        for (const FakeApis::Asked &a : std::as_const(m_apis.asked)) {
            if (a.path.startsWith("/v1/organization/"))
                QCOMPARE(a.key, QByteArray(FakeApis::kOpenAiKey));
            else
                QCOMPARE(a.key, QByteArray(FakeApis::kAnthropicKey));
        }
        QCOMPARE(m_apis.count("/v1/organization/usage/completions"), 2);
        QCOMPARE(m_apis.count("/v1/organization/costs"), 1);
        QCOMPARE(m_apis.count("/v1/organizations/usage_report/messages"), 1);
        QCOMPARE(m_apis.count("/v1/organizations/cost_report"), 1);
        for (const QVariant &v : service()->property("usage").toList()) {
            const QByteArray json = QJsonDocument::fromVariant(v).toJson();
            QVERIFY(!json.contains("sk-admin-test"));
            QVERIFY(!json.contains("sk-ant-admin-test"));
        }

        // The widget: what it cost, per currency.
        QQuickItem *w = widget();
        QVERIFY2(w, noWidget().constData());
        QTRY_COMPARE(w->property("spent").toList().size(), 2);
        const QVariantList spent = w->property("spent").toList();
        QCOMPARE(spent.at(0).toMap().value("currency").toString(), QString("EUR"));
        QCOMPARE(spent.at(0).toMap().value("amount").toDouble(), 2.5);
        QCOMPARE(spent.at(1).toMap().value("currency").toString(), QString("USD"));
        QCOMPARE(spent.at(1).toMap().value("amount").toDouble(), 1.75);

        // Asked again at once: within the minute, not again.
        const qsizetype before = m_apis.asked.size();
        QMetaObject::invokeMethod(service(), "refresh");
        QTest::qWait(TestTime::ms(1500));
        QCOMPARE(m_apis.asked.size(), before);
    }

    // A key the service refuses: a row that says so; the key taken out:
    // the service's rows go, and nothing more is asked.
    void apiKeyRefused()
    {
        SecretStore store;
        QVERIFY(store.set("ushellnt.aiusage", "openaiAdminKey", "sk-admin-wrong-key-3333"));
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:").isEmpty(), TestTime::ms(15000));
        const QVariantMap r = row("openai:");
        QCOMPARE(r.value("state").toString(), QString("error"));
        QVERIFY2(r.value("detail").toString().contains("401"), qPrintable(r.value("detail").toString()));
        // Another account's numbers are not this one's.
        QVERIFY(row("openai:gpt-4o").isEmpty());

        QVERIFY(store.forget("ushellnt.aiusage", "openaiAdminKey"));
        QMetaObject::invokeMethod(service(), "refresh");
        QTRY_VERIFY(row("openai:").isEmpty());
        const int before = m_apis.count("/v1/organization/");
        QMetaObject::invokeMethod(service(), "refresh");
        QTest::qWait(TestTime::ms(1500));
        QCOMPARE(m_apis.count("/v1/organization/"), before);
        // Anthropic's key is still there: its rows stay.
        QVERIFY(!row("anthropic:claude-opus-5-5").isEmpty());
        QVERIFY(store.forget("ushellnt.aiusage", "anthropicAdminKey"));
    }
};

QTEST_MAIN(TestAiUsage)
#include "tst_aiusage.moc"
