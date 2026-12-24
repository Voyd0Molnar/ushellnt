# Privacy policy

µShellNT, last updated 2026-12-12. This page is the privacy policy linked
from the Microsoft Store listing. It covers both editions (the Store package
and the zip on GitHub Releases).

## In short

- No telemetry, no analytics, no adverts, no accounts of ours.
- The shell sends nothing anywhere by itself. A feature that needs the
  network works only after you turn it on, and it talks only to the service
  named below, never to a server of ours (there is none). The one exception
  is the Store edition's licence check, which Windows makes with the
  Microsoft Store.
- Everything the shell keeps stays on your computer.

## What can go to the network, and only when you turn it on

| Feature | Service (host) | What is sent | When |
|---|---|---|---|
| Weather widget | Open-Meteo: `geocoding-api.open-meteo.com` to find the place you type, `api.open-meteo.com` for the forecast | The place name you typed (once, to find it), then its latitude and longitude, and the units | When the widget is on the bars; the forecast every 15 minutes (30 on battery) |
| Calendar (clock) and Next meeting widgets | The calendar addresses you add: Google Calendar (`calendar.google.com`), Outlook (`outlook.office365.com`, `outlook.live.com`), iCloud (`*.icloud.com`) | A request for the calendar's ICS file at the address you pasted (the address itself works as its key) | When you add a calendar; then refreshed while the widget runs |
| AI usage widget | OpenAI (`api.openai.com`), Anthropic (`api.anthropic.com`) | The admin key you entered for that service, to read your organisation's usage and costs | Only for a service you added a key for: at most every 15 minutes, not on battery unless you open the card |
| Get apps panel | winget, Windows' package manager, and the sources it uses (its own servers and the app publishers' download addresses) | What winget sends to search, install or update; the shell only starts winget. Nothing else: no icons or pictures are fetched from the publishers' sites (an app's icon is the installed app's own or a letter) | Only when you search, install or update in that panel |
| Store licence (Store edition) | The Microsoft Store, through Windows | What Windows sends to check the app's licence | When the app starts and when the licence changes |
| Updates (Store edition) | The Microsoft Store, through Windows | What Windows sends to download and install the app's own update | When the Store has staged an update and you restart the shell for it (or while the session is locked, unless that is turned off) |
| Links you click | Your browser opens them | Whatever the website receives from your browser | Only when you click a link (for example a meeting's Join button) |

Plugins made by other people can contact the hosts they declare. The shell
shows those hosts before you install the plugin, and it refuses any other
host: QML plugins reach the network only over HTTPS and only to hosts some
installed plugin lists in its manifest.

## What is kept on your computer

- **Settings and layout**: your bars, widgets, theme, presets and modes,
  in the shell's settings folder.
- **History**: what you open from the search (to rank results, and to show
  it under "Recent" - files by their name and folder; "Clear" there forgets
  all of it, and with "Show Recent" off in Settings no file is noted),
  recent and pinned files and the notification history, each in the
  shell's state folder. "Where my day went"
  (time per app) records only after you turn it on.
- **Files in the search** come from the index Windows keeps anyway (Windows
  Search), asked for names only while you type in the shell's search. The
  shell makes no index of its own and reads nothing inside your files; the
  preview is the picture Windows itself shows for a file, made only when you
  ask for it, kept as one file that the next one replaces, and never
  fetched from the cloud. Settings, "Start & search", turns files off.
- **Searching the web** happens in your own browser with the search engine
  you chose there, and only when you choose that row of the search: nothing
  you type is sent before. A browser the shell cannot ask to search gets an
  address at duckduckgo.com instead.
- **AI usage**: the widget also reads the usage logs AI tools keep on this
  computer, to count tokens; it never reads prompts or answers, and sends
  nothing.
- **Domain password expiry**: on a domain computer the keyboard widget
  asks your domain controller when your password runs out (your own
  account, read as you, signed and sealed) and keeps the last answer for
  when it cannot be reached: `keyboard\password.json` in the state folder,
  with the dates and the domain's name only - never a password or a hash.
  The file goes when the computer leaves the domain.
- **Secrets**: keys for the AI usage widget and other plugins' secrets are
  kept in Windows Credential Manager under `uShellNT/<plugin>/<key>`.
- **Logs**: the guard's log (`guard.log`, at most about 4 MiB with the one
  before it) in the state folder, readable only by you. Lines are cleaned as
  they are written: your home folder reads `%USERPROFILE%`, your user and
  computer names `<user>` and `<machine>`; keys, tokens, passwords, e-mail
  and IP addresses and everything after a web address's host read
  `<removed>` (or `<e-mail>`, `<ip>`). Notification texts and window titles
  are not logged; debug lines, which may have them, are off unless you set
  `USHELLNT_DEBUG=1`.
- **Problem reports**: "Report a problem" saves a folder in
  `Documents\uShellNT reports\` with versions, screens, the plugin list, the
  layout with secrets, addresses, monitor serial numbers and network names
  removed, and the last log lines - every text file cleaned as above. The
  screenshots are as your screens look: check them. Nothing is sent; you
  decide whether to share it.
- **Notifications**: if you allow access, Windows notifications are read to
  show them in the shell's centre; they are kept only in the history above.
- **Wi-Fi networks**: the network widget's card lists the Wi-Fi networks in
  reach while it is open. Windows 11 counts their names as location data,
  so Windows may ask whether the shell may use location; the names are only
  shown, never kept or sent, and the shell never asks for your position.

## Deleting everything

1. Uninstall µShellNT (Settings > Apps). For the Store edition, Windows
   removes the package's own data with it.
2. Delete the shell's folders if any remain:
   - unpackaged (GitHub zip): `%LOCALAPPDATA%\uShellNT`, which also holds
     the settings folder (`%LOCALAPPDATA%\uShellNT\uShellNT`); a portable
     copy keeps everything in `data\` next to the program;
   - Store edition: Windows deletes the package's folder
     (`%LOCALAPPDATA%\Packages\<package>\`, where the shell's data lives
     under `LocalCache\Local\uShellNT`) when you uninstall it.
3. Remove the `uShellNT/...` entries in Credential Manager (Windows
   Credentials).
4. Delete `Documents\uShellNT reports\` if you made reports.

## Children

µShellNT does not collect personal information from anyone, children
included.

## Changes and contact

Changes to this policy are published here with a new date. Questions:
the project's issues page on GitHub, <https://github.com/Voyd0Molnar/ushellnt/issues>.
