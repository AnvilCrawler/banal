#!/usr/bin/env python3
"""Fails if the linker map of the Dist runtime names editor code (Docs/design/01-Architecture.md section 1.5)."""

import argparse
import re
import sys
from pathlib import Path

EDITOR_SYMBOL = re.compile(r"ImGui|Editor[A-Z]|Importer|RpcServer|httplib|ImGuizmo|nfd_")
# String constants are data, not a link on the editor: MSVC COMDATs and ld64 literals.
STRING_CONSTANTS = ("??_C@", "literal string:")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("map_file", type=Path)
    map_file = parser.parse_args().map_file
    if not map_file.is_file():
        print(f"No linker map at '{map_file}'", file=sys.stderr)
        return 1

    lines = map_file.read_text(encoding="utf-8", errors="replace").splitlines()
    matches = [line for line in lines if EDITOR_SYMBOL.search(line) and not any(text in line for text in STRING_CONSTANTS)]
    for line in matches:
        print(line)
    return 1 if matches else 0


if __name__ == "__main__":
    sys.exit(main())
