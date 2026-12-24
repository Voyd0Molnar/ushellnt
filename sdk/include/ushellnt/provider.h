// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QtPlugin>

class QRemoteObjectHostBase;

namespace UShellNT {

// What a native provider plugin implements (ARCHITECTURE.md, "Native
// providers"). The library is a Qt plugin; the core loads it in its own
// process, ushellnt-provider, and calls start() once.
//
//   class SysStatsPlugin : public QObject, public UShellNT::ProviderPlugin
//   {
//       Q_OBJECT
//       Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
//       Q_INTERFACES(UShellNT::ProviderPlugin)
//   public:
//       bool start(QRemoteObjectHostBase *host, const QJsonObject &manifest) override;
//   };
//
// start() publishes one object per service, once per minor version it
// supports: host->enableRemoting<SysStatsV1_0SourceAPI>(&m_stats). The
// objects live as long as the process. Return false if the provider cannot
// work here; the core then reports it as unavailable.
class ProviderPlugin
{
public:
    virtual ~ProviderPlugin() = default;
    virtual bool start(QRemoteObjectHostBase *host, const QJsonObject &manifest) = 0;
};

} // namespace UShellNT

#define UShellNT_ProviderPlugin_iid "org.ushellnt.ProviderPlugin/1"
Q_DECLARE_INTERFACE(UShellNT::ProviderPlugin, UShellNT_ProviderPlugin_iid)
