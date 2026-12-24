// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_hostile: loads, then throws while it starts, as a plugin whose
// start-up fails would.
Item {
    objectName: "thrower"
    implicitWidth: 16
    implicitHeight: 16

    property var settings: ({})

    Component.onCompleted: {
        throw new Error("thrower failed on purpose")
    }
}
