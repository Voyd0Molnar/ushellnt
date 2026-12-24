# Support

µShellNT's support is small. A good report saves a lot of questions, so
this page says how to make one, and where it goes.

## First, get your desktop back

- **Windows' taskbar is gone**: Win+R, `ushellnt restore-taskbar`, Enter.
  (The GitHub zip: double-click `Restore-taskbar.cmd`.)
- **The shell looks wrong, hangs or keeps crashing**: press
  **Ctrl+Alt+Shift+F11**, or Win+R, `ushellnt msg safe-mode`, Enter (the
  GitHub zip: `Safe-mode.cmd`). It starts again with its own
  plugins only, the default dock and no effects. Restarting it from its
  menu (or `ushellnt msg restart`) goes back to the normal start. After
  three quick crashes it starts in safe mode by itself.
- In kiosk mode the safe-mode key is refused: the administrator's code is
  the way out.

What 1.0 was and was not tested on: [known-limits.md](known-limits.md).

## Make a problem report

In the bar's menu: **Report a problem…**, or `ushellnt msg bug`. It writes
a folder in Documents\uShellNT reports and opens nothing online: nothing is
sent anywhere. Look at the files first and remove what you do not want to
share (the screenshots may show private things).

`summary.txt` in that folder has what every report needs, in the order the
issue form asks for it:

- the version and the edition (Store or GitHub)
- the Windows build
- whether the shell ran in safe mode, and whether it kept to the plain look
- the graphics adapter, and whether it draws in software
- each screen's size, scale and refresh rate
- touch screens and pens, and the power source

## Where to send it

- **GitHub issues** (both editions): <https://github.com/Voyd0Molnar/ushellnt/issues>.
  Use the "Problem report" form, paste `summary.txt` into it, attach
  the zipped folder, and say what you did and what you expected. Issues are
  public: look at the files first.

The Store listing's support contact is the same page.

Please one problem per report.

## What to expect

- A crash or a lost taskbar first, then anything that makes the shell
  unusable on some hardware, then everything else.
- Hardware nobody here has (see [known-limits.md](known-limits.md)) may
  need you to try a test build, or a setting, and report back.
- Plugins not made by µShellNT: their own authors first.
