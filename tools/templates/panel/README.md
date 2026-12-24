# @NAME@

A µShellNT panel (`@ID@`): a window the shell opens on demand. A QML file
the shell loads as it is, nothing to compile.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, version, the window's size, what it needs |
| `Panel.qml` | the window's content |

## Try it

```
ushellnt check .                 # the manifest, checked
ushellnt msg panel @ID@          # open it (once uShellNT has loaded it)
```

µShellNT finds the plugins in your plugin folder (the one `ushellnt new`
printed) at its next start: quit it (`ushellnt msg quit`) and start it
again. The panel is then in the command palette by its name, and any widget
can open it with `Shell.openPanel("@ID@")`.

The `panel` object in `plugin.json` sets the window: `width`, `height`,
`minWidth`, `minHeight`; `frameless` (no title bar, on top, like the
command palette), `closeOnDeactivate` (closes when another window gets the
focus) and `keep` (closing only hides it, for a panel opened many times a
day).

## What the template shows

- **Room:** the size in `plugin.json` is for text at 100 %. The window
  grows with the user's text size but never past what the bars leave free
  on its monitor, so the content sits in a `ScrollView`. Next to it,
  `FocusInView { flickable: area.contentItem }` keeps the keyboard's control
  in view and pages with PageUp/PageDown (`Keys.onPressed: (event) =>
  inView.pageKey(event)` on the ScrollView). A `ListView` or `Flickable`
  of your own takes the shell's slim indicator:
  `ScrollIndicator.vertical: ScrollHint {}`.
- **Text size:** `font.pixelSize: Math.round(13 * Theme.textScale)`, never
  a bare number.
- **Screen readers:** every control has an `Accessible.name`.
- **The keyboard:** the first control has `focus: true` and gets the
  keyboard when the panel opens, Tab goes from control to control, and Esc
  closes the panel (`Shortcut { sequence: "Escape" }`).

## Permissions

`permissions` in `plugin.json` lists everything the panel may do beyond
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

- The API a panel may use, and which parts are stable: `docs/plugin-api.md`
  in µShellNT's source.
- Set `license` in `plugin.json` to the licence you chose (an SPDX id).
  This template is CC0-1.0: what you make from it is yours.
