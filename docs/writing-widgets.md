# Writing a widget

A widget is a folder with a `plugin.json` and a QML file. It needs no
compiler: the shell loads the QML as it is.

```
ushellnt new widget myname.cpu      # a widget to start from, in your plugin folder
ushellnt check myname.cpu           # its manifest, checked
```

`ushellnt new` also makes panels, Control Center cards, themes and
providers; [plugin-api.md](plugin-api.md) lists what a plugin may use and
how stable each part is.

```
my.widget/
  plugin.json
  MyWidget.qml
```

```json
{
  "manifest": 1,
  "id": "my.widget",
  "name": "My widget",
  "version": "0.1.0",
  "api": "^0.1",
  "license": "MPL-2.0",
  "kind": "widget",
  "entry": { "qml": "MyWidget.qml" },
  "requires": { "sysstats": "^1" },
  "settings": {
    "label": { "type": "string", "title": "Label", "default": "CPU" }
  }
}
```

```qml
import QtQuick
import UShellNT
import UShellNT.Theme

Item {
    id: root
    property var settings: ({})      // the instance's settings, defaults filled in
    property bool vertical: false    // true on a left or right edge
    property bool compact: false     // true in a slim bar (the menu bar)

    readonly property var stats: Services.get("sysstats", 1, ["cpu"])

    implicitWidth: label.implicitWidth + 8
    implicitHeight: label.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: label.text

    Text {
        id: label
        anchors.centerIn: parent
        text: root.settings.label + " " + (root.stats && root.stats.available
                                           ? Math.round(root.stats.cpuLoad * 100) + "%" : "-")
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round((root.compact ? 13 : 14) * Theme.barTextScale)
    }
}
```

Rules of thumb:

- Colours, sizes, fonts and durations come from `Theme` (`Theme.colors.text`,
  `Theme.metrics.spacing`, `Theme.motion.normal`), so every theme, colour
  scheme, high contrast mode and "no animations" setting reaches the widget
  without work. Never draw your own background: the surface's glass is it.
- Services come from `Services.get(name, major, groups)`; check `available`
  before reading. The interfaces are in [sdk/interfaces](../sdk/interfaces/).
- Size yourself with `implicitWidth` / `implicitHeight`. A widget with nothing
  to show (the battery on a desktop) sets `visible: false` and both to 0: it
  takes no room. When the user added it themselves, the bar keeps its place
  all the same: a dimmed sign whose tip says what it waits for. Give both in
  plugin.json, in `widget`: `glyph` (SVG path data in an 18 x 18 box, drawn
  as lines) and `waits` ("No connections on this computer"). The list of
  widgets shows them too.
- The name under the pointer is a `BarTip { visible: hover.hovered; text:
  root.tip }`, not a `ToolTip`: every tip on a bar looks alike, stands clear
  of the bar and keeps to its own window. Its text is always plain.
- Text follows the user's text size: `font.pixelSize: Math.round(14 *
  Theme.barTextScale)` on the bar, `Math.round(13 * Theme.textScale)` in a
  popover or panel - never a bare number.
- Popups: `Popover { id: pop; content: Component { ColumnLayout { ... } } }`
  and `pop.openNear(root)`. It is a window of its own, so the bar never
  cuts it off, and it opens away from the bar's edge (above a dock, below
  the menu bar) on the screen. `content` builds the card on its first
  opening, and a card taller than the room beside the widget scrolls; the
  older `contentItem: ...` is cut at the monitor's edge. Ids inside
  `content` are the card's own: a control inside sets
  `pop.keyboardItem` itself (`Component.onCompleted`).
- Screen readers: the widget says what it is (`Accessible.role`,
  `Accessible.name`), and every control in its popover has an
  `Accessible.name`.
- The keyboard: with Tab on your widget's tile (Win+T, then Tab), Enter or
  Space calls your `function keyboardActivate(tile)` and Shift+F10 or the
  menu key your `function keyboardMenu(tile)`, when you have them. Open a
  popover with `pop.openNear(root, tile)`: it takes the keyboard (its
  `keyboardItem`, else its first control) and gives it back to the tile
  when it closes. From an entry of a menu open it with
  `pop.openFromMenu(root)`: opened at once it goes with the menu.
  A menu: `menu.popup(root, 0, root.height)` (beside a
  vertical bar: `root.width, 0`), and `tile.forceActiveFocus()` when it closes.
  `ushellnt new widget` makes a widget that does all of this
  ([tools/templates](../tools/templates/)).
- The right click: the bar gives your widget a menu with *Widget
  settings…*, *Edit bars* and *Remove from the bar*. Put one or two things
  of your own above those with a function that returns them:

  ```qml
  function menuActions(p) { // p: where the click was, null from the keyboard
      return [{ text: qsTr("Refresh"), enabled: ready, run: () => root.refresh() }]
  }
  ```

  A widget with a whole menu of its own (`keyboardMenu`, or
  `handlesTouchHold: true` below) gets no menu from the bar. For the
  same three at its end, declare `property var addBarEntries: null` - the
  bar sets it to a function - and in the menu
  `Component.onCompleted: if (root.addBarEntries) root.addBarEntries(menu)`.
  A `HoverHandler` or `TapHandler` put straight into a `Button` makes it
  take every mouse button, so the right click never reaches the bar: put it
  in the button's `contentItem`.
- Touch: a tap reaches your `TapHandler` as a click does. A finger held
  on your widget is its right click: the slot calls your
  `keyboardMenu(null)` when you have one, else shows your
  `property string tip` (a finger has no hover), and held again the menu
  above. A widget whose parts each have a menu or a tooltip (a row of
  buttons) declares `readonly property bool handlesTouchHold: true` and
  puts a `TouchHold { onHeld: p => menu.popup(part, p.x, p.y) }` on each
  part. A `TapHandler` for the right or middle button alone hears a
  finger's tap as well (Qt: a finger has no buttons): give it
  `acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen`.
  Keep what a finger aims at 24 px or more ([touch.md](touch.md)).
- An app's icon: the `iconUrl` the apps and windows services give, the
  app's own icon.
- `property bool compact: false` is set to true in a slim bar (the menu
  bar, about 30 px): one line of text, icons around 18 px.
- The bar's own settings, followed live when declared:
  `property int barIconSize: 0` (the icon size the user set for this bar,
  0: use your own), `property string edge` ("bottom", "top", "left",
  "right") and `property real magnify: 1` (how much icons grow under the
  pointer on the dock; 1: not at all - grow the picture only, never the
  widget's size). Icons that grow make room for each other with `IconWave`:
  declare `property real wavePoint: 0` and `property real waveAmount: 0`
  (where the pointer is along the widget, how much of the wave there is
  now), and tell what stands beside the widget how far to move with
  `waveBefore` and `waveAfter`, as `lay()` gives them.
- Your `settings` in plugin.json become a settings page: a right
  click on the widget, "Widget settings…". Each change is saved at
  once and is one undo step; the widget gets its new `settings`.
- State the user changes on the widget itself (not in Settings) and that
  should survive a restart goes to `Shell.setState(file, key, value)` and is
  read with `Shell.state(file, key, fallback)`. It is shared by every
  instance - a widget on each monitor sees the others' changes at once - so
  bind it through `Shell.stateRevision`:
  `readonly property string pins: Shell.stateRevision >= 0 ? String(Shell.state("my.widget", "pins", "")) : ""`.
  Values come back as strings. (Two QtCore `Settings` on one file overwrite
  each other's values; that is why this exists.)
- The shell ships with Qt 6.8, whose QML parser still reserves `short`,
  `int`, `long`, `double`, `float`, `boolean`, `byte`, `char` and `goto`
  in a .qml: as a function, property, id, variable or parameter name the
  whole file is refused (newer Qt takes it). As a type (`property int n`)
  and after a dot (`row.short`) they are fine.

## The sandbox

`ushellnt-sandbox` shows one widget in a window, on the dock, over a backdrop
that runs from black to white - the two wallpapers your text has to stay
readable over. Saving a `.qml` or `.js` file reloads the widget; saving
`plugin.json` (or a settings file) restarts the shell underneath.

```
ushellnt-sandbox path/to/my.widget
ushellnt-sandbox path/to/my.widget --settings '{"label": "Load"}' --edge left
ushellnt-sandbox path/to/my.widget --colors catppuccin-mocha --tint 0
ushellnt-sandbox path/to/my.widget --plugins tests/plugins   # mock windows, apps, audio, power
ushellnt-sandbox path/to/my.widget --grab shot.png           # render once and quit
```

It runs the real providers, on Linux too (CPU, memory, disks, audio through
pactl, battery from /sys). Windows-only services (windows/1, apps/1) come
from the mock provider in `tests/plugins`. To see how the widget behaves
with the system's wishes, set `USHELLNT_SYSTEM_PREFS` to any of
`no-transparency`, `high-contrast`, `no-animations`.
