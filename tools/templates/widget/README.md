# @NAME@

A µShellNT widget (`@ID@`): a QML file the shell loads as it is, nothing to
compile.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, version, what it needs, its settings |
| `Widget.qml` | the widget on the bar |

## Try it

```
ushellnt check .                 # the manifest, checked
ushellnt-sandbox .               # one widget in a window, reloaded on save (from a source build)
```

µShellNT finds the plugins in your plugin folder (the one `ushellnt new`
printed) at its next start: quit it (`ushellnt msg quit`) and start it again,
then add the widget in edit mode (`ushellnt msg edit`, "+" on a bar).

## What the template shows

- **The card** is a `Popover` with `content: Component { … }`: it is built
  the first time it opens (or a few seconds after the widget shows), stays
  on the widget's monitor and scrolls when it is taller than the room
  beside the widget. Ids inside the component are the card's own, so a
  control inside sets `pop.keyboardItem` itself. The older form,
  `contentItem: …`, builds the card with the widget and is cut off at the
  monitor's edge instead of scrolling.
- **Text size:** text on the bar follows `Theme.barTextScale`, text in the
  card `Theme.textScale`: `font.pixelSize: Math.round(13 * Theme.textScale)`,
  never a bare number, so the widget follows the user's Windows text size.
- **Screen readers:** the widget says what it is (`Accessible.role`,
  `Accessible.name`), and every control in the card has an
  `Accessible.name`, also where its text says it already.
- **The keyboard:** with Win+T and Tab on the widget's tile, Enter or Space
  calls `keyboardActivate(tile)`; the template opens the card with
  `pop.openNear(root, tile)`, so the keyboard goes to the card's
  `keyboardItem` and back to the tile when the card closes. A
  `keyboardMenu(tile)` of your own does the same for Shift+F10.

## Permissions

`permissions` in `plugin.json` lists everything the widget may do beyond
drawing itself. Users see each one in plain words in the plugin index before
they trust it, so ask only for what you use:

| Key | Allows | Example |
|---|---|---|
| `network` | HTTPS to these hosts only (`*.example.com` for subdomains) | `["api.example.com"]` |
| `secrets` | keeping its own API keys and tokens (a `secret` setting) | `true` |
| `launch` | opening apps, files and URLs | `true` |
| `processes` | running programs and reading their output (`Command`) | `true` |
| `windows` | closing, moving, hiding and minimising other apps' windows (the `windows` service; reading the list and bringing one to the front need nothing, `terminate()` needs `processes` too) | `true` |
| `files` | reading these folders outside its own | `["documents"]` |
| `system` | Windows privacy switches it needs on (the user turns them on) | `["location"]` |

Empty lists and `false` ask for nothing; you may also delete those keys.

The shell holds the plugin to them: without `launch`, `Qt.openUrlExternally()`
opens nothing; without `processes`, `Command` and
`Shell.startJob()` start nothing (they return 0, and `Command`'s `refused`
signal says why); without `windows`, the `windows` service's calls that act on
another app's window do nothing; `Secrets` sees only the plugin's own. `Shell.may("launch")`
tells the plugin beforehand, so it can say so instead of failing. What was
refused shows in the plugin index, for the user to see.

## Next

- The API a widget may use, and which parts are stable: `docs/plugin-api.md`
  in µShellNT's source.
- How to write a widget that fits every theme and bar:
  `docs/writing-widgets.md` there.
- Set `license` in `plugin.json` to the licence you chose (an SPDX id).
  This template is CC0-1.0: what you make from it is yours.
