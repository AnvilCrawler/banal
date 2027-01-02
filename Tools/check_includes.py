#!/usr/bin/env python3
"""Checks two first-party source rules and prints the file and line of every violation.

1. Include boundary: nothing under Banal/ includes a header of the editor.
2. Banned pattern: path.string() uses the ANSI code page on Windows. A genuine non-path use
   carries the comment "// check-allow: string()".
"""

import re
import sys
from pathlib import Path
from typing import Iterator

ROOT = Path(__file__).resolve().parent.parent
FIRST_PARTY = ("Banal", "Editor", "Runtime", "Tools/BanalCTL", "Tests")
SUFFIXES = {".h", ".hpp", ".cpp", ".inl", ".mm"}
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]')
BANNED = re.compile(r"\.string\(\)")
ALLOW_COMMENT = "// check-allow: string()"


def find_sources(folder: str) -> Iterator[Path]:
    for path in sorted((ROOT / folder).rglob("*")):
        if path.suffix in SUFFIXES and path.is_file():
            yield path


def main() -> int:
    editor_source = ROOT / "Editor" / "Source"
    editor_headers = {path.relative_to(editor_source).as_posix() for path in find_sources("Editor/Source")}
    violations = []
    for folder in FIRST_PARTY:
        for path in find_sources(folder):
            location = path.relative_to(ROOT).as_posix()
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
            for number, line in enumerate(lines, start=1):
                match = INCLUDE.match(line)
                include = match[1].replace("\\", "/") if match else ""
                if folder == "Banal" and ("Editor" in include.split("/")[:-1] or include in editor_headers):
                    violations.append(f"{location}:{number}: Banal/ must not include the editor header '{include}'")
                if BANNED.search(line) and ALLOW_COMMENT not in line:
                    violations.append(f"{location}:{number}: use FileSystem::ToUtf8 instead of .string()")
    for violation in violations:
        print(violation, file=sys.stderr)
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
