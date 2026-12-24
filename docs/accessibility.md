# Accessibility

µShellNT is meant to be used with Narrator and the keyboard alone. This page
says what was checked in the code, how the keyboard reaches each surface,
what is known not to work yet, and the check to run by hand in the Windows
VM before the Store listing ticks "accessible" (packaging/store/README.md).

## What the code is held to

- **A role and a name.** Every control Tab reaches has an `Accessible.role`
  and a translated `Accessible.name` that says what it is ("Mute the
  microphone for every app", not "Button"). Controls from QtQuick.Controls
  take their name from their text. A glyph-only control (✕, », ▶) names
  itself. A toggle reports `checkable` and `checked`. Pictures that carry a
  state (the battery, the microphone's slash) are named by their control.
  Pictures that carry nothing are left out of the tree.
- **The keyboard.** Every control is reached with Tab or the arrows, in
  reading order. Every focused control shows a ring in the theme's focus
  colour and width (`Theme.colors.focus`, `Theme.metrics.focusWidth`). A
  hand-made control uses `FocusRing {}` from UShellNT.Theme. Enter and Space
  press. Esc closes the card, menu or panel and puts the keyboard back
  where it was. No control keeps Tab from leaving it.
- **Said, not only drawn.** A change that happens away from the focus is
  announced politely with `Accessible.announce`. Qt 6.8 has it; each call is
  guarded, so an older Qt skips it.
  - The volume and brightness card (OSD) says "Volume 40%" once the keys
    rest.
  - The battery says when it starts or stops charging, and when it falls to
    low.
  - The search says how many results there are once typing pauses.
  - A notification arrives as an alert.
  - The task manager says which row Up or Down chose.
- **A bar tile says what its widget shows.** Narrator reads the tile's name
  (the widget's) and a description. The description is the widget's
  `accessibleDescription`, else its tooltip text (`tip`), for example
  "Battery 54%: charging". Narrator's press on a tile does what Enter does
  (`keyboardActivate`).
- **Text size.** Every panel and card scales its text with Windows' *Text
  size* (`Theme.textScale`); bars use `Theme.barTextScale`. The sizes left
  fixed are glyphs (✕, +, icon-font symbols).
- **Not colour alone.** A low battery and an almost full drive show a "!"
  as well as red. A muted microphone has its slash. Battery saver has its
  dot. Errors are written out.

`tools/check-sources.py` warns about a `MouseArea` with `onClicked`, or a
`TapHandler` with `onTapped`, in plugin QML when its object has no
`Accessible.role` and takes no keys. A widget's root counts as reachable
when the file has `keyboardActivate()`. Right-button-only handlers are left
alone. A handler marked `// a11y: why` is left alone too, for example a
click outside a card that Esc also does. `tests/tst_a11y2.cpp` walks the
panels and checks:

- every control Tab reaches has a role and a name;
- Tab goes round the Control Center and back;
- a tile's description, and its Enter and Esc;
- Esc closes a panel;
- the OSD's words.

## The keyboard, surface by surface

The keys themselves are listed in docs/shortcuts.md.

- **Bars.** Win+T (apps) or Win+B (tray) puts the keyboard on the bar, while
  the shell replaces the taskbar. After that:
  - Tab and Shift+Tab move from widget to widget.
  - The arrows move between apps or tray icons.
  - Enter or Space does what a click does.
  - Shift+F10 or the Menu key opens a widget's menu.
  - Esc gives the keyboard back.
- **Cards** (a widget's popover). Enter on the tile opens the card with the
  keyboard in it. Tab stays inside the card. Esc closes it and puts the
  keyboard back on the tile.
  - The meeting card also holds the microphone's switch.
  - The keyboard widget's Enter opens the layouts.
- **Control Center** (Ctrl+Alt+Shift+Q). Tab goes round the cards and back
  to the first. Esc closes it.
- **Search** (Alt+Space). Type, Up and Down choose a result, Enter runs it.
  Tab goes through the actions beside it (show in folder, copy the path, run
  as administrator, close the window), then on to the list; the keyboard
  stays in the field, and Narrator reads the result or the action from
  there. The right arrow at the end of the text shows a file's preview. Esc
  steps back: the action, the preview, the text, the search.
- **Panels.** Tab and Shift+Tab move, PgUp and PgDown scroll, and Esc closes
  when nothing inside took it.
  - In the task manager the column headers sort with Enter. Up and Down
    choose a process, Delete ends it, and Shift+F10 or the Menu key opens
    its menu at its row.
- **Mode pill** (a mode that hides the bars). It never takes the keyboard,
  so it cannot steal it from a presentation. Narrator presses its buttons
  through their actions. With the keyboard, end a mode in the Control
  Center's Modes card.

## Progress and badges

An app's button and each row of its window list say what the bar and the
badge show (windows/1.1): "In progress, 40%", "Paused, 40%", "Stopped by an
error", "Working" when the app cannot say how far, then the badge's own
words ("3 unread messages"). The button tells its windows' most pressing
progress; a row tells its own window's. They are descriptions, read with
the name when the keyboard or Narrator reaches them - never announced on
their own, so a download does not talk over the user.

## Known limits

- **The dock and the themes** are being reworked (motion, magnification) and
  were left out of this pass. The dock's icons keep their names from the
  apps widget, but magnification and bounce must not move the keyboard
  ring. Recheck after that work lands.
- **Popover.qml's open and close animation** is being changed at the same
  time. Its keyboard handling (focus in, Esc, focus back) is unchanged.
- **Inside a widget on the bar,** only the tile takes Tab, apart from the
  apps and the tray, which have their own arrows. A widget with more than
  one action puts the others in its card or its menu: the meeting's
  microphone, the keyboard's password. Narrator can also press them in the
  accessibility tree.
- **`Accessible.announce`** reaches Narrator through UI Automation's
  notification event. Some older screen readers ignore that event and only
  read the focus.
- **225% text.** The scaling is in the code, but clipping can only be judged
  by eye. See the checklist.

## By hand in the VM, before ticking "accessible"

Start Narrator (Ctrl+Win+Enter) and put the mouse away.

1. Win+T: Narrator says the first app. Tab through the bar and check every
   tile says its name and its state ("Battery 80%: plugged in, not
   charging", the volume, the clock's date).
2. On the volume tile, press Enter: the card opens, the slider is "Volume"
   with its value, and the arrows change it. Esc: the card closes and
   Narrator is on the tile again.
3. Press the volume keys a few times: Narrator says the level once, after
   they rest.
4. Ctrl+Alt+Shift+Q: Tab round the whole Control Center and back to the
   first card. Every stop has a name. Esc closes it.
5. Alt+Space: type "set". The number of results is said; Down reads a
   result; Tab reads its first action; Esc goes back, then closes.
6. Open each panel from the bar's menu: Keys, Plugins, Presets, Fonts, Get
   apps and the task manager. Tab through each with no
   stop that says only "button" and no place Tab cannot leave. Esc closes
   each.
7. Windows Settings, Accessibility, Text size at 225%: every panel and card
   still shows all its text, scrolls where it must, and no button is cut.
8. High contrast (Left Alt+Left Shift+Print Screen): every control is
   visible, the focus ring shows, and low battery still shows its "!".
9. A notification from another app: Narrator reads it as it arrives.

Write down what failed in the run's notes. Tick the Store's accessibility
box only when all nine pass.
