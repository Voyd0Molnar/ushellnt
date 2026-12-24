// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_palette: a job from a plugin that may not run programs.
QtObject {
    property string pluginId

    property var commands: [
        { id: "job", title: "Plain job", job: { script: "echo 'should not run'" } }
    ]
}
