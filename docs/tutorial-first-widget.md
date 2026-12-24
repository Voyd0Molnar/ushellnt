# Your first widget in 15 minutes

By the end you have a focus timer on your bar - a ring that empties, the
minutes left, a click to start and stop - with a setting for how long a
round lasts and a card in the Control Center. It is the widget in
[examples/example.pomodoro](../examples/example.pomodoro/README.md), built
step by step. You need µShellNT running and a text editor; no compiler, no
Qt installation, no source tree. QML is enough: it is a declarative
language a bit like CSS with JavaScript inside.

The full reference is [plugin-api.md](plugin-api.md); this page uses only
what it marks **stable**, so the widget keeps working across versions.

## 1. Make the plugin (1 minute)

Pick an id: your name or domain, a dot, the widget's name - lowercase,
never `ushellnt.*` (those are the shell's own).

```
ushellnt new card me.pomodoro --name "Pomodoro" --into .
cd me.pomodoro
```

`card` is the template of a widget with a Control Center card. You get:

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, name, licence, what it is, what it asks to do |
| `Widget.qml` | what sits on the bar |
| `Card.qml` | its card in the Control Center |
| `README.md` | for the people who get it from you |

## 2. See it on the bar (1 minute)

```
ushellnt dev .
```

The shell loads the folder as it is - nothing is installed - and loads it
again half a second after every save. Right-click the bar, *Edit*, and add
*Pomodoro* from the widget gallery. A dot appears; a click lights it.

(The Store edition asks for Windows' Developer Mode first: Settings >
System > For developers. Without it, `ushellnt install .` after each change
works too.)

Leave `ushellnt dev` running in the background while you work: from here
on, save a file and look at the bar.

## 3. A setting (2 minutes)

In `plugin.json`, add `settings` - the shell makes the settings page from
it, with the right control for each type:

```json
"settings": {
  "workMinutes": {
    "type": "integer",
    "title": "Work (minutes)",
    "default": 25,
    "minimum": 5,
    "maximum": 90
  },
  "breakMinutes": { "type": "integer", "title": "Break (minutes)", "default": 5, "minimum": 1, "maximum": 30 }
}
```

The widget receives them in its `settings` property, defaults filled in.
Each widget on the bar has its own: in edit mode, its tile's menu,
*Settings…*.

## 4. State that lasts (3 minutes)

A timer must survive the shell restarting, and the widget on every
monitor - and the card - must show the same round. `Shell.state` keeps
small values between runs, shared by all of them. Keep the end time, not
the seconds left, so nothing has to tick while nobody looks.

Replace the `on` property in `Widget.qml` with:

```qml
readonly property int workMinutes: settings.workMinutes || 25
readonly property int breakMinutes: settings.breakMinutes || 5

readonly property string phase: Shell.stateRevision >= 0 ? String(Shell.state("me.pomodoro", "phase", "")) : ""
readonly property real endsAt: Shell.stateRevision >= 0 ? Number(Shell.state("me.pomodoro", "endsAt", "0")) : 0
readonly property bool running: phase !== ""

property real now: Date.now()
readonly property int secondsLeft: running ? Math.max(0, Math.round((endsAt - now) / 1000)) : workMinutes * 60
```

`Shell.stateRevision >= 0 ? ... : ...` looks odd but matters: it tells
QML to read the value again whenever anyone writes the state. Values come
back as strings, hence `String()` and `Number()`.

Starting and stopping write the state:

```qml
function start() {
    Shell.setState("me.pomodoro", "phase", "work")
    Shell.setState("me.pomodoro", "endsAt", Date.now() + workMinutes * 60000)
}
function stop() { Shell.setState("me.pomodoro", "phase", "") }
function toggle() { running ? stop() : start() }
```

The template's `TapHandler` and `keyboardActivate` already call
`toggle()`.

## 5. A clock that sleeps (2 minutes)

```qml
Timer {
    interval: 1000
    repeat: true
    running: root.running && !Shell.unseen
    triggeredOnStart: true
    onTriggered: {
        root.now = Date.now()
        if (root.endsAt > 0 && root.now >= root.endsAt)
            root.next()
    }
}
```

`Shell.unseen` is true while the screens are off or the session is
locked: a widget that stops its timers then costs the battery nothing. The
end time in the state means nothing is lost. `next()` switches between
work and break - see the example's `Widget.qml` for it, with a sound from
Windows' sound scheme (`Shell.playSound("bell")`).

## 6. Draw it with the theme (3 minutes)

Replace the template's `Rectangle` with a label - and keep every colour,
font and size a token, so every theme, light or dark, high contrast and
the user's text size reach your widget:

```qml
Text {
    anchors.centerIn: parent
    text: Math.ceil(root.secondsLeft / 60)
    color: Theme.colors.text
    font.family: Theme.fonts.ui
    font.pixelSize: Math.round(12 * Theme.barTextScale)
}
```

Never write `"#ff0000"`: high contrast cannot change it, and
`tools/check-plugin.py` warns about it. Use `Theme.colors.accent`,
`.success`, `.warning`, `.error`. The example adds a ring drawn on a
`Canvas` in `Theme.colors.accent`, green (`success`) during a break.

Set `implicitWidth` and `implicitHeight` from what you draw; the bar lays
widgets out by them. `compact` is true in the slim menu bar: show less
there.

## 7. Words people read (1 minute)

Every text a person sees goes through `qsTr()`, so translators can reach
it - including what a screen reader says:

```qml
Accessible.role: Accessible.Button
Accessible.name: running ? qsTr("Pomodoro: %n minute(s) left", "", Math.ceil(secondsLeft / 60))
                         : qsTr("Pomodoro: stopped")
```

## 8. The card (1 minute)

`Card.qml` reads the same state with the same lines as step 4 and shows the
round and a *Start* / *Stop* button. The Control Center gives the card its
width; the card sets only `implicitHeight`. Open the Control Center
(Ctrl+Alt+Shift+Q) to see it. The example's `Card.qml` is the whole thing.

## 9. Check it (1 minute)

```
ushellnt check .
```

reads it as the shell does. For everything the code itself can tell -
permissions you use but did not ask for, a word Qt 6.8 reserves as a name,
text outside `qsTr()`, hex colours - run the SDK's checker (Python 3 only):

```
python3 <SDK>/tools/check-plugin.py --strict .
```

Asking for nothing, this widget needs no permission. A widget that opens a
link needs `"launch": true`, one that fetches from the web names each host
in `"network"` - the checker says which.

## 10. Share it

Stop trying it (`ushellnt dev off`) and zip the folder. Others add it with
`ushellnt install pomodoro.zip`, or *Add from an archive…* in the plugin
index; they see what it asks to do before they say yes. Bump `version` in
`plugin.json` with each release.

## Where next

- [writing-widgets.md](writing-widgets.md): popovers, vertical bars, the
  menu bar, keyboard use.
- [plugin-api.md](plugin-api.md): every service (`Services.get("power", 1)`
  and the rest), permissions, and the **stability promise**: what stays the
  same from 1.0 on.
- A native provider (C++) for data QML cannot reach: `ushellnt new provider`,
  built against the SDK ([plugin-api.md](plugin-api.md#building-outside-the-source-tree)).
