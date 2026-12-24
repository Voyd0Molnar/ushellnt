# @NAME@

A µShellNT widget with a Control Center card (`@ID@`): a switch on the bar
and the same switch among the Control Center's cards. QML files the shell
loads as they are, nothing to compile.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, version, the card, what it needs |
| `Widget.qml` | the widget on the bar |
| `Card.qml` | the card in the Control Center |

Any plugin may offer cards: `cards` in `plugin.json` lists them, each with
an `id`, its `qml` file, a `name` and an `order` (lower first, 100 when
missing). The user can hide and move them; the Control Center keeps that.
Here the plugin is also a widget, as the official volume, brightness and
battery plugins are; a card does not need the widget to be on a bar.

The card sets its height from its content (`implicitHeight`) and the
Control Center scrolls when its cards do not fit, so never give a card a
fixed height. Its text follows the user's text size
(`Math.round(13 * Theme.textScale)`), and its switch has an
`Accessible.name`, since the label beside it is not the switch's own text.
On the bar, the widget is a switch for screen readers too
(`Accessible.role: Accessible.CheckBox`, `Accessible.checked`), and Enter
or Space with the keyboard on its tile (Win+T, Tab) switches it through
`keyboardActivate(tile)`.

## Try it

```
ushellnt check .                 # the manifest, checked
ushellnt-sandbox .               # the widget in a window, reloaded on save (from a source build)
ushellnt msg control open        # the Control Center (once uShellNT has loaded it)
```

µShellNT finds the plugins in your plugin folder (the one `ushellnt new`
printed) at its next start: quit it (`ushellnt msg quit`) and start it
again.

## Permissions

`permissions` in `plugin.json` lists everything the plugin may do beyond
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

- The API a card may use, and which parts are stable: `docs/plugin-api.md`
  in µShellNT's source.
- Set `license` in `plugin.json` to the licence you chose (an SPDX id).
  This template is CC0-1.0: what you make from it is yours.
