# Plugin templates

What `ushellnt new <kind> <id>` makes a new plugin from. The files here are
**CC0-1.0** (public domain, https://creativecommons.org/publicdomain/zero/1.0/),
so a plugin made from them starts with no licence obligations; its author
picks its licence (`--license`, MPL-2.0 when not given).

| Kind | Folder | What it makes |
|---|---|---|
| `widget` | [widget/](widget/) | a widget for the bars: `Widget.qml` with a setting, shared state and a popover |
| `panel` | [panel/](panel/) | a window opened on demand (palette, `Shell.openPanel`, `ushellnt msg panel`) |
| `card` | [card/](card/) | a widget with a Control Center card, the two sharing one switch |
| `theme` | [theme/](theme/) | `tokens.json` with every token at the shell's defaults |
| `provider` | [provider/](provider/) | a native provider of `power/1.0`, built against the SDK (`find_package(UShellNT COMPONENTS SDK)`, `ushellnt_add_provider`) or in the source tree |

Each has a `plugin.json` with a `permissions` object that asks for nothing
(every key present, so the author sees what there is) and a `README.md`.

The QML templates show the forms the official plugins use, so a plugin
made from them fits every screen and text size from the start:

- popovers with `content: Component { … }`: built on first opening and
  scrolling when the card is taller than the room. The older
  `contentItem: …` is cut off at the monitor's edge;
- panels whose content scrolls in a `ScrollView` with `FocusInView`
  (`ScrollHint` for a list of one's own);
- font sizes as `Math.round(n * Theme.textScale)` (`Theme.barTextScale` on
  the bar);
- an `Accessible.name` on every control;
- the keyboard: `keyboardActivate(tile)` on a widget, a popover's
  `keyboardItem`, a panel's first control with `focus: true` and Esc to
  close.

Keep them that way when changing them: they are the first plugin code
most authors read.

The program embeds these folders (`core/host/CMakeLists.txt`, resource
`/templates`) and fills in, in every file:

| Placeholder | Becomes |
|---|---|
| `@ID@` | the plugin id, e.g. `my.clock` |
| `@NAME@` | `--name`, else the id's last part in words ("Clock") |
| `@TYPE@` | the id's last part as a C++ class name (`Clock`) |
| `@LIB@` | the id as a library name (`my_clock`) |
| `@LICENSE@` | `--license`, else `MPL-2.0` |
| `@API@` | the core API range the shell offers, e.g. `^0.1` |

`tools/check-manifests.py` fills them in with sample values and checks
every template's `plugin.json` against the schema, so a template cannot fall
behind it.
