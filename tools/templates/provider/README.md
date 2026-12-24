# @NAME@

A µShellNT provider (`@ID@`): native code, in a process of its own, that
publishes a **service interface** the widgets use. This one provides
`power/1.0` (the battery) as an example; change `provides` in `plugin.json`
and the class in `provider.cpp` to the service you implement.

| File | What it is |
|---|---|
| `plugin.json` | the manifest: id, version, the library, the services it provides |
| `provider.cpp` | the provider: a Qt plugin that publishes the service |
| `CMakeLists.txt` | its build, against µShellNT's SDK or inside its source tree |

## Build it

A provider is compiled against µShellNT's SDK: the headers
(`<ushellnt/provider.h>`), the frozen interfaces (`.rep` files) and
`ushellnt_add_provider()`. Use the Qt version the shell is built with
(`sdk.json` in the SDK says which; Qt refuses a plugin of another minor
version), with Qt Remote Objects.

```
cmake -S . -B build -DCMAKE_PREFIX_PATH="<Qt>;<the SDK's folder>"
cmake --build build --config Release
```

The library is written next to `plugin.json`, so this folder is the plugin:

```
ushellnt check .                 # the manifest, checked
python3 <SDK>/tools/check-plugin.py .   # the same and the code: permissions, words, Qt 6.8
ushellnt dev .                   # loaded into the running shell, again on every change
ushellnt install .               # added for good
```

The SDK comes from a µShellNT build: `cmake --install <build> --component sdk
--prefix <folder>`. Inside µShellNT's source tree the folder builds too:
put it into `plugins/` and build the tree.

## Services and versions

- Each interface is a frozen `.rep` file, `sdk/interfaces/<name>_<major>_<minor>.rep`.
  A released file never changes: a new minor version is a new file, and a
  provider publishes every minor version it supports.
- When several providers offer a service, the highest `priority` wins. The
  official ones use 100; this template says 0, so it is used only where
  nothing else provides the service. To try it over the official one, turn
  that one off in the plugin index, or raise the priority above 100 (a
  provider meant to replace the official one on the machines it fits).
- A new interface (a service nobody provides yet) is a change to the SDK:
  propose its `.rep` file to µShellNT first.

## Trust

Native plugins have full trust: the process isolation protects the shell's
stability, not the computer. The plugin index lists third-party native
plugins only after a review, and their binaries must be signed. Still,
`permissions` in `plugin.json` says what it does (network hosts, programs it
runs), and users see that in plain words.

## Next

- `docs/plugin-api.md` in µShellNT's source: the API and what is stable.
- Set `license` in `plugin.json` to the licence you chose (an SPDX id).
  This template is CC0-1.0: what you make from it is yours.
