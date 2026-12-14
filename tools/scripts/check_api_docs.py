#!/usr/bin/env python3
"""Check that no public symbol is undocumented, apart from those listed as undocumented today (#596).

    python tools/scripts/check_api_docs.py            # exit 1 if a symbol is undocumented and not listed
    python tools/scripts/check_api_docs.py --update   # write the list from this run
    python tools/scripts/check_api_docs.py --doxygen /path/to/doxygen

Doxygen reads the public headers with docs/api/Doxyfile, but warns about every class, struct, member, free
function and macro without documentation and writes no site: EXTRACT_ALL is off, and every header counts as
documented, so the free functions and macros it declares are checked too (Doxygen skips those of undocumented
files). Registration macros used at file scope, such as TESERRA_COMPONENT(...), are not symbols and are skipped. The symbols undocumented when the check came in are listed in docs/api/undocumented.txt, one per line as
`<header>: <Doxygen's warning>`, without line numbers so that edits elsewhere in a header do not matter.

A symbol that is undocumented and not on the list fails the check: new public API comes with its `///`
documentation, so the list only shrinks. Entries that are documented now are reported, and --update removes
them. Doxygen versions word some warnings differently; the list follows the version of the CI api-docs job
(ubuntu-26.04), which runs this check.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DOXYFILE = Path("docs/api/Doxyfile")
LIST_FILE = Path("docs/api/undocumented.txt")
LIST_HEADER = """\
# Public symbols without documentation (#596), written by `python tools/scripts/check_api_docs.py --update`.
# The CI api-docs job fails on an undocumented symbol that is not listed here: document new API with `///`
# instead of adding it. Remove entries by documenting their symbols and running --update with the Doxygen version
# of that job (it prints it), since other versions word some warnings differently.
"""

_WARNING = re.compile(r"^(?P<path>.*?):(?P<line>\d+): (?:warning: )?(?P<message>.+ is not documented\.)\s*$")
# A registration macro used at file scope, such as `TESERRA_COMPONENT(Sprite, "Sprite")`, which Doxygen reads as
# a function of the file. It declares no API (functions are camelBack, ADR-0021), so it needs no documentation.
_MACRO_CALL = re.compile(r"^Member [A-Z][A-Z0-9_]*\(.*\) \(function\) of file ")
# docs/api/Doxyfile's INPUT_FILTER: `.md#anchor` links are escaped so Doxygen does not read the `#` as a command.
_MD_ANCHOR = re.compile(r"[.]md#")


def filter_header(text: str) -> str:
    """The header as Doxygen reads it for the check: documented as a file, with docs/api/Doxyfile's filter."""
    return "/// \\file\n" + _MD_ANCHOR.sub(".md\\\\#", text)


def undocumented(log: str, root: Path) -> list[str]:
    """The `<header>: <warning>` entries of the undocumented symbols in Doxygen's warning `log`, sorted."""
    entries = []
    for line in log.splitlines():
        match = _WARNING.match(line)
        if not match or _MACRO_CALL.match(match["message"]):
            continue
        path = Path(match["path"])
        if path.is_absolute() and path.is_relative_to(root):
            path = path.relative_to(root)
        entries.append(f"{path.as_posix()}: {match['message']}")
    return sorted(entries)


def compare(found: list[str], listed: list[str]) -> tuple[list[str], list[str]]:
    """(new, documented): entries found but not listed, and listed entries no longer found. An entry can
    appear more than once (Doxygen warns once per overload or declaration), so they are counted."""
    found_counts = Counter(found)
    listed_counts = Counter(listed)
    return (sorted((found_counts - listed_counts).elements()), sorted((listed_counts - found_counts).elements()))


def read_list(path: Path) -> list[str]:
    """The entries of a list file: every line that is not blank or a comment."""
    if not path.exists():
        return []
    lines = path.read_text(encoding="utf-8").splitlines()
    return [line for line in lines if line.strip() and not line.startswith("#")]


def write_list(path: Path, entries: list[str]) -> None:
    path.write_text(LIST_HEADER + "".join(f"{entry}\n" for entry in sorted(entries)), encoding="utf-8",
                    newline="\n")


def _quoted(value: str) -> str:
    """`value` as a quoted Doxygen configuration value."""
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def run_doxygen(doxygen: str, root: Path) -> str:
    """Doxygen's warnings about undocumented symbols, for the public headers under `root`."""
    with tempfile.TemporaryDirectory() as directory:
        output = Path(directory)
        log = output / "warnings.log"
        input_filter = f'"{sys.executable}" "{Path(__file__).resolve()}" --filter'
        overrides = {
            "EXTRACT_ALL": "NO",
            "WARN_IF_UNDOCUMENTED": "YES",
            "WARN_AS_ERROR": "NO",
            "WARN_FORMAT": _quoted("$file:$line: $text"),
            "WARN_LOGFILE": _quoted(str(log)),
            "OUTPUT_DIRECTORY": _quoted(str(output)),
            "INPUT_FILTER": _quoted(input_filter),
            "GENERATE_HTML": "NO",
            "GENERATE_LATEX": "NO",
            "QUIET": "YES",
        }
        config = (root / DOXYFILE).read_text(encoding="utf-8")
        config += "\n" + "".join(f"{key} = {value}\n" for key, value in overrides.items())
        # Doxygen's own notes (no output format is selected) are noise here; they are shown only if it fails.
        run = subprocess.run([doxygen, "-"], input=config, text=True, cwd=root, capture_output=True)
        if run.returncode != 0:
            sys.stderr.write(run.stdout + run.stderr)
            raise RuntimeError(f"Doxygen exited with {run.returncode}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--doxygen", default="doxygen", help="the Doxygen program (default: doxygen on PATH)")
    parser.add_argument("--update", action="store_true", help=f"write {LIST_FILE.as_posix()} from this run")
    parser.add_argument("--filter", type=Path, help=argparse.SUPPRESS)  # Doxygen's INPUT_FILTER, see run_doxygen()
    args = parser.parse_args(argv)

    if args.filter:
        sys.stdout.reconfigure(encoding="utf-8", newline="\n")
        sys.stdout.write(filter_header(args.filter.read_text(encoding="utf-8", errors="replace")))
        return 0

    doxygen = shutil.which(args.doxygen)
    if doxygen is None:
        print(f"check_api_docs: '{args.doxygen}' not found; install Doxygen or pass --doxygen", file=sys.stderr)
        return 2
    found = undocumented(run_doxygen(doxygen, REPO_ROOT), REPO_ROOT)
    list_path = REPO_ROOT / LIST_FILE
    if args.update:
        write_list(list_path, found)
        print(f"check_api_docs: wrote {len(found)} undocumented symbols to {LIST_FILE.as_posix()}")
        return 0

    new, documented = compare(found, read_list(list_path))
    if documented:
        print(f"check_api_docs: {len(documented)} listed symbols are documented now; "
              f"`python tools/scripts/check_api_docs.py --update` removes them from {LIST_FILE.as_posix()}:")
        for entry in documented:
            print(f"  {entry}")
    if new:
        print(f"check_api_docs: {len(new)} public symbols are undocumented; document them with `///`:")
        for entry in new:
            print(f"  {entry}")
        return 1
    print(f"check_api_docs: no new undocumented symbols ({len(found)} listed as undocumented)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
