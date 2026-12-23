#!/usr/bin/env python3
"""Run the reference scenes of teserra_perf_baseline and write their frame times as one Markdown report.

    cmake --preset windows-msvc-bench && cmake --build --preset windows-msvc-bench
    python tools/scripts/run_perf_baseline.py                          # the report on stdout
    python tools/scripts/run_perf_baseline.py --out perf-<machine>.md  # or in a file
    python tools/scripts/run_perf_baseline.py --only sprites --measure 300

Each scene runs in its own process (examples/perf_baseline): a warmup, then the frame times of a measured
stretch with vsync off, in a real window. The report has a table of machine facts (the same as
run_benchmarks.py) and one row per scene with the average, median, 99th percentile and worst frame time, and
what was drawn (sprites, tiles, UI quads, lights or GPU particle slots, as the scene has them). A scene that
fails is listed as failed and the others still run; the exit status is then 1.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

from run_benchmarks import DEFAULT_BUILD_DIR, REPO_ROOT, TIMING_BUILD_TYPES, cell, machine_info

# The scenes and counts of the baseline, in report order: (scene, count). A count of 0 means the scene has none.
SCENES: list[tuple[str, int]] = [
    ("idle", 0),
    ("sprites", 1_000),
    ("sprites", 10_000),
    ("sprites", 50_000),
    ("bodies", 1_000),
    ("bodies", 5_000),
    ("particles", 50_000),
    ("gpu_particles", 100_000),
    ("gpu_particles", 1_000_000),
    ("tilemap", 256),
    ("tilemap", 1_024),
    ("ui", 200),
    ("ui", 1_000),
    ("lights", 1_000),
    ("lights", 5_000),
    ("combined", 10_000),
]


@dataclass
class Row:
    scene: str
    count: int
    drawn: int = 0
    frames: int = 0
    average: float = 0.0
    median: float = 0.0
    p99: float = 0.0
    worst: float = 0.0
    error: str = ""

    @property
    def fps(self) -> float:
        return 1000.0 / self.average if self.average > 0.0 else 0.0


def find_program(build_dir: Path) -> Path | None:
    """teserra_perf_baseline in a build directory (a multi-config build has a folder per config)."""
    name = "teserra_perf_baseline" + (".exe" if os.name == "nt" else "")
    folder = build_dir / "examples" / "perf_baseline"
    for candidate in (folder, *sorted(p for p in folder.glob("*") if p.is_dir())):
        if (candidate / name).is_file():
            return candidate / name
    return None


def parse_perf_line(output: str) -> dict | None:
    """The last `PERF {...}` line of a run's output, as a dictionary; None if there is none."""
    found = None
    for line in output.splitlines():
        match = re.match(r"\s*PERF (\{.*\})\s*$", line)
        if match:
            try:
                found = json.loads(match.group(1))
            except json.JSONDecodeError:
                continue
    return found


def row_of(scene: str, count: int, data: dict) -> Row:
    return Row(scene=scene, count=count, drawn=int(data.get("drawn", 0)), frames=int(data.get("frames", 0)),
               average=float(data.get("avg_ms", 0.0)), median=float(data.get("p50_ms", 0.0)),
               p99=float(data.get("p99_ms", 0.0)), worst=float(data.get("max_ms", 0.0)))


def run_scene(program: Path, scene: str, count: int, measure: int, timeout: float) -> Row:
    command = [str(program), "--scene", scene, "--measure", str(measure), "--no-audio"]
    if count:
        command += ["--count", str(count)]
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                              timeout=timeout, stdin=subprocess.DEVNULL, check=False, cwd=program.parent)
    except subprocess.TimeoutExpired:
        return Row(scene, count, error=f"timed out after {timeout:.0f} s")
    except OSError as error:
        return Row(scene, count, error=f"did not start: {error}")
    data = parse_perf_line(done.stdout)
    if data is None:
        return Row(scene, count, error=f"exit code {done.returncode}, no PERF line")
    row = row_of(scene, count, data)
    if done.returncode != 0:
        row.error = f"exit code {done.returncode}"
    elif row.frames == 0:
        row.error = "no frames were measured"
    return row


def markdown(info: dict[str, str], rows: list[Row], measure: int) -> str:
    lines = ["# Teserra performance baseline", "", "| | |", "|---|---|"]
    lines += [f"| {key} | {cell(value)} |" for key, value in info.items()]
    if info.get("Build type") not in TIMING_BUILD_TYPES:
        lines += ["", f"> **Not a timing build:** `{info.get('Build type')}`. Run the numbers from a Release "
                      "build (`windows-msvc-bench`); they are not comparable with the reference machine's."]
    lines += ["", f"Frame times in milliseconds over {measure} frames after the warmup, vsync off, 1280 x 720.", "",
              "| Scene | Count | Drawn | Average | Median | 99th | Worst | FPS |", "|---|---|---|---|---|---|---|---|"]
    for row in rows:
        if row.error:
            lines.append(f"| {cell(row.scene)} | {row.count:,} | | **Failed:** {cell(row.error)} | | | | |")
            continue
        lines.append(f"| {cell(row.scene)} | {row.count:,} | {row.drawn:,} | **{row.average:.2f}** | "
                     f"{row.median:.2f} | {row.p99:.2f} | {row.worst:.2f} | {row.fps:,.0f} |")
    return "\n".join(lines) + "\n"


def select(scenes: list[tuple[str, int]], only: list[str]) -> list[tuple[str, int]]:
    """The scenes whose name is one of `only` (all when empty)."""
    return [entry for entry in scenes if not only or entry[0] in only]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--build-dir", type=Path, default=REPO_ROOT / DEFAULT_BUILD_DIR,
                        help=f"build directory (default: {DEFAULT_BUILD_DIR})")
    parser.add_argument("--measure", type=int, default=600, help="frames measured per scene (default: 600)")
    parser.add_argument("--only", default="", help="comma-separated scene names to run (default: all)")
    parser.add_argument("--timeout", type=float, default=300.0, help="seconds a scene may run (default: 300)")
    parser.add_argument("--out", type=Path, help="write the report to this file instead of stdout")
    args = parser.parse_args(argv)

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    program = find_program(args.build_dir)
    if program is None:
        print(f"no teserra_perf_baseline in {args.build_dir / 'examples'}; build it first "
              "(preset windows-msvc-bench)", file=sys.stderr)
        return 2
    scenes = select(SCENES, [word.strip() for word in args.only.split(",") if word.strip()])
    if not scenes:
        print(f"no scene matches --only {args.only!r}", file=sys.stderr)
        return 2

    rows = []
    for scene, count in scenes:
        print(f"running {scene} {count or ''} ...", file=sys.stderr, flush=True)
        rows.append(run_scene(program, scene, count, args.measure, args.timeout))
    info = machine_info(args.build_dir, 0)
    info.pop("Samples", None)
    report = markdown(info, rows, args.measure)
    if args.out:
        args.out.write_text(report, encoding="utf-8", newline="\n")
        print(f"wrote {args.out}", file=sys.stderr)
    else:
        sys.stdout.write(report)
    return 1 if any(row.error for row in rows) else 0


if __name__ == "__main__":
    sys.exit(main())
