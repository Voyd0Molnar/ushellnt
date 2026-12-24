// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The provider handshake (docs/plugin-api.md, "Provider authentication"):
// - the HMAC and both proofs against known answers (RFC 4231 test case 2,
//   and vectors made with Python's hmac module);
// - the secret line read back, and refused when it is not one;
// - the mock provider started through ushellnt-provider: it proves itself
//   and its services count;
// - a provider process that does not know the secret (the test switch
//   USHELLNT_TEST_PROVIDER_AUTH=wrong-secret, honoured only in hermetic
//   runs): refused, ended, reported and not started again.
// The mock provider only (tests/plugins/test.mock); nothing of the machine's own.

#include "pluginregistry.h"
#include "serviceregistry.h"
#include "testtime.h"

#include <ushellnt/authproof.h>

#include <QBuffer>
#include <QQmlEngine>
#include <QTest>

static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    return true;
}();

namespace {

const QString kMock = QStringLiteral("test.mock");

QByteArray bytesFrom(int first)
{
    QByteArray out;
    for (int i = 0; i < 32; ++i)
        out.append(char(first + i));
    return out;
}

} // namespace

class TestProviderAuth : public QObject
{
    Q_OBJECT

    PluginRegistry m_plugins;

private slots:
    void initTestCase()
    {
        qunsetenv("USHELLNT_TEST_PROVIDER_AUTH");
        m_plugins.discover({QStringLiteral(TEST_SOURCE "/tests/plugins")});
        QVERIFY(m_plugins.find(kMock));
    }
    void cleanup()
    {
        qunsetenv("USHELLNT_TEST_PROVIDER_AUTH");
    }

    // HMAC-SHA256 itself: RFC 4231, test case 2.
    void hmacKnownAnswer()
    {
        const QByteArray mac = UShellNT::AuthProof::hmac("Jefe", "what do ya want for nothing?");
        QCOMPARE(mac.toHex(), QByteArray("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    }

    // Both proofs: label, a zero byte, the nonce; different labels give
    // different answers for the same secret and nonce.
    void proofKnownAnswers()
    {
        using namespace UShellNT;
        const QByteArray secret = bytesFrom(0);  // 00 01 .. 1f
        const QByteArray nonce = bytesFrom(32);  // 20 21 .. 3f
        QCOMPARE(AuthProof::proof(secret, AuthProof::kProviderLabel, nonce).toHex(),
                 QByteArray("4f24f840e593064daea192b1d42847aee55507de4483a5bd7f70bbd1d0a0de3d"));
        QCOMPARE(AuthProof::proof(secret, AuthProof::kHostLabel, nonce).toHex(),
                 QByteArray("a15658d636de550390182b8c9a3adfd44ee27d8c9cebf7343150e183a1553bca"));
        QVERIFY(AuthProof::same(AuthProof::proof(secret, AuthProof::kHostLabel, nonce),
                                AuthProof::proof(secret, AuthProof::kHostLabel, nonce)));
        QVERIFY(!AuthProof::same(AuthProof::proof(secret, AuthProof::kHostLabel, nonce),
                                 AuthProof::proof(secret, AuthProof::kProviderLabel, nonce)));
        QVERIFY(!AuthProof::same(QByteArray("abc"), QByteArray("abcd")));
        QCOMPARE(AuthProof::random(AuthProof::kNonceBytes).size(), AuthProof::kNonceBytes);
        QVERIFY(AuthProof::random(AuthProof::kNonceBytes) != AuthProof::random(AuthProof::kNonceBytes));
    }

    // What the core writes is what the provider reads; anything else is no secret.
    void secretLine()
    {
        using namespace UShellNT;
        const QByteArray secret = AuthProof::random(AuthProof::kSecretBytes);
        QByteArray line = AuthProof::secretLine(secret);
        QBuffer buffer(&line);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QCOMPARE(AuthProof::readSecret(buffer), secret);

        const QList<QByteArray> bad = {
            QByteArray(),
            QByteArray("\n"),
            QByteArray("abcd\n"),
            QByteArray(64, 'g') + '\n',
            secret.toHex().left(62) + '\n',
            secret.toHex() + "00\n",
        };
        for (QByteArray b : bad) {
            QBuffer in(&b);
            QVERIFY(in.open(QIODevice::ReadOnly));
            QVERIFY2(AuthProof::readSecret(in).isEmpty(), b.constData());
        }
    }

    // The ordinary way: the mock provider gets its secret, proves itself,
    // and its services are there as before.
    void mockProviderProvesItself()
    {
        QQmlEngine engine;
        ServiceRegistry services(m_plugins);
        QObject *power = services.get(&engine, QStringLiteral("power"), 1);
        QVERIFY(power);
        QTRY_VERIFY_WITH_TIMEOUT(services.allAvailable(), TestTime::ms(15000));
        QVERIFY(!services.providerRefused(kMock));
        QVERIFY(!services.providerDisabled(kMock));
        const QString status = services.status().join(QLatin1Char('\n'));
        QVERIFY2(status.contains(QStringLiteral("provider test.mock")), qPrintable(status));
        QVERIFY2(!status.contains(QStringLiteral("REFUSED")), qPrintable(status));

        // The handshake's own interface is no service for QML.
        QVERIFY(!services.get(&engine, QStringLiteral("providerauth"), 1));
    }

    // A provider process without the right secret: the core refuses it,
    // ends it, says so, and does not start it again - not even on waking.
    void wrongSecretIsRefused()
    {
        // The provider process honours the switch only in a hermetic run (ctest).
        if (qEnvironmentVariable("USHELLNT_HERMETIC") != QLatin1String("1"))
            QSKIP("needs the hermetic test environment (run through ctest)");
        qputenv("USHELLNT_TEST_PROVIDER_AUTH", "wrong-secret");
        QQmlEngine engine;
        ServiceRegistry services(m_plugins);
        QObject *power = services.get(&engine, QStringLiteral("power"), 1);
        QVERIFY(power);
        QTRY_VERIFY_WITH_TIMEOUT(services.providerRefused(kMock), TestTime::ms(15000));
        QVERIFY(services.providerDisabled(kMock));
        QVERIFY(!services.allAvailable());

        // Past the first restart pause (1 s): ended, still down, still refused.
        QTest::qWait(TestTime::ms(2000));
        QVERIFY(services.providerRefused(kMock));
        QVERIFY(!services.allAvailable());
        const QString status = services.status().join(QLatin1Char('\n'));
        QVERIFY2(status.contains(QStringLiteral("REFUSED (failed authentication)")), qPrintable(status));
        QVERIFY2(status.contains(QStringLiteral("not running")), qPrintable(status));
        QCOMPARE(services.wake(), 0);
        QVERIFY(!services.allAvailable());
    }
};

QTEST_MAIN(TestProviderAuth)
#include "tst_providerauth.moc"
