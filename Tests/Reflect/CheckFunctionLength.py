"""Fails when a top-level function body in the given source exceeds the line limit."""

import re
import sys
from pathlib import Path

LIMIT = 120
STRING = re.compile(r'"(?:\\.|[^"\\])*"')
CHARACTER = re.compile(r"'(?:\\.|[^'\\])'")


def long_functions(path):
    lines = Path(path).read_text(encoding="utf8").split("\n")
    found = []
    depth = 0
    start = None
    name = ""

    for number, line in enumerate(lines, 1):
        text = CHARACTER.sub("''", STRING.sub('""', line)).split("//")[0]

        if text.strip().startswith("namespace") and "{" in text:
            continue

        if depth == 0 and "{" in text and start is None:
            start = number
            name = line.strip()

        depth += text.count("{") - text.count("}")

        if depth < 0:
            depth = 0
            start = None
            continue

        if depth == 0 and start is not None:
            if number - start + 1 > LIMIT:
                found.append((start, number - start + 1, name))

            start = None

    return found


def main():
    failed = False

    for path in sys.argv[1:]:
        for start, length, name in long_functions(path):
            failed = True
            print(f"{path}:{start}: {length} lines exceeds {LIMIT}: {name}")

    if failed:
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
