// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT

// A command plugin (kind "command"): entries for the command palette. Each
// one either runs at once (`run`, a function) or as a background job
// (`job`: { program, arguments } or { script }), whose last line of output
// becomes the notification when it ends. Jobs need the "processes"
// permission in plugin.json. Nothing here goes online.
QtObject {
    id: system

    property string pluginId // set by the palette

    property TextInput clip: TextInput {
        visible: false
    }
    readonly property var copyVersions: ({
        id: "copy-versions",
        title: qsTr("Copy version information"),
        subtitle: qsTr("The shell's and Windows' versions, to paste into a question or a report"),
        keywords: "version about info support report copy",
        run: () => {
            system.clip.text = Shell.versions()
            system.clip.selectAll()
            system.clip.copy()
            Shell.notify(qsTr("Copied"), system.clip.text, "done")
        }
    })

    // Only while it is missing (core/host/noexplorer.h).
    readonly property var startExplorer: ({
        id: "start-explorer",
        title: qsTr("Start Explorer"),
        subtitle: qsTr("Windows' own shell, not running now: apps from the Store and Windows' Settings need it"),
        keywords: "explorer windows taskbar desktop store settings",
        run: () => Shell.command(["explorer", "start"])
    })

    readonly property bool windows: Qt.platform.os === "windows"

    property var commands: [copyVersions].concat(windows ? [
        {
            id: "free-space",
            title: qsTr("Free space on the drives"),
            keywords: "disk drive storage space",
            job: { script: "(Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Used -ne $null } | "
                         + "ForEach-Object { '{0}: {1:N0} GB free' -f $_.Name, ($_.Free / 1GB) }) -join ', '" }
        },
        {
            id: "flush-dns",
            title: qsTr("Flush the DNS cache"),
            keywords: "network dns ipconfig",
            job: { program: "ipconfig", arguments: ["/flushdns"] }
        }
    ].concat(Shell.explorerMissing ? [startExplorer] : []) : [
        {
            id: "free-space",
            title: qsTr("Free space on the drives"),
            keywords: "disk drive storage space df",
            job: { script: "df -h -x tmpfs -x devtmpfs -x efivarfs --output=target,avail | tail -n +2 "
                         + "| awk '{ printf \"%s%s: %s free\", (NR > 1 ? \", \" : \"\"), $1, $2 } END { print \"\" }'" }
        }
    ])
}
