"""Fails when a generated source file exceeds its line limit. Directories are scanned recursively."""

import argparse
import sys
from pathlib import Path

SUFFIXES = (".cpp", ".h", ".cxx", ".cs", ".i", ".py")
PYTHON_WRAPPER_SUFFIX = ".Python_wrap.cxx"


def checked_files(targets):
    found = []

    for target in targets:
        path = Path(target)

        if not path.exists():
            print(f"{target}: no such file or directory", file=sys.stderr)
            sys.exit(2)

        if path.is_dir():
            for candidate in sorted(path.rglob("*")):
                if candidate.is_file() and candidate.suffix in SUFFIXES:
                    found.append(candidate)

            continue

        if path.suffix in SUFFIXES:
            found.append(path)

    return found


def line_count(path):
    return len(Path(path).read_text(encoding="utf8", errors="replace").split("\n"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--limit", type=int, required=True)
    parser.add_argument("--python-limit", type=int, required=True)
    parser.add_argument("targets", nargs="+")
    arguments = parser.parse_args()

    failed = False

    for path in checked_files(arguments.targets):
        limit = arguments.limit

        if path.name.endswith(PYTHON_WRAPPER_SUFFIX):
            limit = arguments.python_limit

        lines = line_count(path)

        if lines > limit:
            failed = True
            print(f"{path}: {lines} lines (limit {limit})")

    if failed:
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
