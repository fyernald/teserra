#!/usr/bin/env python3
"""Run every Teserra benchmark and write the results as one Markdown report, with the machine described.

    cmake --preset windows-msvc-bench && cmake --build --preset windows-msvc-bench
    python tools/scripts/run_benchmarks.py                       # the report on stdout
    python tools/scripts/run_benchmarks.py --out results.md      # or in a file
    python tools/scripts/run_benchmarks.py --samples 10 --only core,sprite

Each `teserra_*_bench` program of the build directory runs with Catch2's XML reporter. The report has a table
of machine facts (CPU, memory, GPU, OS, compiler, build type, commit) and one table of mean times per program,
the form the machine tables of benchmarks/README.md take. A program that fails or finds no GPU is listed as
failed and the others still run; the exit status is then 1.
"""

from __future__ import annotations

import argparse
import ctypes
import datetime
import os
import platform
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILD_DIR = Path("build/windows-msvc-bench")
TIMING_BUILD_TYPES = ("Release", "RelWithDebInfo")


@dataclass
class Result:
    """One BENCHMARK of a test case; every time in nanoseconds."""

    test_case: str
    name: str
    mean: float
    low: float
    high: float
    deviation: float


@dataclass
class Run:
    program: str
    results: list[Result] = field(default_factory=list)
    error: str = ""


def format_duration(nanoseconds: float) -> str:
    """Three significant digits in the unit that keeps the number between 1 and 1000."""
    for limit, unit, scale in ((1e3, "ns", 1.0), (1e6, "µs", 1e3), (1e9, "ms", 1e6)):
        if nanoseconds < limit:
            value = nanoseconds / scale
            break
    else:
        value, unit = nanoseconds / 1e9, "s"
    digits = 0 if value >= 100 else 1 if value >= 10 else 2
    return f"{value:.{digits}f} {unit}"


def parse_results(output: str) -> list[Result]:
    """The BenchmarkResults of Catch2's XML report, in the order they ran."""
    start = output.find("<Catch2TestRun")
    if start < 0:
        raise ValueError("no Catch2 XML report in the output")
    root = ET.fromstring(output[start:])
    results = []
    for test_case in root.iter("TestCase"):
        for bench in test_case.iter("BenchmarkResults"):
            mean = bench.find("mean")
            deviation = bench.find("standardDeviation")
            if mean is None:
                continue
            results.append(Result(
                test_case=test_case.get("name", ""),
                name=bench.get("name", ""),
                mean=float(mean.get("value", "0")),
                low=float(mean.get("lowerBound", "0")),
                high=float(mean.get("upperBound", "0")),
                deviation=float(deviation.get("value", "0")) if deviation is not None else 0.0,
            ))
    return results


def find_programs(build_dir: Path) -> list[Path]:
    """The benchmark programs of a build directory, by name (a multi-config build has a folder per config)."""
    suffix = ".exe" if os.name == "nt" else ""
    folder = build_dir / "benchmarks"
    found = {}
    for candidate in (folder, *sorted(p for p in folder.glob("*") if p.is_dir())):
        for path in candidate.glob(f"teserra_*_bench{suffix}"):
            if path.is_file():
                found.setdefault(path.name, path)
    return [found[name] for name in sorted(found)]


def run_program(program: Path, samples: int, tag: str, timeout: float) -> Run:
    run = Run(program=program.stem)
    command = [str(program), tag, "--benchmark-samples", str(samples), "--reporter", "xml"]
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                              timeout=timeout, stdin=subprocess.DEVNULL, check=False)
    except subprocess.TimeoutExpired:
        run.error = f"timed out after {timeout:.0f} s"
        return run
    except OSError as error:
        run.error = f"did not start: {error}"
        return run
    try:
        run.results = parse_results(done.stdout)
    except (ValueError, ET.ParseError) as error:
        run.error = f"exit code {done.returncode}, no results ({error})"
        return run
    if done.returncode != 0:
        run.error = f"exit code {done.returncode}"
    return run


def cmake_cache(build_dir: Path) -> dict[str, str]:
    cache = {}
    try:
        text = (build_dir / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return cache
    for line in text.splitlines():
        match = re.match(r"([A-Za-z0-9_]+):[A-Z]+=(.*)$", line)
        if match:
            cache[match.group(1)] = match.group(2)
    return cache


def compiler_of(build_dir: Path, cache: dict[str, str]) -> str:
    for file in sorted(build_dir.glob("CMakeFiles/*/CMakeCXXCompiler.cmake")):
        text = file.read_text(encoding="utf-8", errors="replace")
        name = re.search(r'set\(CMAKE_CXX_COMPILER_ID "([^"]*)"', text)
        version = re.search(r'set\(CMAKE_CXX_COMPILER_VERSION "([^"]*)"', text)
        if name and version:
            return f"{name.group(1)} {version.group(1)}"
    return Path(cache.get("CMAKE_CXX_COMPILER", "unknown")).name


def command_output(command: list[str]) -> str:
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                              timeout=30, stdin=subprocess.DEVNULL, check=False)
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return done.stdout.strip() if done.returncode == 0 else ""


def cpu_name() -> str:
    if sys.platform == "win32":
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                                r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
                return " ".join(str(winreg.QueryValueEx(key, "ProcessorNameString")[0]).split())
        except OSError:
            pass
    elif sys.platform == "darwin":
        name = command_output(["sysctl", "-n", "machdep.cpu.brand_string"])
        if name:
            return name
    else:
        try:
            for line in Path("/proc/cpuinfo").read_text(encoding="utf-8", errors="replace").splitlines():
                if line.startswith("model name"):
                    return " ".join(line.split(":", 1)[1].split())
        except OSError:
            pass
    return platform.processor() or "unknown"


def memory_gib() -> str:
    total = 0
    if sys.platform == "win32":
        class MemoryStatus(ctypes.Structure):
            _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong), ("total", ctypes.c_ulonglong),
                        ("available", ctypes.c_ulonglong), ("pageTotal", ctypes.c_ulonglong),
                        ("pageAvailable", ctypes.c_ulonglong), ("virtualTotal", ctypes.c_ulonglong),
                        ("virtualAvailable", ctypes.c_ulonglong), ("extended", ctypes.c_ulonglong)]

        status = MemoryStatus()
        status.length = ctypes.sizeof(status)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
            total = status.total
    elif sys.platform == "darwin":
        total = int(command_output(["sysctl", "-n", "hw.memsize"]) or 0)
    else:
        try:
            for line in Path("/proc/meminfo").read_text(encoding="utf-8", errors="replace").splitlines():
                if line.startswith("MemTotal:"):
                    total = int(line.split()[1]) * 1024
        except (OSError, ValueError):
            pass
    return f"{total / 2**30:.0f} GB" if total else "unknown"


def gpu_names() -> str:
    if sys.platform == "win32":
        text = command_output([
            "powershell", "-NoProfile", "-NonInteractive", "-Command",
            "Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name + ', driver ' + $_.DriverVersion }"])
        names = [line.strip() for line in text.splitlines() if line.strip()]
    else:
        text = command_output(["lspci"])
        names = [line.split(": ", 1)[-1] for line in text.splitlines() if "VGA" in line or "3D controller" in line]
    return "; ".join(names) or "unknown"


def commit_description() -> str:
    return command_output(["git", "-C", str(REPO_ROOT), "describe", "--always", "--dirty", "--tags"]) or "unknown"


def machine_info(build_dir: Path, samples: int) -> dict[str, str]:
    cache = cmake_cache(build_dir)
    build_type = cache.get("CMAKE_BUILD_TYPE", "") or "unknown"
    return {
        "Date": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"),
        "CPU": f"{cpu_name()}, {os.cpu_count() or '?'} hardware threads",
        "RAM": memory_gib(),
        "GPU": gpu_names(),
        "OS": platform.platform(),
        "Compiler": compiler_of(build_dir, cache),
        "Build type": build_type,
        "Commit": commit_description(),
        "Samples": str(samples),
    }


def cell(text: str) -> str:
    return text.replace("|", "\\|")


def markdown(info: dict[str, str], runs: list[Run]) -> str:
    lines = ["# Teserra benchmarks", "", "| | |", "|---|---|"]
    lines += [f"| {key} | {cell(value)} |" for key, value in info.items()]
    if info.get("Build type") not in TIMING_BUILD_TYPES:
        lines += ["", f"> **Not a timing build:** `{info.get('Build type')}`. Run the numbers from a Release "
                      "build (`windows-msvc-bench`); they are not comparable with the reference machine's."]
    for run in runs:
        lines += ["", f"## {run.program}", ""]
        if run.error:
            lines += [f"**Failed:** {cell(run.error)}", ""]
        if run.results:
            lines += ["Mean of the samples, with the 95 % confidence interval and the standard deviation.", "",
                      "| Test case | Benchmark | Mean | Low | High | Std dev |", "|---|---|---|---|---|---|"]
            lines += [f"| {cell(r.test_case)} | {cell(r.name)} | **{format_duration(r.mean)}** | "
                      f"{format_duration(r.low)} | {format_duration(r.high)} | {format_duration(r.deviation)} |"
                      for r in run.results]
    return "\n".join(lines) + "\n"


def select(programs: list[Path], only: list[str], skip: list[str]) -> list[Path]:
    """Programs whose name contains one of `only` (all when empty) and none of `skip`."""
    return [p for p in programs
            if (not only or any(word in p.stem for word in only)) and not any(word in p.stem for word in skip)]


def split_words(text: str) -> list[str]:
    return [word for word in text.split(",") if word]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--build-dir", type=Path, default=REPO_ROOT / DEFAULT_BUILD_DIR,
                        help=f"build directory of a benchmark build (default: {DEFAULT_BUILD_DIR})")
    parser.add_argument("--samples", type=int, default=50, help="Catch2 samples per benchmark (default: 50)")
    parser.add_argument("--only", default="", help="comma-separated words; run only programs named with one")
    parser.add_argument("--skip", default="", help="comma-separated words; leave out programs named with one")
    parser.add_argument("--tag", default="[!benchmark]", help="Catch2 test spec of the benchmarks to run")
    parser.add_argument("--timeout", type=float, default=900.0, help="seconds a program may run (default: 900)")
    parser.add_argument("--out", type=Path, help="write the report to this file instead of stdout")
    args = parser.parse_args(argv)

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    programs = select(find_programs(args.build_dir), split_words(args.only), split_words(args.skip))
    if not programs:
        print(f"no benchmark programs in {args.build_dir / 'benchmarks'}; build with TESERRA_BUILD_BENCHMARKS=ON "
              "(preset windows-msvc-bench)", file=sys.stderr)
        return 2

    runs = []
    for program in programs:
        print(f"running {program.name} ...", file=sys.stderr, flush=True)
        runs.append(run_program(program, args.samples, args.tag, args.timeout))
    report = markdown(machine_info(args.build_dir, args.samples), runs)
    if args.out:
        args.out.write_text(report, encoding="utf-8", newline="\n")
        print(f"wrote {args.out}", file=sys.stderr)
    else:
        sys.stdout.write(report)
    return 1 if any(run.error for run in runs) else 0


if __name__ == "__main__":
    sys.exit(main())
