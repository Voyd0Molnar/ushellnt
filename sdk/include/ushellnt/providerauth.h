// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The provider's half of the handshake (docs/plugin-api.md, "Provider
// authentication"). ushellnt-provider runs it for every provider plugin, so
// a plugin gets it for nothing and does not see it: its start() is called
// only once the core has proved itself.
//
//   UShellNT::ProviderAuth auth(secret);         // from standard input
//   auth.listen(&host, [&] { plugin->start(&host, manifest); });
//
// One round trip: the core reads providerNonce with the first connection,
// calls challenge() with its proof and its own nonce, and gets this side's
// proof back. Until then only this object is published.

#include <ushellnt/authproof.h>

#include "rep_providerauth_1_0_source.h"

#include <QRemoteObjectHostBase>
#include <QTimer>

#include <functional>
#include <utility>

namespace UShellNT {

class ProviderAuth : public ProviderAuthV1_0SimpleSource
{
public:
    explicit ProviderAuth(const QByteArray &secret, QObject *parent = nullptr)
        : ProviderAuthV1_0SimpleSource(parent), m_secret(secret)
    {
        setProviderNonce(AuthProof::random(AuthProof::kNonceBytes));
    }

    // Publishes the handshake on `host`. `whenVerified` runs once, after
    // the core proved itself and the answer is on its way (so that what it
    // publishes reaches the core after the answer).
    bool listen(QRemoteObjectHostBase *host, std::function<void()> whenVerified)
    {
        m_whenVerified = std::move(whenVerified);
        return host->enableRemoting(this);
    }

    bool verified() const { return m_verified; }

    QByteArray challenge(QByteArray hostNonce, QByteArray hostProof) override
    {
        // One try: a second call (another client of the pipe, a replay)
        // learns nothing.
        if (m_answered)
            return QByteArray();
        m_answered = true;
        if (m_secret.size() != AuthProof::kSecretBytes || hostNonce.size() != AuthProof::kNonceBytes
            || !AuthProof::same(hostProof, AuthProof::proof(m_secret, AuthProof::kHostLabel, providerNonce())))
            return QByteArray();
        m_verified = true;
        QTimer::singleShot(0, this, [this] {
            if (m_whenVerified)
                m_whenVerified();
        });
        return AuthProof::proof(m_secret, AuthProof::kProviderLabel, hostNonce);
    }

private:
    QByteArray m_secret;
    std::function<void()> m_whenVerified;
    bool m_answered = false;
    bool m_verified = false;
};

} // namespace UShellNT
