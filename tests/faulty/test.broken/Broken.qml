// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_resilience: does not load on purpose (an unknown type), as a plugin
// written for another version of the shell may not.
Item {
    implicitWidth: 16
    implicitHeight: 16
    NoSuchTypeAnywhere {}
}
