// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "secrets.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

// AI services read with an API key the user gave (the secrets store; the
// provider's manifest asks for "secrets" and names each key as a "secret"
// setting): this month's tokens per model and the cost, from the service's
// own usage and cost reports. One service per entry of serviceTable()
// (apiusage.cpp), each its own small state machine; they live in this one
// provider because the registry runs one provider per interface.
//
// Nothing is sent but the requests themselves, with the key in the header
// the service wants, and only to the hosts the manifest's "network" names
// (USHELLNT_NET_ALLOW adds test hosts, as the net gate does for QML):
// redirects are not followed. A service is asked only when it has a key,
// at most every fifteen minutes, or at once when its key changed; a
// refresh the widget asks for (its card opening) at most once a minute.
// While the machine saves power only the widget's refreshes ask.
// The provider itself runs only while some widget uses aiusage.
//
// USHELLNT_AIUSAGE_OPENAI_URL and USHELLNT_AIUSAGE_ANTHROPIC_URL replace a
// service's address (tests, against a made-up server on 127.0.0.1).
class ApiUsage : public QObject
{
    Q_OBJECT

public:
    ApiUsage(const QJsonObject &manifest, QObject *parent = nullptr);
    ~ApiUsage() override;

    // Asks the services that are due; `asked` is a consumer's refresh().
    void refresh(bool asked);
    // Rows as aiusage/1.1 has them, every service's together.
    QVariantList rows() const;

signals:
    void changed();

public:
    // A service's month so far, made from its answers.
    struct ModelUse
    {
        qint64 input = 0, output = 0, cacheRead = 0, cacheWrite = 0;
        int requests = 0;
        double spent = -1;
        QDateTime last;
    };
    struct State
    {
        QString keyHash;            // the key it was read with (a hash, never the key)
        qint64 fetchedAt = 0;       // ms since the epoch; 0 = never
        bool busy = false;
        QString error;              // the last attempt's, or ""
        QString errorId;            // its code and arguments, for the shell to say it
        QVariantList errorArgs;     // in the user's language (core/host/providertext.h)
        QString currency;           // "USD", ...
        QHash<QString, ModelUse> models; // by model ("" = costs no model was named for)
        QString month;
        // The answer being put together: pages still to come.
        QHash<QString, ModelUse> building;
        QString buildingCurrency;
        int pages = 0;
    };

private:
    struct Service;
    void fetch(const Service &service, const QString &key);
    void get(const Service &service, const QString &key, const QUrl &url,
             const std::function<void(const QJsonObject &)> &done);
    void fail(const Service &service, const char *whyId, const QString &why, const QVariantList &whyArgs = {});
    void finish(const Service &service);
    bool allowed(const QUrl &url) const;

    // OpenAI's two reports, then Anthropic's.
    void openAiUsage(const Service &s, const QString &key, const QString &page);
    void openAiCosts(const Service &s, const QString &key, const QString &page);
    void anthropicUsage(const Service &s, const QString &key, const QString &page);
    void anthropicCosts(const Service &s, const QString &key, const QString &page);

    Secrets::Store m_store;
    QStringList m_hosts; // the manifest's "network"
    QNetworkAccessManager *m_net = nullptr;
    QHash<QString, State> m_states; // by service id
    QDateTime m_monthStart;
};
