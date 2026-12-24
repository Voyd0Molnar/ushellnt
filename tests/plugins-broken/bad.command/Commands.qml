// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// Broken on purpose: the palette reads `commands` and calls `search(query)`;
// this root object has neither, so it would add nothing.
QtObject {
    property string pluginId
    property var entries: []
    function query(text) {
        return []
    }
}
