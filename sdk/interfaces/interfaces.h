// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

class QRemoteObjectNode;
class QRemoteObjectReplica;

// Every interface version this build knows, generated from sdk/interfaces.
struct InterfaceVersion
{
    const char *name;      // "sysstats"
    int major;
    int minor;
    const char *className; // "SysStatsV1_0", also the remote object's name
    // A new static replica on that node.
    QRemoteObjectReplica *(*create)(QRemoteObjectNode *node);
};

extern const InterfaceVersion kInterfaceVersions[];
extern const int kInterfaceVersionCount;
