# December 2026 design proposals

Accepted by the user on 2026-12-19 ("no i pięknie wszystkie trzy"), after
the aesthetic review of the ZORIA shell session. They answer what the user
found when trying the Store build: the shell looked sparse, navigation was
unintuitive, settings were in six places, magnify on hover did nothing, and
there was no parity with other shells out of the box.

1. `1-settings-home.svg`: one Settings window. The sidebar has search that
   finds single settings. The Home page shows a miniature of the user's
   desktop, six category tiles with plain links ("Change the theme", "Pin
   an app") and one "Recently changed … Undo" row. The welcome window,
   presets, fonts, keys, plugins and per-bar settings become pages of it.
2. `2-look-and-bar-menu.svg`: the bar's right-click menu cut to six entries:
   - Settings of this bar…
   - Add a widget…
   - Theme ▸
   - Lock the bars ✓
   - Task manager
   - µShellNT Settings…

   The Look page uses theme swatches, one setting per row, with a sentence
   under each label. "More" is folded.
3. `3-default-desktop.svg`: the default when µShellNT replaces Windows'
   taskbar.
   - A 28 px top bar holds the Start glyph, the active app's name, the
     centre clock (with a notification badge), the tray and quick settings.
   - The calendar drops from the clock with events and notifications.
   - Quick settings has six toggles, two sliders and media. "On" tiles are
     tinted, not solid accent.
   - The floating dock has three parts, pins | running | stacks, with the
     recycle bin and Downloads as fanned stacks. Running apps get a dot,
     the focused one a pill.
   - Magnify reaches 1.7× above the dock, because the dock's window is
     taller than the reserved strip.
4. `4-control-center.svg`: a clearer Control Center (accepted 2026-12-21,
   after the ZORIA session's review).
   - It drops from its bar icon, as tall as what it shows: no scrolling
     with the default cards.
   - Tiles three to a row: an icon, one word, its state. On is a tint with
     an accent icon; the words stay neutral. Every tile has the same small,
     dim chevron to its page (Do not disturb, Mode, or Windows' own).
   - Cards have no titles. Brightness, media, battery and notifications
     show only when there is something to show.
   - A pending question is one quiet amber line with its one step and ×.
   - Footer: arrange the cards, Settings, then the power button apart
     (restart or quit), each named on hover.
5. `5-sound-icon.svg`: the bar's sound icon (C chosen 2026-12-22). A filled
   speaker with soft corners and three waves (quiet, middle, loud; two at
   first, but then middle and loud looked the same); a wave the volume does
   not reach is pale, so the icon keeps its width. Before, its edges were
   jagged and it shrank at a low volume.
6. `6-window-previews.svg`: the windows of an app under the pointer (A,
   cards, chosen 2026-12-22). A card per window in one popover: icon and
   name, × on the hovered one, the live picture under them. It takes the
   place of the name's tooltip after 0.4 s and moves to the next button at
   once. Windows draws the picture over everything else, with straight
   corners, so nothing lies on it. More than five windows: names alone.
8. `8-dock-hover.svg`: what a dock icon does under the pointer, and its name
   (proposed 2026-12-23, reviewed by the ZORIA session; A chosen and built
   the same day: `IconWave`, `BarTip`).
9. `9-empty-widgets.svg`: widgets with nothing to show, on the bar, in edit
   mode and in the list of widgets (proposed 2026-12-23; A chosen and built
   the same day: `showEmpty` in the layout, `glyph` and `waits` in manifests).
10. `10-small-touches.svg`: six small touches - the minute rolls over, a
   glint on the dock's edge, colours that change softly, the bin's lid, the
   volume that shows its end, the active app's name that opens its
   windows - and one switch (proposed 2026-12-23, redrawn the same day
   with the glint advised against; nothing built).
11. `11-search.svg`: the shell's own search instead of the one in Windows'
   Start, grown out of the command palette: A one list with actions beside
   the chosen result, B a list and a preview; the first sign that narrows,
   the lens on the bar, its settings (proposed 2026-12-23 on the user's
   word; A chosen and built the same day: `ushellnt.panel.palette`,
   `ushellnt.win.files`).
12. `12-widget-menu.svg`: a right click on a widget without a menu of its
    own - one or two things it offers itself, then what every widget has
    (proposed 2026-12-24; B chosen). `12b-widget-menu-after-review.svg`: B
    after the ZORIA session's review, chosen and built the same day: no name
    on top, "Widget settings…", "Remove from the bar" set apart, the same
    end in the clock's and the workspaces' menus, and a card to undo a
    removal (the shell's own notice, in the corner of the screen).

Rules from the review: settings live in one place only. Every setting gets
one sentence of explanation. The Settings window uses the system font and
a solid surface; glass is only for what floats over the wallpaper. Accent
appears on the selected item and one primary button per page. Motion stays
under 200 ms. No trademark names.

Comparison with the other Windows shell we measured against (v2.8.13,
December 2026):
- It has one settings window (Win+K), a fixed default top bar and dock,
  and it copies the user's Windows taskbar pins on first run.
- It has no hover magnification at all.
- Its most-upvoted complaint was the missing system tray.

Spacing (2026-12-21, from the ZORIA session's review; one rhythm for every
popover and the Control Center):
- A popover keeps 6 px off its bar and 8 px off the screen's edges. Its
  padding is 16 on all sides, so text sits 16 px from the edge. Plugins
  leave `padding` alone.
- Scroll indicators show only when the card overflows. They are 4 px wide
  and drawn over the card.
- Links out of a popover (`PopoverLink`) are 32 px rows of accent text,
  without underline.
- Sliders sit in one column after a 32 px icon column, followed by the
  level in a 44 px column. The icon mutes. In the mixer an app's name sits
  over its slider, so its row has the same three columns as the device's.
- Control Center tiles are 72 px tall with 10 px padding all round. Cards
  have 12/8 padding and sit 8 px apart. The divider sits 8 px under the
  last card, then come 32 px footer buttons.
- Radii follow the theme's radiusSmall. Cards and tiles inside a panel use
  4 less, so inner corners are never rounder than outer ones.
- Calendar days are 32 px squares.

Still open from the review:
- A slide-in motion instead of the scale.
- A state rather than "Settings" on the Airplane mode and Night light
  tiles, which Windows does not let us read.
