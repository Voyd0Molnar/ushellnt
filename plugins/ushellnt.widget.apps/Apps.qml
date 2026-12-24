// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Window
import UShellNT
import UShellNT.Theme

// Start, the pinned apps (apps/1) and the open windows (windows/1).
//
// Pinned apps come first, in the user's order, then the other running apps.
// Right click: pin / unpin, new window, close; an app with several windows
// also minimises or restores them all; on Start: task manager.
// Drag a button to move it: among the pins it moves the pin (a running app
// dropped there gets pinned), among the running apps it keeps its new place.
//
// style "dock":    one icon per app (or per window with group off), dots
//                  for its windows; click = bring it up / next window /
//                  minimise the only active one; middle click or
//                  Shift+click = a new window (as on Windows' taskbar;
//                  "middleClick": "close" makes the middle click close
//                  the app's top window instead). Ctrl+click goes to the
//                  app's next window in either style (a taskbar's combined
//                  button too, without its list). "wheelCycles": the mouse
//                  wheel over a button goes through the app's windows
//                  (down: next, up: back), in a fixed order.
// style "taskbar": one button per window with its title, a line under the
//                  running ones; pins without windows are just their icon.
//                  combine "never" / "full" (when they do not fit) /
//                  "always" puts an app's windows on one button, whose click
//                  lists them. Names can be hidden for all ("labels": false
//                  is the icons-only taskbar, still a button per window) or
//                  per app (right click, kept in the shell's state); a
//                  vertical bar has no room for them (the tooltip has them).
// screens "this":  only windows on this widget's monitor.
// Progress and badges (windows/1.1): what apps put on their buttons - a bar
//                  under the icon (across a wide button), coloured by its
//                  state; the badge on the icon's corner, its meaning in
//                  the tooltip. A button with several windows shows the
//                  most pressing progress and the first badge.
// Win+1 … Win+0:   like a click on the 1st … 10th app (Start not counted);
//                  with Shift a new window. Only the dock on the monitor of
//                  the active window answers (the core picks it).
// A file dragged:  held over a button for a moment, its window comes up
//                  (several: the list, or the topmost in the dock), so the
//                  file can be dropped into it - as on Windows' taskbar.
//                  Dropped on an app's button (pinned or running; not
//                  Start), files and folders on this
//                  computer open with that app (windows/1.7,
//                  launchWithFiles; a ring shows it takes them); web
//                  addresses are not taken, an app that takes no files
//                  says so in a notice. Never in kiosk mode.
// Window pictures: a running app's button under the pointer for a moment
//                  shows a card for each of its windows - its name, its live
//                  picture (WindowPreview: Windows draws it), a player's
//                  buttons - a click brings the window up, a middle click or
//                  the x closes it. The next button's cards come at once.
//                  Too many for the monitor (more than five): their names
//                  alone. "previews": false leaves only a player's buttons.
//                  docs/design/2026-12/6-window-previews.svg, A.
// Show desktop:    Start's right-click menu; again (or with the same
//                  windows still minimised) brings them back.
// Kiosk mode:      only the kiosk's apps (Shell.kioskApps), in its order,
//                  whether pinned or not; no Start, no menus, no moving, no
//                  new windows, no minimising, no files dropped - a click
//                  brings the app up.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false // a slim bar (the menu bar): small icons
    property string screen
    // From the bar's settings (WidgetSlot): its edge, its icon size in
    // pixels (0: ours) and how much icons grow under the pointer (1: not).
    property string edge: "bottom"
    property int barIconSize: 0
    property real magnify: 1

    readonly property var win: Services.get("windows", 1)
    readonly property var apps: Services.get("apps", 1)
    readonly property bool taskbarStyle: settings.style === "taskbar"
    readonly property string combine: ["never", "full", "always"].indexOf(settings.combine) >= 0 ? settings.combine : "full"
    readonly property bool labels: settings.labels !== false
    readonly property bool middleCloses: settings.middleClick === "close"
    readonly property bool wheelCycles: settings.wheelCycles === true
    readonly property int iconSize: barIconSize > 0 ? barIconSize : compact ? 18 : Theme.metrics.iconSize

    // Touch (docs/touch.md): a finger held on a button is its right click -
    // the app's menu at the button, with "Window buttons" there for an app
    // whose windows have thumbnail buttons (hovering shows them; a finger
    // cannot hover). Held between the buttons: the bar's menu. The slot
    // leaves this widget's holds to it.
    readonly property bool handlesTouchHold: true

    // Magnify (the dock shape): the icons near the pointer grow away from
    // the bar's edge, the nearest most, and move aside for each other
    // (IconWave). Only what is drawn grows and moves: the buttons keep their
    // places and sizes in the list, so nothing goes into the dock's » menu
    // for it. The dock tells where the pointer is and how much of the wave
    // there is now; it moves what stands beside this widget by waveBefore
    // and waveAfter.
    property real wavePoint: 0
    property real waveAmount: 0
    readonly property bool waves: magnify > 1 && !taskbarStyle
    readonly property bool magnifying: waves && waveAmount > 0
    readonly property real waveBefore: wave.before
    readonly property real waveAfter: wave.after
    // An icon being dragged follows the pointer: no wave meanwhile.
    property Item dragged: null
    readonly property bool waveHold: dragged !== null
    IconWave {
        id: iconWave
        point: root.wavePoint
        amount: root.waves ? root.waveAmount : 0
        magnify: root.magnify
        iconSize: root.iconSize
        pitch: root.iconSize + 6 + list.spacing
    }
    readonly property var waveButtons: {
        const shown = []
        const all = list.children // follows the buttons as they come and go
        for (let i = 0; i < all.length; ++i) {
            if (all[i].isAppButton === true && all[i].visible)
                shown.push(all[i])
        }
        return shown.sort((a, b) => vertical ? a.y - b.y : a.x - b.x)
    }
    readonly property var wave: magnifying ? iconWave.lay(waveButtons.map(b => vertical ? [b.y, b.height] : [b.x, b.width]))
                                           : iconWave.none
    readonly property int growFrom: edge === "top" ? Item.Top : edge === "left" ? Item.Left
                                  : edge === "right" ? Item.Right : Item.Bottom
    // Taskbar style shows every window, unless they do not fit even at the
    // narrowest - then ("full") it combines them by app, like Windows' "when full".
    readonly property int minWide: root.iconSize + 16
    readonly property int minLength: vertical ? root.iconSize + 10 : minWide
    readonly property real screenLength: vertical ? Screen.height : Screen.width
    readonly property bool taskbarFull: taskbarStyle && windowCount * (minLength + 4) > screenLength * 0.6
    readonly property bool grouped: taskbarStyle ? (combine === "always" || (combine === "full" && taskbarFull))
                                                 : settings.group !== false
    property int windowCount: 0
    property int wideCount: 0
    // Taskbar style: buttons with titles share ~60 % of the screen's width and
    // shrink (down to the icon alone) when there are many.
    readonly property int wideWidth: wideCount === 0 ? 180
        : Math.max(root.minWide, Math.min(180, Math.floor(Screen.width * 0.6 / wideCount) - 4))

    // Apps whose titles the user hid (taskbar style), shared by every Apps widget.
    readonly property string noLabelsText: Shell.stateRevision >= 0 ? String(Shell.state("apps", "noLabels", "")) : ""
    readonly property var noLabels: noLabelsText === "" ? [] : noLabelsText.split(",")
    function setLabel(appId, on) {
        const list = noLabels.filter(a => a !== appId)
        if (!on)
            list.push(appId)
        Shell.setState("apps", "noLabels", list.join(","))
    }
    onNoLabelsChanged: Qt.callLater(rebuild)

    // Rows of the model as plain objects, rebuilt when anything changes.
    property var buttons: []
    readonly property var noButton: ({ key: "", appId: "", appName: "", title: "", label: "", iconUrl: "", windows: [],
                                       active: false, attention: false, pinned: false })
    property var firstSeen: ({})
    property int seenCounter: 0
    property var pinOrder: [] // every pinned appId, in order
    readonly property bool kiosk: Shell.kiosk
    readonly property var kioskApps: Shell.kioskApps
    onKioskChanged: Qt.callLater(rebuild)
    onKioskAppsChanged: Qt.callLater(rebuild)

    // The windows' rows while their contents are on the way: the list comes
    // from another process, and after a window went or another came to the
    // front the rows are here some 50 ms before what is in them (measured).
    // Built from those, the bar lost every running app's button for that
    // moment, the places the apps had, and the cards or list open over one.
    // Kept as it is until they are here (each then asks for a rebuild), or
    // for half a second, should they never come.
    function rowsOnTheirWay() {
        for (let i = 0; i < rowSource.count; ++i) {
            const r = rowSource.objectAt(i)
            if (r && r.windowId === undefined)
                return true
        }
        return false
    }
    Timer {
        id: rowsWait
        interval: 500
        onTriggered: root.rebuildNow()
    }
    function rebuild() {
        if (buttons.length > 0 && rowsOnTheirWay()) {
            if (!rowsWait.running)
                rowsWait.start()
            return
        }
        rebuildNow()
    }
    function rebuildNow() {
        rowsWait.stop()
        let pins = []
        for (let i = 0; i < pinSource.count; ++i) {
            const p = pinSource.objectAt(i)
            if (p && p.appId)
                pins.push({ appId: p.appId, name: p.name || p.appId, iconUrl: p.iconUrl || "" })
        }
        pinOrder = pins.map(p => p.appId)
        // Kiosk mode: its apps as the pins, in its order (a pin's name and
        // icon when there is one, else a window's).
        if (kiosk) {
            const known = {}
            for (const p of pins)
                known[p.appId] = p
            for (let i = 0; i < rowSource.count; ++i) {
                const r = rowSource.objectAt(i)
                if (r && r.appId && !known[r.appId])
                    known[r.appId] = { appId: r.appId, name: r.appName || r.appId, iconUrl: r.iconUrl || "" }
            }
            pins = kioskApps.map(id => known[id] ? { appId: id, name: known[id].name, iconUrl: known[id].iconUrl }
                                                 : { appId: id, name: id, iconUrl: "" })
        }
        const rows = []
        for (let i = 0; i < rowSource.count; ++i) {
            const r = rowSource.objectAt(i)
            if (!r || r.windowId === undefined || !r.appId)
                continue
            if (kiosk && kioskApps.indexOf(r.appId) < 0)
                continue
            if (settings.screens !== "all" && root.screen && r.screen && r.screen !== root.screen)
                continue
            rows.push({ windowId: r.windowId, appId: r.appId, appName: r.appName || r.appId,
                        title: r.title || "", iconUrl: r.iconUrl || "", state: r.state,
                        active: r.active === true, attention: r.attention === true, z: i })
        }
        windowCount = rows.length
        // Stable order: as the apps (or windows) first appeared, like a taskbar.
        const keyOf = row => grouped ? row.appId : String(row.windowId)
        const seen = {}
        for (const row of rows) { // forget closed windows
            if (firstSeen[keyOf(row)] !== undefined)
                seen[keyOf(row)] = firstSeen[keyOf(row)]
        }
        firstSeen = seen
        for (const row of rows) {
            if (seen[keyOf(row)] === undefined)
                seen[keyOf(row)] = seenCounter++
        }
        const result = []
        const byKey = {}
        const pinned = {}
        // Pinned apps first, in pin order; their windows join them when grouped.
        for (const pin of pins) {
            pinned[pin.appId] = true
            const b = { key: "pin:" + pin.appId, appId: pin.appId, appName: pin.name, title: pin.name,
                        iconUrl: pin.iconUrl, windows: [], active: false, attention: false, pinned: true }
            result.push(b)
            if (grouped)
                byKey[pin.appId] = b
        }
        const running = []
        for (const row of rows) {
            const key = keyOf(row)
            let b = byKey[key]
            if (!b) {
                b = byKey[key] = { key: key, appId: row.appId, appName: row.appName, title: row.title,
                                   iconUrl: row.iconUrl, windows: [], active: false, attention: false,
                                   pinned: pinned[row.appId] === true }
                running.push(b)
            }
            b.windows.push(row)
            b.active = b.active || row.active
            b.attention = b.attention || row.attention
        }
        running.sort((a, b) => seen[a.key] - seen[b.key])
        // Ungrouped: a pin with open windows is shown by them, in its place
        // (as on the Windows taskbar); the other apps' windows follow.
        const all = []
        for (const p of result) {
            const own = grouped ? [] : running.filter(b => b.appId === p.appId)
            if (own.length > 0)
                own.forEach(b => all.push(b))
            else
                all.push(p)
        }
        running.filter(b => grouped || !pinned[b.appId]).forEach(b => all.push(b))
        // Taskbar style: the title (or, for an app's combined windows, its
        // name) next to the icon of every running button. Not on a vertical
        // bar: it is as thick as the dock, too narrow for titles.
        let wide = 0
        for (const b of all) {
            b.label = ""
            if (taskbarStyle && labels && !vertical && b.windows.length > 0 && noLabels.indexOf(b.appId) < 0)
                b.label = (grouped ? b.appName : b.windows[0].title) || b.appName
            if (b.label !== "")
                ++wide
        }
        wideCount = wide
        buttons = all
        watchRecent()
    }

    // Apps' progress and badges on these buttons while Windows' taskbar
    // shows too ("progressNextToExplorer"): the GitHub edition's alone.
    // The Store's cannot - the calls go to one receiver, Windows' taskbar,
    // and no public API lets another program watch a copy - so its menu
    // shows the switch unavailable with this note.
    readonly property bool nextToExplorerAllowed: Shell.editionAllows("explorer-taskband")
    readonly property string nextToExplorerNote: nextToExplorerAllowed ? ""
        : qsTr("Not in this edition: while Windows' taskbar shows, only it receives the apps' progress and badges. They show here when this replaces the taskbar.")

    // Progress and badges by window (windows/1.1; empty with 1.0).
    readonly property var progressMap: win && win.progress ? win.progress : ({})
    readonly property var badgeMap: win && win.badges ? win.badges : ({})
    function progressOf(windows) {
        const rank = { error: 3, paused: 2, normal: 1, indeterminate: 0 }
        let best = null
        for (const w of windows) {
            const p = progressMap[String(w.windowId)]
            if (p && (!best || rank[p.state] > rank[best.state]
                      || (p.state === best.state && p.value > best.value)))
                best = p
        }
        return best
    }
    function badgeOf(windows) {
        for (const w of windows) {
            const b = badgeMap[String(w.windowId)]
            if (b)
                return b
        }
        return null
    }
    // What a screen reader hears of a progress and a badge: "In progress,
    // 40%", "Paused, 40%", "Stopped by an error", "Working" when the app
    // cannot say how far, then the badge's own words (unread mail, a
    // status) - empty when there is neither.
    function stateWords(progress, badge) {
        const words = []
        if (progress) {
            const pct = Math.round(Math.max(0, Math.min(1, Number(progress.value) || 0)) * 100)
            switch (String(progress.state)) {
            case "normal": words.push(qsTr("In progress, %1%").arg(pct)); break
            case "paused": words.push(qsTr("Paused, %1%").arg(pct)); break
            case "error": words.push(qsTr("Stopped by an error")); break
            case "indeterminate": words.push(qsTr("Working")); break
            }
        }
        if (badge)
            words.push(badge.description ? String(badge.description) : qsTr("Has a badge"))
        return words.join(", ")
    }

    // Thumbnail buttons by window (windows/1.4: a player's previous,
    // play/pause, next; empty with older providers). Hidden ones are not
    // drawn and keep no place.
    readonly property var thumbMap: win && win.thumbButtons ? win.thumbButtons : ({})
    function thumbsOf(windowId) {
        const list = thumbMap[String(windowId)]
        return list ? list.filter(t => !t.hidden) : []
    }
    // The windows of a button that have buttons to show, topmost first.
    function windowsWithThumbs(windows) {
        return windows.filter(w => thumbsOf(w.windowId).length > 0)
    }
    function clickThumb(windowId, button) {
        if (button.enabled && button.interactive && !button.hidden && win)
            win.clickThumbButton(windowId, button.id)
    }

    readonly property bool previews: settings.previews !== false && !kiosk
    // The windows hovering a button shows cards for.
    function stripWindows(b) {
        return previews ? b.windows : windowsWithThumbs(b.windows)
    }
    function itemOf(key) {
        const at = buttons.findIndex(b => b.key === key)
        return at >= 0 ? buttonRepeater.itemAt(at) : null
    }
    // Hovering a running button shows its windows' cards in a strip; it goes
    // when the pointer has left both. One at a time: over the next button
    // it moves there.
    // QtObject, not var: it turns null when the strip goes, so nothing
    // calls into a destroyed popup.
    property QtObject thumbStrip: null
    property int openLists: 0 // window lists open (they show the buttons themselves)
    // From the keyboard (see keyStrip) the strip takes it. For a finger
    // (`touch`, the menu's "Window buttons") it stays until a press outside
    // it, not only while the pointer is over it.
    function openThumbStrip(b, item, keyboard, touch) {
        if (kiosk || !item || openLists > 0 || stripWindows(b).length === 0)
            return
        const asked = keyboard === true || touch === true
        if (thumbStrip) {
            const same = thumbStrip.anchorItem === item
            if (same && (!asked || (keyboard ? thumbStrip.keysKept : thumbStrip.touchKept)))
                return
            if (!same && !asked && thumbStrip.forPointer) {
                thumbStrip.moveTo(b, item)
                return
            }
            thumbStrip.close() // one for the pointer cannot take the keyboard: made anew
        }
        thumbStrip = thumbStripComponent.createObject(root, { target: b, anchorItem: item, forPointer: !asked,
                                                              touchKept: touch === true })
        thumbStrip.settle()
        if (keyboard) {
            thumbStrip.keysKept = true
            keepKeyOn(thumbStrip, item)
        }
        thumbStrip.openNear(item, keyboard ? root : undefined)
    }
    // From the keyboard, Shift and the arrow away from the bar's edge
    // (Shift+Up on a dock at the bottom) on a button whose windows have
    // thumbnail buttons opens their strip with the keyboard in it - see the
    // strip. The plain arrows always go from button to button, so the same
    // key never does two things by a state the user cannot see. Opened only then,
    // never just for the keyboard passing over a button: the strip's window
    // would take the keys from the bar.
    function keyStrip() {
        for (let i = 0; i < buttonRepeater.count; ++i) {
            if (buttonRepeater.itemAt(i) === keyItem) {
                const b = buttons[i]
                if (!b || windowsWithThumbs(b.windows).length === 0)
                    return false
                openThumbStrip(b, keyItem, true)
                return thumbStrip !== null && thumbStrip.anchorItem === keyItem
            }
        }
        return false
    }
    function towardsStrip(key) {
        return edge === "top" ? key === Qt.Key_Down : edge === "left" ? key === Qt.Key_Right
             : edge === "right" ? key === Qt.Key_Left : key === Qt.Key_Up
    }
    // For tests and the keyboard: the strip of the app's button, by app.
    function openThumbStripFor(appId) {
        for (let i = 0; i < buttons.length; ++i) {
            if (buttons[i].appId === appId) {
                openThumbStrip(buttons[i], buttonRepeater.itemAt(i))
                return thumbStrip
            }
        }
        return null
    }

    // Recent files (recent/1, optional) for the apps on this bar: the menu
    // lists them on top, like Windows' jump lists.
    readonly property var recent: Services.get("recent", 1)
    property string watchedApps: ""
    function watchRecent() {
        if (!recent || !recent.available)
            return
        const ids = buttons.map(b => b.appId).filter(id => id !== "")
        const key = ids.join("\n")
        if (key === watchedApps)
            return
        watchedApps = key
        recent.watch(ids)
    }
    Connections {
        target: root.recent
        ignoreUnknownSignals: true
        function onAvailableChanged() { root.watchedApps = ""; root.watchRecent() }
    }
    // The files pinned in the app's jump list (recent/1.2; Windows, read
    // only - pinning stays in Windows' own jump list).
    function recentPinned(appId) {
        if (!recent || !recent.available || !recent.pinned)
            return []
        const list = recent.pinned[appId]
        return list ? list.slice(0, 10) : []
    }
    // A path as compared between the lists (Windows: case does not count).
    function pathKey(path) {
        return Qt.platform.os === "windows" ? String(path).toLowerCase() : String(path)
    }
    // Recent files, without the ones already pinned (as Windows shows them).
    function recentFiles(appId) {
        if (!recent || !recent.available || !recent.files)
            return []
        const list = recent.files[appId]
        if (!list)
            return []
        const pinned = recentPinned(appId).map(f => pathKey(f.path))
        return list.filter(f => pinned.indexOf(pathKey(f.path)) < 0).slice(0, 8)
    }
    // The app's own categories, then its tasks (as Windows shows them).
    function recentTasks(appId) {
        if (!recent || !recent.available || !recent.tasks)
            return []
        const list = recent.tasks[appId]
        if (!list)
            return []
        const own = list.filter(t => t.category !== "").slice(0, 10)
        const tasks = list.filter(t => t.category === "").slice(0, 10)
        return own.concat(tasks)
    }
    // Long names shortened in the middle, so the menu stays narrow.
    function shortName(name) {
        return name.length <= 42 ? name : name.slice(0, 26) + "…" + name.slice(-15)
    }

    function isPinned(appId) {
        return pinOrder.indexOf(appId) >= 0
    }

    // "Run as administrator" (windows/1.6): a desktop app, never in kiosk
    // mode, and only with a provider that has the call (the Windows one;
    // others serve an older windows/1). A packaged (Store) app's appId is an
    // AUMID with "!" in it: it cannot run elevated.
    function canRunAsAdmin(appId) {
        return !kiosk && !!win && typeof win.launchElevated === "function"
            && !!appId && !(appId.indexOf("!") >= 0 && !/^([A-Za-z]:[\\\/]|\/)/.test(appId))
    }
    // Asks for it, remembering who asked: every bar's apps widget hears
    // the provider's launchElevatedFailed (windows/1.7), only this one says
    // it. A "No" in the UAC prompt sends nothing - the user knows.
    property string elevatedAskedFor: ""
    function runAsAdmin(appId) {
        if (!canRunAsAdmin(appId))
            return false
        elevatedAskedFor = appId
        win.launchElevated(appId)
        return true
    }

    // Files dropped on an app's button open with that app (windows/1.7,
    // launchWithFiles): an app's button only (pinned or running - not
    // Start), never in kiosk mode, only with a provider
    // that has the call.
    function canOpenFiles(appId) {
        return !kiosk && !!win && typeof win.launchWithFiles === "function" && !!appId
    }
    // Shortcuts and programs dragged here (from the desktop, File Explorer)
    // and apps dragged from Start are pinned, as on Windows' taskbar: their
    // local paths or Start entries when every one is a .lnk, an .exe or a
    // Start entry, else [] (files open with an app).
    function appPathsOf(urls) {
        if (kiosk || !apps || !urls || urls.length === 0)
            return []
        const out = []
        for (let i = 0; i < urls.length; ++i) {
            const p = localPathOf(urls[i])
            const entry = p === "" ? startEntryOf(urls[i]) : ""
            if (entry !== "")
                out.push(entry)
            else if (/\.(lnk|exe)$/i.test(p))
                out.push(p)
            else
                return []
        }
        return out
    }
    // An app dragged from Start: Start hands over its entry in
    // shell:AppsFolder as the "file" (VM, 2026-12-20), which Qt makes a
    // relative file: URL - an AUMID ("windows.immersivecontrolpanel_
    // cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", "MSEdge") or
    // a desktop app's path under a known folder ("{6D809377-...}\\app\\
    // app.exe"). "" for anything else.
    function startEntryOf(url) {
        const s = String(url)
        if (!s.startsWith("file:") || s.startsWith("file:/"))
            return ""
        let entry = ""
        try {
            entry = decodeURIComponent(s.slice(5))
        } catch (e) {
            return ""
        }
        if (/^\{[0-9A-Fa-f-]{36}\}[\\\/][^:*?"<>|]+\.exe$/i.test(entry))
            return entry.replace(/\//g, "\\")
        return /^[^\\\/:*?"<>|\s]+$/.test(entry) ? entry : ""
    }
    // Pins them at a pin's place (index in pinOrder; -1: after the last).
    function pinDropped(urls, index) {
        const paths = appPathsOf(urls)
        for (let i = 0; i < paths.length; ++i)
            apps.pin(paths[i], index < 0 ? -1 : index + i)
        return paths.length > 0
    }
    // The local path of a file: URL ("file:///C:/a%20b" -> "C:/a b",
    // "file://server/share/x" -> "//server/share/x"); "" for anything else
    // (http, ftp, a relative address).
    function localPathOf(url) {
        let s = String(url)
        if (!/^file:\/\//i.test(s))
            return ""
        s = s.replace(/^file:\/\//i, "")                 // "/C:/…", "/home/…" or "server/share/…"
        if (s.startsWith("localhost/"))
            s = s.substring("localhost".length)
        s = s.startsWith("/") ? s.replace(/^\/([A-Za-z]:)/, "$1") : "//" + s
        try {
            return decodeURIComponent(s)
        } catch (e) {
            return ""
        }
    }
    // What a drop on an app's button did: "launched" (asked the provider;
    // it says so itself if the app takes no files), or why nothing was
    // asked: "kiosk", "noApp", "noProvider", "remote" (any address not a
    // local file - nothing is downloaded), "empty".
    function openFilesWith(appId, urls) {
        if (kiosk)
            return "kiosk"
        if (!appId)
            return "noApp"
        if (!canOpenFiles(appId))
            return "noProvider"
        const paths = []
        for (let i = 0; i < (urls ? urls.length : 0); ++i) {
            const p = localPathOf(urls[i])
            if (p === "")
                return "remote"
            paths.push(p)
        }
        if (paths.length === 0)
            return "empty"
        filesAskedFor = appId
        win.launchWithFiles(appId, paths)
        return "launched"
    }
    // The app this widget last asked to open files: every bar's apps
    // widget hears the provider's answer, only the one dropped on says it.
    property string filesAskedFor: ""
    function appNameOf(appId) {
        for (const b of buttons)
            if (b.appId === appId)
                return b.appName || appId
        return appId
    }
    Connections {
        target: root.win
        ignoreUnknownSignals: true // a provider before windows/1.7 has no such signal
        function onLaunchWithFilesFailed(appId, reason) {
            if (appId !== root.filesAskedFor)
                return
            root.filesAskedFor = ""
            Shell.notify(reason === "unsupported" ? qsTr("%1 can't open files").arg(root.appNameOf(appId))
                                                  : qsTr("The files were not opened with %1").arg(root.appNameOf(appId)),
                         reason === "paths" ? qsTr("Only files and folders on this computer can be dropped on an app.")
                         : reason === "tooMany" ? qsTr("Too many files at once - drop fewer.") : "",
                         "failed")
        }
        // windows/1.7; an older provider never sends it (and logs why).
        function onLaunchElevatedFailed(appId, reason) {
            if (appId !== root.elevatedAskedFor)
                return
            root.elevatedAskedFor = ""
            if (reason === "cancelled") // the user's own "No" (a provider sends none for it)
                return
            Shell.notify(reason === "packaged" ? qsTr("%1 can't run as administrator").arg(root.appNameOf(appId))
                                               : qsTr("%1 was not started as administrator").arg(root.appNameOf(appId)),
                         reason === "packaged" ? qsTr("Apps from the Store always run as you.")
                         : reason === "noApp" ? qsTr("Windows no longer finds this app.") : "",
                         "failed")
        }
    }

    // Started from a button: its icon hops (away from the bar's edge) until
    // a new window of the app is there, three seconds at most - the dock's
    // "it is coming". Nothing with animations off or in the taskbar style.
    // appId -> { at: Date.now(), windows: how many it had }.
    property var launching: ({})
    function windowsOf(appId) {
        const b = root.buttons.find(x => x.appId === appId)
        return b ? b.windows.length : 0
    }
    function launchApp(appId) {
        if (!win)
            return
        win.launch(appId)
        if (!appId || root.taskbarStyle || Theme.motion.normal <= 0)
            return
        const next = Object.assign({}, root.launching)
        next[appId] = { at: Date.now(), windows: root.windowsOf(appId) }
        root.launching = next
        launchWatch.start()
    }
    Timer {
        id: launchWatch
        interval: 250
        repeat: true
        onTriggered: {
            const now = Date.now()
            const next = {}
            let left = 0
            for (const appId in root.launching) {
                const l = root.launching[appId]
                if (now - l.at < 3000 && root.windowsOf(appId) <= l.windows) {
                    next[appId] = l
                    ++left
                }
            }
            root.launching = next
            if (left === 0)
                stop()
        }
    }
    // Away from the bar's edge: where an icon hops and bounces to.
    readonly property int awayX: edge === "left" ? 1 : edge === "right" ? -1 : 0
    readonly property int awayY: edge === "top" ? 1 : edge === "left" || edge === "right" ? 0 : -1

    function onButtonClicked(b, mouse, item) {
        if (kiosk) { // bring it up (the core starts it again when it is gone)
            if (mouse.button === Qt.RightButton)
                return
            if (b.windows.length === 0)
                root.launchApp(b.appId)
            else
                win.activate(b.windows[b.windows.length - 1].windowId)
            return
        }
        if (mouse.button === Qt.RightButton) {
            root.showMenu(menuComponent.createObject(root, { target: b, anchorButton: item, touch: mouse.touch === true }), item,
                          mouse.keyboard === true, mouse.touch === true)
            return
        }
        // Ctrl+Shift+click: a new one as administrator (UAC asks), as on
        // Windows' taskbar; a packaged app cannot, so it just starts.
        const mods = mouse.modifiers || 0
        if (mouse.button === Qt.LeftButton && (mods & Qt.ShiftModifier) && (mods & Qt.ControlModifier)
                && canRunAsAdmin(b.appId)) {
            runAsAdmin(b.appId)
            return
        }
        // Middle click set to close: the app's top window asks to close,
        // like its X. Only a real middle click (`pointer`): Win+Shift+n
        // arrives here as a middle click too and still opens a new one.
        if (mouse.button === Qt.MiddleButton && middleCloses && mouse.pointer === true && b.windows.length > 0) {
            win.close(b.windows[0].windowId) // topmost first
            return
        }
        const shifted = mouse.button === Qt.LeftButton && (mods & Qt.ShiftModifier)
        if (mouse.button === Qt.MiddleButton || shifted || b.windows.length === 0) {
            root.launchApp(b.appId)
            return
        }
        // Ctrl+click: the app's next window, without the taskbar's list.
        if (mouse.button === Qt.LeftButton && (mods & Qt.ControlModifier) && b.windows.length > 1) {
            win.cycle(b.appId)
            return
        }
        if (b.windows.length > 1) {
            // A taskbar's combined button lists its windows; the dock goes to the next one.
            if (taskbarStyle && item)
                openWindowList(b, item, mouse.keyboard === true)
            else
                win.cycle(b.appId)
            return
        }
        const w = b.windows[0]
        if (w.active && w.state !== 1)
            win.minimize(w.windowId)
        else
            win.activate(w.windowId)
    }

    // The wheel over a button ("wheelCycles"): `steps` windows on (down)
    // or back (up) through the app's windows. They go in a fixed order (by
    // id), not the z-order a click cycles in, which changes with each
    // activation - so back really goes back. With none of them active the
    // first step lands on the first (down) or the last (up); a single
    // window just comes up.
    function onButtonWheel(b, steps) {
        if (!win || !wheelCycles || steps === 0 || b.windows.length === 0)
            return
        if (b.windows.length === 1) {
            win.activate(b.windows[0].windowId)
            return
        }
        const ordered = b.windows.slice().sort((x, y) => x.windowId < y.windowId ? -1 : x.windowId > y.windowId ? 1 : 0)
        let i = ordered.findIndex(w => w.active && w.state !== 1)
        if (i < 0)
            i = steps > 0 ? -1 : 0
        const n = ordered.length
        win.activate(ordered[((i + steps) % n + n) % n].windowId)
    }

    // A window group's actions (the button's menu). Windows come topmost
    // first; restored bottom first, so they keep their order and the one
    // that was on top ends on top. Restore only brings back minimised
    // windows: on a maximised one it would undo the maximise.
    function minimizeAll(b) {
        for (const w of b.windows)
            if (w.state !== 1)
                win.minimize(w.windowId)
    }
    function restoreAll(b) {
        for (let i = b.windows.length - 1; i >= 0; --i)
            if (b.windows[i].state === 1)
                win.restore(b.windows[i].windowId)
    }

    // Moves buttons[from] so that it ends up at index `to` of the others.
    // Pins stay pins (moved with apps/1); a running app dropped among the
    // pins is pinned there; running apps keep their new order until they close.
    function moveButton(from, to) {
        const b = buttons[from]
        if (!b || to < 0)
            return
        const rest = buttons.filter((x, i) => i !== from)
        to = Math.min(to, rest.length)
        const isPin = x => x.pinned === true // a pin, or a window of a pinned app
        let pinCount = 0
        while (pinCount < rest.length && isPin(rest[pinCount]))
            ++pinCount
        const pinsWithout = pinOrder.filter(a => a !== b.appId)
        if (isPin(b) || to < pinCount) {
            if (!apps || !apps.available)
                return
            const index = to < pinCount ? pinsWithout.indexOf(rest[to].appId)
                        : pinCount > 0 ? pinsWithout.indexOf(rest[pinCount - 1].appId) + 1 : 0
            apps.pin(b.appId, index)
            return
        }
        const order = rest.slice(pinCount).map(x => x.key)
        order.splice(to - pinCount, 0, b.key)
        const seen = Object.assign({}, firstSeen)
        order.forEach((key, i) => seen[key] = i)
        firstSeen = seen
        seenCounter = Math.max(seenCounter, order.length)
        rebuild()
    }
    // Where a button dragged to `pos` (along the bar, in the list's
    // coordinates) would land among the others.
    function dropIndex(from, pos) {
        let to = 0
        for (let i = 0; i < buttonRepeater.count; ++i) {
            const item = buttonRepeater.itemAt(i)
            if (i === from || !item)
                continue
            const centre = vertical ? item.y + item.height / 2 : item.x + item.width / 2
            if (centre < pos)
                ++to
        }
        return to
    }

    // A file held over a button (AppButton.fileHeld): its window comes up.
    // Nothing for a pin without windows - a drop on the bar opens nothing.
    function bringUpForFile(b, item) {
        if (!win || b.windows.length === 0)
            return
        if (b.windows.length > 1 && taskbarStyle && !kiosk)
            openWindowList(b, item)
        else
            win.activate(b.windows[0].windowId) // topmost first
    }

    // Show desktop: every window not minimised is minimised and kept here;
    // the next time, those still minimised come back, bottom first. A
    // window the user brought back meanwhile is left as it is.
    property var desktopMinimised: []
    // Restart, or quit (asked first when Windows' taskbar is hidden for
    // the shell: it comes back). The confirmation menu, when shown, is
    // returned (tests).
    function leaveShell(restart) {
        if (restart) {
            Shell.restartShell()
            return null
        }
        if (Shell.replacesTaskbar) {
            const confirm = quitConfirmComponent.createObject(root)
            confirm.popup()
            return confirm
        }
        Shell.quitShell()
        return null
    }

    function showDesktop() {
        if (!win || kiosk)
            return
        const states = {}
        for (let i = 0; i < rowSource.count; ++i) {
            const w = rowSource.objectAt(i)
            if (w)
                states[w.windowId] = w.state
        }
        const back = desktopMinimised.filter(id => states[id] === 1)
        desktopMinimised = []
        if (back.length > 0) {
            for (let i = back.length - 1; i >= 0; --i)
                win.restore(back[i])
            return
        }
        const gone = []
        for (const id in states)
            if (states[id] !== 1) {
                win.minimize(id)
                gone.push(id)
            }
        desktopMinimised = gone
    }

    // From the keyboard (Enter on the button) the list takes it - see the
    // list - and gives it back to that button when it closes.
    function openWindowList(b, item, keyboard) {
        const list = windowListComponent.createObject(item, { target: b })
        if (keyboard)
            keepKeyOn(list, item)
        list.openNear(item, keyboard ? root : undefined)
        return list
    }
    // A popup opened from the keyboard at `item`: closed, the keyboard is on
    // that button again, as after a menu (showMenu).
    function keepKeyOn(popup, item) {
        const back = item
        popup.closed.connect(() => root.keyBackOn(back))
    }
    // The keyboard on `back` again once a popup opened from it closed. On
    // Qt 6.8 a popup in a window of its own may close leaving no window of
    // the shell's active (VM run 24: the list had no keyboard after Esc in
    // a window list): the bar takes it again (BarFocus), not only the item.
    // Asked again for a moment after (keyBackTimer): on Qt 6.8 the popup's
    // window going away may clear the bar's focus after this ran, and the
    // bar's own controls then take the loose keyboard (EditControls'
    // takeLooseKeys) - VM run 26: "on EditControls" after Esc in a list.
    function keyBackOn(back) {
        if (!root.keyNavigating || root.keyItems().indexOf(back) < 0)
            return
        root.takeKeysHere()
        root.keyItem = back
        keyBackTimer.back = back
        keyBackTimer.tries = 0
        keyBackTimer.restart()
    }
    function takeKeysHere() {
        const bar = root.Window.window
        if (!bar || Shell.keyboardBar !== bar || !Shell.takeKeys(root))
            root.forceActiveFocus(Qt.PopupFocusReason)
    }
    Timer {
        id: keyBackTimer
        property Item back: null
        property int tries: 0
        interval: 50
        repeat: true
        onTriggered: {
            if (!root.keyNavigating || root.keyItem !== back || ++tries > 10) {
                stop()
                return
            }
            // Only a keyboard left loose in the bar: never one another
            // popup or item took on purpose.
            const bar = root.Window.window
            const now = bar ? bar.activeFocusItem : null
            if (!root.activeFocus && (now === null || now === bar.contentItem || now.objectName === "editControls"))
                root.takeKeysHere()
        }
    }

    WinNumbers {
        screen: root.screen
        onPressed: (number, shift) => {
            const b = root.buttons[number - 1]
            if (b)
                root.onButtonClicked(b, { button: shift ? Qt.MiddleButton : Qt.LeftButton }, buttonRepeater.itemAt(number - 1))
        }
        // Win+T: the keyboard into the apps. Taken from the system only when
        // the shell replaces the taskbar (Explorer's has it otherwise);
        // `ushellnt msg focus apps` reaches it either way.
        letters: "T"
        takeLetters: Shell.replacesTaskbar && !root.kiosk
        onLetterPressed: letter => {
            if (!root.kiosk)
                root.keyboardEnter()
        }
    }

    // Keyboard (Win+T, `ushellnt msg focus apps`, Tab from the widget
    // before): the bar takes the keyboard for a while (Shell.takeKeys).
    // Arrows move between Start and the buttons, Home and End to the first
    // and last; Enter or Space is a click (Shift+Enter another window),
    // Shift+F10 or the menu key the right-click menu; Shift and the arrow away
    // from the bar's edge go into the button's thumbnail-button strip (keyStrip);
    // Esc gives the keyboard back to the window that had it. Tab goes on to
    // the bar's next widget.
    readonly property bool keyNavigating: Shell.keyboardBar !== null && Shell.keyboardBar === root.Window.window
    property Item keyItem: null
    activeFocusOnTab: keyNavigating
    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Running and pinned apps")

    // A right-click menu: at the pointer, or from the keyboard (Shift+F10,
    // the menu key) at the button itself - beside it on a vertical bar,
    // under it on a horizontal one, flipped above (or to the other side)
    // where the screen ends. Closed, it gives the keyboard back to that button.
    // A finger's menu (`touch`) opens at the button as the keyboard's does,
    // not where Windows last put the pointer.
    function showMenu(menu, item, keyboard, touch) {
        if (touch && item) {
            root.popupAtButton(menu, item)
            return
        }
        if (!keyboard || !item) {
            menu.popup()
            return
        }
        const back = item
        menu.closed.connect(() => root.keyBackOn(back))
        root.popupAtButton(menu, item)
    }
    // Away from the bar, flush with the button: under it (beside it on a
    // vertical bar) when that fits on its monitor, else above it (before
    // it). Qt flips a menu that does not fit around the point it was given,
    // or pushes it back onto the monitor, which leaves it over the button
    // (VM runs 18 and 19, Qt 6.8: keyboardMenuAtTheButton; the clock's menu
    // does the same). `across`: beside the item even on a horizontal bar
    // (false: under or above it, as for a row of a window list).
    function popupAtButton(menu, item, across) {
        const side = across === undefined ? root.vertical : across
        const off = root.menuOffset(item, menu.implicitWidth, menu.implicitHeight, side)
        menu.popup(item, off.x, off.y)
        // Its size is only sure once it is open and laid out (VM run 23: a
        // menu measured before had 120 px less and went over the button):
        // placed again whenever its size changes while open, until it closes.
        const again = () => {
            if (!menu || !menu.visible || !item || menu.parent !== item)
                return
            const at = root.menuOffset(item, menu.width, menu.height, side)
            if (menu.x !== at.x)
                menu.x = at.x
            if (menu.y !== at.y)
                menu.y = at.y
        }
        const done = () => {
            menu.widthChanged.disconnect(again)
            menu.heightChanged.disconnect(again)
            menu.closed.disconnect(done)
        }
        menu.widthChanged.connect(again)
        menu.heightChanged.connect(again)
        menu.closed.connect(done)
        again()
        Qt.callLater(again)
    }
    // Where a menu of w x h goes beside `item` (see popupAtButton).
    function menuOffset(item, w, h, across) {
        const side = across === undefined ? root.vertical : across
        const near = Qt.point(side ? item.width : 0, side ? 0 : item.height)
        const at = item.mapToGlobal(0, 0)
        const area = Theme.screenArea(Qt.point(at.x + item.width / 2, at.y + item.height / 2))
        if (!area || area.width <= 0 || area.height <= 0 || w <= 0 || h <= 0)
            return near
        if (side)
            return at.x + item.width + w <= area.x + area.width + 0.5 ? near : Qt.point(-w, 0)
        return at.y + item.height + h <= area.y + area.height + 0.5 ? near : Qt.point(0, -h)
    }

    function keyItems() {
        const out = []
        if (startButton.visible)
            out.push(startButton)
        if (workButton.visible)
            out.push(workButton)
        for (let i = 0; i < buttonRepeater.count; ++i) {
            const it = buttonRepeater.itemAt(i)
            if (it && it.visible)
                out.push(it)
        }
        return out
    }
    function keyboardEnter() {
        const items = keyItems()
        if (items.length === 0 || Shell.editMode || !Shell.takeKeys(root))
            return false
        // The app in front, where Windows starts too; else the first.
        const at = items.findIndex(it => it.active)
        keyItem = items[at >= 0 ? at : 0]
        return true
    }
    function moveKey(to) {
        const items = keyItems()
        if (items.length === 0)
            return
        const i = items.indexOf(keyItem)
        keyItem = items[to === "first" ? 0 : to === "last" ? items.length - 1
                        : Math.max(0, Math.min(items.length - 1, (i < 0 ? 0 : i) + to))]
    }
    // A shortcut or a program dropped between the buttons (or past the
    // last one) is pinned at the end; on a button, at that button's place.
    DropArea {
        objectName: "appsPinDrop"
        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: drag => {
            if (root.appPathsOf(drag.urls).length > 0)
                drag.accept(Qt.LinkAction)
            else
                drag.accepted = false
        }
        onDropped: drop => {
            if (root.pinDropped(drop.urls, -1))
                drop.accept(Qt.LinkAction)
            else
                drop.accepted = false
        }
    }
    // Whether `p` is a button's: as far as each takes the pointer (its
    // reachOut), not only its icon - else a click beside a dock's icon
    // opened the app's menu and the bar's, one on the other.
    function overButton(p) {
        return keyItems().some(b => {
            const q = b.mapFromItem(root, p.x, p.y)
            const outX = vertical ? 0 : b.reachOut || 0
            const outY = vertical ? b.reachOut || 0 : 0
            return q.x >= -outX && q.y >= -outY && q.x < b.width + outX && q.y < b.height + outY
        })
    }
    // A right click between the buttons (or past the last one) is a click
    // on the bar: its own menu, as on any other empty part of it.
    TapHandler {
        objectName: "appsBackgroundMenu"
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
        enabled: !Shell.editMode
        onTapped: point => {
            const p = point.position
            if (root.overButton(p))
                return // the button's own menu
            Shell.openBarMenu(root, p.x, p.y)
        }
    }
    // A finger held there: the same (a button's hold is its own, below).
    TouchHold {
        objectName: "appsBackgroundHold"
        enabled: !Shell.editMode
        onHeld: p => {
            if (root.overButton(p))
                return
            Shell.openBarMenu(root, p.x, p.y)
        }
    }
    onActiveFocusChanged: {
        if (activeFocus && !keyItem) {
            const items = keyItems()
            keyItem = items.length > 0 ? items[0] : null
        } else if (!activeFocus) {
            keyItem = null
        }
    }
    Keys.onPressed: event => {
        if (!keyItem)
            return
        const menuKey = event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))
        if ((event.modifiers & Qt.ShiftModifier) && towardsStrip(event.key) && keyStrip()) {
            // the strip has the keyboard now
        } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Up)
            moveKey(-1)
        else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down)
            moveKey(1)
        else if (event.key === Qt.Key_Home)
            moveKey("first")
        else if (event.key === Qt.Key_End)
            moveKey("last")
        else if (menuKey) // at the button, not at the pointer (see showMenu)
            keyItem.clicked({ button: Qt.RightButton, modifiers: Qt.NoModifier, keyboard: true })
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space)
            keyItem.clicked({ button: Qt.LeftButton, modifiers: event.modifiers & Qt.ShiftModifier, keyboard: true })
        else if (event.key === Qt.Key_Escape)
            Shell.giveKeysBack(true)
        else
            return // Tab and the rest: on to the bar
        event.accepted = true
    }

    Instantiator {
        id: rowSource
        model: root.win ? root.win.windows : null
        delegate: QtObject {
            required property var windowId
            required property var appId
            required property var appName
            required property var title
            required property var iconUrl
            required property var state
            required property var active
            required property var attention
            required property var screen
            readonly property var signature: [windowId, appId, appName, title, iconUrl, state, active, attention, screen]
            onSignatureChanged: Qt.callLater(root.rebuild)
        }
        onObjectAdded: Qt.callLater(root.rebuild)
        onObjectRemoved: Qt.callLater(root.rebuild)
    }
    Instantiator {
        id: pinSource
        model: root.apps ? root.apps.pinned : null
        delegate: QtObject {
            required property var appId
            required property var name
            required property var iconUrl
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.rebuild)
        }
        onObjectAdded: Qt.callLater(root.rebuild)
        onObjectRemoved: Qt.callLater(root.rebuild)
    }

    // Right-click menu, in its own window: the bar is too low to hold it.
    // Made anew for every click, and always with the same items for one
    // style: a popup window kept the size of the previous contents (Qt 6.8).
    Component {
        id: menuComponent
        Menu {
            id: menu
            required property var target
            // Opened by a finger held on `anchorButton` (showMenu): "Window buttons" shows.
            property Item anchorButton: null
            property bool touch: false
            readonly property bool pinned: root.isPinned(target.appId)
            popupType: Popup.Window
            onClosed: destroy(1000)
            // The app's pinned files (recent/1.2) and recent files first,
            // when it has any (made with the menu: its window keeps the
            // size it opened with).
            // Then its own categories and its tasks (recent/1.1), as in a
            // Windows jump list; a desktop file's actions are its tasks.
            Component.onCompleted: {
                const pinnedFiles = root.recentPinned(menu.target.appId)
                const files = root.recentFiles(menu.target.appId)
                const tasks = root.recentTasks(menu.target.appId)
                if (pinnedFiles.length === 0 && files.length === 0 && tasks.length === 0)
                    return
                let at = 0
                if (pinnedFiles.length > 0) {
                    menu.insertItem(at++, recentHeader.createObject(menu, { text: qsTr("Pinned") }))
                    for (const f of pinnedFiles)
                        menu.insertItem(at++, recentItem.createObject(menu, { appId: menu.target.appId, file: f }))
                }
                if (files.length > 0) {
                    menu.insertItem(at++, recentHeader.createObject(menu, { text: qsTr("Recent") }))
                    for (const f of files)
                        menu.insertItem(at++, recentItem.createObject(menu, { appId: menu.target.appId, file: f }))
                }
                let category = null
                for (const t of tasks) {
                    if (t.category !== category) {
                        category = t.category
                        menu.insertItem(at++, recentHeader.createObject(menu, { text: category === "" ? qsTr("Tasks") : category }))
                    }
                    menu.insertItem(at++, taskItem.createObject(menu, { appId: menu.target.appId, task: t }))
                }
                menu.insertItem(at, recentSeparator.createObject(menu))
                // Laid out now: the menu's window takes its size when it
                // opens and does not follow later (Qt 6.8, Popup.Window).
                if (menu.contentItem && menu.contentItem.forceLayout)
                    menu.contentItem.forceLayout()
            }

            MenuItem {
                text: menu.target.appName
                enabled: false
            }
            MenuSeparator {}
            MenuItem {
                text: menu.pinned ? qsTr("Unpin") : qsTr("Pin")
                enabled: root.apps !== null && root.apps.available
                onTriggered: menu.pinned ? root.apps.unpin(menu.target.appId) : root.apps.pin(menu.target.appId, -1)
            }
            MenuItem {
                text: qsTr("New window")
                onTriggered: root.launchApp(menu.target.appId)
            }
            // An app's window group: all of its windows at once. Always in
            // the menu (hidden for one window or none), so the items below
            // keep their places.
            MenuItem {
                objectName: "minimizeAll"
                readonly property bool shown: menu.target.windows.length > 1
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                enabled: menu.target.windows.some(w => w.state !== 1)
                text: qsTr("Minimise all windows")
                onTriggered: root.minimizeAll(menu.target)
            }
            MenuItem {
                objectName: "restoreAll"
                readonly property bool shown: menu.target.windows.length > 1
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                enabled: menu.target.windows.some(w => w.state === 1)
                text: qsTr("Restore all windows")
                onTriggered: root.restoreAll(menu.target)
            }
            MenuItem {
                objectName: "closeAll"
                text: menu.target.windows.length > 1 ? qsTr("Close all windows") : qsTr("Close window")
                enabled: menu.target.windows.length > 0
                onTriggered: {
                    for (const w of menu.target.windows)
                        root.win.close(w.windowId)
                }
            }
            // Last, so the other items keep their places in both styles.
            MenuItem {
                objectName: "labelItem"
                readonly property bool shown: root.taskbarStyle
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                checkable: true
                checked: root.noLabels.indexOf(menu.target.appId) < 0
                enabled: root.labels
                text: qsTr("Show names")
                onTriggered: root.setLabel(menu.target.appId, checked)
            }
            // After "Show names", so the items above keep their places. Windows
            // asks first (UAC). Not for a packaged app, not in kiosk mode (the
            // menu does not open there anyway).
            MenuItem {
                objectName: "runAsAdmin"
                readonly property bool shown: root.canRunAsAdmin(menu.target.appId)
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                text: qsTr("Run as administrator")
                onTriggered: root.runAsAdmin(menu.target.appId)
            }
            // A finger's way to the thumbnail buttons hovering shows. Last,
            // like the other items shown only sometimes, so the items above
            // keep their places (VM run 24: put second, it moved "Pin").
            MenuItem {
                objectName: "thumbStripItem"
                readonly property bool shown: menu.touch && menu.anchorButton !== null && root.windowsWithThumbs(menu.target.windows).length > 0
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                text: qsTr("Window buttons")
                onTriggered: root.openThumbStrip(menu.target, menu.anchorButton, false, true)
            }
        }
    }

    Component {
        id: recentHeader
        MenuItem {
            objectName: "recentHeader"
            enabled: false
        }
    }
    Component {
        id: taskItem
        MenuItem {
            property string appId
            property var task
            objectName: "task:" + task.id
            text: root.shortName(task.title)
            // Tinted like the text: jump list icons are mostly white glyphs
            // for the dark taskbar, and some styles draw the text in
            // icon.color (a transparent one hid it on Windows).
            icon.source: task.iconUrl || ""
            ToolTip.text: task.description || ""
            ToolTip.visible: hovered && ToolTip.text !== ""
            ToolTip.delay: 600
            onTriggered: root.recent.runTask(appId, task.id)
        }
    }
    Component {
        id: recentItem
        MenuItem {
            property string appId
            property var file
            objectName: "recent:" + file.path
            text: root.shortName(file.name)
            // The file type's icon (recent/1.2): a PNG of Windows' own, or
            // a theme name; tinted like the text, as the tasks' icons.
            icon.source: file.iconUrl || ""
            icon.name: file.iconName || ""
            ToolTip.text: file.path
            ToolTip.visible: hovered
            ToolTip.delay: 600
            onTriggered: root.recent.open(appId, file.path)
        }
    }
    Component {
        id: recentSeparator
        MenuSeparator {}
    }

    // Right click on Start: the shell's own tools.
    Component {
        id: startMenuComponent
        Menu {
            popupType: Popup.Window
            onClosed: destroy(1000)
            MenuItem { text: qsTr("Task manager"); onTriggered: Shell.openPanel("ushellnt.panel.tasks") }
            MenuItem {
                objectName: "windowsSettings"
                text: qsTr("Settings")
                onTriggered: Qt.openUrlExternally("ms-settings:")
            }
            MenuItem {
                objectName: "showDesktop"
                text: qsTr("Show desktop")
                onTriggered: root.showDesktop()
            }
            // The layout's "progressNextToExplorer" (Windows): one receiver
            // of the apps' progress and badges exists; with this on it is
            // the shell, which passes each on to Windows' taskbar too.
            MenuItem {
                objectName: "progressNextToExplorer"
                // The GitHub edition's alone (docs/store-compliance.md):
                // shown in the Store's too, unavailable, saying why.
                readonly property bool shown: Qt.platform.os === "windows"
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                checkable: true
                checked: root.nextToExplorerAllowed && Shell.progressNextToExplorer
                enabled: Shell.canEdit && root.nextToExplorerAllowed
                text: root.nextToExplorerAllowed ? qsTr("Progress and badges here too")
                                                 : qsTr("Progress and badges here too") + "\n" + root.nextToExplorerNote
                ToolTip.text: qsTr("While Windows' taskbar shows, the apps' progress (downloads, copies) and badges appear on these buttons as well, and Windows' taskbar still gets them.")
                ToolTip.visible: hovered
                ToolTip.delay: 400
                onTriggered: Shell.setProgressNextToExplorer(checked)
            }
            // The way out (never in kiosk mode, where Start does not show
            // either): the same as `ushellnt msg restart|quit`.
            MenuSeparator {
                readonly property bool shown: !Shell.kiosk
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
            }
            MenuItem {
                objectName: "restartShell"
                readonly property bool shown: !Shell.kiosk
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                text: qsTr("Restart µShellNT")
                onTriggered: root.leaveShell(true)
            }
            MenuItem {
                objectName: "quitShell"
                readonly property bool shown: !Shell.kiosk
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                text: qsTr("Quit µShellNT")
                onTriggered: root.leaveShell(false)
            }
        }
    }
    // Quit while the shell stands in for Windows' taskbar: say first that
    // it comes back, as one more small menu (Quit or Cancel).
    Component {
        id: quitConfirmComponent
        Menu {
            objectName: "quitConfirm"
            popupType: Popup.Window
            onClosed: destroy(1000)
            MenuItem {
                text: qsTr("Windows' taskbar comes back.")
                enabled: false
            }
            MenuSeparator {}
            MenuItem {
                objectName: "quitConfirmYes"
                text: qsTr("Quit µShellNT")
                onTriggered: Shell.quitShell()
            }
            MenuItem {
                objectName: "quitConfirmNo"
                text: qsTr("Cancel")
            }
        }
    }
    // The windows of a combined taskbar button: click one to bring it up,
    // × asks it to close.
    Component {
        id: windowListComponent
        Popover {
            id: listPopup
            objectName: "windowList"
            required property var target
            property var windows: target.windows
            padding: 6
            keyboardItem: listKeys
            // The keyboard in the list (opened by Enter on the button): the
            // row it is on. Left/Right and Up/Down move, Home and End go to the
            // first and last; Enter or Space brings that window up, Delete or
            // Ctrl+W closes it (as its x does), Shift+F10 or the menu key opens
            // its menu at the row; Tab reaches its thumbnail buttons and x;
            // Esc closes the list with the keyboard back on the app's button.
            property int keyIndex: 0
            function startIndex() {
                const at = windows.findIndex(w => w.active)
                return at >= 0 ? at : 0
            }
            function moveKey(to) {
                const n = windows.length
                if (n === 0)
                    return
                keyIndex = to === "first" ? 0 : to === "last" ? n - 1
                         : Math.max(0, Math.min(n - 1, keyIndex + to))
            }
            function keyRow() {
                return listRows.itemAt(Math.min(keyIndex, listRows.count - 1))
            }
            // The row the keyboard is on is kept in view when the list scrolls.
            onKeyIndexChanged: if (opened) Qt.callLater(() => showItem(keyRow()))
            // The window brought up takes the keyboard: the bar gives it up
            // first (to nobody), so it does not come back to the front when
            // the list goes.
            function activateWindow(windowId) {
                if (root.keyNavigating) {
                    fromKeyboard = false
                    Shell.giveKeysBack(false)
                }
                root.win.activate(windowId)
                close()
            }
            function keyPress(event) {
                const n = windows.length
                if (n === 0)
                    return false
                const menuKey = event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))
                const w = windows[Math.min(keyIndex, n - 1)]
                if (event.key === Qt.Key_Left || event.key === Qt.Key_Up)
                    moveKey(-1)
                else if (event.key === Qt.Key_Right || event.key === Qt.Key_Down)
                    moveKey(1)
                else if (event.key === Qt.Key_Home)
                    moveKey("first")
                else if (event.key === Qt.Key_End)
                    moveKey("last")
                else if (menuKey)
                    showWindowMenu(w, keyRow())
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space)
                    activateWindow(w.windowId)
                else if (event.key === Qt.Key_Delete || (event.key === Qt.Key_W && (event.modifiers & Qt.ControlModifier)))
                    closeWindow(w.windowId)
                else
                    return false // Tab and Esc: the card's own
                return true
            }
            // A window's own menu, at its row (from the keyboard); closed,
            // the keyboard is back on the list.
            function showWindowMenu(w, row) {
                if (!w || !row)
                    return
                // Made in the list, not in the row: the row goes once its
                // window closes from the menu.
                const menu = windowMenuComponent.createObject(listKeys, { window: w, list: listPopup })
                menu.closed.connect(() => {
                    if (listPopup.opened)
                        listKeys.forceActiveFocus(Qt.PopupFocusReason)
                })
                // Under the row, or above it where the monitor ends (Qt 6.8
                // pushed it back onto the monitor, over the row: VM run 23).
                root.popupAtButton(menu, row, false)
            }
            // Its rows have the thumbnail buttons: no strip over it.
            // Counted once, uncounted once - also when the list goes with
            // its button without closing (the app's last window closed from
            // it), or the strips would never show again.
            property bool counted: false
            function uncount() {
                if (counted) {
                    counted = false
                    --root.openLists
                }
            }
            onOpened: {
                if (!counted) {
                    counted = true
                    ++root.openLists
                }
                if (root.thumbStrip)
                    root.thumbStrip.close()
                keyIndex = startIndex()
            }
            onClosed: {
                uncount()
                destroy(1000)
            }
            Component.onDestruction: uncount()
            // Here, not in the row: the row is gone once the list changes.
            function closeWindow(windowId) {
                root.win.close(windowId)
                windows = windows.filter(w => w.windowId !== windowId)
                keyIndex = Math.max(0, Math.min(keyIndex, windows.length - 1))
                if (windows.length === 0)
                    close()
            }
            card: Column {
                id: listKeys
                objectName: "windowListKeys"
                spacing: 2
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Windows of %1").arg(listPopup.target.appName)
                Keys.onPressed: event => { if (listPopup.keyPress(event)) event.accepted = true }
                Text {
                    width: 260
                    leftPadding: 6
                    bottomPadding: 4
                    text: listPopup.target.appName
                    elide: Text.ElideRight
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                Repeater {
                    id: listRows
                    model: listPopup.windows
                    delegate: Item {
                        id: row
                        required property var modelData
                        required property int index
                        objectName: "window:" + modelData.windowId
                        // The keyboard on this row: a ring round it, and
                        // screen readers hear the window's title.
                        readonly property bool keyFocused: listKeys.activeFocus && listPopup.keyIndex === index
                        Accessible.role: Accessible.ListItem
                        Accessible.name: row.modelData.title || row.modelData.appName
                        // This window's own progress and badge (windows/1.1).
                        Accessible.description: root.stateWords(root.progressMap[String(row.modelData.windowId)] || null,
                                                                root.badgeMap[String(row.modelData.windowId)] || null)
                        Accessible.focusable: true
                        Accessible.focused: keyFocused
                        Accessible.selected: keyFocused
                        Accessible.onPressAction: listPopup.activateWindow(row.modelData.windowId)
                        // The app's thumbnail buttons (windows/1.4) under the title.
                        readonly property var thumbs: root.thumbsOf(modelData.windowId)
                        width: 260
                        height: 32 + (thumbs.length > 0 ? rowThumbs.height + 4 : 0)
                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.metrics.radiusSmall
                            color: Theme.colors.highlight
                            opacity: row.modelData.active ? 0.6 : rowHover.hovered ? 0.4 : 0
                        }
                        ThumbButtons {
                            id: rowThumbs
                            visible: row.thumbs.length > 0
                            x: 34
                            y: 32
                            windowId: row.modelData.windowId
                            buttons: row.thumbs
                            onDismissed: listPopup.close()
                        }
                        Image {
                            id: rowIcon
                            x: 6
                            y: (32 - height) / 2
                            width: 20
                            height: 20
                            source: row.modelData.iconUrl
                            sourceSize: Qt.size(40, 40)
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                        }
                        // This window's own badge and progress (windows/1.1),
                        // not the app's most pressing as on the button.
                        Image {
                            objectName: "rowBadge"
                            readonly property var badge: root.badgeMap[String(row.modelData.windowId)] || null
                            visible: badge !== null
                            x: rowIcon.x + rowIcon.width - width + 3
                            y: rowIcon.y + rowIcon.height - height + 3
                            width: 10
                            height: 10
                            source: badge ? badge.iconUrl : ""
                            sourceSize: Qt.size(20, 20)
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            ToolTip.text: badge && badge.description ? badge.description : ""
                            ToolTip.visible: rowBadgeHover.hovered && ToolTip.text !== ""
                            ToolTip.delay: 400
                            HoverHandler { id: rowBadgeHover }
                        }
                        ProgressLine {
                            objectName: "rowProgress"
                            progress: root.progressMap[String(row.modelData.windowId)] || null
                            x: rowIcon.x + rowIcon.width + 8
                            width: closeButton.x - x - 6
                            y: 32 - height - 3
                            height: 2
                        }
                        Text {
                            anchors.left: rowIcon.right
                            anchors.leftMargin: 8
                            anchors.right: closeButton.left
                            anchors.verticalCenter: rowIcon.verticalCenter
                            text: row.modelData.title || row.modelData.appName
                            elide: Text.ElideRight
                            color: row.modelData.attention ? Theme.colors.error : Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        HoverHandler { id: rowHover }
                        TapHandler {
                            onTapped: listPopup.activateWindow(row.modelData.windowId)
                        }
                        Rectangle {
                            objectName: "windowRing"
                            visible: row.keyFocused
                            anchors.fill: parent
                            radius: Theme.metrics.radiusSmall
                            color: "transparent"
                            border.width: 2
                            border.color: Theme.colors.accent
                            z: 30
                        }
                        ToolButton {
                            id: closeButton
                            objectName: "close"
                            anchors.right: parent.right
                            y: 2
                            width: 28
                            height: 28
                            text: "✕"
                            font.pixelSize: 11
                            ToolTip.text: qsTr("Close window")
                            Accessible.name: qsTr("Close %1").arg(row.modelData.title || row.modelData.appName)
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            onClicked: listPopup.closeWindow(row.modelData.windowId)
                            // Enter on the x (Tab) is the x's, not the keyed row's.
                            Keys.onReturnPressed: event => { listPopup.closeWindow(row.modelData.windowId); event.accepted = true }
                            Keys.onEnterPressed: event => { listPopup.closeWindow(row.modelData.windowId); event.accepted = true }
                        }
                    }
                }
            }
        }
    }

    // One window's menu in a window list (Shift+F10 on its row): bring it up,
    // minimise or restore, maximise, close - as its row and x do.
    Component {
        id: windowMenuComponent
        Menu {
            id: windowMenu
            objectName: "windowMenu"
            required property var window
            required property var list
            popupType: Popup.Window
            onClosed: destroy(1000)
            MenuItem {
                text: windowMenu.window.title || windowMenu.window.appName
                enabled: false
            }
            MenuSeparator {}
            MenuItem {
                objectName: "windowMenuActivate"
                text: qsTr("Bring to front")
                onTriggered: Qt.callLater(windowMenu.list.activateWindow, windowMenu.window.windowId)
            }
            MenuItem {
                objectName: "windowMenuMinimize"
                text: windowMenu.window.state === 1 ? qsTr("Restore") : qsTr("Minimise")
                onTriggered: windowMenu.window.state === 1 ? root.win.restore(windowMenu.window.windowId)
                                                           : root.win.minimize(windowMenu.window.windowId)
            }
            MenuItem {
                objectName: "windowMenuMaximize"
                text: qsTr("Maximise")
                enabled: windowMenu.window.state !== 2
                onTriggered: root.win.maximize(windowMenu.window.windowId)
            }
            MenuSeparator {}
            MenuItem {
                objectName: "windowMenuClose"
                text: qsTr("Close window")
                // Once the menu has gone: closing the last window closes the list.
                onTriggered: Qt.callLater(windowMenu.list.closeWindow, windowMenu.window.windowId)
            }
        }
    }

    // The cards of a hovered button's windows (see "Window pictures" at the
    // top): beside each other, under each other on a vertical bar. Without
    // pictures ("previews" off) the windows' thumbnail buttons only, the
    // title above when the app has several. Gone once the pointer has left
    // both the button and the strip.
    Component {
        id: thumbStripComponent
        Popover {
            id: strip
            objectName: "thumbStrip"
            required property var target
            // anchorItem is Popover's own (given by createObject and openNear):
            // not declared again - a second property of the same name hides
            // the one Popover places by (Qt 6.8; VM run 18: hoverOpensTheStrip).
            // The button as it is now: its windows come, go and change their
            // titles while the strip is open.
            readonly property var live: root.buttons.find(b => b.key === strip.target.key) || null
            readonly property var windows: live ? root.stripWindows(live) : []
            // Their ids, each kept where it is while the strip is open: a new
            // title or order must not make the cards (and pictures) anew.
            property var ids: []
            readonly property var noRow: ({ windowId: 0, title: "", appName: "", iconUrl: "", attention: false })
            function rowOf(id) {
                return windows.find(w => w.windowId === id) || noRow
            }
            function keepIds() {
                const now = windows.map(w => w.windowId)
                const kept = ids.filter(id => now.indexOf(id) >= 0)
                const next = kept.concat(now.filter(id => kept.indexOf(id) < 0))
                if (next.length !== ids.length || next.some((id, at) => id !== ids[at]))
                    ids = next
            }
            // Pictures while the cards have room beside each other on the
            // monitor, five at most: more are found sooner by their names.
            readonly property int pictureWidth: 164
            readonly property int pictureHeight: 102
            readonly property int headHeight: Math.round(28 * Math.max(1, Theme.textScale))
            readonly property int most: Math.min(5, Math.floor((root.screenLength - 40)
                                        / ((root.vertical ? pictureHeight + headHeight : pictureWidth) + 24)))
            readonly property bool pictures: root.previews && ids.length <= most
            // Over the icon as it has grown (magnify), not across it.
            gap: 6 + (root.magnify > 1 && !root.taskbarStyle ? Math.round((root.magnify - 1) * root.iconSize) : 0)
            // Its cards laid out now, for its place is worked out from its size.
            function settle() {
                keepIds()
                stripKeys.forceLayout()
            }
            // Over the next button: the same strip with that one's windows.
            function moveTo(b, item) {
                target = b
                anchorItem = item
                misses = 0
                settle()
                place()
            }
            function activateWindow(windowId) {
                root.win.activate(windowId)
                close()
            }
            // It came with the pointer alone: the app the user types in keeps
            // the keyboard. A Qt::Popup would not do - shown, it takes the
            // front itself (QWindowsWindow::setVisible, QTBUG-44928), holds
            // the mouse and goes whenever another window becomes active. A
            // tooltip's window does none of that; set here, once the popup's
            // window is made and before it is shown.
            property bool forPointer: false
            readonly property QtObject ownWindow: stripKeys.Window.window
            onOwnWindowChanged: {
                if (!forPointer || !ownWindow || ownWindow === root.Window.window)
                    return
                ownWindow.flags = Qt.ToolTip | Qt.FramelessWindowHint | Qt.NoDropShadowWindowHint
                                  | Qt.WindowDoesNotAcceptFocus
                Shell.neverActivates(ownWindow)
            }
            // One card fewer: the strip draws in, maybe from under the
            // pointer, which gets a second and a half to come back - to
            // close the next one too.
            property double closedAt: 0
            function closeWindow(windowId) {
                closedAt = Date.now()
                root.win.close(windowId)
            }
            // Opened for a finger: kept until a press outside it.
            property bool touchKept: false
            // It came with the pointer: a click on the app's button is for the app.
            openerCloses: false
            // Side by side, not `padding`: the shell's style (FluentWinUI3)
            // sets each side itself, which wins over it - the tests' Basic
            // does not. Cards have room of their own; bare buttons keep a
            // popover's.
            readonly property int side: root.previews ? 8 : 16
            leftPadding: side
            rightPadding: side
            topPadding: side
            bottomPadding: side
            // Fading away already counts as gone: the next button asked for
            // then gets cards of its own, not these on their way out.
            onAboutToHide: {
                if (root.thumbStrip === strip)
                    root.thumbStrip = null
            }
            onClosed: destroy(1000)
            onWindowsChanged: {
                keepIds()
                if (windows.length === 0) {
                    close()
                    return
                }
                // Another button went: this app's may be another item now.
                const item = root.itemOf(target.key)
                if (item && opened && item !== anchorItem) {
                    anchorItem = item
                    Qt.callLater(place)
                }
            }
            // From the keyboard (Shift and the arrow away from the bar's edge
            // on its button): the first button takes it; arrows and Tab go from
            // button to button, Enter or Space presses one, Esc closes the
            // strip with the keyboard back on the app's button.
            property bool keysKept: false
            // Kept while the pointer is on it or its button, while it has
            // the keyboard, or while the keyboard is on its button. "Has the
            // keyboard" only in keyboard mode: a strip shown for the pointer
            // has active focus too wherever its own window is made active on
            // showing, and would never go. A few looks in a row without the
            // pointer: on its way to the next button or to a card it crosses
            // what belongs to neither (wide over icons that grow), and there
            // it may be over another program's window, where nobody tells us.
            readonly property bool keyedButton: root.keyNavigating && root.activeFocus && root.keyItem === anchorItem
            property int misses: 0
            Timer {
                interval: 150
                repeat: true
                running: strip.opened
                onTriggered: {
                    if ((strip.keysKept && strip.activeFocus) || strip.keyedButton || strip.touchKept
                            || Date.now() - strip.closedAt < 1500) {
                        strip.misses = 0
                        return
                    }
                    const hovered = stripHover.hovered || (strip.anchorItem && strip.anchorItem.hovered)
                    // The strip's own window (a popup) takes the pointer's
                    // moves while it is open: the bar under it may never hear
                    // the pointer leave the button, whose hover then stays.
                    // Where the pointer really is decides (VM run 19, Qt 6.8:
                    // hoverOpensTheStrip); the gap to the button counts as on it.
                    const away = PointerWatch.known() && !PointerWatch.over(strip.background, 2)
                                 && !(strip.anchorItem && PointerWatch.over(strip.anchorItem, strip.gap + 4))
                    strip.misses = !hovered || away ? strip.misses + 1 : 0
                    const between = PointerWatch.known() && PointerWatch.over(strip.background, strip.gap + 4)
                    if (strip.misses >= (between ? 4 : 2))
                        strip.close()
                }
            }
            contentItem: Grid {
                id: stripKeys
                objectName: "thumbStripKeys"
                columns: strip.pictures && !root.vertical ? Math.max(1, strip.ids.length) : 1
                spacing: strip.pictures ? 4 : root.previews ? 0 : 4
                Accessible.role: Accessible.ToolBar
                Accessible.name: root.previews ? qsTr("Windows of %1").arg(strip.target.appName)
                                               : qsTr("Buttons of %1").arg(strip.target.appName)
                // Arrows move along the buttons as Tab does (they are the
                // keyboard's buttons; the arrows' keys reach here unused).
                Keys.onPressed: event => {
                    const back = event.key === Qt.Key_Left || event.key === Qt.Key_Up
                    if (!back && event.key !== Qt.Key_Right && event.key !== Qt.Key_Down)
                        return
                    const focused = strip.contentItem.Window.activeFocusItem
                    const next = focused ? focused.nextItemInFocusChain(!back) : null
                    for (let p = next; p; p = p.parent) {
                        if (p === stripKeys) {
                            next.forceActiveFocus(back ? Qt.BacktabFocusReason : Qt.TabFocusReason)
                            break
                        }
                    }
                    event.accepted = true
                }
                HoverHandler { id: stripHover }
                Repeater {
                    model: strip.ids
                    delegate: Item {
                        id: card
                        required property var modelData // the window's id
                        readonly property var row: strip.rowOf(modelData)
                        readonly property var thumbs: root.thumbsOf(modelData)
                        readonly property string name: row.title || row.appName
                        readonly property bool headed: root.previews || strip.ids.length > 1
                        readonly property int pad: strip.pictures ? 8 : root.previews ? 4 : 0
                        readonly property real room: strip.pictures ? strip.pictureWidth : root.previews ? 236
                                                   : headed ? Math.min(cardName.implicitWidth + 4, 260) : 0
                        objectName: "preview:" + modelData
                        implicitWidth: Math.max(room, thumbs.length > 0 ? cardThumbs.implicitWidth : 0) + 2 * pad
                        implicitHeight: (headed ? strip.headHeight : 0) + (strip.pictures ? strip.pictureHeight + 2 * pad - 4 : 0)
                                        + (thumbs.length > 0 ? cardThumbs.implicitHeight + 4 : 0)
                        Accessible.role: Accessible.Button
                        Accessible.name: name
                        Accessible.onPressAction: strip.activateWindow(modelData)
                        Rectangle {
                            visible: root.previews
                            anchors.fill: parent
                            radius: Theme.metrics.radiusSmall
                            color: Theme.colors.highlight
                            opacity: cardHover.hovered ? 0.6 : 0
                            Behavior on opacity { NumberAnimation { duration: Theme.motion.fast } }
                        }
                        Image {
                            id: cardIcon
                            visible: root.previews
                            x: card.pad
                            y: (strip.headHeight - height) / 2 + (strip.pictures ? 2 : 0)
                            width: 16
                            height: 16
                            source: card.row.iconUrl
                            sourceSize: Qt.size(32, 32)
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                        }
                        Text {
                            id: cardName
                            objectName: "previewName"
                            visible: card.headed
                            x: root.previews ? cardIcon.x + cardIcon.width + 6 : 2
                            width: card.width - x - (cardClose.visible ? cardClose.width + 4 : card.pad)
                            y: cardIcon.y + (cardIcon.height - height) / 2
                            text: card.name
                            elide: Text.ElideRight
                            color: card.row.attention ? Theme.colors.error
                                 : root.previews ? Theme.colors.text : Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                        }
                        // For the pointer: the keyboard closes windows in the
                        // app's window list and menu.
                        ToolButton {
                            id: cardClose
                            objectName: "previewClose"
                            visible: root.previews && (cardHover.hovered || strip.touchKept)
                            anchors.right: parent.right
                            anchors.rightMargin: 3
                            y: cardIcon.y + (cardIcon.height - height) / 2
                            width: 24
                            height: 24
                            focusPolicy: Qt.NoFocus
                            text: "✕"
                            font.pixelSize: 11
                            Accessible.name: qsTr("Close %1").arg(card.name)
                            onClicked: strip.closeWindow(card.modelData)
                        }
                        // Under the picture, and seen where there is none.
                        Rectangle {
                            id: frame
                            visible: strip.pictures
                            x: (card.width - width) / 2
                            y: strip.headHeight + 4
                            width: strip.pictureWidth
                            height: strip.pictureHeight
                            radius: 4
                            color: picture.showing ? "transparent" : Qt.alpha(Theme.colors.text, 0.06)
                            Image {
                                objectName: "previewIcon"
                                visible: !picture.showing
                                anchors.centerIn: parent
                                width: 40
                                height: 40
                                source: card.row.iconUrl
                                sourceSize: Qt.size(80, 80)
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                            }
                            WindowPreview {
                                id: picture
                                objectName: "previewPicture"
                                anchors.fill: parent
                                windowId: strip.pictures ? card.modelData : 0
                            }
                        }
                        ThumbButtons {
                            id: cardThumbs
                            visible: card.thumbs.length > 0
                            x: root.previews ? (card.width - width) / 2 : 0
                            y: card.height - height - (strip.pictures ? 4 : 0)
                            windowId: card.modelData
                            buttons: card.thumbs
                            onDismissed: strip.close()
                        }
                        HoverHandler { id: cardHover }
                        TapHandler {
                            enabled: root.previews
                            acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                            onTapped: (point, button) => {
                                // Heard here as well as by the buttons on the card.
                                if ([cardClose, cardThumbs].some(i => i.visible && i.contains(card.mapToItem(i, point.position))))
                                    return
                                if (button === Qt.MiddleButton)
                                    strip.closeWindow(card.modelData)
                                else
                                    strip.activateWindow(card.modelData)
                            }
                        }
                    }
                }
            }
        }
    }

    // One window's progress in its row of a window list: the button's bar,
    // thinner - green, yellow when paused, red on an error, a sliding piece
    // when the app cannot say how far. Nothing without progress.
    component ProgressLine: Item {
        id: line
        property var progress: null // { state, value }
        readonly property string kind: progress ? String(progress.state) : ""
        readonly property real value: progress ? Math.max(0, Math.min(1, Number(progress.value) || 0)) : 0
        visible: kind !== ""
        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: Theme.colors.textSecondary
            opacity: 0.3
        }
        Rectangle {
            id: lineFill
            objectName: "progressFill"
            readonly property bool sliding: line.kind === "indeterminate"
            // Its own window shown (not hidden by a mode or a full-screen app,
            // not minimised): the slide runs only then, never for nobody.
            readonly property bool windowShown: Window.window !== null && Window.window.visible
                                                && Window.visibility !== Window.Minimized
            height: parent.height
            radius: height / 2
            width: sliding ? parent.width * (Theme.reduceMotion ? 1 : 0.3) : parent.width * line.value
            opacity: sliding && Theme.reduceMotion ? 0.5 : 1
            color: line.kind === "error" ? Theme.colors.error
                 : line.kind === "paused" ? Theme.colors.warning : Theme.colors.success
            Behavior on width { enabled: !lineFill.sliding; NumberAnimation { duration: Theme.motion.fast } }
            SequentialAnimation on x {
                running: lineFill.sliding && !Theme.reduceMotion && line.visible && lineFill.windowShown && !Shell.unseen
                         && !Shell.powerSaving // decoration only (docs/power.md)
                loops: Animation.Infinite
                onRunningChanged: if (!running) lineFill.x = 0
                NumberAnimation { from: 0; to: line.width * 0.7; duration: 700; easing.type: Easing.InOutQuad }
                NumberAnimation { to: 0; duration: 700; easing.type: Easing.InOutQuad }
            }
        }
    }

    // A window's thumbnail buttons in the app's order: its picture, else
    // its tooltip's words; greyed out when disabled, frameless without a
    // background, only a picture when not interactive. Tab reaches each.
    component ThumbButtons: Row {
        id: thumbRow
        property var windowId: 0
        property var buttons: []
        signal dismissed()
        spacing: 2
        Repeater {
            model: thumbRow.buttons
            delegate: ToolButton {
                id: thumbButton
                required property var modelData
                objectName: "thumb:" + modelData.id
                readonly property bool pictureOnly: !modelData.interactive
                width: Math.max(32, implicitWidth)
                height: 28
                enabled: modelData.enabled
                focusPolicy: pictureOnly ? Qt.NoFocus : Qt.StrongFocus
                hoverEnabled: !pictureOnly
                flat: !modelData.background
                text: hasIcon ? "" : modelData.tooltip
                readonly property bool hasIcon: String(modelData.iconUrl) !== ""
                font.pixelSize: Math.round(11 * Theme.textScale)
                icon.source: hasIcon ? modelData.iconUrl : ""
                icon.width: 16
                icon.height: 16
                icon.color: "transparent" // the app's own colours
                opacity: enabled ? 1 : 0.4
                background: Rectangle {
                    visible: thumbButton.modelData.background || thumbButton.hovered || thumbButton.visualFocus
                    radius: Theme.metrics.radiusSmall
                    color: thumbButton.down ? Theme.colors.highlight
                         : thumbButton.hovered && !thumbButton.pictureOnly ? Qt.alpha(Theme.colors.highlight, 0.6)
                         : Qt.alpha(Theme.colors.text, 0.06)
                    border.width: thumbButton.visualFocus ? Theme.metrics.focusWidth || 2 : 0
                    border.color: Theme.colors.accent
                }
                Accessible.name: modelData.tooltip || qsTr("Button %1").arg(modelData.id)
                ToolTip.text: modelData.tooltip
                ToolTip.visible: hovered && modelData.tooltip !== "" && !pictureOnly
                ToolTip.delay: 400
                function press() {
                    if (pictureOnly)
                        return
                    root.clickThumb(thumbRow.windowId, modelData)
                    if (modelData.dismiss)
                        thumbRow.dismissed()
                }
                onClicked: press()
                // Space is a button's own key; Enter too here, as everywhere
                // else in the shell (not the row's or the list's Enter).
                Keys.onReturnPressed: event => { press(); event.accepted = true }
                Keys.onEnterPressed: event => { press(); event.accepted = true }
            }
        }
    }

    onScreenChanged: Qt.callLater(rebuild)
    onVerticalChanged: Qt.callLater(rebuild)
    onGroupedChanged: { firstSeen = ({}); Qt.callLater(rebuild) }
    onSettingsChanged: Qt.callLater(rebuild)

    implicitWidth: list.implicitWidth
    implicitHeight: list.implicitHeight

    Grid {
        id: list
        flow: root.vertical ? Grid.TopToBottom : Grid.LeftToRight
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: root.taskbarStyle ? 4 : Theme.metrics.spacing
        verticalItemAlignment: Grid.AlignVCenter

        // Start: opens the system's Start menu.
        // settings.showStart: false leaves it out (the Windows key still opens Start).
        AppButton {
            id: startButton
            objectName: "startButton"
            visible: Shell.platform === "windows" && !root.kiosk && root.settings.showStart !== false
            // The shell's own long work (Shell.work: background jobs, an
            // unpacking, a download), drawn the way an app's progress is
            // on the app's button.
            readonly property bool working: Shell.work.busy === true
            progress: working ? Shell.work.progress : null
            tip: working ? qsTr("Start") + "\n" + Shell.work.title : qsTr("Start")
            Accessible.name: qsTr("Start")
            Accessible.description: working ? root.stateWords(Shell.work.progress, null) + ", " + Shell.work.title : ""
            onClicked: mouse => {
                if (mouse.button === Qt.LeftButton)
                    Shell.startPressed()
                else if (mouse.button === Qt.RightButton)
                    root.showMenu(startMenuComponent.createObject(root), startButton, mouse.keyboard === true,
                                  mouse.touch === true)
            }
            // The theme's shape: four tiles, or Gloss's glossy orb with white tiles.
            Item {
                id: orb
                objectName: "startOrb"
                readonly property bool on: Theme.shapes.startButton === "orb"
                visible: on
                anchors.centerIn: parent
                width: root.iconSize + 2
                height: width
                Rectangle {
                    anchors.fill: parent
                    radius: width / 2
                    border.width: 1
                    border.color: Qt.rgba(1, 1, 1, 0.55)
                    gradient: Gradient {
                        // The orb is never shown in high contrast (Theme gives "tiles").
                        GradientStop { position: 0; color: "#7fd8ff" } // not in high contrast
                        GradientStop { position: 0.5; color: "#1f7fc0" } // not in high contrast
                        GradientStop { position: 1; color: "#0b3f6e" } // not in high contrast
                    }
                }
                // Light caught in the lower half.
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 2
                    width: parent.width * 0.7
                    height: parent.height * 0.35
                    radius: height / 2
                    color: "#6fe3ff" // not in high contrast
                    opacity: 0.45
                }
                // Gloss on the upper half.
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 2
                    width: parent.width * 0.78
                    height: parent.height * 0.46
                    radius: height / 2
                    gradient: Gradient {
                        GradientStop { position: 0; color: Qt.rgba(1, 1, 1, 0.75) }
                        GradientStop { position: 1; color: Qt.rgba(1, 1, 1, 0.08) }
                    }
                }
            }
            Grid {
                anchors.centerIn: parent
                columns: 2
                spacing: orb.on ? 1.5 : 2
                Repeater {
                    model: 4
                    Rectangle {
                        width: root.iconSize * (orb.on ? 0.17 : 0.24)
                        height: width
                        radius: orb.on ? 1 : 2
                        color: orb.on ? "white" : Theme.colors.accent
                    }
                }
            }
        }

        // The shell's own search, for a dock on its own; off by default: the
        // bar at the top has the lens (ushellnt.widget.activeapp).
        AppButton {
            id: searchButton
            objectName: "searchButton"
            visible: !root.kiosk && root.settings.showSearch === true
            tip: qsTr("Search")
            Accessible.name: qsTr("Search")
            onClicked: mouse => {
                if (mouse.button === Qt.LeftButton)
                    Shell.command(["palette"])
            }
            Item {
                anchors.centerIn: parent
                width: Math.round(root.iconSize * 0.56)
                height: width
                // The lens, drawn: a ring and its handle.
                Rectangle {
                    x: 0
                    y: 0
                    width: parent.width * 0.78
                    height: width
                    radius: width / 2
                    color: "transparent"
                    border.width: Math.max(1.5, parent.width * 0.11)
                    border.color: Theme.colors.text
                }
                Rectangle {
                    x: parent.width * 0.66
                    y: parent.width * 0.66 - height / 2
                    width: parent.width * 0.44
                    height: Math.max(1.5, parent.width * 0.12)
                    radius: height / 2
                    color: Theme.colors.text
                    transformOrigin: Item.Left
                    rotation: 45
                }
            }
        }

        // The shell's own work where there is no Start button (Linux, or
        // "showStart": false): a button of its own, shown only while
        // something runs; a click opens the palette, which lists the jobs
        // and stops them.
        AppButton {
            id: workButton
            objectName: "shellWork"
            visible: !startButton.visible && !root.kiosk && Shell.work.busy === true
            tip: Shell.work.title || ""
            progress: Shell.work.busy === true ? Shell.work.progress : null
            Accessible.name: qsTr("The shell is working")
            Accessible.description: Shell.work.busy === true ? root.stateWords(Shell.work.progress, null) + ", " + Shell.work.title : ""
            onClicked: mouse => {
                if (mouse.button === Qt.LeftButton)
                    Shell.command(["palette", "open"])
            }
            Text {
                anchors.centerIn: parent
                text: "\u2026"
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(root.iconSize * 0.6)
            }
        }

        // By index, not by value: a window changing its title must not rebuild
        // every button (that loses clicks, hover and running animations).
        Repeater {
            id: buttonRepeater
            model: root.buttons.length
            delegate: AppButton {
                id: button
                required property int index
                readonly property var modelData: root.buttons[index] || root.noButton
                objectName: "app:" + modelData.appId
                tip: (root.taskbarStyle && modelData.windows.length === 1 ? modelData.windows[0].title || modelData.appName
                                                                          : modelData.appName)
                     + (badge && badge.description ? "\n" + badge.description : "")
                progress: root.progressOf(modelData.windows)
                badge: root.badgeOf(modelData.windows)
                hasThumbs: root.windowsWithThumbs(modelData.windows).length > 0
                hasCards: root.stripWindows(modelData).length > 0
                onThumbsWanted: root.openThumbStrip(modelData, button)
                active: modelData.active
                attention: modelData.attention
                launching: root.launching[modelData.appId] !== undefined
                windowCount: modelData.windows.length
                wide: modelData.label !== ""
                label: modelData.label
                iconSource: modelData.iconUrl
                movable: !root.kiosk
                onClicked: mouse => root.onButtonClicked(modelData, mouse, button)
                onDropped: pos => root.moveButton(index, root.dropIndex(index, pos))
                onFileHeld: root.bringUpForFile(modelData, button)
                filesAppId: modelData.appId
                onFilesDropped: urls => root.openFilesWith(modelData.appId, urls)
                onWheeled: steps => root.onButtonWheel(modelData, steps)
                // The dock's line between the pinned apps and the others
                // that run (settings.separator: false leaves it out). In
                // the gap before the first unpinned button: the buttons
                // keep their places.
                Rectangle {
                    objectName: "pinsSeparator"
                    readonly property var before: button.index > 0 ? root.buttons[button.index - 1] : null
                    visible: !root.taskbarStyle && root.settings.separator !== false && !root.kiosk
                             && !!before && before.pinned === true && button.modelData.pinned !== true
                    x: root.vertical ? (button.width - width) / 2 : -list.spacing / 2 - width / 2 - button.extra / 2
                    y: root.vertical ? -list.spacing / 2 - height / 2 - button.extra / 2 : (button.height - height) / 2
                    width: root.vertical ? button.width * 0.6 : 1
                    height: root.vertical ? 1 : button.height * 0.6
                    color: Theme.colors.text
                    opacity: 0.25
                }
            }
        }
    }

    component AppButton: Item {
        id: btn
        readonly property bool isAppButton: true
        property string tip
        property bool active: false
        property bool attention: false
        // Just started from here (root.launchApp): the icon hops.
        property bool launching: false
        property int windowCount: 0
        property bool wide: false
        property string label
        property url iconSource
        property bool movable: false
        property var progress: null // { state, value }
        property var badge: null    // { iconUrl, description }
        // Its windows have thumbnail buttons (windows/1.4).
        property bool hasThumbs: false
        // Its windows' cards show after a moment under the pointer - not
        // again after a click on it, until the pointer has been elsewhere.
        property bool hasCards: false
        property bool quiet: false
        readonly property bool hovered: hover.hovered
        onHoveredChanged: if (!hovered) quiet = false
        default property alias content: face.data
        signal clicked(var mouse)
        signal thumbsWanted()
        // A file (or anything with addresses) dragged over it for a moment.
        signal fileHeld()
        // The app files dropped on it open with ("" : none - Start), and
        // the drop: its file: URLs.
        property string filesAppId: ""
        signal filesDropped(var urls)
        // The wheel turned over it ("wheelCycles"): whole notches, down > 0.
        signal wheeled(int steps)
        // The keys held when it was pressed (a tap's own point has none).
        property int pressModifiers: Qt.NoModifier
        // Released after a drag, at `pos` along the bar (the list's coordinates).
        signal dropped(real pos)

        // The keyboard is on it (Win+T, arrows): a ring in the accent, only
        // then - never for the pointer. Screen readers hear its tooltip.
        readonly property bool keyFocused: root.keyItem === btn && root.activeFocus
        Accessible.role: Accessible.Button
        Accessible.name: btn.tip
        // The app's most pressing progress and its badge.
        Accessible.description: root.stateWords(btn.progress, btn.badge)
        Accessible.focusable: true
        Accessible.focused: btn.keyFocused
        Accessible.onPressAction: btn.clicked({ button: Qt.LeftButton, modifiers: Qt.NoModifier })
        Rectangle {
            objectName: "focusRing"
            visible: btn.keyFocused
            anchors.fill: parent
            radius: Theme.metrics.radiusSmall
            color: "transparent"
            border.width: Theme.metrics.focusWidth || 2
            border.color: Theme.colors.focus || Theme.colors.accent
            z: 30
        }

        implicitWidth: wide ? root.wideWidth : root.iconSize + 6
        implicitHeight: root.iconSize + (root.compact ? 8 : 10)
        // How much its picture grows under the pointer (magnify), the room
        // that takes along the bar, and how far it moves aside.
        readonly property int waveIndex: root.magnifying ? root.waveButtons.indexOf(btn) : -1
        readonly property real grown: waveIndex < 0 ? 1 : root.wave.grown[waveIndex] || 1
        readonly property real extra: waveIndex < 0 ? 0 : root.wave.extra[waveIndex] || 0
        readonly property real waveShift: waveIndex < 0 ? 0 : root.wave.shift[waveIndex] || 0
        readonly property real reachOut: (extra + list.spacing) / 2
        z: drag.active ? 10 : 0

        transform: [
            Translate { id: shift },
            Translate {
                x: root.vertical ? 0 : btn.waveShift
                y: root.vertical ? btn.waveShift : 0
            }
        ]

        // Gloss: the light under the pointer. Not under an icon that grows
        // out of it: it stayed behind as a stain.
        Glow {
            anchors.fill: parent
            anchors.margins: 1
            on: (hover.hovered || drag.active) && !root.waves
        }
        // Hover and active background; it gives way to an icon that grows.
        Capsule {
            anchors.fill: parent
            anchors.margins: 1
            radius: Theme.metrics.radiusSmall
            active: btn.active && btn.wide
            opacity: root.waves ? (btn.active ? 0.5 * (1 - Math.min(1, (btn.grown - 1) / (root.magnify - 1))) : 0)
                   : btn.active ? (btn.wide ? 0.35 : 0.5)
                   : hover.hovered || drag.active ? (root.taskbarStyle ? 0.35 : 0.55) : 0
            Behavior on opacity { enabled: !root.magnifying; NumberAnimation { duration: Theme.motion.fast } }
        }
        // Taskbar style: a window asking for attention flashes its button
        // (steady without animations), as on the Windows taskbar: seven
        // flashes, then it stays lit (an app that asks for hours would
        // otherwise keep the bar drawing twice a second).
        Rectangle {
            objectName: "flash"
            visible: btn.attention && root.taskbarStyle
            anchors.fill: parent
            anchors.margins: 1
            radius: Theme.metrics.radiusSmall
            color: Theme.colors.error
            opacity: 0.35
            SequentialAnimation on opacity {
                running: btn.attention && root.taskbarStyle && !Theme.reduceMotion
                loops: 7
                NumberAnimation { to: 0.1; duration: 500 }
                NumberAnimation { to: 0.45; duration: 500 }
            }
        }

        Item {
            id: face
            width: root.iconSize
            height: root.iconSize
            // Lifted away from the bar's edge by the attention bounce (a
            // negative `bounce`, kept for the tests) and the launch hop.
            readonly property real lift: hop - bounce
            x: (btn.wide ? 6 : (parent.width - width) / 2) + lift * root.awayX
            y: (parent.height - height) / 2 - 2 + lift * root.awayY
            property real bounce: 0
            property real hop: 0
            objectName: "face"
            transformOrigin: root.growFrom
            // The wave follows the pointer at once; a press is a motion.
            property real pressed: press.pressed ? 0.9 : 1
            Behavior on pressed { NumberAnimation { duration: Theme.motion.fast } }
            scale: pressed * btn.grown

            Image {
                anchors.fill: parent
                anchors.margins: root.compact ? 0 : btn.wide ? 8 : 2
                source: btn.iconSource
                sourceSize: Qt.size(128, 128)
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                asynchronous: true
            }

            // A window asking for attention bounces in the dock (with
            // animations on; its dot still says so without them) - five
            // times, then the dot alone, so nothing draws at rest.
            SequentialAnimation on bounce {
                running: btn.attention && !root.taskbarStyle && !Theme.reduceMotion
                loops: 5
                alwaysRunToEnd: true
                NumberAnimation { from: 0; to: -6; duration: 220; easing.type: Easing.OutQuad }
                NumberAnimation { to: 0; duration: 260; easing.type: Easing.InQuad }
                PauseAnimation { duration: 600 }
            }

            // Started from here: hops until its window comes (root.launchApp).
            SequentialAnimation on hop {
                running: btn.launching && !root.taskbarStyle && Theme.motion.normal > 0
                loops: Animation.Infinite
                alwaysRunToEnd: true
                NumberAnimation { from: 0; to: Math.round(root.iconSize * 0.25); duration: Theme.motion.normal; easing.type: Easing.OutQuad }
                NumberAnimation { to: 0; duration: Theme.motion.slow; easing.type: Easing.OutBounce }
            }

            // The app's badge (unread mail, a status), on the icon's corner.
            Image {
                objectName: "badge"
                visible: btn.badge !== null
                source: btn.badge ? btn.badge.iconUrl : ""
                width: root.compact ? 10 : 16
                height: width
                sourceSize: Qt.size(32, 32)
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.rightMargin: root.compact ? -2 : -3
                anchors.bottomMargin: root.compact ? -2 : -3
                smooth: true
            }

            // Taskbar style: how many windows a combined button holds.
            Rectangle {
                visible: root.taskbarStyle && btn.windowCount > 1
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: btn.wide ? 2 : -4
                anchors.topMargin: btn.wide ? 2 : -2
                width: Math.max(height, count.implicitWidth + 6)
                height: Math.max(15, count.implicitHeight)
                radius: height / 2
                color: Theme.colors.accent
                Text {
                    id: count
                    anchors.centerIn: parent
                    text: btn.windowCount
                    color: Theme.colors.onAccent
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(10 * Theme.barTextScale)
                    font.bold: true
                }
            }
        }

        // Progress the app shows (a download, a copy): on the icon's lower
        // edge, across the bottom of a wide button; green, yellow when paused, red on an error, a
        // sliding piece when it cannot say how far.
        Item {
            id: progressBar
            objectName: "progress"
            readonly property string kind: btn.progress ? String(btn.progress.state) : ""
            readonly property real value: btn.progress ? Math.max(0, Math.min(1, Number(btn.progress.value) || 0)) : 0
            visible: kind !== ""
            x: btn.wide ? 6 : face.x + (root.compact ? 0 : 3)
            // Short of the badge, which sits on the same corner.
            width: btn.wide ? btn.width - 12
                            : face.width - (root.compact ? 0 : 6) - (btn.badge !== null ? (root.compact ? 8 : 13) : 0)
            height: root.compact ? 2 : 3
            // On the icon's lower edge in the dock: the dots are below it.
            y: btn.wide ? btn.height - height - 5 : face.y + face.height - height - (root.compact ? 0 : 1)
            Rectangle {
                anchors.fill: parent
                radius: height / 2
                color: Theme.colors.textSecondary
                opacity: 0.3
            }
            Rectangle {
                id: fill
                objectName: "progressFill"
                readonly property bool sliding: progressBar.kind === "indeterminate"
                // Its own window shown (not hidden by a mode or a full-screen app,
                // not minimised): the slide runs only then, never for nobody.
                readonly property bool windowShown: Window.window !== null && Window.window.visible
                                                    && Window.visibility !== Window.Minimized
                height: parent.height
                radius: height / 2
                width: sliding ? parent.width * (Theme.reduceMotion ? 1 : 0.3) : parent.width * progressBar.value
                opacity: sliding && Theme.reduceMotion ? 0.5 : 1
                color: progressBar.kind === "error" ? Theme.colors.error
                     : progressBar.kind === "paused" ? Theme.colors.warning : Theme.colors.success
                Behavior on width { enabled: !fill.sliding; NumberAnimation { duration: Theme.motion.fast } }
                SequentialAnimation on x {
                    running: fill.sliding && !Theme.reduceMotion && progressBar.visible && fill.windowShown && !Shell.unseen
                             && !Shell.powerSaving // decoration only (docs/power.md)
                    loops: Animation.Infinite
                    onRunningChanged: if (!running) fill.x = 0
                    NumberAnimation { from: 0; to: progressBar.width * 0.7; duration: 700; easing.type: Easing.InOutQuad }
                    NumberAnimation { to: 0; duration: 700; easing.type: Easing.InOutQuad }
                }
            }
        }

        Text {
            id: labelText
            visible: btn.wide && btn.width > root.iconSize + 40
            anchors.left: face.right
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            text: btn.label
            elide: Text.ElideRight
            color: Theme.colors.text
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            font.family: Theme.fonts.ui
        }

        // Dock: one dot per window (up to 3), brighter for the active app.
        Row {
            visible: btn.windowCount > 0 && !root.taskbarStyle
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            spacing: 3
            Repeater {
                model: Math.min(btn.windowCount, 3)
                Rectangle {
                    width: btn.active ? 6 : 4
                    height: 4
                    radius: 2
                    color: btn.attention ? Theme.colors.error : btn.active ? Theme.colors.accent : Theme.colors.textSecondary
                }
            }
        }
        // Taskbar: a line under a running button, long for the active one.
        Rectangle {
            visible: btn.windowCount > 0 && root.taskbarStyle
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            width: btn.active ? Math.max(12, parent.width * 0.5) : 8
            height: 3
            radius: 1.5
            color: btn.attention ? Theme.colors.error : btn.active ? Theme.colors.accent : Theme.colors.textSecondary
            Behavior on width { NumberAnimation { duration: Theme.motion.fast } }
        }

        // What takes the pointer is as long as the icon has grown and half
        // the space to the next one, so nothing goes out between the two.
        Item {
            objectName: "pointed"
            anchors.fill: parent
            anchors.leftMargin: root.vertical ? 0 : -btn.reachOut
            anchors.rightMargin: root.vertical ? 0 : -btn.reachOut
            anchors.topMargin: root.vertical ? -btn.reachOut : 0
            anchors.bottomMargin: root.vertical ? -btn.reachOut : 0
            HoverHandler { id: hover }
            Timer {
                // From button to button at once, yet not for one crossed on the
                // way to a card.
                interval: root.thumbStrip ? 120 : root.previews ? 400 : 600
                running: btn.hasCards && hover.hovered && !btn.quiet && !drag.active && !press.pressed && !Shell.editMode
                onTriggered: btn.thumbsWanted()
            }
            TapHandler { // a11y: btn has the role, the name and the keys
                id: press
                acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                onPressedChanged: if (pressed) btn.pressModifiers = point.modifiers
                onTapped: (point, button) => {
                    btn.quiet = true
                    if (root.thumbStrip && !root.thumbStrip.keysKept)
                        root.thumbStrip.close()
                    btn.clicked({ button: button, modifiers: btn.pressModifiers, pointer: true })
                }
                // A finger held on it: its right click, the menu at the button.
                onLongPressed: {
                    if (point.device && point.device.type === PointerDevice.TouchScreen && !drag.active)
                        btn.clicked({ button: Qt.RightButton, modifiers: Qt.NoModifier, pointer: true, touch: true })
                }
            }
            // Only with "wheelCycles" on (else the wheel goes on to the bar, which
            // may turn the volume with it). Notches add up, so a touchpad's small
            // steps count too, and one step at most every 120 ms: a flicked
            // wheel does not race through the windows.
            WheelHandler {
                objectName: "wheelCycles"
                enabled: root.wheelCycles && btn.windowCount > 0 && !Shell.editMode
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                property real rest: 0
                property double last: 0
                onWheel: event => {
                    rest -= (event.angleDelta.y !== 0 ? event.angleDelta.y : -event.angleDelta.x) / 120
                    const steps = Math.trunc(rest)
                    if (steps === 0)
                        return
                    rest -= steps
                    const now = Date.now()
                    if (now - last < 120)
                        return
                    last = now
                    btn.wheeled(steps > 0 ? 1 : -1)
                }
            }
            // Along the bar only; the button follows the pointer and lands where
            // it is let go.
            DragHandler {
                id: drag
                enabled: btn.movable
                target: null
                acceptedButtons: Qt.LeftButton
                xAxis.enabled: !root.vertical
                yAxis.enabled: root.vertical
                onActiveTranslationChanged: {
                    shift.x = root.vertical ? 0 : activeTranslation.x
                    shift.y = root.vertical ? activeTranslation.y : 0
                }
                onActiveChanged: {
                    root.dragged = active ? btn : null
                    if (active)
                        return
                    const pos = root.vertical ? btn.y + shift.y + btn.height / 2 : btn.x + shift.x + btn.width / 2
                    shift.x = 0
                    shift.y = 0
                    btn.dropped(pos)
                }
            }
        }
        // A file held over it for a moment brings the app's window up (as
        // on Windows' taskbar); dropped on an app's button, files on this
        // computer open with that app (windows/1.7). Anything else - an
        // address on the web, Start - is not taken. Always a
        // copy, never a move: the files stay where they are.
        DropArea {
            id: fileOver
            objectName: "fileDrop"
            anchors.fill: parent
            keys: ["text/uri-list"]
            property bool opensFiles: false
            property bool pinsApps: false // shortcuts or programs: pinned here
            onEntered: drag => {
                pinsApps = btn.filesAppId !== "" && root.appPathsOf(drag.urls).length > 0
                let local = drag.hasUrls && drag.urls.length > 0
                for (let i = 0; local && i < drag.urls.length; ++i)
                    local = root.localPathOf(drag.urls[i]) !== ""
                opensFiles = !pinsApps && local && btn.filesAppId !== "" && root.canOpenFiles(btn.filesAppId)
                drag.accept(pinsApps ? Qt.LinkAction : Qt.CopyAction)
            }
            onExited: {
                opensFiles = false
                pinsApps = false
            }
            onDropped: drop => {
                if (pinsApps) {
                    pinsApps = false
                    drop.accept(Qt.LinkAction)
                    root.pinDropped(drop.urls, root.pinOrder.indexOf(btn.filesAppId))
                    return
                }
                const take = opensFiles
                opensFiles = false
                if (!take) {
                    drop.accepted = false
                    return
                }
                drop.accept(Qt.CopyAction)
                btn.filesDropped(drop.urls)
            }
        }
        // Where the files would go: a ring while they are held over it.
        Rectangle {
            objectName: "fileDropRing"
            visible: fileOver.containsDrag && fileOver.opensFiles
            anchors.fill: parent
            radius: Theme.metrics.radiusSmall
            color: Qt.alpha(Theme.colors.accent, 0.18)
            border.width: 2
            border.color: Theme.colors.accent
            z: 29
        }
        Timer {
            interval: 700
            running: fileOver.containsDrag
            onTriggered: btn.fileHeld()
        }
        // The app's name (a window's title) above the button, in its own
        // window: drawn inside the dock it was cut off at the dock's edge.
        // With a title shown, only when it does not fit.
        BarTip {
            objectName: "appTip"
            // Over the icon as it has moved, clear of the most it grows to:
            // the same height all along the dock.
            parent: root
            middle: root.vertical ? list.y + btn.y + btn.height / 2 + btn.waveShift
                                  : list.x + btn.x + btn.width / 2 + btn.waveShift
            reach: root.waves ? 7 + root.iconSize * root.magnify : 0 // the icon stands 7 px in
            visible: hover.hovered && !drag.active && btn.tip.length > 0 && (!btn.wide || labelText.truncated || !labelText.visible)
                     && !(root.thumbStrip && root.thumbStrip.anchorItem === btn) // the strip names the windows
                     && !(root.previews && btn.hasCards && !Shell.editMode) // and is about to
            text: btn.tip
        }
    }
}
