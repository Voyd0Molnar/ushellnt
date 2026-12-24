# plugins/

Official plugins, one folder per plugin, named after its ID. Every
`plugin.json` is checked against [the schema](../sdk/schema/plugin.schema.json)
(`tools/check-manifests.py`).

| Plugin | Kind | Provides / needs |
|---|---|---|
| `ushellnt.win.windows` | provider (Windows) | provides `windows/1.7`: windows (also started as administrator through UAC, or with files dropped on their button), the progress, badges and thumbnail buttons of ITaskbarList3 (also next to Explorer's taskbar, passed on to it), placing, hiding and sliding |
| `ushellnt.win.media` | provider (Windows) | provides `media/1` |
| `ushellnt.linux.mpris` | provider (Linux) | provides `media/1` |
| `ushellnt.sysstats` | provider | provides `sysstats/1` |
| `ushellnt.processes` | provider | provides `processes/1` |
| `ushellnt.audio` | provider | provides `audio/1.2` (Core Audio / pactl): volume, devices, the mixer, the microphone's mute |
| `ushellnt.power` | provider | provides `power/1` (battery, power source) |
| `ushellnt.dock` | surface | the dock |
| `ushellnt.menubar` | surface | the slim top bar; its widgets are `compact` |
| `ushellnt.widget.apps` | widget | needs `windows/1`; dock or classic taskbar style; recent files from `recent/1`; the apps' thumbnail buttons (`windows/1.4`) on hover and in a combined button's window list, where each window's row also shows its own progress and badge; Start's menu has "Progress and badges here too" (the layout's `progressNextToExplorer`) |
| `ushellnt.recent` | provider | provides `recent/1.2`: jump lists - recent and pinned files with type icons, tasks, categories (Windows) / recently-used.xbel, desktop actions (Linux) |
| `ushellnt.win.tray` | provider (Windows) | provides `tray/1.1`: hosts the notification area next to Explorer |
| `ushellnt.linux.sni` | provider (Linux) | provides `tray/1.1`: StatusNotifierItem host or watcher |
| `ushellnt.widget.tray` | widget | needs `tray/1`, optional `windows/1`: pinned icons, the rest in a popover, apps' badges on their icons |
| `ushellnt.workspaces` | provider | provides `workspaces/1` (Windows virtual desktops, GlazeWM, komorebi / KDE Plasma, Hyprland, sway, i3) |
| `ushellnt.widget.workspaces` | widget | needs `workspaces/1`: this screen's workspaces, click, wheel, new, rename, send the window; an experimental grid (columns, wrap-around, Ctrl+Win+arrows) with an overview |
| `ushellnt.widget.script` | widget | a command's output: text or Waybar-style JSON (`processes` permission) |
| `ushellnt.widget.clock` | widget | — |
| `ushellnt.widget.meeting` | widget | the next meeting from the calendars, Join; the microphone's mute from `audio/1.2` and `privacy/1` |
| `ushellnt.widget.sysmon` | widget | needs `sysstats/1`: CPU, RAM, network |
| `ushellnt.widget.disks` | widget | needs `sysstats/1`: free space |
| `ushellnt.widget.volume` | widget | needs `audio/1` |
| `ushellnt.widget.battery` | widget | needs `power/1` |
| `ushellnt.brightness` | provider | provides `brightness/1` (DDC/CI + WMI / backlight + logind) |
| `ushellnt.machine` | provider | provides `machine/1` (Windows and Linux) |
| `ushellnt.widget.machine` | widget | needs `machine/1`: the computer's name, an environment tag, the details to copy |
| `ushellnt.office` | provider | provides `office/1` (RAS, WNet, the spooler / nmcli, fstab, CUPS) |
| `ushellnt.widget.vpn` | widget | needs `office/1`: the padlock, connect and disconnect |
| `ushellnt.widget.netdrives` | widget | needs `office/1`: disconnected network drives (red and crossed out), reconnect |
| `ushellnt.widget.printer` | widget | needs `office/1`: the default printer's state and queue, cancel a job |
| `ushellnt.security` | provider | provides `security/1` (Security Center, the firewall, BitLocker, Windows Update / systemd, LUKS, the package manager) |
| `ushellnt.widget.security` | widget | needs `security/1`: a shield, shown when something needs a look |
| `ushellnt.widget.brightness` | widget | needs `brightness/1`: the wheel, a slider per display |
| `ushellnt.timeuse` | provider | provides `timeuse/1`: the app in front every 5 s, not while idle (Windows; Linux not yet) |
| `ushellnt.widget.timeuse` | widget | needs `timeuse/1`: today's time on the bar, the apps and seven days on a click, the switch, forget |
| `ushellnt.panel.tasks` | panel | task manager, needs `processes/1` |
| `ushellnt.panel.palette` | panel | the search (once the command palette): one best result, then apps, windows, files, Windows' settings, remote hosts, commands; `?` `=` `>`, actions, preview, recent |
| `ushellnt.command.system` | command | palette entries run as background jobs: free space on the drives, flush the DNS cache (`processes` permission); the version information copied |
| `ushellnt.command.calc` | command | palette: sums and unit conversions, Enter copies the answer |
| `ushellnt.command.dates` | command | palette: `today + 6 weeks`, `2027-03-01 - today`, a date's week; Enter copies the answer |
| `ushellnt.command.symbols` | command | palette: characters keyboards lack, by name in five languages ("em dash", "degree"), copied |
| `ushellnt.command.colors` | command | palette: a colour typed as hex, rgb() or hsl() in the other notations, copied |
| `ushellnt.command.timer` | command | palette: `10 min tea` in five languages, a timer that ends in a notification |
| `ushellnt.command.clipboard` | command | palette: the clipboard's text without formatting, in capitals or small letters, without accents; its words counted |
| `ushellnt.command.settings` | command | palette: the pages of Windows' Settings (`launch` permission) |
| `ushellnt.keyboard` | provider | provides `keyboard/1`: Caps / Num Lock, the layouts, a domain password's expiry |
| `ushellnt.widget.keyboard` | widget | needs `keyboard/1`: "Caps", the layout with a switch, "Password: 5 days"; no room otherwise |
| `ushellnt.win.files` | provider | provides `files/1`: files by name from Windows' index, a preview's picture, open and show in folder |
| `ushellnt.remotes` | provider | provides `remotes/1`: SSH config hosts, .rdp files, WSL, Docker containers, Hyper-V machines (for members of Hyper-V Administrators) |
| `ushellnt.panel.fonts` | panel | the interface and code fonts, font files installed for the user |
| `ushellnt.panel.kiosk` | panel | kiosk mode set-up: the allowed apps, the code, resets, Windows' restrictions, what it cannot enforce |
| `ushellnt.panel.welcome` | panel | the first start: a look to try, what is missing, the keys (Ctrl+Alt+Shift+H) |
| `ushellnt.panel.keys` | panel | Keyboard shortcuts: the shell's system-wide keys changed, set back or turned off; refused with the reason when Windows keeps the key, AltGr types with it or another shortcut has it (docs/shortcuts.md) |
| `ushellnt.panel.getapps` | panel | "Get apps": search, categories, install, update and open with winget; installed marks (`processes` permission) |
| `ushellnt.panel.control` | panel | the Control Center (Ctrl+Alt+Shift+Q): the cards plugins offer, ordered and hidden by the user; modes, the notification history (the shell's own notices and Windows', search, a rule per app) |
| `ushellnt.notifications` | provider | provides `notifications/1`: Windows' notification list and the access to it (the Store package only, after the user's yes) |
| `ushellnt.widget.control` | widget | the button for the Control Center |
| `ushellnt.widget.nowplaying` | widget | needs `media/1` |
| `ushellnt.widget.weather` | widget | network: Open-Meteo |
| `ushellnt.win.apps` | provider (Windows) | the pinned apps and the apps in the Start menu |
| `ushellnt.privacy` | provider | provides `privacy/1`: which apps use the microphone, the camera or the location now |
| `ushellnt.widget.privacy` | widget | needs `privacy/1`: shown while an app uses the microphone, camera or location, and which one |
| `ushellnt.aiusage` | provider | provides `aiusage/1`: tokens this month per AI service and model, from the tools' local usage logs and, with an admin key you give, the OpenAI and Anthropic APIs; never prompts or answers |
| `ushellnt.widget.aiusage` | widget | needs `aiusage/1`: tokens per model and a plan's limit where known; takes no room without use |
| `ushellnt.panel.plugins` | panel | every installed plugin: what it is, whether it runs here or why not, and what it may do |
| `ushellnt.panel.presets` | panel | presets: whole desktops or one part (the bars, the look), save, export, import, lock and share your own |

The themes are in [../themes/](../themes/).
