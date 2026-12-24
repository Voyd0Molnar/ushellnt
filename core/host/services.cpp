// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "services.h"

#include "serviceregistry.h"

#include <QQmlEngine>

Services::Services(QObject *parent) : QObject(parent) {}

QObject *Services::get(const QString &name, int major, const QStringList &interest, QObject *owner) const
{
    ServiceRegistry *registry = ServiceRegistry::instance();
    // From QML: who asks is noted (a provider that only plugins turned off
    // asked for stops: ServiceRegistry::pluginsChanged).
    return registry ? registry->get(qmlEngine(this), name, major, interest, owner, true) : nullptr;
}
