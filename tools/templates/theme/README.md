# @NAME@

A µShellNT theme (`@ID@`): one file of design tokens, no code. Every widget,
bar and panel draws with these tokens, so the theme reaches all of them.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, version, where the tokens are |
| `tokens.json` | the tokens; it starts as a copy of the shell's own defaults |

## Try it

```
ushellnt check .                 # the manifest and tokens.json, checked
ushellnt msg theme @ID@          # use it (once uShellNT has loaded it)
ushellnt msg theme ushellnt.theme.liquid   # back to the default
```

µShellNT finds the plugins in your plugin folder (the one `ushellnt new`
printed) at its next start: quit it (`ushellnt msg quit`) and start it
again.

## The tokens

A token you leave out keeps the shell's default, so a theme may be a few
lines. The groups:

| Group | Tokens |
|---|---|
| `colors.light`, `colors.dark` | `surface` (the glass, `#aarrggbb`), `surfaceBorder`, `highlight`, `text`, `textSecondary`, `accent`, `shadow`, `error`, `success`, `warning`, `background` and `card` (panels and popovers); `onAccent` is worked out when missing |
| `tinting` | how strongly each colour named here takes the hue of the wallpaper or the accent, 0..1; leave the group out and the glass keeps its own colour |
| `metrics` | `radius`, `radiusSmall`, `spacing`, `padding`, `borderWidth`, `iconSize` (px) |
| `glass` | `blur`, `refraction`, `gloss`, `highlight`, `glow`, `reflection` (0..1, blur in px) |
| `shapes` | `startButton`: `tiles` or `orb` |
| `motion` | `fast`, `normal`, `slow` (ms; 0 everywhere when the user turned animations off) |
| `fonts` | `ui`, `display`, `mono` (family names; the user's choice wins) |

What the shell keeps whatever the theme says: text on the glass stays
readable (4.5:1, 3:1 for secondary text) over any wallpaper - the glass goes
more opaque when it must; Windows' high contrast colours replace the
theme's; the user's colour scheme, accent and fonts are laid over it.

## Next

- Set `license` in `plugin.json` to the licence you chose (an SPDX id).
  This template is CC0-1.0: what you make from it is yours.
- Never name a theme after another company's product or trademark.
