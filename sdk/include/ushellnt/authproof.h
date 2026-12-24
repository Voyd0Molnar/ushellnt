// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The arithmetic of the provider handshake (docs/plugin-api.md, "Provider
// authentication"), shared by the core (core/host/serviceregistry.cpp) and
// every provider process (ushellnt/providerauth.h). Qt Core only.
//
// The core makes a secret per provider launch and writes it, as one line
// of hex, to the provider's standard input - never its command line or
// environment, which other processes may read. Each side then proves it
// knows the secret with an HMAC over the other side's fresh nonce, under
// its own label, so neither answer can be replayed as the other.

#include <QByteArray>
#include <QCryptographicHash>
#include <QIODevice>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>

namespace UShellNT::AuthProof {

inline constexpr int kSecretBytes = 32;
inline constexpr int kNonceBytes = 32;
inline constexpr char kHostLabel[] = "ushellnt-auth/1 host";
inline constexpr char kProviderLabel[] = "ushellnt-auth/1 provider";

// `bytes` bytes from the system's secure generator.
inline QByteArray random(int bytes)
{
    QByteArray out;
    out.reserve(bytes + 4);
    QRandomGenerator *g = QRandomGenerator::system();
    while (out.size() < bytes) {
        const quint32 word = g->generate();
        out.append(reinterpret_cast<const char *>(&word), sizeof word);
    }
    out.truncate(bytes);
    return out;
}

inline QByteArray hmac(const QByteArray &key, const QByteArray &message)
{
    return QMessageAuthenticationCode::hash(message, key, QCryptographicHash::Sha256);
}

// HMAC-SHA256(secret, label 0x00 nonce).
inline QByteArray proof(const QByteArray &secret, const char *label, const QByteArray &nonce)
{
    QByteArray message(label);
    message.append('\0');
    message.append(nonce);
    return hmac(secret, message);
}

// Equal, without telling by the time it took how much matched.
inline bool same(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

// The line the core writes: the secret in hex and a newline.
inline QByteArray secretLine(const QByteArray &secret)
{
    return secret.toHex() + '\n';
}

// The secret from that line, empty if it is not one: read from `in`, the
// provider's standard input, which the core closes right after writing.
inline QByteArray readSecret(QIODevice &in)
{
    const QByteArray line = in.readLine(2 * kSecretBytes + 8).trimmed();
    if (line.size() != 2 * kSecretBytes)
        return QByteArray();
    for (char c : line)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return QByteArray();
    return QByteArray::fromHex(line);
}

} // namespace UShellNT::AuthProof
