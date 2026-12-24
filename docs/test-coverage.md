# Test coverage: what is tested by what, and what is not

A map of the automated tests (tests/tst_*.cpp, run by ctest), made before
1.0 to find code that no test reaches. This is not a line-coverage report.
It says which plugin, class, `ushellnt msg` command and service interface
some test drives, and whether that test checks behaviour: a card showing
the mock's value, a click reaching the mock, a key doing what it says, an
empty or error state shown.

Every test runs offscreen and hermetic (`USHELLNT_HERMETIC=1`, set for the
whole suite in cmake/UShellNTTests.cmake). Services come from the mock
provider (tests/plugins/test.mock) or from a provider reading a made-up
file (`USHELLNT_*_FAKE`, `USHELLNT_POWER_SUPPLY`, `USHELLNT_MOUNTINFO`).
No test touches the real volume, brightness, music, microphone, desktops,
registry, fonts or taskbar.
How to write one for the Qt the release uses (6.8.3): docs/testing.md.

## How the map was made

Re-run these from the source root to refresh it:

- **Plugins.** For each folder under plugins/, grep tests/ for its id, and
  for each `objectName: "..."` in its QML grep tests/ for that name in
  quotes. A plugin whose names never appear has controls no test presses.
- **Classes.** For each `class` / `struct` in core/host/*.h and
  core/common/*.h, `grep -rlw <Name> tests`.
- **msg commands.** The `cmd == QLatin1String("...")` table in
  `Host::command` (core/host/host.cpp) against `command({"<cmd>"` and
  `msg({"<cmd>"` in tests/.
- **Services.** The sdk/interfaces/*.rep files against the mock's
  `enableRemoting` list and the providers that read a fake.

## Covered, by area

| Area | Tests | What they check |
|---|---|---|
| Clock, calendar | tst_widgets: clockTip, clockZones, calendar, calendarTextIsPlain, keyboardIntoThePopover, trayClockAndCalendarOnEveryScreen, **calendarMonthButtons**, **clockMenuCopiesDateAndTime** | tooltip, other time zones, .ics events (plain text), the days by keyboard, the month buttons, the copy menu (clipboard) |
| Next meeting | tst_widgets: nextMeeting, meetingSharesTheClocksRead | the next event and its countdown, one calendar read for both |
| Battery | tst_widgets: batteryShowsLevelAndTimeLeft, powerProviderReadsSysfs, noBatteryTakesNoRoom, **batteryChargingWithSaver**, **batteryOnMains**; tst_controlcenter: **batteryCardShowsTheMock** | level, time left, low, charging and full in, fully charged, plugged in but not charging, the battery saver mark, no battery, the Control Center card |
| Volume, mixer | tst_widgets: volumeWheelMuteAndSlider, mixerAndDevices, longMixerScrolls, **volumePopupMuteButtonAndKey**; tst_controlcenter: osdShowsAndGoes, **volumeCardMuteAndKeys**; tst_audiologic | wheel, middle click, slider, device switch, per-app volume and mute, the mute button and M key, the OSD, the Sound card |
| Brightness | tst_widgets: brightness, brightnessProviderReadsSysfs; tst_controlcenter: osdShowsAndGoes | per-display slider and wheel (mock), the sysfs provider, the OSD |
| Now playing | tst_widgets: nowPlaying, **nowPlayingCardPreviousAndPause**; tst_mpris; tst_controlcenter: **nowPlayingCardButtons** | title, play / pause, next, previous, seek, the Control Center card, MPRIS on Linux |
| Weather | tst_widgets: weather, **weatherCardAndImperial** | geocoding kept, forecast, stale when refused, °F asked and shown, the refresh timer |
| Network, system | tst_widgets: disksShowTheSystemDrive, disksLeaveOutNetworkMounts, officeWidgets (VPN, network drives, printer), securityWidget, machineAndTag; tst_machine | each widget's states and the call its button makes to the fake |
| Notifications | tst_notifications (all, incl. **centreSingletonFollowsNotices**, **cardRuleMenuAndClear**); tst_controlcenter: panelShowsCards | access, cap, search, rules (also from the card's menu), forget (button and Delete), Clear and its empty note, kept over a restart, hostile text |
| Tray | tst_widgets: tray; tst_sni; tst_traylogic | pinning, the overflow popup, clicks reaching the app, badges, keyboard |
| Widgets on the bars, edit mode | tst_widgets: addsFromTheList, emptyWidgetStays, emptyNamesGiveWay, listSaysWhatWaits, overflowMenu | a click in the list adds it, an empty one the user added keeps its dimmed place, what the list says of each, the » menu |
| The dock's icons | tst_eyecandy: waveMovesAside, tipsStandClear, the magnify tests | nothing overlaps wherever the pointer is, the icon pointed at stays under it, the glass holds them all, the name clear of the icon |
| Apps, start menu | tst_apps (incl. **menuPinsAndClosesAll**); tst_thumbbuttons; tst_recent; tst_droppaths | buttons per screen, grouping, menus (pin, close all, minimise / restore all), the window list by keyboard, jump lists, file drops, crash recovery |
| Control Center | tst_controlcenter (incl. **tilePagesStartAndEnd**, **dropsFromItsWidget**); tst_panels (dropFromItsItem); tst_modes | cards from manifests, arrange / hide / undo, every control named, my own cards, the tiles' pages (modes, do not disturb for an hour, until tomorrow or until turned off), dropped from its widget as tall as it is, empty cards left out |
| Workspaces | tst_workspaces; tst_scratchpads | each window manager's reader, the grid, scratchpads |
| Keyboard, privacy, time use | tst_keyboard; tst_privacy; tst_timeuse | lock keys, layouts, password expiry, microphone / camera pills, time per app |
| Kiosk, policies | tst_kiosk; tst_deployment; tst_guardpolicy; **tst_msgcommands: kioskAnswersWhileOff** | kiosk on / off / reset and its limits, policies from the deployment folders |
| Panels | tst_panels; tst_welcome; tst_shortcuts; tst_pluginindex; tst_presets; tst_layoutio; tst_palette; tst_search | each panel's own flows |
| `ushellnt msg` | tst_widgets: msgCommands; tst_controlchannel; **tst_msgcommands** (all) and the tests named in the next section | answers, refusals, usage lines |

Bold names are the tests added with this map.

## Gaps found, and what was done

### (a) Plugin controls no test pressed

Daily use first. Each is now tested:

- **Control Center Sound card**: Mute, M on the slider, a drag.
  `tst_controlcenter: volumeCardMuteAndKeys`.
- **Control Center Now Playing card**: previous, next, play / pause.
  `tst_controlcenter: nowPlayingCardButtons`.
- **Control Center Battery card**: its state, percentage and time left.
  `tst_controlcenter: batteryCardShowsTheMock`.
- **Control Center tile pages**: the Mode page's buttons, the Mode tile
  ending a mode, do not disturb for an hour, until tomorrow or until
  turned off, the "ends by itself" line, the night light link while
  Cinema is on, Back and Esc. `tst_controlcenter: tilePagesStartAndEnd`.
- **Control Center placement**: dropped from its bar widget, as tall as
  its content. `tst_controlcenter: dropsFromItsWidget`, `tst_panels:
  dropFromItsItem`.
- **Notifications card**: the rule menu (Keep silently, Hide this app's),
  Delete on a row, Clear, and the card left out once nothing is in it.
  `tst_notifications: cardRuleMenuAndClear`.
- **Volume popover**: its mute button and M on its slider.
  `tst_widgets: volumePopupMuteButtonAndKey`.
- **Now Playing card (the widget's own)**: previous, the big play / pause
  button, the card's title. `tst_widgets: nowPlayingCardPreviousAndPause`.
- **Calendar**: the month title and the previous / next buttons.
  `tst_widgets: calendarMonthButtons`.
- **Clock menu**: Copy the date, Copy the time, and "Adjust date and
  time" shown only on Windows. `tst_widgets: clockMenuCopiesDateAndTime`.
- **Weather card**: the temperature, the description, the refresh timer,
  imperial units. `tst_widgets: weatherCardAndImperial`.
- **Battery widget**: charging, full, not charging, battery saver.
  `tst_widgets: batteryChargingWithSaver, batteryOnMains`.
- **Apps menu**: Pin, Close all windows, Unpin.
  `tst_apps: menuPinsAndClosesAll`.

Still not pressed by a test:

- **Control Center**: quit's warning step (`quitWarning`, `quitCancel`:
  only when the shell hides the taskbar, which hermetic tests never do),
  the my-card editor's form fields (the data side is in myOwnCards and
  myOwnCardsEditing), and the Windows settings links (`focusSettings`,
  `nightLightSettings`, `openNotificationSettings`: they open Windows'
  Settings; tst_modes checks Shell.openSystemSettings).
- **Apps**: the per-window menu items (`windowMenuMinimize`,
  `windowMenuMaximize`, `windowMenuClose`), the quit confirmation, the
  file drop ring and the start orb. The same calls are tested from the
  app menu and the window list's keys.
- **Presets panel**: share/export. The data side is in tst_presets.
- **Plugins, Get apps and Fonts panels**: the unpacking progress, the
  catalogue's tiles, the font picker's sample. tst_pluginindex,
  tst_panels: getApps and tst_widgets: fonts test the flows behind them.
- **Welcome panel**: the other-screens choice and the autostart error
  line. These are fork-owned, recent work.
- Smaller items: the widgets' settings links (`windowsSettings`,
  `dateTimeSettings` on Windows), the workspaces overview grid, the
  script widget's refresh, the AI usage keys button.

### (b) Classes no test names

Each of these is constructed by the host and reached through it:

- `Jobs`: tst_palette, through `msg jobs`.
- `NotificationCenter`: now constructed directly in
  `tst_notifications: centreSingletonFollowsNotices`.
- `AttentionRelay`: tst_autohide.
- `LinkGate`: tst_hostile, tst_permissions.
- `Policy::Rules`: tst_deployment, tst_guardpolicy.
- `Layout`'s `SurfaceConfig` and `WidgetInstance`: every host test
  (Layout::fromJson builds them at the start).

Internal followers (`Follower` in notices.h, osd.h, screenplace.h and
trial.h), `ServiceRegistry::InterfaceVersion` and `PluginEvents` are
details of classes their tests drive.

`GlobalHotkeyReporter` (hotkey.h) works only on Windows: global hotkeys
are never taken offscreen. It is checked by hand in the VM. The rest of
the grep's list is Qt or Windows types (`QLockFile`, `IShellItem`,
`QWinEventNotifier`, `QFileSystemWatcher`), not ours.

### (c) `ushellnt msg` commands no test asked

These are now asked in tst_msgcommands:

- `version`
- `theme` (the one in use, a switch and back, a non-theme refused)
- `themes`, `panels`, `plugins` (the list and its usage line)
- `schemes` (sorted, unique, each one pickable with `colors`)
- `cleanup` (only listing; nothing undone)
- `taskbar` and `taskbar give-back`
- `autostart` (status and usage line)
- `focus` (usage line; no widget to take the keyboard)
- `kiosk` while it is off (`limits`, `reset`, usage line)
- usage lines for `notify`, `sound`, `panel`, `mode`, `shortcut`, `store`
  and an unknown command

Still not asked, and why:

- `start` opens the Start menu. tst_apps opens it through the same
  Shell.openStartMenu.
- `focus apps|tray` with a widget there takes the keyboard into a bar.
  tst_apps uses the same WinNumbers::pressLetter.
- `autostart on|off` and `cleanup now` change what stays after the
  shell. Even with dry-run stand-ins, a test that "undoes" the user's
  setup is the wrong reflex; the pieces are tested one by one:
  - autostart: tst_welcome's Start page
- `store refresh` asks the Microsoft Store. tst_welcome asks it with
  `USHELLNT_STORE_TIMEOUT_MS`.
- `quit` and `restart`: tst_controlcenter: leaveTheShell, a dry run.

### (d) Service interfaces

- **Read through the mock:**
  - windows 1.0 to 1.7
  - apps 1.0
  - audio 1.0 to 1.2 (the microphone: tst_privacy, tst_widgets)
  - media 1.0
  - brightness 1.0
  - power 1.0
  - tray 1.0 and 1.1
- **Read through a provider with a fake:**
  - aiusage
  - keyboard
  - machine 1.0 to 1.2
  - notifications
  - office
  - privacy
  - remotes
  - security
  - timeuse
  - workspaces
- **Read from made-up files:**
  - power (`USHELLNT_POWER_SUPPLY`)
  - brightness (sysfs)
  - sysstats' disks (`USHELLNT_MOUNTINFO`)
- **Read-only on the machine:**
  - sysstats' CPU and memory
  - processes (tst_panels' task manager)
  - recent (tst_recent, with its own folders)
- **Its own test:** providerauth (tst_providerauth).

No .rep service is left unread.

Some providers are not run by any automated test:

- The Windows-only providers `ushellnt.win.apps`, `ushellnt.win.media`,
  `ushellnt.win.tray` and `ushellnt.win.windows`. They call the
  Windows shell and the media session. The tests replace them with the
  mock, which serves the same interfaces. They are checked by the smoke
  script and by hand in the VM.
- `ushellnt.audio` on Windows (Core Audio). The Linux build reads the
  default output, read only (audioProviderReadsTheDefaultOutput).
- `ushellnt.command.system`, the palette's system commands. It is fork
  173's area (palette and search).

## Product changes for testing

- plugins/ushellnt.widget.battery/Card.qml: `objectName: "timeLeft"` on
  the time-left line, so the Control Center test can read it.
