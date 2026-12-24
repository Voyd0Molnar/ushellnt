# Broken plugins

Each folder here is a plugin `tools/check-plugin.py` must refuse
(`plugin-check-refuses-broken` in core/host/CMakeLists.txt). The shell never loads
them: no test's plugin roots name this folder.

| Folder | What is wrong |
|---|---|
| `bad.no-license` | no licence |
| `bad.kind` | a kind there is not |
| `bad.api` | a core API this SDK is not |
| `bad.interface` | a service there is not |
| `bad.provides` | an interface version not frozen |
| `bad.missing-qml` | a QML file that is not there |
| `bad.outside` | a path out of the folder |
| `bad.reserved` | a name Qt 6.8 reserves |
| `bad.twice` | a handler set twice |
| `bad.launch` | a link opened without the launch permission |
| `bad.network` | a host the manifest does not name |
| `bad.http` | plain http |
| `bad.command` | a command plugin with neither `commands` nor `search(query)` |
