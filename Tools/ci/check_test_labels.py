#!/usr/bin/env python3
"""Fails on any discovered test that no label selection runs (Docs/design/13-Testing.md section 13.1.1)."""

import argparse
import json
import subprocess
import sys

LABELS = {"Unit", "Gpu", "Editor", "Slow"}
# The coverage gate selects these by name.
EXEMPT_PREFIX = "Rpc:"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_directory", nargs="?", default="build/debug")
    build_directory = parser.parse_args().build_directory

    command = ["ctest", "--test-dir", build_directory, "--show-only=json-v1"]
    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", check=False)
    if result.returncode != 0:
        print(result.stderr, file=sys.stderr)
        return 1

    tests = json.loads(result.stdout)["tests"]
    if not tests:
        print(f"No tests were discovered in '{build_directory}'", file=sys.stderr)
        return 1

    unreachable = []
    for test in tests:
        labels = {label for entry in test.get("properties", []) if entry["name"] == "LABELS" for label in entry["value"]}
        if not labels & LABELS and not test["name"].startswith(EXEMPT_PREFIX):
            unreachable.append(test["name"])
    for name in unreachable:
        print(f"'{name}' has none of the labels {', '.join(sorted(LABELS))}", file=sys.stderr)
    return 1 if unreachable else 0


if __name__ == "__main__":
    sys.exit(main())
