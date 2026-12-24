# Store listing (en-US)

Text for Partner Center. Limits: short description 1000 characters, each
feature 200 characters, up to 20 features, up to 7 keywords. Policy 10.1
asks the listing to describe what the product really does; policy 10.2.2
makes the plugins acceptable only as a described part of the product, so
the description names them plainly (docs/store-compliance.md, #23 and #24).

## Product name

µShellNT

Exactly the name reserved in Partner Center and passed to
`tools\msix-windows.cmd -DisplayName` (the manifest's DisplayName):
certification refuses a package whose name differs from the reservation.

## Short description

A light desktop shell for Windows: a dock, a menu bar, a tray and widgets on
every monitor, built from plugins you choose. No adverts, nothing online
unless you turn it on.

## Description

µShellNT is a dock, a menu bar and widgets for Windows. It works on each
monitor separately and lets you set up your desktop your way, with no ads,
no telemetry and no messing with the system.

- Layout. Put your own dock at the bottom and a bar at the top. Clock,
  volume, battery, weather, calendar, tray, app buttons: move them, add
  them, throw them out, and undo it if you change your mind.

- Presets. Don't feel like clicking it all together from scratch? Pick a
  preset, try it out, and change the whole desktop in one go.

- Looks. See-through, glossy or plain, with colours taken from your
  wallpaper. When the background gets in the way, the text stays readable
  instead of drowning in the glass.

- Search. One box for apps, open windows, files and settings, and it only
  looks on your computer.

- Modes. Do not disturb (for an hour or until tomorrow), plus modes for
  films, games and presentations.

- Plugins. You can add other people's plugins from a file. Each one shows
  what it wants access to before it is turned on, and you say yes or no.
  Only use the ones you trust.

It's an ordinary app without administrator rights. It doesn't touch system
files. It hides the Windows taskbar only if you want it to, and gives it
back when you quit (or if it crashes). There are no ads and no telemetry,
and it goes online only for features that need it, like the weather.

We tested version 1.0 mostly on Windows 11 in a virtual machine, and not yet
on touch screens, pens or HDR. If something goes wrong, Ctrl+Alt+Shift+F11
starts µShellNT with only its built-in plugins.

Tray icons show up on µShellNT's bars, and Windows notifications only once
you allow it. It starts with Windows only if you ask it to.

µShellNT is open source (MPL 2.0). The code is at
github.com/Voyd0Molnar/ushellnt

## Features

1. A dock and a menu bar on every monitor, each with its own clock, tray and apps.
2. Pinned apps and open windows in one place, with window previews and jump lists.
3. Taskbar mode: windows shown one by one with their titles, like the Windows taskbar.
4. The tray with pinned icons and an overflow menu; app notifications in the shell's own notification centre.
5. Download and copy progress, app badges and media buttons on the app buttons while the shell replaces the taskbar.
6. Widgets: clock and calendar, volume, battery, network, disk, CPU and memory, weather, next meeting, AI usage.
7. A search for apps, windows, files, settings and commands that looks only on this computer and learns what you use.
8. Edit mode: drag widgets between bars and slots; every change can be undone; a lock keeps the layout as it is.
9. Presets: a whole desktop in one choice, tried first and kept only if you confirm.
10. Modes such as Do not disturb (also for an hour or until tomorrow), Cinema, Game and Presentation.
11. A scratchpad window: a shortcut brings any app's window in and out.
12. Themes as materials: glass that turns solid when text would be hard to read, gloss, plain.
13. Colour schemes as files, the accent from the wallpaper, your own UI and code fonts.
14. Keyboard access: Win+1…0 for apps, keyboard navigation in the bars, names for screen readers.
15. Plugins from files you choose, each with its permissions shown in plain words before it runs.
16. Get apps: find, install and update programs with winget; each app's licence is shown first.
17. Kiosk mode for shops, receptions and schools, with a code to leave it.
18. Translated into English, Polish, German, Danish and Russian.
19. Light: no telemetry, no adverts, nothing online unless you turn it on.

## Keywords

dock, taskbar, menu bar, desktop shell, widgets, tray, customization

## What's new in 1.0

The first release in the Microsoft Store: a dock and a menu bar on every
monitor, the tray and notifications, widgets, presets, modes,
plugins with permissions, and Get apps.

## System requirements

- x64: Windows 10 version 1809 or later, or Windows 11.
- ARM64: Windows 11.

## What it changes in Windows

- It hides the Windows taskbar only if you turn that on; the taskbar comes
  back when the shell quits or crashes.
- It hosts the notification area (tray) so that apps' tray icons appear on
  its bars; their messages are passed on to Windows as well.
- It starts with Windows only if you turn that on, through Windows' own
  startup setting for apps, which you can turn off in Settings.
- It shows your Windows notifications in its own centre only after you allow
  access in Windows.
- Run as administrator shows Windows' own consent prompt (UAC) each time;
  the shell never asks for administrator rights itself.

## Tested on, and support

Support contact (Partner Center, Properties): <https://github.com/Voyd0Molnar/ushellnt/issues>.

## Accessibility

For Partner Center's accessibility declaration (Properties): tick "This
product has been tested to meet accessibility guidelines" only after a run
with Narrator and the keyboard alone in the VM. The statement, for the end
of the description:

µShellNT can be used with the keyboard alone: Win+1…0 open your apps, the
search opens with Alt+Space, and while the shell
replaces the taskbar Win+T and Win+B move the keyboard into the bars. Every
control has a name for screen readers such as Narrator. The shell follows
Windows' high contrast themes, its text size and its animation and
transparency settings.
