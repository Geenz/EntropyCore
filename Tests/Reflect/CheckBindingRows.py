"""Fails when the BindingMatrix fixture, its drivers or its compat omissions disagree with Types.json and the expected outcomes."""

import argparse
import json
import re
import sys
from pathlib import Path

HOSTS = ("c", "csharp", "python")
DECLARATION = re.compile(r"\br(\d\d)_\w+")
TOKEN = re.compile(r"[A-Za-z0-9_]+")


def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf8"))


def normalize(name):
    return name.replace("_", "").lower()


def host_outcome(value):
    """Reads one expected host entry: 'bound', 'omitted: reason', or {'omitted': reason}. Returns (bound, reason)."""
    if isinstance(value, dict):
        return (False, str(value.get("omitted", "")))

    text = str(value)

    if text == "bound":
        return (True, "")

    if text.startswith("omitted:"):
        return (False, text[len("omitted:"):].strip())

    return (False, text)


def expected_outcomes(entry):
    hosts = entry["hosts"]
    return {host: host_outcome(hosts[host]) for host in HOSTS if host in hosts}


def compat_outcomes(compat, names):
    """Maps each 'Owner::member' name to {host: reason} for every omission whose qualified name is fixture::<name>."""
    found = {name: {} for name in names}

    for omission in compat.get("omissions", []):
        name = omission.get("qualified", "").removeprefix("fixture::")

        if name not in found:
            continue

        for target in omission.get("targets", []):
            found[name][target] = omission.get("reason", "")

    return found


def driver_tokens(path):
    return {normalize(token) for token in TOKEN.findall(Path(path).read_text(encoding="utf8"))}


def called(tokens, name):
    """A call names the member, or for a C field its generated _get or _set accessor."""
    wanted = normalize(name.split("::")[-1])

    for token in tokens:
        if token.endswith(wanted) or token.endswith(wanted + "get") or token.endswith(wanted + "set"):
            return True

    return False


def check_rows(arguments, problems):
    text = Path(arguments.header).read_text(encoding="utf8")
    prefixes = {match.group(0)[:4] for match in DECLARATION.finditer(text)}

    for row in load_json(arguments.types).get("crossings", []):
        prefix = row["id"].lower() + "_"

        if prefix not in prefixes:
            problems.append(f"{arguments.header}:1: crossings row {row['id']} has no {prefix} declaration")

    return set(TOKEN.findall(text))


def check_drivers(arguments, expected, problems):
    for host, driver in zip(HOSTS, arguments.drivers):
        tokens = driver_tokens(driver)

        for name, entry in expected.items():
            outcome = expected_outcomes(entry).get(host)

            if outcome is None or not outcome[0]:
                continue

            if not called(tokens, name):
                problems.append(f"{driver}:1: {name} is expected bound for {host} but the driver never calls it")


def check_compat(arguments, expected, problems):
    actual = compat_outcomes(load_json(arguments.compat), list(expected))

    for name, entry in expected.items():
        wanted = expected_outcomes(entry)

        for host in HOSTS:
            if host not in wanted:
                continue

            bound, reason = wanted[host]
            omitted = actual[name].get(host)

            if bound and omitted is not None:
                problems.append(f"{arguments.compat}:1: {name} is expected bound for {host} but omitted: {omitted}")
            elif not bound and omitted is None:
                problems.append(f"{arguments.compat}:1: {name} is expected omitted for {host} but not recorded in compat")
            elif not bound and reason not in omitted:
                problems.append(f"{arguments.compat}:1: {name} omission for {host} has reason '{omitted}', expected '{reason}'")

    return actual


def check_twins(arguments, expected, actual, problems):
    for name, entry in expected.items():
        twin = entry.get("twin")

        if not twin:
            continue

        if twin not in expected:
            problems.append(f"{arguments.expected}:1: {name} names twin {twin} that has no expected entry")
            continue

        if expected_outcomes(entry) != expected_outcomes(expected[twin]):
            problems.append(f"{arguments.expected}:1: twins {name} and {twin} expect different outcomes")

        if actual[name] != actual[twin]:
            problems.append(f"{arguments.compat}:1: twins {name} and {twin} are omitted differently in compat")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--types", required=True)
    parser.add_argument("--header", required=True)
    parser.add_argument("--drivers", required=True, nargs=3, metavar=("C", "CSHARP", "PYTHON"))
    parser.add_argument("--expected", required=True)
    parser.add_argument("--compat", required=True)
    arguments = parser.parse_args()
    problems = []
    document = load_json(arguments.expected)
    expected = document.get("declarations", document)
    declared = check_rows(arguments, problems)

    for name in expected:
        if not set(name.split("::")) <= declared:
            problems.append(f"{arguments.header}:1: expected declaration {name} is missing from the header")

    expected = {name: entry for name, entry in expected.items() if set(name.split("::")) <= declared}
    check_drivers(arguments, expected, problems)
    actual = check_compat(arguments, expected, problems)
    check_twins(arguments, expected, actual, problems)

    for problem in problems:
        print(problem)

    if problems:
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
