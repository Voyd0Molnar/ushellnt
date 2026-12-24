// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT

// tst_palette's command plugin. The scripts run in PowerShell on Windows
// and sh elsewhere: only what both understand.
QtObject {
    property string pluginId

    property var commands: [
        { id: "hello", title: "Hello from a plugin", keywords: "greeting", run: () => Shell.notify("Hello ran") },
        { id: "job-ok", title: "Test job that works", job: { script: "echo 'first'; echo 'all done'" } },
        { id: "job-bad", title: "Test job that fails", job: { script: "echo 'broken'; exit 3" } },
        { id: "job-long", title: "Test job that waits",
          job: Qt.platform.os === "windows" ? { script: "Start-Sleep -Seconds 60" } : { script: "exec sleep 60" } }
    ]

    // What is typed after "=" comes back as an entry.
    function search(query) {
        if (!query.startsWith("="))
            return []
        return [{ id: "echo", title: "Echo " + query.slice(1), remember: false, run: () => Shell.notify("Echo", query.slice(1)) }]
    }
}
