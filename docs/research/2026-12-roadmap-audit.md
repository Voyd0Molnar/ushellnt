# ROADMAP audit: the "Still to do" notes against the code (2026-12-16)

**Taken over into ROADMAP.md on 2026-12-22**, checked again against the code
and without what was cut for 1.0 on 2026-12-16; this page stays as the record.

Forks do not edit ROADMAP.md, so its "Still to do:" notes fell behind the
code. This audit takes every such note in ROADMAP.md (at `wip/integration`
a798570), checks each clause against the code and `git log`, and proposes
the text that should replace the note. Nothing here is a test result: "done"
means the code and its tests are written and merged; the Windows VM has not
run them green yet (VM run 19 was 83 %, run 20 did not compile, run 21 is
the first with all of this).

Status words:

- **done** - written and merged, with the commit that did it.
- **partly** - some of it; what is missing is named.
- **open** - not written.
- **VM only** - nothing left to write; only the check in the Windows VM.
- **out** - out of scope, with the reason.

Counts over the 69 clauses below (0.3 to 0.8): **done 36**, **partly 2**, **open 1**,
**VM only 19**, **out 11**.

## 0.3 - tray and daily use

### Tray

| Clause | Status | Evidence |
|---|---|---|
| badges | done | 2f3adaf (2026-12-11) tray/1.1: badges on tray icons, `plugins/ushellnt.widget.tray/Tray.qml` |
| balloons as notifications | done | 2f3adaf: balloons become the shell's notices; tst_trayballoons (its click case failed in VM run 19; test fixed in 8bdeb4b) |
| dbusmenu menus on Linux | out | Linux is later (ROADMAP "Later") |

Proposed note: "(2026-12-11) tray/1.1: badges on icons, balloons as the
shell's notices (a click reaches the app). Still to do: the Windows VM
check; dbusmenu menus when the Linux port comes."

### Software from winget, simply

| Clause | Status | Evidence |
|---|---|---|
| icons | done | 3e24db7: apps' own icons from the Start menu; publishers' sites not asked (privacy.md says why) |
| screenshots | out | winget has none; fetching them from publishers' sites would tell them who looks (3e24db7) |
| categories | done | category chips, 3e24db7 / e066808 (tst_getapps2) |
| "installed" marks in the results | done | 3e24db7: by winget id or in the Start menu, updates from a newer version |

Proposed note: "(2026-12-16) installed apps marked (by winget id or the
Start menu), updates shown from a newer version, the apps' own icons,
category chips. No screenshots (winget has none) and no icons from
publishers' sites (each lookup would tell them). Still to do: the Windows
VM check."

### Terminal and PowerShell theming

| Clause | Status | Evidence |
|---|---|---|
| oh-my-posh / Starship themes | done | f1f8ce6, 53642af: prompt themes with exit code and time, setup lines to copy |
| making a running Windows Terminal reload | out | Windows Terminal reads fragments only at start and reloads only settings.json, which is never edited; the panel says so while an older Terminal runs (53642af) |

Proposed note: "(2026-12-16) oh-my-posh and Starship themes from the
scheme (exit code, time), each tool's setup line to copy. A running
Windows Terminal cannot be made to reload a fragment: the panel says so
until it is restarted. Still to do: the Windows VM check."

## 0.4 - nothing missing from the taskbar

### Progress and badges

| Clause | Status | Evidence |
|---|---|---|
| the option to take them next to Explorer | done (GitHub edition) | db43221 windows/1.5 `setProgressNextToExplorer`; the Store edition shows the switch unavailable with a note (287a07c, store-compliance) |
| the window list's rows | done | db43221 (drawn), b680301 (said to Narrator) |

Proposed note: "(2026-12-16) each window's progress and badge in the
window list, also for Narrator; next to Windows' taskbar in the GitHub
edition only (the Store edition shows why not). Still to do: the Windows
VM check."

### Jump lists

| Clause | Status | Evidence |
|---|---|---|
| pinned items | done | cc1a2e6 recent/1.2: pinned files on top |
| file icons | done | cc1a2e6; the icon freed by its owner in b680301 (`fileicons.h`) |

Proposed note: "(2026-12-16) pinned files on top, each with its type's
icon. Still to do: the Windows VM check."

## 0.5 - open the plugin API

### `workspaces/1`

| Clause | Status | Evidence |
|---|---|---|
| GlazeWM and komorebi on a real machine | VM only | needs those window managers installed in the VM (no code missing) |
| Windows' rename and moving other apps' windows | out | no public API |
| GNOME and X11 (EWMH) | out | Linux is later |

Proposed note: unchanged apart from "Still to do: GlazeWM and komorebi
installed in the Windows VM. No public API for Windows' desktop names or
moving other apps' windows between desktops; GNOME and X11 with the Linux
port."

### Activities

| Clause | Status | Evidence |
|---|---|---|
| where windows go on screen | done | 1285ed0; 48f84e6 (places by name or share, remember/forget, a window that will not move said once; tst_activities2 - its moc error fixed in 2f0243c) |
| do not disturb | out | no public setter on Windows; Modes reads Windows' state (eec8f06) |
| a check in the Windows VM | VM only | |

Proposed note: "(2026-12-16) where their windows go: named places, shares
of the work area, on a monitor by name, remembered from the command line;
a window that will not move is said once. Windows' do not disturb cannot
be set by another app. Still to do: the Windows VM check."

### AI usage

| Clause | Status | Evidence |
|---|---|---|
| services with an API key | done | 1b1da40 (secrets store, OpenAI and Anthropic usage/cost APIs) |
| cost | done | 1b1da40 (`spent`, `currency` in aiusage/1.1) |
| plan limits | done | 1b1da40, 810c56a (`limits`, `limitPercent`, Codex's rate limits as percent) |
| Codex versions before "token_usage_record" | done | 810c56a: not counted (could count twice), said as too old, their limits still shown |
| a check on Windows | VM only | |

Proposed note: "(2026-12-16) aiusage/1.1: cost and plan limits, the
OpenAI and Anthropic usage APIs with keys in the secrets store (never on
battery, at most once a minute when asked), Codex's limits as percentages;
an older Codex is said to be too old instead of counted twice. Still to
do: the Windows VM check."

### Command palette

| Clause | Status | Evidence |
|---|---|---|
| command plugins adding their own results | done | 11e68a1; a time budget for their search e49d0e1 |
| background jobs with a notification | done | 11e68a1 (Jobs, Shell.startJob) |
| remote hosts | done | 1803137, Hyper-V 07826dc |

Proposed note: "(2026-12-11) command plugins with their own results (on a
time budget), background jobs with a notice, remote hosts. Still to do:
the Windows VM check."

### Presets made of parts

| Clause | Status | Evidence |
|---|---|---|
| shortcuts as a part | done | d812da0 |

Proposed note: "(2026-12-16) the keys as a third part: saved with the
desktop, tried on trial, keys the shell refuses named, the policy wins.
Still to do: the Windows VM check."

### Safe apply

| Clause | Status | Evidence |
|---|---|---|
| the bars moved to another monitor | done | adc882d, e48119d |
| the monitors' arrangement | done | e48119d: the trial counts once Windows' arrangement settles; an unplugged monitor sends it back |

Proposed note: "(2026-12-16) a bar moved to another monitor goes on trial
on that monitor; the trial waits for the arrangement to settle and goes
back if a monitor it is about is unplugged. Still to do: the Windows VM
check (now possible with a virtual second monitor)."

### Scratchpad for any window

| Clause | Status | Evidence |
|---|---|---|
| animation | done | 04eca2d (slide in and out; none when Windows' animation effects are off) |
| the bars' menu | done | 04eca2d (`core/host/qml/EditControls.qml` scratchpads menu) |

Proposed note: "(2026-12-11) slides in and out (not with animations off),
a Scratchpads menu on the bars. Still to do: the Windows VM check."

### Modes that give everything back

| Clause | Status | Evidence |
|---|---|---|
| do not disturb (read only on Windows) | done | eec8f06: Windows' notification state read and shown, never set |
| night light | out | no documented setter; the mode opens `ms-settings:nightlight` (`core/host/modes.cpp`) |
| pausing the widgets' polling | done | eec8f06: Shell.quiet and the "quiet" interest |
| the Windows VM check (High performance on Modern Standby) | VM only | |

Proposed note: "(2026-12-11) Game asks for quiet (widgets' downloads and
polling wait); Windows' do not disturb and night light are read or opened,
never set (no documented way). Still to do: the Windows VM check (High
performance may not exist on Modern Standby machines)."

### Bug report bundle

| Clause | Status | Evidence |
|---|---|---|
| a keyboard shortcut | done | 8ba776a: Ctrl+Alt+Shift+B (`bug show`) |
| the Windows VM check | VM only | summary.txt fields added in f254654 |

Proposed note: "(2026-12-16) Ctrl+Alt+Shift+B saves a report and opens
its folder; summary.txt on top has what the issue form asks. Still to do:
the Windows VM check."

### freedesktop.org standards on Windows

| Sub-item | Clause | Status | Evidence |
|---|---|---|---|
| Icon themes | the panels | done | 89c19cc |
| Icon themes | Windows VM check (bsdtar, .tar.xz) | VM only | |
| Sound themes | the volume step | done | 89c19cc (`Shell.playSound("audio-volume-change")` in the volume widget) |
| Sound themes | Windows VM check | VM only | |
| Desktop entries | pins | done | 89c19cc (`launcher:` pins in the apps widget) |
| Desktop entries | Windows VM check | VM only | |
| Cursor themes | Windows VM check | VM only | |

Proposed notes: icon themes "(2026-12-11) in the panels too. Still to do:
the Windows VM check (bsdtar and .tar.xz)."; sound themes "(2026-12-11)
the volume step. Still to do: the Windows VM check."; desktop entries
"(2026-12-11) as pins in the apps widget. Still to do: the Windows VM
check."; cursor themes unchanged.

### Profiles that switch themselves

| Clause | Status | Evidence |
|---|---|---|
| the Windows VM check (network rule not compiled on Windows) | VM only | 4ecd527 is in d86376a, which MSVC compiled in VM run 19: compiled now, not yet checked |

Proposed note: replace the parenthesis with "(the network rule compiles on
Windows since VM run 19; not yet checked there)".

## 0.6 - at work

| Item | Clause | Status | Evidence / reason |
|---|---|---|---|
| Next meeting | TZID | done | ical.js + timezones (61bd8c1), WKST and Outlook's UTC names 8ba776a |
| Next meeting | OAuth calendars | out | needs registered client ids |
| Next meeting | a shortcut for the mute | done | 8ba776a: Ctrl+Alt+Shift+M |
| Password expiry | the Windows VM check | VM only | needs a domain; the VM has none (docs/known-limits.md) |
| Password expiry | fine-grained password policies | written, not run in a domain | msDS-UserPasswordExpiryTimeComputed, else msDS-ResultantPSO, else maxPwdAge; last answer kept "as of" (tst_keyboard2) |
| Where my day went | checking it in the Windows VM | VM only | |
| Where my day went | Linux | out | no general way on Wayland |
| Presentation | checking it in the Windows VM | done | 2026-12-22, live: no message box on a PC without a battery, the user's own presentation settings left on, screen saver, timer, crash; a duplicated screen not (one screen in the VM) |
| Presentation | the shell's own notifications | done | `core/host/notices.cpp:229`: any active mode keeps the shell's notices back (2f3adaf made tray balloons notices) |
| Presentation | a projector that extends the desktop | partly | profiles match a screen by name and the screen count; no built-in rule for an extended projector |
| This machine at a glance | building and checking the Windows side | VM only | compiled since run 13 (fb89236) |
| Environment tag | the Windows side | VM only | |
| Remote hosts | Hyper-V VMs | done | 07826dc |
| Remote hosts | checking it in the Windows VM | VM only | |
| Deployment | the MSI | out | docs/deployment.md: the Store package only, no MSI (the GitHub zip for the rest) |
| Deployment | the registry side in the Windows VM | done | 2026-12-22, live (both hives, live changes, the Group Policy editor) and tst_deployment; open: a real domain or Intune |
| Kiosk mode | checking it in the Windows VM | done | 2026-12-22, live and tst_kiosk; open: with a standard account and Windows' policies set |

Proposed notes:

- Next meeting: "(2026-12-16) Outlook's time zones (Windows names, its
  UTC), WKST, a date-only EXDATE; Ctrl+Alt+Shift+M mutes the microphone for
  every app. Still to do: OAuth calendars (need registered client ids), the
  Windows VM check."
- Password expiry: "Still to do: fine-grained password policies; checking
  it needs a domain (not in the test VM)."
- Presentation: "(2026-12-16) the shell's own notices wait while a mode is
  on. Still to do: a built-in rule for a projector that extends the
  desktop (a screen-name rule does it by hand), the Windows VM check."
- Remote hosts: "(2026-12-11) Hyper-V machines, when the user may list
  them. Still to do: the Windows VM check."
- Deployment: "No MSI: the Store package for managed machines, the GitHub
  zip otherwise (docs/deployment.md). Still to do: the registry side in the
  Windows VM."

## 0.8 - polish

| Item | Clause | Status | Evidence |
|---|---|---|---|
| Lightness shown with numbers | the method and tooling | partly | 3d60e74: tools/measure-windows.ps1 and the method in docs/lightness.md; no numbers measured (the VM never counts) |
| Plugin index | installing and removing plugins | done | `ushellnt install` / `remove`, the panel's add, remove and "Put back" (before 2026-12-16) |
| Plugin index | an online index to browse | out | Store policy 10.2.2 (store-compliance row #23) |
| Plugin index | switching without a restart | done | 08bbf70 (one case left: a service off since start-up needs a restart for widgets that asked while it was off) |
| First start | permissions plugins asked for in "missing" | done | 0a867b3, 8e56848 |
| First start | the Windows VM check | done | 2026-12-22, live with empty settings (ROADMAP.md, 0.8) |

Proposed notes:

- Lightness: "(2026-12-16) the method (docs/lightness.md) and
  tools/measure-windows.ps1: after the services answer, 5 min settled, 10
  min sampled, 3 runs, every shell on one machine. Still to do: measuring
  on a real machine and publishing the files."
- Plugin index: "(2026-12-16) switching takes effect at once (a service
  that was off since start-up still waits for a restart for the widgets
  that asked while it was off). No online index: the Store refuses
  downloaded code (10.2.2). Still to do: the Windows VM check."
- First start: "(2026-12-16) "What is missing" also lists Windows privacy
  switches, keys a plugin needs, blocked addresses and plugins turned off
  by policy, each with the place to fix it; About says how to get Windows'
  taskbar back. Still to do: the Windows VM check."

## 1.0 - release

| Item | Status | Evidence / what is left |
|---|---|---|
| Code signing, licences via Polar, signed auto-update | out as written | The Store signs and updates the Store edition; the GitHub edition is never signed and has no updater (decided 2026-12-11). Licences: the Store's own (`core/host/storelicence.h`), not Polar. Proposed: "Signing and updates by the Store; the GitHub zip unsigned, without an updater; the Store's licence and trial (no price model yet)." |
| Windows notifications in our notification centre | done | 18b91c5 (history, search, rules), b53828d (dismissing also removes from Action Center); VM check left |
| ARM64 build next to x64 | partly (code), VM only after a download | 6976de3: cross build, bundle, upload. Needs Qt 6.8.3 for ARM64 in the VM (a download, the user's yes) and Windows 11 on ARM for a run |
| winget (and Scoop) packages | done | 3cd9cac (GitHub edition; the Store edition via winget's msstore source); placeholders for publisher, repository, product id |
| Translations: en, pl, de, da, ru | done | i18n syncs up to 26 (6d48017); de, da and ru listings and strings best read by a native speaker |

## What is really left for 1.0

**Code (small):**

1. Whatever VM runs 21 and later still fail (run 19: 26 of 149; fixes for
   most are merged, six only gained better failure messages).
2. Fine-grained password policies (optional for 1.0: could be left as a
   known limit).
3. A built-in profile rule for an extended projector (optional).

**Checks in the Windows VM (no code missing):**

1. A green build and test run, then merging `wip/integration` into main.
2. The smoke run and the touch tour (tools/winvm/touch-tour.ps1) with the
   shell running for real.
3. A second, virtual monitor (Virtual Display Driver, approved 2026-12-16):
   screens, mixed scale, plugging, safe apply on another monitor.
4. The MSIX and the certification kit (tools/run-wack.cmd; trusting the
   test certificate in the VM is the user's call).
5. The VM-only items above (tray, Get apps, terminal, jump lists,
   activities, AI usage, modes, freedesktop themes, profiles,
   machine and tag, remotes). Done 2026-12-22: first start, kiosk,
   presentation, policy registry.
6. ARM64, after the user agrees to download Qt for ARM64.
7. Measuring lightness needs a real machine, not the VM.

**The user's steps (packaging/store/README.md, "The maintainer's
checklist"):**

1. Reserve the name µShellNT; take the identity (Name, Publisher,
   PublisherDisplay).
2. Justify runFullTrust and userNotificationListener; ask Microsoft the
   questions in docs/store-compliance.md.
3. Publish the privacy policy at a public address.
4. Choose the support e-mail and the GitHub issues address (PLACEHOLDER
   in docs/support.md and listing-en.md).
5. Have native speakers read the de, da and ru listings.
6. Screenshots for each listing; the cat icon (the SVG is a placeholder).
7. Price and trial; the age rating questionnaire; product declarations.
8. Fill the winget/Scoop placeholders (publisher, repository, Store
   product id) when publishing the GitHub edition.
9. Real hardware the VM cannot stand in for (docs/known-limits.md): a real
   GPU, battery, a touch screen, physical monitors - or ship them as known
   limits.
