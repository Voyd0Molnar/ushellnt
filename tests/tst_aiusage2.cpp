// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// AI usage, the provider alone: the aiusage plugin loaded into the test (as
// tst_recent does), both its versions acquired as the core would. What it
// reads is made up: Claude Code and Codex logs in a temporary folder, the
// OpenAI and Anthropic admin APIs on 127.0.0.1, the keys in the secrets
// store's test file. Checks: aiusage/1.1 carries the cost, the fullest
// limit (limitPercent, resetsAt) and where a row comes from; 1.0 is still
// served from the same object; a key never reaches a log line, a row or any
// other file; the services are not asked on the provider's own clock while
// the machine saves power, nor twice within the minute; Codex's plan limits
// in percent; logs of a Codex too old to count are said, not counted.

#include "testtime.h"

#include "rep_aiusage_1_0_replica.h"
#include "rep_aiusage_1_1_replica.h"

#include <ushellnt/provider.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QPluginLoader>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <algorithm>
#include <memory>

// A test run (the suite sets the hermetic switch: docs/test-matrix.md): no
// network host but the test's own, power saving only when a test asks for
// it (ushellnt/pace.h), debug lines on so a key in one would show.
static const bool g_testEnv = [] {
    qputenv("USHELLNT_NET_ALLOW", "127.0.0.1");
    qputenv("USHELLNT_DEBUG", "1");
    qunsetenv("USHELLNT_TEST_POWER_SAVING");
    qunsetenv("USHELLNT_TEST_AWAY");
    return true;
}();

// Every log line of the test's process, the provider's included (it runs
// here); its reading thread logs too.
static QMutex g_logLock;
static QStringList g_log;
static QtMessageHandler g_previous = nullptr;
static void keepLog(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    {
        QMutexLocker lock(&g_logLock);
        g_log.append(message);
    }
    if (g_previous)
        g_previous(type, context, message);
}

static const char *const kOpenAiKey = "sk-admin-test2-openai-5555";
static const char *const kAnthropicKey = "sk-ant-admin-test2-6666";

// Made-up OpenAI and Anthropic admin APIs: one page of usage and one of
// costs each, 401 for any other key. What was asked, and with which key,
// is kept.
class FakeApis : public QTcpServer
{
public:
    struct Asked
    {
        QByteArray path, key, request;
    };
    QList<Asked> asked;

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
                    asked.append({path, key, request});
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
    static QByteArray monthStart()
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
            if (path.startsWith("/v1/organization/usage/completions"))
                return "{\"object\":\"page\",\"data\":[{\"object\":\"bucket\",\"start_time\":" + monthStart() +
                       ",\"end_time\":" + monthStart() + ",\"results\":[{\"object\":\"organization.usage.completions.result\","
                       "\"input_tokens\":1000,\"output_tokens\":200,\"input_cached_tokens\":300,\"num_model_requests\":5,"
                       "\"model\":\"gpt-4o\"}]}],\"has_more\":false,\"next_page\":null}";
            if (path.startsWith("/v1/organization/costs"))
                return "{\"object\":\"page\",\"data\":[{\"object\":\"bucket\",\"start_time\":" + monthStart() +
                       ",\"end_time\":" + monthStart() + ",\"results\":["
                       "{\"object\":\"organization.costs.result\",\"amount\":{\"value\":1.25,\"currency\":\"usd\"},"
                       "\"line_item\":\"gpt-4o, input\",\"project_id\":null}]}],\"has_more\":false,\"next_page\":null}";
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
                       "\"model\":\"claude-opus-5-5\"}]}],\"has_more\":false,\"next_page\":null}";
            if (path.startsWith("/v1/organizations/cost_report"))
                return "{\"data\":[{\"starting_at\":\"" + day + "\",\"ending_at\":\"" + day + "\",\"results\":[{"
                       "\"currency\":\"EUR\",\"amount\":\"250\",\"description\":\"Claude Opus usage\","
                       "\"cost_type\":\"tokens\",\"model\":\"claude-opus-5-5\"}]}],\"has_more\":false,\"next_page\":null}";
        }
        *status = 404;
        return "{}";
    }
};

class TestAiUsage2 : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    FakeApis m_apis;
    QPluginLoader m_loader{QStringLiteral(AIUSAGE_PLUGIN)};
    UShellNT::ProviderPlugin *m_plugin = nullptr;
    QJsonObject m_manifest;
    std::unique_ptr<QRemoteObjectHost> m_host;
    std::unique_ptr<QRemoteObjectNode> m_node;
    std::unique_ptr<AiUsageV1_0Replica> m_v10;
    std::unique_ptr<AiUsageV1_1Replica> m_v11;
    int m_runs = 0;

    // The secrets store's test file: the suite's, else one of the test's own.
    QString secrets() const { return qEnvironmentVariable("USHELLNT_SECRETS_FAKE"); }

    // The keys as the secrets store's test file keeps them.
    void setKeys(bool openai, bool anthropic)
    {
        QJsonObject keys;
        if (openai)
            keys.insert("ushellnt.aiusage/openaiAdminKey", QString::fromLatin1(kOpenAiKey));
        if (anthropic)
            keys.insert("ushellnt.aiusage/anthropicAdminKey", QString::fromLatin1(kAnthropicKey));
        QFile f(secrets());
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(QJsonDocument(keys).toJson());
    }

    // A Codex home of its own for a test: the provider reads it from then on.
    QString codexHome(const QString &name)
    {
        const QString home = m_dir.filePath("codex-" + name);
        QDir().mkpath(home + "/sessions");
        qputenv("USHELLNT_AIUSAGE_CODEX_FAKE", home.toLocal8Bit());
        return home;
    }
    static QString rollout(const QString &home, const QString &name)
    {
        return home + "/sessions/" + QDate::currentDate().toString("yyyy/MM/dd") + "/rollout-" + name + ".jsonl";
    }
    static void append(const QString &file, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        QVERIFY(f.open(QIODevice::Append));
        f.write(text);
    }

    // Codex rollout lines: the new shape (a "token_usage_record" per
    // answer) and the older one (only "token_count" events).
    static QByteArray stamp(const QDateTime &at) { return at.toUTC().toString(Qt::ISODateWithMs).toLatin1(); }
    static QByteArray codexTurn(const QByteArray &model, const QDateTime &at)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"type\":\"turn_context\",\"payload\":{\"turn_id\":\"t\","
               "\"cwd\":\"/home/user\",\"model\":\"" + model + "\",\"effort\":\"high\"}}\n";
    }
    static QByteArray codexRecord(const QByteArray &id, const QDateTime &at, int in, int cached, int out)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"type\":\"token_usage_record\",\"payload\":{\"thread_id\":\"th\","
               "\"turn_id\":\"t\",\"response_id\":\"" + id + "\",\"usage\":{\"input_tokens\":" + QByteArray::number(in) +
               ",\"cached_input_tokens\":" + QByteArray::number(cached) + ",\"cache_write_input_tokens\":0,"
               "\"output_tokens\":" + QByteArray::number(out) + ",\"reasoning_output_tokens\":0,\"total_tokens\":" +
               QByteArray::number(in + out) + "}}}\n";
    }
    static QByteArray codexTokenCount(const QDateTime &at, int in, int out, const QByteArray &rateLimits)
    {
        const QByteArray usage = "{\"input_tokens\":" + QByteArray::number(in) + ",\"cached_input_tokens\":0,"
                                 "\"output_tokens\":" + QByteArray::number(out) + ",\"reasoning_output_tokens\":0,"
                                 "\"total_tokens\":" + QByteArray::number(in + out) + "}";
        return "{\"timestamp\":\"" + stamp(at) + "\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
               "\"info\":{\"total_token_usage\":" + usage + ",\"last_token_usage\":" + usage +
               ",\"model_context_window\":272000}" + (rateLimits.isEmpty() ? QByteArray() : ",\"rate_limits\":" + rateLimits) +
               "}}\n";
    }
    static QByteArray codexLimits(const QDateTime &at, const QByteArray &rateLimits)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
               "\"info\":null,\"rate_limits\":" + rateLimits + "}}\n";
    }
    // A prompt that names the new shape: it must not make an old log new.
    static QByteArray codexPrompt(const QDateTime &at)
    {
        return "{\"timestamp\":\"" + stamp(at) + "\",\"type\":\"response_item\",\"payload\":{\"type\":\"message\","
               "\"role\":\"user\",\"content\":[{\"type\":\"input_text\",\"text\":\"SECRET "
               "\\\"type\\\":\\\"token_usage_record\\\"\"}]}}\n";
    }

    // The provider, published on a node of its own as the core would.
    bool start()
    {
        const QUrl url(QStringLiteral("local:ushellnt-tst-aiusage2-%1-%2").arg(QCoreApplication::applicationPid()).arg(++m_runs));
        m_host = std::make_unique<QRemoteObjectHost>(url);
        if (!m_plugin->start(m_host.get(), m_manifest))
            return false;
        m_node = std::make_unique<QRemoteObjectNode>();
        if (!m_node->connectToNode(url))
            return false;
        m_v10.reset(m_node->acquire<AiUsageV1_0Replica>());
        m_v11.reset(m_node->acquire<AiUsageV1_1Replica>());
        return m_v10->waitForSource(TestTime::ms(5000)) && m_v11->waitForSource(TestTime::ms(5000));
    }
    void stop()
    {
        m_v11.reset();
        m_v10.reset();
        m_node.reset();
        m_host.reset();
    }
    static QVariantMap find(const QVariantList &rows, const QString &id)
    {
        for (const QVariant &v : rows)
            if (v.toMap().value("id").toString() == id)
                return v.toMap();
        return {};
    }
    QVariantMap row(const QString &id) { return m_v11 ? find(m_v11->usage(), id) : QVariantMap(); }
    QVariantMap row10(const QString &id) { return m_v10 ? find(m_v10->usage(), id) : QVariantMap(); }

private slots:
    void initTestCase()
    {
        QVERIFY(g_testEnv);
        g_previous = qInstallMessageHandler(keepLog);
        QLoggingCategory::setFilterRules("*.debug=true\nqt.*.debug=false");
        QVERIFY(m_dir.isValid());
        QVERIFY(m_apis.isListening());
        QDir().mkpath(m_dir.filePath("projects"));
        qputenv("USHELLNT_AIUSAGE_FAKE", m_dir.filePath("projects").toLocal8Bit());
        if (qEnvironmentVariableIsEmpty("USHELLNT_SECRETS_FAKE"))
            qputenv("USHELLNT_SECRETS_FAKE", m_dir.filePath("secrets.json").toLocal8Bit());
        // The suite's file is in test-data/<test>, which only a shell makes
        // (its state folder there): none runs here, and on a fresh build
        // the folder is not there yet - setKeys() could not write (VM run 23).
        QVERIFY(QDir().mkpath(QFileInfo(secrets()).absolutePath()));
        QFile::remove(secrets());
        qputenv("USHELLNT_AIUSAGE_OPENAI_URL", m_apis.base().toLatin1());
        qputenv("USHELLNT_AIUSAGE_ANTHROPIC_URL", m_apis.base().toLatin1());

        QFile f(TEST_SOURCE "/plugins/ushellnt.aiusage/plugin.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        m_manifest = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(m_manifest.value("id").toString(), QString("ushellnt.aiusage"));
        QObject *instance = m_loader.instance();
        QVERIFY2(instance, qPrintable(m_loader.errorString()));
        m_plugin = qobject_cast<UShellNT::ProviderPlugin *>(instance);
        QVERIFY(m_plugin);
    }
    void cleanup()
    {
        stop();
        QFile::remove(secrets());
        qunsetenv("USHELLNT_TEST_POWER_SAVING");
        m_apis.asked.clear();
    }
    void cleanupTestCase()
    {
        qInstallMessageHandler(g_previous);
    }

    // One object, both versions: 1.1 has the cost in the account's currency,
    // the fullest limit and the source; 1.0 the same rows.
    void servesBothVersions()
    {
        const QString home = codexHome("both");
        const QDateTime now = QDateTime::currentDateTime();
        const qint64 inThreeHours = QDateTime::currentSecsSinceEpoch() + 3 * 3600;
        const QString file = rollout(home, "both");
        append(file, codexTurn("gpt-6.1", now.addSecs(-30)));
        append(file, codexRecord("resp_1", now.addSecs(-20), 1000, 400, 50));
        append(file, codexLimits(now.addSecs(-10), "{\"primary\":{\"used_percent\":62.0,\"window_minutes\":300,\"resets_at\":" +
                                                     QByteArray::number(inThreeHours) + "},\"secondary\":{\"used_percent\":20.0,"
                                                     "\"window_minutes\":10080,\"resets_in_seconds\":172800}}"));
        setKeys(true, true);
        QVERIFY(start());

        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:gpt-4o").isEmpty(), TestTime::ms(15000));
        QTRY_VERIFY_WITH_TIMEOUT(!row("anthropic:claude-opus-5-5").isEmpty(), TestTime::ms(15000));
        QTRY_VERIFY_WITH_TIMEOUT(!row("codex:gpt-6.1").isEmpty(), TestTime::ms(15000));

        const QVariantMap gpt = row("openai:gpt-4o");
        QCOMPARE(gpt.value("spent").toDouble(), 1.25);
        QCOMPARE(gpt.value("currency").toString(), QString("USD"));
        QCOMPARE(gpt.value("cost").toDouble(), 1.25);
        QCOMPARE(gpt.value("source").toString(), QString("api"));
        QCOMPARE(gpt.value("limitPercent").toDouble(), -1.0);
        QCOMPARE(gpt.value("state").toString(), QString("ok"));

        const QVariantMap opus = row("anthropic:claude-opus-5-5");
        QCOMPARE(opus.value("spent").toDouble(), 2.5);
        QCOMPARE(opus.value("currency").toString(), QString("EUR"));
        QCOMPARE(opus.value("cost").toDouble(), -1.0); // 1.0's cost is US dollars only
        QCOMPARE(opus.value("source").toString(), QString("api"));

        const QVariantMap codex = row("codex:gpt-6.1");
        QCOMPARE(codex.value("source").toString(), QString("logs"));
        QCOMPARE(codex.value("inputTokens").toLongLong(), 600); // the cached 400 taken off
        QCOMPARE(codex.value("cacheReadTokens").toLongLong(), 400);
        QCOMPARE(codex.value("spent").toDouble(), -1.0);
        QCOMPARE(codex.value("currency").toString(), QString());
        QCOMPARE(codex.value("limitPercent").toDouble(), 62.0);
        QCOMPARE(codex.value("resetsAt").toDateTime().toSecsSinceEpoch(), inThreeHours);
        QCOMPARE(codex.value("limits").toList().size(), 2);

        // 1.0: the same rows, its own keys as they were.
        QTRY_VERIFY(m_v10->usage() == m_v11->usage());
        QCOMPARE(m_v10->month(), QDate::currentDate().toString("yyyy-MM"));
        QTRY_VERIFY(m_v10->updatedAt().isValid());
        const QVariantMap codex10 = row10("codex:gpt-6.1");
        QCOMPARE(codex10.value("unit").toString(), QString("percent"));
        QCOMPARE(codex10.value("limit").toDouble(), 100.0);
        QCOMPARE(codex10.value("used").toDouble(), 62.0);
        QCOMPARE(codex10.value("outputTokens").toLongLong(), 50);
        QCOMPARE(row10("openai:gpt-4o").value("cost").toDouble(), 1.25);
        QCOMPARE(row10("openai:gpt-4o").value("inputTokens").toLongLong(), 700);
        // A 1.0 consumer can ask too.
        m_v10->refresh();
        QTRY_VERIFY(!row10("codex:gpt-6.1").isEmpty());
    }

    // A key goes into its own service's header and nowhere else: not the
    // address, not a log line, not a row, not a file but the store's.
    void keyNeverInLogsOrLayout()
    {
        codexHome("keys");
        {
            QMutexLocker lock(&g_logLock);
            g_log.clear();
        }
        setKeys(true, true);
        QVERIFY(start());
        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:gpt-4o").isEmpty(), TestTime::ms(15000));
        QTRY_VERIFY_WITH_TIMEOUT(!row("anthropic:claude-opus-5-5").isEmpty(), TestTime::ms(15000));
        QVERIFY(!m_apis.asked.isEmpty());
        for (const FakeApis::Asked &a : std::as_const(m_apis.asked)) {
            QCOMPARE(a.key, QByteArray(a.path.startsWith("/v1/organization/") ? kOpenAiKey : kAnthropicKey));
            QVERIFY(!a.path.contains(kOpenAiKey));
            QVERIFY(!a.path.contains(kAnthropicKey));
            // The other service's key is never sent along.
            QVERIFY(!a.request.contains(a.path.startsWith("/v1/organization/") ? kAnthropicKey : kOpenAiKey));
        }

        // A key the service refuses: the row says so, without the key.
        QFile f(secrets());
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{\"ushellnt.aiusage/openaiAdminKey\": \"sk-admin-wrong-test2-7777\"}");
        f.close();
        m_v11->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:").isEmpty(), TestTime::ms(15000));
        QCOMPARE(row("openai:").value("state").toString(), QString("error"));

        for (const char *key : {kOpenAiKey, kAnthropicKey, "sk-admin-wrong-test2-7777"}) {
            {
                QMutexLocker lock(&g_logLock);
                for (const QString &line : std::as_const(g_log))
                    QVERIFY2(!line.contains(QLatin1String(key)), qPrintable("a log line has a key: " + line.left(80)));
            }
            for (const QVariant &v : m_v11->usage())
                QVERIFY(!QJsonDocument::fromVariant(v).toJson().contains(key));
            // No file the shell writes - a layout, a state file, a cache -
            // has it; only the store's own test file does.
            QStringList folders{m_dir.path()};
            for (const char *variable : {"USHELLNT_STATE_DIR", "USHELLNT_CONFIG_DIR"})
                if (!qEnvironmentVariableIsEmpty(variable))
                    folders << qEnvironmentVariable(variable);
            for (const QString &folder : std::as_const(folders)) {
                QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QString path = it.next();
                    if (QFileInfo(path) == QFileInfo(secrets()))
                        continue;
                    QFile file(path);
                    if (!file.open(QIODevice::ReadOnly))
                        continue; // another test's, still open
                    QVERIFY2(!file.readAll().contains(key), qPrintable(path));
                }
            }
        }
        // The keys are secret settings: the store keeps them, never the
        // layout (the store's own guarantees: tst_secrets).
        const QJsonObject settings = m_manifest.value("settings").toObject();
        for (const char *name : {"openaiAdminKey", "anthropicAdminKey"}) {
            QCOMPARE(settings.value(name).toObject().value("type").toString(), QString("secret"));
            QCOMPARE(settings.value(name).toObject().value("scope").toString(), QString("plugin"));
        }
        // Only the hosts the manifest names.
        const QJsonArray hosts = m_manifest.value("permissions").toObject().value("network").toArray();
        QVERIFY(hosts.contains(QJsonValue("api.openai.com")));
        QVERIFY(hosts.contains(QJsonValue("api.anthropic.com")));
    }

    // While the machine saves power the provider's own clock asks no
    // service; the card's refresh still does, then not again within the
    // minute (nor on the clock within fifteen).
    void pacing()
    {
        if (qEnvironmentVariableIntValue("USHELLNT_HERMETIC") != 1)
            QSKIP("power saving is made up only in a hermetic run (USHELLNT_HERMETIC=1, as CTest sets it)");
        codexHome("pacing");
        setKeys(true, false);
        qputenv("USHELLNT_TEST_POWER_SAVING", "1");
        QVERIFY(start());
        QTRY_VERIFY(m_v11->updatedAt().isValid()); // the logs were read
        QTest::qWait(TestTime::ms(1000));
        QCOMPARE(m_apis.asked.size(), 0); // the start's own look: not on battery

        m_v11->refresh(); // the card opening
        QTRY_VERIFY_WITH_TIMEOUT(!row("openai:gpt-4o").isEmpty(), TestTime::ms(15000));
        QCOMPARE(m_apis.count("/v1/organization/usage/completions"), 1);
        QCOMPARE(m_apis.count("/v1/organization/costs"), 1);
        QCOMPARE(m_apis.count("/v1/organizations/"), 0); // no Anthropic key: never asked

        const qsizetype before = m_apis.asked.size();
        m_v11->refresh();
        m_v10->refresh();
        QTest::qWait(TestTime::ms(1500));
        QCOMPARE(m_apis.asked.size(), before);

        qunsetenv("USHELLNT_TEST_POWER_SAVING");
        m_v11->refresh();
        QTest::qWait(TestTime::ms(1500));
        QCOMPARE(m_apis.asked.size(), before);
    }

    // Codex's plan as its logs tell it: the newest snapshot of any line
    // wins, "resets_at" or "resets_in_seconds" from the line's time, the
    // fullest window first and in the row's limitPercent and resetsAt.
    void codexPercentages()
    {
        const QString home = codexHome("percent");
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime newest = now.addSecs(-60);
        const qint64 inThreeHours = QDateTime::currentSecsSinceEpoch() + 3 * 3600;
        const QString file = rollout(home, "percent");
        append(file, codexTurn("gpt-6.1", now.addSecs(-300)));
        append(file, codexRecord("resp_p1", now.addSecs(-290), 200, 0, 20));
        append(file, codexLimits(newest, "{\"primary\":{\"used_percent\":62.0,\"window_minutes\":300,\"resets_at\":" +
                                             QByteArray::number(inThreeHours) + "},\"secondary\":{\"used_percent\":80.0,"
                                             "\"window_minutes\":10080,\"resets_in_seconds\":259200}}"));
        // Older, written later: the time wins.
        append(file, codexLimits(now.addSecs(-3600), "{\"primary\":{\"used_percent\":99.0,\"window_minutes\":300,"
                                                     "\"resets_at\":" + QByteArray::number(inThreeHours) + "}}"));
        QVERIFY(start());
        QTRY_VERIFY_WITH_TIMEOUT(!row("codex:gpt-6.1").value("limits").toList().isEmpty(), TestTime::ms(15000));
        const QVariantMap r = row("codex:gpt-6.1");
        const QVariantList limits = r.value("limits").toList();
        QCOMPARE(limits.size(), 2);
        const QVariantMap week = limits.at(0).toMap();
        QCOMPARE(week.value("name").toString(), QString("week"));
        QCOMPARE(week.value("kind").toString(), QString("percent"));
        QCOMPARE(week.value("used").toDouble(), 80.0);
        QCOMPARE(week.value("limit").toDouble(), 100.0);
        QCOMPARE(week.value("windowMinutes").toInt(), 10080);
        QCOMPARE(week.value("resetsAt").toDateTime().toSecsSinceEpoch(), newest.addSecs(259200).toSecsSinceEpoch());
        const QVariantMap hours = limits.at(1).toMap();
        QCOMPARE(hours.value("name").toString(), QString("5 hours"));
        QCOMPARE(hours.value("used").toDouble(), 62.0);
        QCOMPARE(hours.value("resetsAt").toDateTime().toSecsSinceEpoch(), inThreeHours);

        QCOMPARE(r.value("limitPercent").toDouble(), 80.0);
        QCOMPARE(r.value("resetsAt").toDateTime().toSecsSinceEpoch(), newest.addSecs(259200).toSecsSinceEpoch());
        QCOMPARE(r.value("unit").toString(), QString("percent"));
        QCOMPARE(r.value("used").toDouble(), 80.0);
        QCOMPARE(row10("codex:gpt-6.1").value("used").toDouble(), 80.0);
        QCOMPARE(m_apis.asked.size(), 0); // no key: no request
    }

    // A Codex that writes only "token_count" events: nothing of it is
    // counted (an answer could count twice), a row says the version is too
    // old, its limits still show. A log of a newer Codex is counted and does
    // not say so.
    void oldCodexShape()
    {
        const QString oldHome = codexHome("old");
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime limitsAt = now.addSecs(-30);
        const QString oldFile = rollout(oldHome, "old");
        append(oldFile, codexTurn("gpt-5", now.addSecs(-120)));
        append(oldFile, codexPrompt(now.addSecs(-110)));
        append(oldFile, codexTokenCount(now.addSecs(-100), 1200, 80, QByteArray()));
        append(oldFile, codexTokenCount(limitsAt, 1500, 90,
                                        "{\"primary\":{\"used_percent\":30.0,\"window_minutes\":300,\"resets_in_seconds\":3600}}"));
        QVERIFY(start());

        QTRY_VERIFY_WITH_TIMEOUT(!row("codex:").isEmpty(), TestTime::ms(15000));
        const QVariantMap r = row("codex:");
        QCOMPARE(r.value("service").toString(), QString("codex"));
        QCOMPARE(r.value("state").toString(), QString("error"));
        QCOMPARE(r.value("detailId").toString(), QString("aiusage.codexTooOld"));
        QVERIFY2(r.value("detail").toString().contains("too old"), qPrintable(r.value("detail").toString()));
        QCOMPARE(r.value("source").toString(), QString("logs"));
        QCOMPARE(r.value("inputTokens").toLongLong(), 0);
        QCOMPARE(r.value("limitPercent").toDouble(), 30.0);
        QCOMPARE(r.value("limits").toList().size(), 1);
        QCOMPARE(r.value("resetsAt").toDateTime().toSecsSinceEpoch(), limitsAt.addSecs(3600).toSecsSinceEpoch());
        // Nothing counted from it.
        for (const QVariant &v : m_v11->usage()) {
            const QVariantMap each = v.toMap();
            if (each.value("service").toString() == "codex")
                QCOMPARE(each.value("model").toString(), QString());
            QVERIFY(!QJsonDocument::fromVariant(v).toJson().contains("SECRET"));
        }
        // 1.0 sees the same row.
        QTRY_COMPARE(row10("codex:").value("state").toString(), QString("error"));

        // A newer Codex's log beside it: counted; the old one still said.
        const QString newFile = rollout(oldHome, "new");
        append(newFile, codexTurn("gpt-6.1", now.addSecs(-20)));
        append(newFile, codexTokenCount(now.addSecs(-15), 300, 30, QByteArray()));
        append(newFile, codexRecord("resp_n1", now.addSecs(-15), 300, 0, 30));
        m_v11->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!row("codex:gpt-6.1").isEmpty(), TestTime::ms(15000));
        QCOMPARE(row("codex:gpt-6.1").value("inputTokens").toLongLong(), 300);
        QVERIFY(!row("codex:").isEmpty());

        // Only newer logs: nothing to say.
        const QString newHome = codexHome("new");
        const QString onlyNew = rollout(newHome, "new");
        append(onlyNew, codexTurn("gpt-6.1", now.addSecs(-20)));
        append(onlyNew, codexTokenCount(now.addSecs(-15), 300, 30, QByteArray()));
        append(onlyNew, codexRecord("resp_n2", now.addSecs(-15), 300, 0, 30));
        m_v11->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(row("codex:").isEmpty(), TestTime::ms(15000));
        QVERIFY(!row("codex:gpt-6.1").isEmpty());
        QCOMPARE(row("codex:gpt-6.1").value("state").toString(), QString("ok"));
    }
};

QTEST_GUILESS_MAIN(TestAiUsage2)
#include "tst_aiusage2.moc"
