// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "netgate.h"

#include "hermetic.h"
#include "pluginregistry.h"

#include <QJsonArray>
#include <QLoggingCategory>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

Q_LOGGING_CATEGORY(lcNet, "ushellnt.net")

namespace {

// What was turned away this session, in order ("https://host"), each once.
QMutex g_lock;
QStringList g_told;

// Hands every request to the gate first; a refused one goes to a scheme no
// one serves, so it fails at once without a lookup or a byte sent.
class GatedManager : public QNetworkAccessManager
{
public:
    GatedManager(const NetGate *gate, QObject *parent) : QNetworkAccessManager(parent), m_gate(gate) {}

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *data) override
    {
        if (m_gate->reaches(request.url()))
            return watched(QNetworkAccessManager::createRequest(op, guarded(request), data));
        {
            QMutexLocker locker(&g_lock);
            const QString host = request.url().scheme() + QStringLiteral("://") + request.url().host();
            if (!g_told.contains(host)) {
                g_told.append(host);
                if (m_gate->allows(request.url()))
                    qCWarning(lcNet).noquote() << "blocked" << host << "- a hermetic test run reaches only USHELLNT_NET_ALLOW";
                else
                    qCWarning(lcNet).noquote() << "blocked" << host << "- no plugin asks for it (permissions.network, https)";
            }
        }
        QNetworkRequest blocked(request);
        blocked.setUrl(QUrl(QStringLiteral("ushellnt-blocked:") + request.url().host()));
        return QNetworkAccessManager::createRequest(op, blocked, data);
    }

private:
    // A redirect is asked about first (the gate again), unless the caller
    // follows them itself; and nothing waits forever.
    static QNetworkRequest guarded(const QNetworkRequest &request)
    {
        QNetworkRequest r(request);
        const QVariant policy = r.attribute(QNetworkRequest::RedirectPolicyAttribute);
        if (!policy.isValid() || policy.toInt() != QNetworkRequest::ManualRedirectPolicy)
            r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
        if (r.transferTimeoutAsDuration().count() == 0)
            r.setTransferTimeout(NetGate::kTransferTimeoutMs);
        return r;
    }

    // Qt follows a redirect inside the reply, past createRequest(): the
    // gate checks the new address before it is followed. A body over the
    // cap is cut off (the caller sees an aborted request).
    QNetworkReply *watched(QNetworkReply *reply)
    {
        const NetGate *gate = m_gate;
        connect(reply, &QNetworkReply::redirected, reply, [reply, gate](const QUrl &to) {
            if (gate->reaches(to)) {
                emit reply->redirectAllowed();
                return;
            }
            qCWarning(lcNet).noquote() << "redirect refused to" << (to.scheme() + QStringLiteral("://") + to.host());
            reply->abort();
        });
        connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
            if (received > NetGate::kMaxBodyBytes || total > NetGate::kMaxBodyBytes) {
                qCWarning(lcNet).noquote() << "answer from" << reply->url().host() << "over"
                                           << NetGate::kMaxBodyBytes / (1024 * 1024) << "MB - cut off";
                reply->abort();
            }
        });
        return reply;
    }

    const NetGate *m_gate;
};

} // namespace

NetGate::NetGate(const PluginRegistry &registry)
{
    for (const QString &h : qEnvironmentVariable("USHELLNT_NET_ALLOW").split(QLatin1Char(','), Qt::SkipEmptyParts))
        m_testHosts.append(h.trimmed().toLower());
    refresh(registry);
}

void NetGate::refresh(const PluginRegistry &registry)
{
    QStringList hosts;
    for (const Manifest &m : registry.plugins())
        for (const QJsonValue &v : m.json.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("network")).toArray())
            if (!v.toString().isEmpty() && !hosts.contains(v.toString().toLower()))
                hosts.append(v.toString().toLower());
    qCInfo(lcNet).noquote() << "allowed hosts:" << (hosts.isEmpty() ? QStringLiteral("(none)") : hosts.join(QStringLiteral(", ")));
    QMutexLocker locker(&m_hostsLock);
    m_hosts = hosts;
}

QStringList NetGate::hosts() const
{
    QMutexLocker locker(&m_hostsLock);
    return m_hosts;
}

bool NetGate::allows(const QUrl &url) const
{
    const QString scheme = url.scheme().toLower();
    if (url.isLocalFile() || scheme == QLatin1String("qrc") || scheme == QLatin1String("data") || scheme.isEmpty())
        return true;
    const QString host = url.host().toLower();
    if (m_testHosts.contains(host) && (scheme == QLatin1String("http") || scheme == QLatin1String("https")))
        return true;
    if (scheme != QLatin1String("https"))
        return false;
    for (const QString &allowed : hosts()) {
        if (allowed.startsWith(QLatin1String("*."))) {
            if (host.endsWith(allowed.mid(1)) && host.size() > allowed.size() - 1)
                return true;
        } else if (host == allowed) {
            return true;
        }
    }
    return false;
}

bool NetGate::reaches(const QUrl &url) const
{
    if (!allows(url))
        return false;
    if (!Hermetic::on())
        return true;
    const QString scheme = url.scheme().toLower();
    if (url.isLocalFile() || scheme == QLatin1String("qrc") || scheme == QLatin1String("data") || scheme.isEmpty())
        return true;
    return m_testHosts.contains(url.host().toLower());
}

QNetworkAccessManager *NetGate::create(QObject *parent)
{
    return new GatedManager(this, parent);
}

QStringList NetGate::refused()
{
    QMutexLocker locker(&g_lock);
    return g_told;
}
