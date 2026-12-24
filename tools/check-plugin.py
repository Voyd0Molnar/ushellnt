#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Check a µShellNT plugin folder offline, before the shell sees it.

Part of the plugin SDK (installed as <sdk>/tools/check-plugin.py, next to
check-sources.py, whose QML rules it uses). Needs Python 3.9 and nothing
else; with the 'jsonschema' package installed the manifest is checked by it,
else by the small validator below (the keywords plugin.schema.json uses).

What `ushellnt check` reads, plus what only the code shows:
- plugin.json against sdk/schema/plugin.schema.json;
- the core API range ("api") includes this SDK's core API;
- every service in provides/requires/optional, and every Services.get()
  in the code, is a frozen interface this SDK has (sdk/interfaces);
- the files the manifest names exist inside the folder;
- the code uses only the permissions the manifest asks for (launching,
  programs, other apps' windows, secrets, the hosts it reaches over the
  network - HTTPS only);
- QML: names Qt 6.8 reserves, a signal handler set twice (both break the
  file on the shell's Qt), colours written out instead of Theme tokens,
  popups made with createObject and never destroyed, words shown to people
  without qsTr().

  python3 check-plugin.py <folder>...     ok / problem / warning per line,
                                          exit 1 when there is a problem
  python3 check-plugin.py --strict ...    warnings count as problems
  python3 check-plugin.py --official ...  ids in ushellnt.* are fine
                                          (the shell's own plugins)
  python3 check-plugin.py --expect-problem <folder>...
                                          exit 0 only if every folder has a
                                          problem, the one its
                                          expected-problem.txt names (the
                                          broken samples' test)
  python3 check-plugin.py --self-test
"""

import importlib.util
import json
import pathlib
import re
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent


# --- where the SDK is --------------------------------------------------------

class Sdk:
    """The installed SDK (<sdk>/tools/check-plugin.py, <sdk>/sdk.json) or a
    µShellNT source tree (tools/check-plugin.py, sdk/)."""

    def __init__(self, here=HERE):
        if (here.parent / "sdk.json").is_file():
            root = here.parent
            info = json.loads((root / "sdk.json").read_text(encoding="utf-8"))
            self.api = tuple(int(x) for x in info["api"].split("."))
            self.schema_dir = root / "schema"
            self.interface_dir = root / "interfaces"
        else:
            repo = here.parent
            header = (repo / "core/host/manifest.h").read_text(encoding="utf-8")
            self.api = tuple(int(re.search(r"kApi%s = ([0-9]+)" % part, header).group(1))
                             for part in ("Major", "Minor", "Patch"))
            self.schema_dir = repo / "sdk/schema"
            self.interface_dir = repo / "sdk/interfaces"
        self.schema = json.loads((self.schema_dir / "plugin.schema.json").read_text(encoding="utf-8"))
        self.interfaces = {}  # name -> {major: {minor, ...}}
        for rep in self.interface_dir.glob("*.rep"):
            m = re.fullmatch(r"([a-z][a-z0-9]*)_([0-9]+)_([0-9]+)\.rep", rep.name)
            if m:
                self.interfaces.setdefault(m.group(1), {}).setdefault(int(m.group(2)), set()).add(int(m.group(3)))


def load_rules():
    """check-sources.py's QML rules (the same file the repository's lint runs)."""
    sys.dont_write_bytecode = True  # no __pycache__ in the SDK's or the author's folders
    spec = importlib.util.spec_from_file_location("ushellnt_check_sources", HERE / "check-sources.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# --- the manifest's schema ---------------------------------------------------

class MiniValidator:
    """The JSON Schema keywords plugin.schema.json uses (draft 2020-12), for
    machines without the jsonschema package. 'format' is not checked."""

    TYPES = {
        "object": lambda v: isinstance(v, dict),
        "array": lambda v: isinstance(v, list),
        "string": lambda v: isinstance(v, str),
        "boolean": lambda v: isinstance(v, bool),
        "integer": lambda v: isinstance(v, int) and not isinstance(v, bool),
        "number": lambda v: isinstance(v, (int, float)) and not isinstance(v, bool),
        "null": lambda v: v is None,
    }

    def __init__(self, schema):
        self.root = schema

    def errors(self, value):
        out = []
        self._check(value, self.root, [], out)
        return out

    def _resolve(self, ref):
        if not ref.startswith("#/"):
            raise ValueError("only local $ref: " + ref)
        node = self.root
        for part in ref[2:].split("/"):
            node = node[part.replace("~1", "/").replace("~0", "~")]
        return node

    def _valid(self, value, schema):
        out = []
        self._check(value, schema, [], out)
        return not out

    def _check(self, v, s, path, out):
        if s is True or s is None:
            return
        if s is False:
            out.append((path, "not allowed here"))
            return
        if "$ref" in s:
            self._check(v, self._resolve(s["$ref"]), path, out)
        t = s.get("type")
        if t is not None:
            kinds = t if isinstance(t, list) else [t]
            if not any(self.TYPES[k](v) for k in kinds):
                out.append((path, f"{json.dumps(v)[:60]} is not of type {' or '.join(kinds)}"))
                return
        if "const" in s and v != s["const"]:
            out.append((path, f"{json.dumps(v)[:60]} is not {json.dumps(s['const'])}"))
        if "enum" in s and v not in s["enum"]:
            out.append((path, f"{json.dumps(v)[:60]} is not one of {s['enum']}"))
        if isinstance(v, str):
            if "pattern" in s and not re.search(s["pattern"], v):
                out.append((path, f"{v!r} does not match {s['pattern']!r}"))
            if "minLength" in s and len(v) < s["minLength"]:
                out.append((path, f"{v!r} is shorter than {s['minLength']}"))
            if "maxLength" in s and len(v) > s["maxLength"]:
                out.append((path, f"{v[:40]!r}... is longer than {s['maxLength']}"))
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            if "minimum" in s and v < s["minimum"]:
                out.append((path, f"{v} is less than {s['minimum']}"))
            if "maximum" in s and v > s["maximum"]:
                out.append((path, f"{v} is more than {s['maximum']}"))
        if isinstance(v, list):
            if "minItems" in s and len(v) < s["minItems"]:
                out.append((path, f"needs at least {s['minItems']} item(s)"))
            if s.get("uniqueItems"):
                seen = []
                for item in v:
                    if item in seen:
                        out.append((path, f"{json.dumps(item)[:60]} is there twice"))
                    seen.append(item)
            if "items" in s:
                for i, item in enumerate(v):
                    self._check(item, s["items"], path + [i], out)
        if isinstance(v, dict):
            for key in s.get("required", []):
                if key not in v:
                    out.append((path, f"'{key}' is a required property"))
            if "minProperties" in s and len(v) < s["minProperties"]:
                out.append((path, f"needs at least {s['minProperties']} key(s)"))
            props = s.get("properties", {})
            for key, item in v.items():
                if "propertyNames" in s:
                    self._check(key, s["propertyNames"], path + [key], out)
                if key in props:
                    self._check(item, props[key], path + [key], out)
                elif "additionalProperties" in s:
                    extra = s["additionalProperties"]
                    if extra is False:
                        out.append((path, f"unknown key '{key}'"))
                    else:
                        self._check(item, extra, path + [key], out)
        for sub in s.get("allOf", []):
            self._check(v, sub, path, out)
        if "oneOf" in s:
            n = sum(1 for sub in s["oneOf"] if self._valid(v, sub))
            if n != 1:
                out.append((path, f"{json.dumps(v)[:60]} matches {n} of the allowed forms, not one"))
        if "not" in s and self._valid(v, s["not"]):
            out.append((path, f"{json.dumps(v)[:60]} is a form that is not allowed"))
        if "if" in s and self._valid(v, s["if"]):
            if "then" in s:
                self._check(v, s["then"], path, out)
        elif "if" in s and "else" in s:
            self._check(v, s["else"], path, out)


def schema_errors(schema, data):
    """(where, message) for each way `data` breaks the schema."""
    try:
        import jsonschema
    except ImportError:
        return [("/".join(str(p) for p in path) or "(root)", msg) for path, msg in MiniValidator(schema).errors(data)]
    validator = jsonschema.Draft202012Validator(schema)
    return [("/".join(str(p) for p in e.absolute_path) or "(root)", e.message)
            for e in sorted(validator.iter_errors(data), key=lambda e: list(e.absolute_path))]


# --- versions (core/host/manifest.cpp, rangeIncludes) -------------------------

def parse_version(text):
    m = re.fullmatch(r"(\d+)(?:\.(\d+))?(?:\.(\d+))?", text.strip())
    if not m:
        return None
    parts = len([g for g in m.groups() if g is not None])
    return tuple(int(g or 0) for g in m.groups()), parts


def comparator_includes(item, version):
    for op in (">=", "<=", ">", "<", "="):
        if item.startswith(op):
            p = parse_version(item[len(op):])
            if not p:
                return False
            bound = p[0]
            return {">=": version >= bound, "<=": version <= bound, ">": version > bound,
                    "<": version < bound, "=": version == bound}[op]
    if item[:1] in ("^", "~"):
        p = parse_version(item[1:])
        if not p or p[0] > version:
            return False
        (major, minor, patch), parts = p
        if item[0] == "~":
            return version[0] == major if parts == 1 else version[:2] == (major, minor)
        if major > 0 or parts == 1:
            return version[0] == major
        if minor > 0 or parts == 2:
            return version[0] == 0 and version[1] == minor
        return version == (0, 0, patch)
    p = parse_version(item)
    return bool(p) and p[0] == version


def range_includes(rng, version):
    items = rng.split()
    return 0 < len(items) <= 2 and all(comparator_includes(i, version) for i in items)


# --- the code ------------------------------------------------------------------

# What a call needs (docs/plugin-api.md, "Permissions"). The windows service's
# calls only count in a plugin that names that service: elsewhere minimize()
# and place() are some other object's. A heuristic, not a proof: the shell
# itself checks every call when it is made.
LAUNCH_CALLS = re.compile(r"\b(Qt\.openUrlExternally|\.launch|\.launchElevated|"
                          r"\.launchWithFiles|\.runTask)\s*\(")
PROCESS_CALLS = re.compile(r"\b(Command\.run|Command\.runScript|Shell\.startJob|Shell\.stopJob)\s*\(")
# A lowercase receiver: the service's object in a property or variable
# (ControlCenter.setHidden(), a singleton of the shell's, is not it).
WINDOW_CALLS = re.compile(r"(?<![\w.])[a-z_]\w*(?:\.[a-z_]\w*)*\.(minimize|maximize|place|setHidden|slideIn|slideAway|"
                          r"clickThumbButton|terminate)\s*\(")
# Secrets' calls; a SecretsForm in a widget's settings is the core's page
# and may show the secrets of the providers the widget requires.
# A command plugin's entry that becomes a background job ({ job: { ... } }):
# the palette runs it through Shell.startJob, which needs "processes" - but
# for { timer: seconds }, which runs nothing.
COMMAND_JOB = re.compile(r"(?<![\w.])(job)\s*:\s*(?:\{(?!\s*timer\s*:)|Qt\.platform)")
# What makes a command plugin's root object one: its entries or its search.
COMMAND_API = re.compile(r"\bproperty\s+var\s+commands\b|\bfunction\s+search\s*\(")
SECRET_USE = re.compile(r"\b(Secrets\.(?:set|forget|fields|keepersFor))\s*\(")
NETWORK_USE = re.compile(r"\bXMLHttpRequest\b")
URL_LITERAL = re.compile(r"""(["'`])(https?)://([A-Za-z0-9.-]+)""")
SERVICE_GET = re.compile(r"""\bServices\.get\(\s*["']([a-z][a-z0-9-]*)["']\s*,\s*([0-9]+)""")
# Words people read, given as a plain literal: the shell cannot translate them.
SHOWN_TEXT = re.compile(r"""^\s*(?:text|title|placeholderText|ToolTip\.text|Accessible\.name|Accessible\.description|label)"""
                        r"""\s*:\s*(["'])((?:(?!\1).)*[A-Za-z]{2}(?:(?!\1).)*)\1\s*(?:;|$|//)""")


def host_allowed(host, patterns):
    host = host.lower()
    for p in patterns:
        if p.startswith("*."):
            if host.endswith(p[1:]) and host != p[2:]:
                return True
        elif host == p:
            return True
    return False


def code_files(folder):
    return sorted(p for p in folder.rglob("*") if p.suffix in (".qml", ".js", ".mjs") and p.is_file())


class Result:
    def __init__(self, folder):
        self.folder = folder
        self.problems = []
        self.warnings = []
        self.asks = []

    def problem(self, text):
        self.problems.append(text)

    def warn(self, text):
        self.warnings.append(text)


def check_folder(folder, sdk, rules, official=False):
    r = Result(folder)
    manifest_path = folder / "plugin.json"
    if not manifest_path.is_file():
        r.problem("no plugin.json")
        return r
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (json.JSONDecodeError, UnicodeDecodeError) as e:
        r.problem(f"plugin.json is not JSON: {e}")
        return r
    if not isinstance(data, dict):
        r.problem("plugin.json is not a JSON object")
        return r

    for where, msg in schema_errors(sdk.schema, data):
        r.problem(f"plugin.json: {where}: {msg}")

    pid = data.get("id", "")
    if isinstance(pid, str):
        if folder.name != pid:
            r.warn(f"the folder is called \"{folder.name}\": name it after the id, \"{pid}\"")
        if pid.startswith("ushellnt.") and not official:
            r.problem("ids in ushellnt.* are for the plugins that come with µShellNT: pick your own, e.g. myname."
                      + pid[len("ushellnt."):])

    api = data.get("api")
    if isinstance(api, str) and not range_includes(api, sdk.api):
        r.problem(f"api \"{api}\" does not include this SDK's core API {'.'.join(map(str, sdk.api))}")

    # Services.
    declared = {}
    for key in ("requires", "optional"):
        ranges = data.get(key, {})
        if isinstance(ranges, dict):
            for name, rng in ranges.items():
                declared[name] = rng
                majors = sdk.interfaces.get(name)
                if not majors:
                    r.problem(f"{key}: there is no service \"{name}\" (sdk/interfaces)")
                elif isinstance(rng, str) and not any(range_includes(rng, (m, max(v), 0)) for m, v in majors.items()):
                    r.problem(f"{key}: \"{name}\": \"{rng}\" includes none of its versions ({', '.join(f'{m}.{max(v)}' for m, v in sorted(majors.items()))})")
    for p in data.get("provides", []) if isinstance(data.get("provides"), list) else []:
        if not isinstance(p, dict):
            continue
        name, version = p.get("service", ""), str(p.get("version", ""))
        m = re.fullmatch(r"([0-9]+)\.([0-9]+)", version)
        if m and int(m.group(2)) not in sdk.interfaces.get(name, {}).get(int(m.group(1)), set()):
            r.problem(f"provides {name}/{version}: there is no frozen interface sdk/interfaces/{name}_{m.group(1)}_{m.group(2)}.rep")

    # Files the manifest names.
    def must_exist(where, rel):
        if not isinstance(rel, str) or not rel:
            return
        if pathlib.PurePath(rel).is_absolute() or ".." in re.split(r"[/\\]", rel):
            r.problem(f"{where}: \"{rel}\" must be a path inside the plugin's folder")
        elif not (folder / rel).exists():
            r.problem(f"{where}: \"{rel}\" does not exist")

    entry = data.get("entry", {}) if isinstance(data.get("entry"), dict) else {}
    for key in ("qml", "tokens", "translations"):
        must_exist(f"entry.{key}", entry.get(key))
    widget = data.get("widget", {}) if isinstance(data.get("widget"), dict) else {}
    must_exist("widget.popover", widget.get("popover"))
    for card in data.get("cards", []) if isinstance(data.get("cards"), list) else []:
        if isinstance(card, dict):
            must_exist(f"cards/{card.get('id')}", card.get("qml"))
    library = entry.get("library")
    # The shell's own providers are built beside the program, not the manifest.
    if isinstance(library, str) and library and not official:
        names = (f"{library}.dll", f"lib{library}.so", f"lib{library}.dylib")
        if not any((folder / n).exists() for n in names):
            r.warn(f"entry.library: no {library}.dll / lib{library}.so next to plugin.json yet (build it first)")

    # Permissions.
    perms = data.get("permissions", {}) if isinstance(data.get("permissions"), dict) else {}
    hosts = [h for h in perms.get("network", []) if isinstance(h, str)]
    for h in hosts:
        r.asks.append(f"connect to {h}")
    for key, words in (("secrets", "keep its own secrets (API keys, tokens)"),
                       ("launch", "open apps, files and web pages"),
                       ("windows", "close, move and hide other apps' windows"),
                       ("processes", "run programs and read their output")):
        if perms.get(key) is True:
            r.asks.append(words)

    uses_windows_service = "windows" in declared
    is_command = data.get("kind") == "command"
    used = {}
    for path in code_files(folder):
        rel = path.relative_to(folder).as_posix()
        try:
            text = path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            r.problem(f"{rel}: not UTF-8")
            continue
        code = rules.qml_strip(text)  # comments and string insides blanked, same positions

        def line_at(pos):
            return text.count("\n", 0, pos) + 1

        for pattern, perm in ((LAUNCH_CALLS, "launch"), (PROCESS_CALLS, "processes"), (SECRET_USE, "secrets")):
            for m in pattern.finditer(code):
                used.setdefault(perm, f"{rel}:{line_at(m.start())} {m.group(1).lstrip('.')}")
        if is_command:
            for m in COMMAND_JOB.finditer(code):
                used.setdefault("processes", f"{rel}:{line_at(m.start())} a background job")
        if uses_windows_service:
            own = set(re.findall(r"\bfunction\s+(\w+)\s*\(", code))  # root.setHidden(): its own function
            for m in WINDOW_CALLS.finditer(code):
                if m.group(1) in own:
                    continue
                used.setdefault("windows", f"{rel}:{line_at(m.start())} {m.group(1)}")
                if m.group(1) == "terminate":
                    used.setdefault("processes", f"{rel}:{line_at(m.start())} terminate (ends a process)")
        if NETWORK_USE.search(code):
            reached = []
            for m in URL_LITERAL.finditer(text):
                if code[m.start()] != m.group(1):
                    continue  # in a comment
                if m.group(2) == "http":
                    r.problem(f"{rel}:{line_at(m.start())}: http://{m.group(3)}: the shell allows HTTPS only")
                reached.append((m.group(3), line_at(m.start())))
            for host, ln in reached:
                if not host_allowed(host, hosts):
                    r.problem(f"{rel}:{ln}: reaches {host}, which permissions.network does not name")
            if not reached and not hosts:
                r.problem(f"{rel}: uses XMLHttpRequest, and permissions.network names no host")
        for m in SERVICE_GET.finditer(text):
            if code[m.start()] == " ":
                continue  # in a comment
            name, major = m.group(1), int(m.group(2))
            ln = line_at(m.start())
            if major not in sdk.interfaces.get(name, {}):
                r.problem(f"{rel}:{ln}: Services.get(\"{name}\", {major}): this SDK has no {name}/{major}")
            elif name not in declared:
                r.warn(f"{rel}:{ln}: uses the service \"{name}\" without naming it in requires or optional")

        if path.suffix == ".qml":
            for ln, word in rules.qml_reserved_names(text):
                r.problem(f"{rel}:{ln}: \"{word}\" as a name: Qt 6.8 (the shell's Qt) reserves it and the file does not load")
            for ln, name, first in rules.qml_twice_handled(text):
                r.problem(f"{rel}:{ln}: {name} set twice in one object (first on line {first}): the file does not load")
            for ln, literal in rules.qml_hex_colours(text):
                r.warn(f"{rel}:{ln}: the colour {literal} written out: use a Theme token, so themes and high contrast reach it")
            for ln, name, call in rules.qml_popups_kept(text):
                r.warn(f"{rel}:{ln}: {name}.createObject(...).{call}() is never destroyed: add onClosed: destroy()")
            for n, line in enumerate(text.split("\n"), 1):
                m = SHOWN_TEXT.match(line)
                # Not words: an address to fill in, sample code, symbols.
                if m and not re.match(r"(?i)https?:|www\.", m.group(2)) and not re.search(r"[{};=<>]", m.group(2)):
                    r.warn(f"{rel}:{n}: \"{m.group(2)[:40]}\" shown as it is: qsTr(\"…\") lets it be translated")

    # A command plugin: the palette reads its root object's `commands` and
    # calls its `search(query)`; with neither it adds nothing.
    qml_entry = entry.get("qml")
    if is_command and isinstance(qml_entry, str) and (folder / qml_entry).is_file():
        try:
            entry_code = rules.qml_strip((folder / qml_entry).read_text(encoding="utf-8"))
        except UnicodeDecodeError:
            entry_code = ""
        if not COMMAND_API.search(entry_code):
            r.problem(f"{qml_entry}: a command plugin needs \"property var commands\" or \"function search(query)\" "
                      "on its root object, or the palette shows nothing of it")

    for perm, where in sorted(used.items()):
        if perms.get(perm) is not True:
            r.problem(f"{where}: needs permissions.{perm}, which plugin.json does not ask for (the shell refuses the call)")
    return r


def report(results, strict=False):
    clean = True
    for r in results:
        shown = str(r.folder)
        if not r.problems and not (strict and r.warnings):
            print(f"ok       {shown}")
        for p in r.problems:
            print(f"problem  {shown}: {p}")
        for w in r.warnings:
            print(f"{'problem ' if strict else 'warning '} {shown}: {w}")
        for a in r.asks:
            print(f"  asks to {a}")
        clean = clean and not r.problems and not (strict and r.warnings)
    return clean


# --- --self-test ---------------------------------------------------------------

GOOD_MANIFEST = {
    "manifest": 1, "id": "test.good", "name": "Good", "version": "0.1.0", "api": "^0.1",
    "license": "MPL-2.0", "kind": "widget", "entry": {"qml": "Widget.qml"},
    "widget": {"sizes": ["1x1"]},
    "permissions": {"network": [], "secrets": False, "launch": False, "processes": False,
                    "windows": False, "files": [], "system": []},
}
GOOD_QML = """import QtQuick
import UShellNT
import UShellNT.Theme

Item {
    // A comment may say Qt.openUrlExternally("https://example.com") and #ff0000.
    Text {
        text: qsTr("Hello")
        color: Theme.colors.text
    }
}
"""

COMMAND_MANIFEST = {"kind": "command", "entry": {"qml": "Commands.qml"}, "widget": None}
COMMAND_QML = """import QtQuick

QtObject {
    property string pluginId
    property var commands: []
    function search(query) {
        return query === "hi" ? [{ id: "hi", title: qsTr("Hello"), run: () => {} }] : []
    }
}
"""

# (what, manifest changes, files, a piece of the expected problem or None, a piece of an expected warning or None)
SELF_TESTS = [
    ("a clean widget", {}, {"Widget.qml": GOOD_QML}, None, None),
    ("a link opened without launch", {}, {"Widget.qml": GOOD_QML.replace(
        "color: Theme.colors.text", "color: Theme.colors.text\n        TapHandler { onTapped: Qt.openUrlExternally(\"https://example.com\") }")},
     "needs permissions.launch", None),
    ("the same with launch", {"permissions": dict(GOOD_MANIFEST["permissions"], launch=True)}, {"Widget.qml": GOOD_QML.replace(
        "color: Theme.colors.text", "color: Theme.colors.text\n        TapHandler { onTapped: Qt.openUrlExternally(\"https://example.com\") }")},
     None, None),
    ("a program run without processes", {}, {"Widget.qml": GOOD_QML.replace(
        "color: Theme.colors.text", "color: Theme.colors.text\n        Component.onCompleted: Command.run(\"whoami\")")},
     "needs permissions.processes", None),
    ("a host it does not name", {"permissions": dict(GOOD_MANIFEST["permissions"], network=["api.example.com"])},
     {"Widget.qml": GOOD_QML.replace("color: Theme.colors.text", "color: Theme.colors.text\n        function load() {\n"
                                     "            const x = new XMLHttpRequest()\n            x.open(\"GET\", \"https://other.example.org/v1\")\n        }")},
     "reaches other.example.org", None),
    ("a host it names, by a wildcard", {"permissions": dict(GOOD_MANIFEST["permissions"], network=["*.example.com"])},
     {"Widget.qml": GOOD_QML.replace("color: Theme.colors.text", "color: Theme.colors.text\n        function load() {\n"
                                     "            const x = new XMLHttpRequest()\n            x.open(\"GET\", \"https://api.example.com/v1\")\n        }")},
     None, None),
    ("plain http", {"permissions": dict(GOOD_MANIFEST["permissions"], network=["api.example.com"])},
     {"Widget.qml": GOOD_QML.replace("color: Theme.colors.text", "color: Theme.colors.text\n        function load() {\n"
                                     "            const x = new XMLHttpRequest()\n            x.open(\"GET\", \"http://api.example.com/v1\")\n        }")},
     "HTTPS only", None),
    ("a name Qt 6.8 reserves", {}, {"Widget.qml": GOOD_QML.replace(
        "color: Theme.colors.text", "color: Theme.colors.text\n        function short(n) { return n }")},
     "Qt 6.8", None),
    ("a handler set twice", {}, {"Widget.qml": GOOD_QML.replace(
        "color: Theme.colors.text", "color: Theme.colors.text\n        Component.onCompleted: {}\n        Component.onCompleted: {}")},
     "set twice", None),
    ("a colour written out", {}, {"Widget.qml": GOOD_QML.replace("color: Theme.colors.text", "color: \"#ff0000\"")},
     None, "Theme token"),
    ("words without qsTr", {}, {"Widget.qml": GOOD_QML.replace("text: qsTr(\"Hello\")", "text: \"Hello there\"")},
     None, "qsTr"),
    ("no licence", {"license": None}, {"Widget.qml": GOOD_QML}, "license", None),
    ("an api this SDK is not", {"api": "^9.0"}, {"Widget.qml": GOOD_QML}, "does not include", None),
    ("a service there is not", {"requires": {"teleport": "^1"}}, {"Widget.qml": GOOD_QML}, "no service \"teleport\"", None),
    ("a QML file that is not there", {"entry": {"qml": "Missing.qml"}}, {"Widget.qml": GOOD_QML}, "does not exist", None),
    ("an id of the shell's", {"id": "ushellnt.widget.mine"}, {"Widget.qml": GOOD_QML}, "ushellnt.*", None),
    ("an unknown key", {"colour": "red"}, {"Widget.qml": GOOD_QML}, "colour", None),
    ("a command plugin that searches", COMMAND_MANIFEST, {"Commands.qml": COMMAND_QML}, None, None),
    ("a command plugin with neither commands nor search", COMMAND_MANIFEST,
     {"Commands.qml": COMMAND_QML.replace("function search(query)", "function look(query)")
                                 .replace("property var commands: []", "property var entries: []")},
     "property var commands", None),
    ("a command plugin's job without processes", COMMAND_MANIFEST,
     {"Commands.qml": COMMAND_QML.replace("property var commands: []",
                                          "property var commands: [{ id: \"df\", title: qsTr(\"Disks\"), job: { script: \"df\" } }]")},
     "needs permissions.processes", None),
    ("a command plugin's timer without processes", COMMAND_MANIFEST,
     {"Commands.qml": COMMAND_QML.replace("property var commands: []",
                                          "property var commands: [{ id: \"tea\", title: qsTr(\"Tea\"), job: { timer: 180 } }]")},
     None, None),
]


def self_test():
    sdk = Sdk()
    rules = load_rules()
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for i, (what, changes, files, problem, warning) in enumerate(SELF_TESTS):
            data = dict(GOOD_MANIFEST)
            for key, value in changes.items():
                if value is None:
                    data.pop(key, None)
                else:
                    data[key] = value
            folder = pathlib.Path(tmp) / f"case{i}" / data.get("id", "test.good")
            folder.mkdir(parents=True)
            (folder / "plugin.json").write_text(json.dumps(data, indent=2), encoding="utf-8")
            for name, text in files.items():
                (folder / name).write_text(text, encoding="utf-8")
            r = check_folder(folder, sdk, rules)
            ok = True
            if problem is None and r.problems:
                ok = False
            if problem is not None and not any(problem in p for p in r.problems):
                ok = False
            if warning is not None and not any(warning in w for w in r.warnings):
                ok = False
            if warning is None and problem is None and r.warnings:
                ok = False
            print(f"{'ok  ' if ok else 'FAIL'} {what}")
            if not ok:
                failed += 1
                for p in r.problems:
                    print(f"       problem: {p}")
                for w in r.warnings:
                    print(f"       warning: {w}")
    # The ranges, as core/host/manifest.cpp reads them (tst_core's rows).
    for rng, version, expected in (("^0.1", (0, 1, 9), True), ("^0.1", (0, 2, 0), False), ("~1", (1, 5, 0), True),
                                   ("~1.2.3", (1, 2, 2), False), (">=0.1 <0.3", (0, 2, 5), True),
                                   (">=0.1 <0.3", (0, 3, 0), False), ("1.2.3", (1, 2, 3), True), ("", (1, 0, 0), False)):
        if range_includes(rng, version) != expected:
            print(f"FAIL range {rng!r} with {version}")
            failed += 1
    # The small validator against the schema: the manifest above passes, a broken one does not.
    mini = MiniValidator(sdk.schema)
    if mini.errors(GOOD_MANIFEST) or not mini.errors(dict(GOOD_MANIFEST, kind="gadget")):
        print("FAIL the small validator")
        failed += 1
    print(f"{len(SELF_TESTS)} cases: {'all pass' if not failed else f'{failed} failed'}")
    return 1 if failed else 0


def main(argv):
    if argv[1:2] == ["--self-test"]:
        return self_test()
    strict = official = expect_problem = False
    folders = []
    for a in argv[1:]:
        if a == "--strict":
            strict = True
        elif a == "--official":
            official = True
        elif a == "--expect-problem":
            expect_problem = True
        elif a.startswith("--"):
            print(__doc__)
            return 2
        else:
            folders.append(pathlib.Path(a).resolve())
    if not folders:
        folders = [pathlib.Path.cwd()]
    sdk = Sdk()
    rules = load_rules()
    results = [check_folder(f, sdk, rules, official) for f in folders]
    if expect_problem:
        # Each folder refused - for the reason its expected-problem.txt names, when it has one.
        missed = 0
        for r in results:
            wanted = r.folder / "expected-problem.txt"
            piece = wanted.read_text(encoding="utf-8").strip() if wanted.is_file() else ""
            hit = [p for p in r.problems if piece in p]
            if hit:
                print(f"refused  {r.folder}: {hit[0]}")
            else:
                missed += 1
                print(f"MISSED   {r.folder}: wanted a problem with \"{piece}\", got {r.problems or 'none'}")
        return 1 if missed else 0
    return 0 if report(results, strict) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
