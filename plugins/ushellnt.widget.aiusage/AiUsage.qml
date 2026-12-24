// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// AI usage (aiusage/1): the tokens used this month, all services together,
// as "AI 1.2M"; with a plan's limit, the share of the fullest one used
// instead ("AI 42%"). A click opens a card with a row per service and
// model: tokens in and out, the cache, answers, what it cost; each plan's
// limits once (aiusage/1.1: Codex's five hours and week), each a bar that
// says itself ("62% of the 5 hours limit used, resets Friday"); where each
// row's numbers come from (local logs or a service's API); and the API keys
// (the provider's, in the secrets store - never shown back). A key is the
// opt-in: no key, no request to that service. Takes no room
// while there is no use this month: then the keys are on the widget's
// settings page (edit mode, "Settings…"). Settings: countCache (tokens read
// from the cache count too; they are cheap and many, so not by default).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var service: Services.get("aiusage", 1)
    readonly property bool ready: service !== null && service.available
    readonly property var rows: ready && service.usage ? service.usage : []
    readonly property bool countCache: settings.countCache === true
    // The provider whose API keys the card offers.
    readonly property string provider: "ushellnt.aiusage"

    function tokens(r) {
        return (r.inputTokens || 0) + (r.outputTokens || 0) + (r.cacheWriteTokens || 0)
               + (countCache ? (r.cacheReadTokens || 0) : 0)
    }
    readonly property real total: rows.reduce((sum, r) => sum + tokens(r), 0)
    // The fullest limit, when a service has one: 0..1, or -1.
    readonly property real fullest: rows.reduce((most, r) => r.limit > 0 ? Math.max(most, r.used / r.limit) : most, -1)

    // Each service's limits once (aiusage/1.1; a 1.0 provider has none):
    // [{ service, name, limits: [...] }].
    readonly property var plans: {
        const seen = {}
        const out = []
        for (const r of rows) {
            if (!r.limits || r.limits.length === 0 || seen[r.service])
                continue
            seen[r.service] = true
            out.push({ service: r.service, name: r.name, limits: r.limits })
        }
        return out
    }
    // This month's cost per currency: [{ currency, amount }].
    readonly property var spent: {
        const by = {}
        for (const r of rows) {
            const amount = r.spent !== undefined ? r.spent : r.cost
            const currency = r.spent !== undefined ? (r.currency || "") : "USD"
            if (amount === undefined || amount < 0 || currency === "")
                continue
            by[currency] = (by[currency] || 0) + amount
        }
        return Object.keys(by).sort().map(c => ({ currency: c, amount: by[c] }))
    }

    function brief(n) {
        if (n >= 1e9) return (n / 1e9).toFixed(1) + "G"
        if (n >= 1e6) return (n / 1e6).toFixed(1) + "M"
        if (n >= 1e3) return Math.round(n / 1e3) + "k"
        return String(Math.round(n))
    }
    function money(amount, currency) {
        const symbols = { USD: "$", EUR: "€", GBP: "£", JPY: "¥", PLN: "zł", CHF: "CHF", DKK: "kr" }
        const symbol = symbols[currency] || currency
        return Number(amount).toLocaleCurrencyString(Qt.locale(), symbol)
    }
    // A limit's window in words: "5 hours", "week".
    function windowName(l) {
        const m = l.windowMinutes || 0
        if (m === 10080) return qsTr("week")
        if (m === 1440) return qsTr("day")
        if (m > 0 && m % 1440 === 0) return qsTr("%n day(s)", "", m / 1440)
        if (m > 0 && m % 60 === 0) return qsTr("%n hour(s)", "", m / 60)
        if (m > 0) return qsTr("%n minute(s)", "", m)
        return l.name || qsTr("limit")
    }
    function used(l) {
        return l.limit > 0 ? Math.round(100 * l.used / l.limit) : 0
    }
    // When a limit starts again, in words: "today at 14:00", "tomorrow at
    // 09:00", "Friday" within the week, else "18 December"; "" when unknown.
    function resetWords(t) {
        if (!t || isNaN(t))
            return ""
        const at = new Date(t)
        const now = new Date()
        const days = Math.round((new Date(at.getFullYear(), at.getMonth(), at.getDate())
                                 - new Date(now.getFullYear(), now.getMonth(), now.getDate())) / 86400000)
        if (days <= 0)
            return qsTr("today at %1").arg(Qt.formatTime(at, "HH:mm"))
        if (days === 1)
            return qsTr("tomorrow at %1").arg(Qt.formatTime(at, "HH:mm"))
        if (days < 7)
            return Qt.locale().dayName(at.getDay(), Locale.LongFormat)
        return Qt.formatDate(at, "d MMMM")
    }
    // A limit bar's words for Narrator: "62% of the 5 hours limit used,
    // resets Friday" (a 1.0 limit has no window: "62% of the limit used").
    function limitWords(percent, window, resetsAt) {
        const when = resetWords(resetsAt)
        const what = window !== "" ? qsTr("%1% of the %2 limit used").arg(percent).arg(window)
                                   : qsTr("%1% of the limit used").arg(percent)
        return when !== "" ? qsTr("%1, resets %2").arg(what).arg(when) : what
    }
    // Where a row's numbers come from (aiusage/1.1 "source").
    function sourceWords(r) {
        return r.source === "api" ? qsTr("from the service's API")
             : r.source === "logs" ? qsTr("from local logs") : ""
    }

    readonly property string label: fullest >= 0 ? Math.round(fullest * 100) + "%" : brief(total)
    readonly property string tip: rows.length === 0 ? ""
        : qsTr("AI this month: %1 tokens").arg(brief(total))
          + spent.map(s => " · " + money(s.amount, s.currency)).join("") + "\n"
          + plans.map(p => p.name + ": " + p.limits.map(l => qsTr("%1% of the %2").arg(used(l)).arg(windowName(l))).join(", ")).join("\n")
          + (plans.length > 0 ? "\n" : "")
          + rows.slice(0, 5).map(r => r.name + " " + Shell.providerText(r, "model", "aiusage") + ": " + brief(tokens(r))).join("\n")

    visible: rows.length > 0
    implicitWidth: visible ? text.implicitWidth + 12 : 0
    implicitHeight: visible ? 24 : 0

    Text {
        id: text
        objectName: "aiusageLabel"
        anchors.centerIn: parent
        text: (root.compact ? "" : "AI ") + root.label
        color: root.fullest > 0.9 ? Theme.colors.error : root.fullest > 0.75 ? Theme.colors.warning : Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(12 * Theme.barTextScale)
    }

    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened && root.tip !== ""
        text: root.tip
    }
    function toggle(tile) {
        if (card.opened) {
            card.close()
        } else {
            root.service.refresh()
            card.openNear(root, tile)
        }
    }
    function keyboardActivate(tile) { toggle(tile || true) }
    TapHandler { onTapped: root.toggle(null) }

    Popover {
        id: card
        objectName: "aiusageCard"
        property bool keys: false
        onClosed: keys = false
        content: Component { ColumnLayout {
            spacing: 10
            Label {
                objectName: "month"
                text: qsTr("AI usage, %1").arg(root.ready && root.service.month
                      ? Qt.formatDate(new Date(root.service.month + "-01T00:00:00"), "MMMM yyyy") : "")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(14 * Theme.textScale)
                font.bold: true
            }
            Label {
                objectName: "spent"
                visible: root.spent.length > 0
                text: qsTr("Spent: %1").arg(root.spent.map(s => root.money(s.amount, s.currency)).join(", "))
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }

            // The plans' limits, once per service.
            Repeater {
                model: root.plans.length
                delegate: ColumnLayout {
                    id: plan
                    required property int index
                    readonly property var p: root.plans[index] || ({ limits: [] })
                    objectName: "plan:" + (p.service || "")
                    spacing: 3
                    Layout.minimumWidth: 260
                    Label {
                        text: qsTr("%1 plan").arg(plan.p.name || "")
                        textFormat: Text.PlainText
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                    }
                    Repeater {
                        model: plan.p.limits.length
                        delegate: ColumnLayout {
                            id: limit
                            required property int index
                            readonly property var l: plan.p.limits[index] || ({})
                            objectName: "limit:" + (plan.p.service || "") + ":" + index
                            spacing: 1
                            Layout.fillWidth: true
                            ProgressBar {
                                objectName: "limitBar"
                                from: 0
                                to: limit.l.limit > 0 ? limit.l.limit : 1
                                value: limit.l.used || 0
                                Layout.fillWidth: true
                                Accessible.role: Accessible.ProgressBar
                                Accessible.name: root.limitWords(root.used(limit.l), root.windowName(limit.l), limit.l.resetsAt)
                            }
                            Label {
                                objectName: "limitText"
                                text: qsTr("%1% of the %2").arg(root.used(limit.l)).arg(root.windowName(limit.l))
                                      + (root.resetWords(limit.l.resetsAt) !== ""
                                         ? " · " + qsTr("resets %1").arg(root.resetWords(limit.l.resetsAt)) : "")
                                Accessible.ignored: true // the bar above says it
                                color: root.used(limit.l) > 90 ? Theme.colors.error : Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                            }
                        }
                    }
                }
            }

            Repeater {
                model: root.rows.length
                delegate: ColumnLayout {
                    id: entry
                    required property int index
                    readonly property var r: root.rows[index] || ({})
                    readonly property real amount: r.spent !== undefined ? r.spent : (r.cost !== undefined ? r.cost : -1)
                    readonly property string currency: r.spent !== undefined ? (r.currency || "") : "USD"
                    objectName: "usage:" + (r.id || "")
                    spacing: 2
                    Layout.minimumWidth: 260
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: (entry.r.model ? Shell.providerText(entry.r, "model", "aiusage") : entry.r.name) || ""
                            textFormat: Text.PlainText
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            Layout.fillWidth: true
                        }
                        Label {
                            objectName: "total"
                            visible: entry.r.state !== "error" || root.tokens(entry.r) > 0
                            text: root.brief(entry.r.inputTokens !== undefined ? root.tokens(entry.r) : 0)
                                  + (entry.amount >= 0 && entry.currency !== "" ? " · " + root.money(entry.amount, entry.currency) : "")
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                        }
                    }
                    Label {
                        objectName: "detail"
                        text: entry.r.state === "needs-key" ? qsTr("%1: no API key yet").arg(entry.r.name)
                            : entry.r.state === "error" ? entry.r.name + ": " + Shell.providerText(entry.r, "detail", "aiusage")
                            : (entry.r.requests > 0
                               ? qsTr("%1 · in %2 · out %3 · cache %4 · %n answer(s)", "", entry.r.requests)
                               : qsTr("%1 · in %2 · out %3 · cache %4"))
                                  .arg(entry.r.name).arg(root.brief(entry.r.inputTokens || 0))
                                  .arg(root.brief(entry.r.outputTokens || 0))
                                  .arg(root.brief((entry.r.cacheReadTokens || 0) + (entry.r.cacheWriteTokens || 0)))
                              + (entry.r.state === "ok" && entry.r.detail ? " · " + Shell.providerText(entry.r, "detail", "aiusage") : "")
                              + (entry.r.state === "ok" && root.sourceWords(entry.r) !== "" ? " · " + root.sourceWords(entry.r) : "")
                        color: entry.r.state === "error" ? Theme.colors.error : Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                    // A 1.0 provider's single limit (1.1's are in the plans above).
                    ProgressBar {
                        visible: entry.r.limit > 0 && entry.r.limits === undefined
                        from: 0
                        to: entry.r.limit > 0 ? entry.r.limit : 1
                        value: entry.r.used || 0
                        Layout.fillWidth: true
                        Accessible.role: Accessible.ProgressBar
                        Accessible.name: root.limitWords(Math.round(100 * (entry.r.used || 0) / (entry.r.limit || 1)), "", entry.r.resetsAt)
                    }
                    Label {
                        visible: entry.r.limit > 0 && entry.r.limits === undefined
                        text: qsTr("%1% of the limit").arg(Math.round(100 * (entry.r.used || 0) / (entry.r.limit || 1)))
                              + (root.resetWords(entry.r.resetsAt) !== ""
                                 ? " · " + qsTr("resets %1").arg(root.resetWords(entry.r.resetsAt)) : "")
                        Accessible.ignored: true // the bar above says it
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                }
            }

            // The provider's API keys (OpenAI, Anthropic), behind a button.
            Button {
                objectName: "keysButton"
                flat: true
                text: card.keys ? qsTr("Hide the API keys") : qsTr("API keys…")
                onClicked: card.keys = !card.keys
            }
            SecretsForm {
                objectName: "keys"
                visible: card.keys
                plugin: root.provider
                Layout.fillWidth: true
                // A new key: ask the service now, not in fifteen minutes.
                onSaved: if (root.ready) root.service.refresh()
                onRemoved: if (root.ready) root.service.refresh()
            }

            Label {
                text: qsTr("Counted on this computer from the services' own logs, or asked of a service with the key you gave; never the prompts or the answers.")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(10 * Theme.textScale)
                wrapMode: Text.WordWrap
                Layout.maximumWidth: 280
            }
        } }
    }
}
