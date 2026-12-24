#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Check every plugin.json in the repository.

Schema validation plus the rules a JSON schema cannot express:
- the folder name equals the plugin's id;
- every provided or required service has a frozen interface file
  sdk/interfaces/<name>_<major>_<minor>.rep (one per minor version);
- a provider's declared major version matches that file;
- a 'secret' setting needs permissions.secrets;
- permissions.windows (acting on other apps' windows) needs the windows
  service in requires or optional;
- a widget's surfaces name surface types some plugin declares;
- a text said in more than one language is said in every language the shell
  speaks (LANGUAGES): a window titled in English among German ones is what
  the user would see;
- every plugin template in tools/templates (what `ushellnt new` makes,
  core/host/scaffold.cpp) gives such a manifest once its placeholders are
  filled in, uses no other placeholder, and names files it has.

Usage: python3 -I tools/check-manifests.py [repo-root]
"""

import json
import pathlib
import re
import sys

try:
    import jsonschema
except ImportError:
    sys.exit("needs the 'jsonschema' Python package")


LANGUAGES = ("en", "pl", "de", "da", "ru")


def untranslated(value, where=""):
    """(place, missing languages) of every text in some languages only."""
    if isinstance(value, dict):
        if "en" in value and all(isinstance(v, str) for v in value.values()):
            missing = [lang for lang in LANGUAGES if not value.get(lang)]
            if missing:
                yield where, missing
            return
        for key, v in value.items():
            yield from untranslated(v, f"{where}/{key}" if where else key)
    elif isinstance(value, list):
        for i, v in enumerate(value):
            yield from untranslated(v, f"{where}/{i}")


def main() -> int:
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent).resolve()
    schema = json.loads((root / "sdk/schema/plugin.schema.json").read_text(encoding="utf-8"))
    jsonschema.Draft202012Validator.check_schema(schema)
    validator = jsonschema.Draft202012Validator(schema, format_checker=jsonschema.FormatChecker())

    interfaces = {}
    for rep in (root / "sdk/interfaces").glob("*.rep"):
        m = re.fullmatch(r"([a-z][a-z0-9]*)_([0-9]+)_[0-9]+\.rep", rep.name)
        if m:
            interfaces.setdefault(m.group(1), set()).add(int(m.group(2)))

    manifests = sorted(p for d in ("plugins", "themes") for p in (root / d).glob("*/plugin.json"))
    errors = []
    loaded = {}
    for path in manifests:
        rel = path.relative_to(root)
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as e:
            errors.append(f"{rel}: not JSON: {e}")
            continue
        for e in sorted(validator.iter_errors(data), key=lambda e: list(e.absolute_path)):
            where = "/".join(str(p) for p in e.absolute_path) or "(root)"
            errors.append(f"{rel}: {where}: {e.message}")
        for where, missing in untranslated(data):
            errors.append(f"{rel}: {where}: no text in {', '.join(missing)}")
        # The Plugins window shows it to everybody.
        if not isinstance(data.get("description"), dict):
            errors.append(f"{rel}: description: missing, or in English only")
        loaded[rel] = data

    # The built-in presets: names and descriptions people read.
    preset_validator = jsonschema.Draft202012Validator(json.loads((root / "sdk/schema/preset.schema.json").read_text(encoding="utf-8")))
    for path in sorted((root / "core/host/presets").glob("*.json")):
        rel = path.relative_to(root)
        preset = json.loads(path.read_text(encoding="utf-8"))
        for e in preset_validator.iter_errors(preset):
            where = "/".join(str(p) for p in e.absolute_path) or "(root)"
            errors.append(f"{rel}: {where}: {e.message}")
        for key in ("name", "description"):
            for where, missing in untranslated({key: preset.get(key)}):
                errors.append(f"{rel}: {where}: no text in {', '.join(missing)}")
        if not isinstance(preset.get("description"), dict):
            errors.append(f"{rel}: description: in English only")

    template_errors, templates = check_templates(root)
    errors += template_errors
    for rel, data in templates.items():
        for e in sorted(validator.iter_errors(data), key=lambda e: list(e.absolute_path)):
            where = "/".join(str(p) for p in e.absolute_path) or "(root)"
            errors.append(f"{rel}: {where}: {e.message}")
    loaded.update(templates)

    surface_types = {d.get("surface", {}).get("type") for d in loaded.values() if d.get("kind") == "surface"}

    for rel, data in loaded.items():
        if rel not in templates and data.get("id") != rel.parent.name:
            errors.append(f"{rel}: folder '{rel.parent.name}' differs from id '{data.get('id')}'")
        for p in data.get("provides", []):
            name, major = p["service"], int(p["version"].split(".")[0])
            if major not in interfaces.get(name, set()):
                errors.append(f"{rel}: provides {name}/{major} but there is no sdk/interfaces/{name}_{major}_*.rep")
        for key in ("requires", "optional"):
            for name, rng in data.get(key, {}).items():
                majors = [int(x) for x in re.findall(r"(?:^|[ =<>^~])([0-9]+)", rng)[:1]]
                if name not in interfaces:
                    errors.append(f"{rel}: {key} '{name}' has no interface file in sdk/interfaces")
                elif majors and majors[0] not in interfaces[name]:
                    errors.append(f"{rel}: {key} {name} {rng}: no {name}_{majors[0]}_*.rep")
        secret = [k for k, s in data.get("settings", {}).items() if s.get("type") == "secret"]
        if secret and not data.get("permissions", {}).get("secrets"):
            errors.append(f"{rel}: settings {secret} are secrets but permissions.secrets is not true")
        uses_windows = "windows" in data.get("requires", {}) or "windows" in data.get("optional", {})
        if data.get("permissions", {}).get("windows") and not uses_windows:
            errors.append(f"{rel}: permissions.windows is true but the plugin neither requires nor optionally uses the windows service")
        for s in data.get("widget", {}).get("surfaces", []):
            if s not in surface_types:
                errors.append(f"{rel}: widget.surfaces names '{s}', which no surface plugin declares")

    for e in errors:
        print(e)
    print(f"{len(loaded) - len(templates)} manifests, {len(templates)} templates, {sum(len(v) for v in interfaces.values())} interfaces, {len(errors)} problems")
    return 1 if errors else 0


# The placeholders scaffold.cpp fills in, with sample values: a name with
# quotes, as the C++ escapes it in JSON and QML files.
def fill(text: str, suffix: str, kind: str, api: str) -> str:
    name = 'Say "hi"'
    if suffix in (".json", ".qml", ".js"):
        name = json.dumps(name)[1:-1]
    values = {"ID": f"example.made-{kind}", "NAME": name, "TYPE": f"Made{kind.capitalize()}",
              "LIB": f"example_made_{kind}", "LICENSE": "MPL-2.0", "API": api}
    return re.sub(r"@([A-Z]+)@", lambda m: values.get(m.group(1), m.group(0)), text)


def check_templates(root: pathlib.Path):
    """Each template's plugin.json, filled in, for the schema and the rules above."""
    errors, manifests = [], {}
    header = (root / "core/host/manifest.h").read_text(encoding="utf-8")
    major = re.search(r"kApiMajor = ([0-9]+)", header)
    minor = re.search(r"kApiMinor = ([0-9]+)", header)
    if not major or not minor:
        return ["core/host/manifest.h: kApiMajor / kApiMinor not found"], manifests
    api = f"^{major.group(1)}.{minor.group(1)}"
    for folder in sorted(p for p in (root / "tools/templates").iterdir() if p.is_dir()):
        kind = folder.name
        rel_folder = folder.relative_to(root)
        if not (folder / "plugin.json").is_file() or not (folder / "README.md").is_file():
            errors.append(f"{rel_folder}: a template needs plugin.json and README.md")
            continue
        for path in folder.rglob("*"):
            if path.is_file():
                text = fill(path.read_text(encoding="utf-8"), path.suffix, kind, api)
                for left in sorted(set(re.findall(r"@[A-Z]+@", text))):
                    errors.append(f"{path.relative_to(root)}: unknown placeholder {left}")
        rel = rel_folder / "plugin.json"
        try:
            data = json.loads(fill((folder / "plugin.json").read_text(encoding="utf-8"), ".json", kind, api))
        except json.JSONDecodeError as e:
            errors.append(f"{rel}: not JSON once filled in: {e}")
            continue
        entry = data.get("entry", {})
        files = [entry.get(k, "") for k in ("qml", "tokens", "translations")] + [c.get("qml", "") for c in data.get("cards", [])]
        for f in files:
            if f and not (folder / f).exists():
                errors.append(f"{rel}: names {f}, which the template does not have")
        manifests[rel] = data
    return errors, manifests


if __name__ == "__main__":
    sys.exit(main())
