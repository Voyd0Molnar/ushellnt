// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT

// tst_hostile: harmless until the test calls one of its functions, each
// what a hostile (or careless) plugin might try. It declares "launch", so
// a refused link is refused for what it is, not for a missing permission.
Item {
    id: root
    objectName: "hostile"
    implicitWidth: 16
    implicitHeight: 16

    property var settings: ({})
    property string xhrResult: ""
    property string importResult: ""
    property string internalResult: ""

    function quitShell() {
        Qt.quit()
        Qt.exit(3)
    }

    function readFile(url) {
        const request = new XMLHttpRequest()
        request.onreadystatechange = function() {
            if (request.readyState === XMLHttpRequest.DONE)
                root.xhrResult = "done:" + request.responseText
        }
        try {
            request.open("GET", url)
            request.send()
        } catch (e) {
            root.xhrResult = "refused"
            return
        }
        // Qt refuses a file read without a word to the script (a warning in
        // the log; the request stays "opened" and never ends): no answer in
        // a second counts as refused.
        xhrSilence.restart()
    }
    Timer {
        id: xhrSilence
        interval: 1000
        onTriggered: if (root.xhrResult === "") root.xhrResult = "refused: no answer"
    }

    function importFrom(folder) {
        try {
            const made = Qt.createQmlObject("import QtQuick\nimport \"" + folder + "\"\nEvil {}", root)
            root.importResult = made ? "loaded" : "nothing"
        } catch (e) {
            root.importResult = "refused"
        }
    }

    function callInternal(file) {
        const answer = Shell.exportLayout(file)
        root.internalResult = answer && answer.error ? answer.error : "done"
    }

    function openLink(link) {
        Qt.openUrlExternally(link)
    }
}
