// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QMutex>
#include <QQmlNetworkAccessManagerFactory>
#include <QStringList>

class PluginRegistry;

// The net gate (ARCHITECTURE.md): QML reaches the network only over HTTPS
// and only to the hosts some installed plugin asks for in its manifest
// ("permissions": { "network": ["api.open-meteo.com", "*.example.com"] }).
// Anything else fails at once (never resolved or sent) and is logged once
// per host. Local files and resources are not network.
//
// USHELLNT_NET_ALLOW (a comma list of hosts) also lets those through, over
// http too: tests serve their made-up APIs on 127.0.0.1.
class NetGate : public QQmlNetworkAccessManagerFactory
{
public:
    // Every request QML makes: given up after this long without a byte
    // (unless it set its own), cut off past this size, and a redirect goes
    // only where the gate lets a request go.
    static constexpr int kTransferTimeoutMs = 30 * 1000;
    static constexpr qint64 kMaxBodyBytes = 16 * 1024 * 1024;

    explicit NetGate(const PluginRegistry &registry);
    // The hosts again, after the plugins were looked for anew (one installed,
    // removed, turned on or off). QML may ask from its loader threads.
    void refresh(const PluginRegistry &registry);
    QNetworkAccessManager *create(QObject *parent) override;

    // Is `url` allowed out? (Also what the tests check.)
    bool allows(const QUrl &url) const;
    // Does a request for `url` really go out? allows(), and in a hermetic
    // test run (core/common/hermetic.h) only to the test's own servers
    // (USHELLNT_NET_ALLOW) - a plugin's real hosts are never reached.
    bool reaches(const QUrl &url) const;
    QStringList hosts() const;
    // What was turned away so far this session ("https://host", each once):
    // "What is missing" lists them.
    static QStringList refused();

private:
    mutable QMutex m_hostsLock;
    QStringList m_hosts;     // exact names and "*.domain" patterns (https)
    QStringList m_testHosts; // from USHELLNT_NET_ALLOW (http or https)
};
