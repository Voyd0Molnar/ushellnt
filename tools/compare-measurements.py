#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Compares runs written by tools/measure-windows.ps1 and checks them
against the budget (perf/budget.json). The method is docs/lightness.md.

    python3 -I tools/compare-measurements.py <folder or .json> ...
    python3 -I tools/compare-measurements.py lightness --budget
    python3 -I tools/compare-measurements.py a b --force   # different machines

One row per subject (the run's label): the median of its runs' medians,
with the range over the runs in brackets. A claim uses the worst run, so
the budget is checked against each run on its own.

Runs from different machines are not compared (a number is only ever set
beside one from the same machine), nor runs of one subject from different
builds (its version or Qt differ); --force prints them anyway, marked.

Exit status: 0 fine, 1 over the budget, 2 refused (mixed machines or
builds) or nothing to read."""

import argparse
import json
import pathlib
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
WHAT = "memory and CPU at rest"


def load(paths):
    runs = []
    for p in paths:
        p = pathlib.Path(p)
        files = sorted(p.glob("*.json")) if p.is_dir() else [p]
        for f in files:
            try:
                j = json.loads(f.read_text(encoding="utf-8-sig"))
            except (OSError, ValueError) as e:
                print(f"skipped {f}: {e}", file=sys.stderr)
                continue
            if isinstance(j, dict) and str(j.get("what", "")).startswith(WHAT):
                j["_file"] = str(f)
                runs.append(j)
    return runs


def machine_key(run):
    m = run.get("machine") or {}
    displays = tuple(
        (d.get("width"), d.get("height"), d.get("scalePercent"))
        for d in (m.get("displays") or [])
    )
    return (m.get("cpuName"), m.get("logicalCpus"), m.get("ramGB"), m.get("windows"), displays)


def build_key(run):
    return (run.get("qt"), (run.get("subject") or {}).get("version"))


def label(run):
    return (run.get("subject") or {}).get("label", "?")


def stat(run, name, which):
    v = (run.get("numbers") or {}).get(name)
    if isinstance(v, dict):
        v = v.get(which)
    return v if isinstance(v, (int, float)) else None


def cell(values, digits):
    values = [v for v in values if v is not None]
    if not values:
        return "-"
    fmt = f"{{:.{digits}f}}"
    mid = fmt.format(statistics.median(values))
    if len(values) == 1:
        return mid
    return f"{mid} ({fmt.format(min(values))}–{fmt.format(max(values))})"


COLUMNS = [
    ("Working set MB", "workingSetMB", "median", 1),
    ("Private MB", "privateMB", "median", 1),
    ("CPU % mean", "cpuPercent", "mean", 3),
    ("CPU % p95", "cpuPercent", "p95", 3),
    ("CPU s/min", "cpuSecondsPerMinute", None, 3),
    ("Handles", "handles", "median", 0),
    ("Threads", "threads", "median", 0),
    ("GPU MB", "gpuDedicatedMB", "median", 1),
]


def table(groups):
    head = ["Subject", "Version", "Runs"] + [c[0] for c in COLUMNS]
    lines = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    for name, runs in groups.items():
        versions = sorted({str((r.get("subject") or {}).get("version", "unknown")) for r in runs})
        row = [name, ", ".join(versions), str(len(runs))]
        for _, key, which, digits in COLUMNS:
            row.append(cell([stat(r, key, which) for r in runs], digits))
        lines.append("| " + " | ".join(row) + " |")
    return "\n".join(lines)


def growth(run):
    """Private memory: the last ten minutes' median against the first ten's,
    in per cent; None when the run is shorter than twenty minutes."""
    samples = run.get("samples") or []
    if len(samples) < 2:
        return None
    method = run.get("method") or {}
    interval = float(method.get("intervalSeconds") or 0)
    if interval <= 0:
        return None
    n = int(600 / interval)
    if len(samples) < 2 * n:
        return None
    first = statistics.median(s["privateMB"] for s in samples[:n] if s.get("privateMB") is not None)
    last = statistics.median(s["privateMB"] for s in samples[-n:] if s.get("privateMB") is not None)
    return (last - first) / first * 100 if first else None


def check_budget(groups, budget):
    problems, notes = [], []
    for rule in budget.get("rules", []):
        subject = rule["subject"]
        runs = [r for name, rs in groups.items() if name == subject for r in rs]
        if not runs:
            notes.append(f"{subject}: no run to check")
            continue
        for r in runs:
            where = f"{subject} run {r.get('run', '?')}"
            for key, limit in rule.get("limits", {}).items():
                if not isinstance(limit, (int, float)):
                    notes.append(f"{where}: {key} has no limit yet ({limit})")
                    continue
                if key == "privateGrowthPercent":
                    v = growth(r)
                    if v is None:
                        notes.append(f"{where}: shorter than 20 minutes, memory growth not checked")
                        continue
                else:
                    name, _, which = key.partition(".")
                    v = stat(r, name, which or None)
                    if v is None:
                        notes.append(f"{where}: {key} not in the run")
                        continue
                if v >= limit:
                    problems.append(f"{where}: {key} {v:g} is not under {limit:g}")
    return problems, notes


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("paths", nargs="+", help="folders of runs or single run files")
    ap.add_argument("--force", action="store_true", help="compare runs from different machines or builds")
    ap.add_argument("--budget", nargs="?", const=str(ROOT / "perf" / "budget.json"),
                    help="check against a budget file (default perf/budget.json)")
    a = ap.parse_args()

    runs = load(a.paths)
    if not runs:
        print("no measured runs found", file=sys.stderr)
        return 2

    refused = []
    machines = {machine_key(r) for r in runs}
    if len(machines) > 1:
        refused.append(f"runs from {len(machines)} different machines")
    groups = {}
    for r in sorted(runs, key=lambda r: (label(r), r.get("run", 0))):
        groups.setdefault(label(r), []).append(r)
    for name, rs in groups.items():
        builds = {build_key(r) for r in rs}
        if len(builds) > 1:
            refused.append(f"{name}: runs of {len(builds)} different builds")
    if refused and not a.force:
        for line in refused:
            print("refused: " + line, file=sys.stderr)
        print("(--force compares them anyway, marked as such)", file=sys.stderr)
        return 2

    print(table(groups))
    m = runs[0].get("machine") or {}
    displays = ", ".join(
        f"{d.get('width', '?')}×{d.get('height', '?')} at {d.get('scalePercent', '?')} %"
        for d in (m.get("displays") or []))
    method = runs[0].get("method") or {}
    print()
    print(f"Machine: {m.get('cpuName', '?')}, {m.get('cores', '?')} cores / {m.get('logicalCpus', '?')} logical, "
          f"{m.get('ramGB', '?')} GB RAM; {m.get('windows', '?')}; displays: {displays or '?'}. "
          f"Settle {method.get('settleSeconds', '?')} s, then {method.get('minutes', '?')} min "
          f"sampled every {method.get('intervalSeconds', '?')} s.")
    if any((r.get("machine") or {}).get("elevated") for r in runs):
        print("Some runs were elevated (an administrator's PowerShell).")
    if refused:
        print()
        print("NOT COMPARABLE (forced): " + "; ".join(refused))

    if a.budget:
        budget = json.loads(pathlib.Path(a.budget).read_text(encoding="utf-8"))
        problems, notes = check_budget(groups, budget)
        print()
        for n in notes:
            print("note: " + n)
        if problems:
            for p in problems:
                print("OVER BUDGET: " + p)
            return 1
        print("within the budget")
    return 0


if __name__ == "__main__":
    sys.exit(main())
