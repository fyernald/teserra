#!/usr/bin/env python3
"""Sum up a Clang coverage export per engine module, as a Markdown table.

    llvm-cov export -summary-only -instr-profile=coverage.profdata <binaries> > coverage.json
    python tools/scripts/coverage_summary.py coverage.json            # the table on stdout
    python tools/scripts/coverage_summary.py coverage.json --root DIR # paths relative to another checkout

A module is `engine/<module>/` (a backend under `engine/rhi/backends/<name>/` is `rhi_<name>`, as its target);
other files count under their top two directories. Used by the `Coverage` workflow, which writes the table to
the job summary (docs/guides/testing-strategy.md#coverage).
"""

from __future__ import annotations

import argparse
import json
import sys
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

REPO_ROOT = Path(__file__).resolve().parents[2]
KINDS = ("lines", "functions", "regions")


@dataclass
class Counts:
    covered: dict[str, int] = field(default_factory=lambda: dict.fromkeys(KINDS, 0))
    total: dict[str, int] = field(default_factory=lambda: dict.fromkeys(KINDS, 0))

    def add(self, summary: dict) -> None:
        for kind in KINDS:
            self.covered[kind] += summary[kind]["covered"]
            self.total[kind] += summary[kind]["count"]

    def percent(self, kind: str) -> str:
        if self.total[kind] == 0:
            return "-"
        return f"{100.0 * self.covered[kind] / self.total[kind]:.1f} %"


def module_of(path: PurePosixPath) -> str:
    parts = path.parts
    if len(parts) >= 4 and parts[:3] == ("engine", "rhi", "backends"):
        return f"rhi_{parts[3]}"
    if len(parts) >= 2 and parts[0] == "engine":
        return parts[1]
    return "/".join(parts[:2])


def summarize(export: dict, root: Path) -> dict[str, Counts]:
    """Counts per module of the files under `root`; files outside it are left out."""
    modules: dict[str, Counts] = {}
    for data in export["data"]:
        for file in data["files"]:
            try:
                relative = Path(file["filename"]).resolve().relative_to(root.resolve())
            except ValueError:
                continue
            module = module_of(PurePosixPath(relative.as_posix()))
            modules.setdefault(module, Counts()).add(file["summary"])
    return modules


def markdown(modules: dict[str, Counts]) -> str:
    lines = ["| Module | Lines | Functions | Regions |", "|---|---|---|---|"]
    total = Counts()
    for name in sorted(modules):
        counts = modules[name]
        lines.append(f"| {name} | {counts.percent('lines')} | {counts.percent('functions')} | "
                     f"{counts.percent('regions')} |")
        for kind in KINDS:
            total.covered[kind] += counts.covered[kind]
            total.total[kind] += counts.total[kind]
    lines.append(f"| **All** | **{total.percent('lines')}** | **{total.percent('functions')}** | "
                 f"**{total.percent('regions')}** |")
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("export", type=Path, help="the JSON of `llvm-cov export -summary-only`")
    parser.add_argument("--root", type=Path, default=REPO_ROOT, help="the checkout the paths are under")
    args = parser.parse_args()
    export = json.loads(args.export.read_text(encoding="utf-8"))
    modules = summarize(export, args.root)
    if not modules:
        print(f"coverage_summary: no file of {args.export} is under {args.root}", file=sys.stderr)
        return 1
    sys.stdout.write(markdown(modules))
    return 0


if __name__ == "__main__":
    sys.exit(main())
