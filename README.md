# µShellNT

**µShell, Not Taskbar.** A small-core, plugin-everything dock and menu bar for
Windows 10/11 (Linux/Wayland later), written in Qt 6 / QML.

> Status: **before the first release.** What [ROADMAP.md](ROADMAP.md) plans
> for 1.0 is written and is being tested on Windows 10 and 11 before the
> first Microsoft Store release; there is no published build yet. Details
> per feature: [core/README.md](core/README.md).

## Idea

- A **tiny core**: plugin host, service registry, screen-edge surfaces, layout,
  theme engine, a few base services and a watchdog that always gives the
  Windows taskbar back.
- **Everything else is a plugin** — the dock, the menu bar, every widget, every
  data source, every theme. Built-in widgets use exactly the same API as
  third-party ones.
- **Two bars**: a slim menu bar on top for status and widgets, a dock at the
  bottom for apps — or either one alone, or next to the Windows taskbar.
- **Themes are materials**, not colour sets: "Liquid" (translucent refracting
  glass) and "Gloss" (shiny 2000s glass) ship first, with "Deckle" (ink on
  paper), "Jig" (flat, dense, 7:1) and "Tallow" (warm, little blue) beside
  them, and plugin widgets follow whichever is active.
- **Every monitor is first-class**: its own bar, clock, tray and layout.
  The whole tray, the clock and the calendar can be on every screen —
  Windows 11 keeps the tray and the calendar on the main one only. A new
  user starts with the bar on the main screen and is asked once whether
  the others should have it too. Tray menus and app flyouts open at the
  icon that was clicked, on its own screen; any widget can be kept to the
  main screen, or to the others.
- **Runs in ring 3**: no administrator rights, no patching of Explorer or
  Windows files, so there is nothing in Windows for an update to break.
- **Light, and only said with numbers**: memory and CPU at rest are
  measured by a published method next to other shells on the same machine
  ([docs/lightness.md](docs/lightness.md)); until a number is there, no
  claim is made.
- **No adverts, nothing online unasked**: the search looks through this
  computer only, no web results, no telemetry; only a widget made for
  online data (weather, a calendar) goes out, to the hosts it names.

## Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — how the core, plugins and services fit
  together
- [ROADMAP.md](ROADMAP.md) — what comes in which version, tray first
- [docs/research/](docs/research/) — what users of other taskbar replacements
  ask for
- [sdk/schema/plugin.schema.json](sdk/schema/plugin.schema.json) — the plugin
  manifest format
- [sdk/interfaces/](sdk/interfaces/) — service interfaces (`windows/1`,
  `media/1`, `sysstats/1`, `tray/1` and the others)
- [docs/getting-started.md](docs/getting-started.md) — installing, the first
  start, replacing the taskbar, and the way back if something goes wrong
- [docs/known-limits.md](docs/known-limits.md) — what 1.0 was tested on,
  and what it was not (real graphics cards, touch screens, monitors)
- [docs/support.md](docs/support.md) — safe mode, problem reports and where
  to send them
- [docs/privacy.md](docs/privacy.md) — what goes online (only what you turn
  on) and what is kept on the computer
- [docs/system-changes.md](docs/system-changes.md) — every change the shell
  makes in Windows, and how each one is undone
- [docs/deployment.md](docs/deployment.md) — installing and configuring it
  in an organisation
- [docs/writing-widgets.md](docs/writing-widgets.md) — a widget in QML,
  tried in the sandbox (`ushellnt-sandbox`)
- [docs/lightness.md](docs/lightness.md) — how memory and CPU at rest are
  measured, and the numbers (only what is measured is claimed)
- [LICENSING.md](LICENSING.md) — what is licensed how
- [CONTRIBUTING.md](CONTRIBUTING.md) — how to contribute

## Repository layout

```
core/        plugin host, service registry, surfaces, layout, themes, guard
sdk/         manifest schema, service interfaces, headers for providers
plugins/     official plugins (providers, surfaces, widgets, panels)
themes/      official themes (liquid, gloss, deckle, jig, tallow, nacre)
tools/       build, packaging and check scripts; plugin templates
             (`ushellnt new`); VM helpers
packaging/   the Store package, the GitHub zip, Group Policy templates
i18n/        translations (en, pl, de, da, ru) and their glossaries
prototypes/  throw-away code that answers one question each (roadmap 0.0)
```

## License

The core is licensed under the [Mozilla Public License 2.0](LICENSE). See
[LICENSING.md](LICENSING.md) for plugins, templates and assets.
