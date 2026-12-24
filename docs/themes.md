# Themes, blur and motion

The official themes are in `themes/`: Liquid, Gloss, Deckle, Jig, Tallow and
Nacre. A theme is a `tokens.json` of colours (light and dark), metrics, glass
parameters, motion durations and fonts; anything it leaves out comes from the
built-in defaults (`core/theme/theme.cpp`). `core/theme/theme.h` describes
every token.

## Blur behind menus and cards

On Windows 11 version 22H2 (build 22621) and later, Windows blurs the windows
behind the shell's popovers: the calendar, the volume card, the tray's
overflow, the overview. It uses Windows' own material through public DWM
attributes (`DWMWA_SYSTEMBACKDROP_TYPE` and the round-corner preference). The
card is then drawn lighter over it, `colors.cardBlurred`: the theme's
`glass.backdropFill` (0.7 unless the theme says otherwise) of the card's
opacity. It is never so light that the text drops below 4.5:1 over black or
white, so the card does not rely on the blur to stay readable.

The bars keep the glass the shell draws itself. Windows draws its material
solid in a window that is not active, and a bar never is.

It is off, and the card is as before, when:

- the layout says `"backdrop": "drawn"`: the switch "Blur what is behind
  menus and cards" on the bars' Glass page, or `Shell.setTweak(null,
  "look/blurBehind", false)`; an administrator can fix the key;
- Windows is older than 22H2;
- Windows' transparency effects are off, high contrast is on, or the energy
  saver is on;
- the shell keeps to the plain look (below).

## The plain look

On hardware nobody tested ([known-limits.md](known-limits.md)) the shell
keeps, in doubt, to what draws well anywhere: the glass solid, no blur
behind popovers, every motion token 0. `Theme.plainLook` says why, and the
Glass page says it in words (`core/host/plainlook.h`):

- `"safeMode"`: started in safe mode;
- `"software"`: the scene graph draws in software (after a graphics
  failure, `USHELLNT_GRAPHICS=software`), or the graphics device is the CPU
  (Windows' "Microsoft Basic Render Driver", a virtual machine without a
  graphics card; llvmpipe on Linux);
- `"slowFrames"`: the bars' frames take more than 14 ms to draw (the median
  of the last 120, the first 30 of each bar not counted) - until the next
  start.

The layout's `"effects": "always"` keeps the effects on a CPU device and with
slow frames; nothing keeps them in safe mode or in the software scene graph,
which has no shaders to draw them with. `Theme.reduceTransparency` and
`Theme.reduceMotion` are true in the plain look, so a plugin that follows
them follows it too. `USHELLNT_PLAIN_LOOK` (`off`, `auto`, or a reason)
overrides it for development and tests; a test run (hermetic, or on the
offscreen platform) never keeps to the plain look unless it is set.

## Motion

Every duration in the shell comes from `Theme.motion`:

| token | default | used for |
|---|---|---|
| `fast` | 120 ms | a popover growing in, hover and press feedback, a toast fading in |
| `normal` | 220 ms | a bar sliding back in (auto-hide), a toast sliding in, the overview's tiles, the launch hop |
| `slow` | 360 ms | the hop's landing |
| `exit` | 80 ms | a popover going: quicker than it came |

All of them are 0 when Windows' "Animation effects" are off, in the Game mode,
in the plain look (above), and when a test asks for no motion (`USHELLNT_SYSTEM_PREFS=no-animations`).
Bounces and pulses stop then too. Their meaning still shows without motion:
the attention dot, the active line.

The animations:

- **Popovers** grow out of the bar's edge (from 96 %) and fade in, then fade
  out and shrink a little as they go.
- **Dock icons** magnify under the pointer (the dock's `magnifyAmount`,
  130 % by default, kept to what the shelf holds). Neighbours grow less,
  falling off over two and a half icons. The buttons keep their places, so
  the dock never changes length.
- **An app started from its button** hops away from the bar's edge until a
  new window of it appears, three seconds at most. A window asking for
  attention bounces five times, then keeps its dot.
- **Toasts** slide in from the screen's edge as they fade in.
- **The workspace overview's tiles** fade and grow in, one after another.
- **Auto-hidden bars** slide in and out. **Scratchpads** slide in from their
  edge.

## Nacre

Mother-of-pearl at dusk. Deep violet glass, pearly in the light scheme, with
a soft gloss and a lit lower edge, a strong glow on the accent, and slightly
livelier motion. Its preset ("Nacre") also gives the glass the wallpaper's
hue. Its text holds 4.5:1 on the glass over anything, like every theme
(`tst_glass`, `tst_eyecandy`).
