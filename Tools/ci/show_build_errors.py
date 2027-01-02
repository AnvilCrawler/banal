#!/usr/bin/env python3
"""Turns the error lines of a failed build's logs into GitHub annotations. Always exits 0: it reports, it does not judge."""

import argparse
import re
import sys
from pathlib import Path

LOGS = ("build-configure.log", "build.log", "dist-configure.log", "dist-build.log", "dist-symbols.log")
MAX_LINES_PER_LOG = 40
ERROR = re.compile(r"error C\d+:|fatal error|error:|CMake Error|FAILED:|undefined symbol|LNK\d+:")
# path(line) or path(line,column) from MSVC, path:line:column from GCC and Clang.
LOCATION = re.compile(r"^\s*(?P<file>(?:[A-Za-z]:)?[^:()]+?)(?:\((?P<msvc>\d+)(?:,\d+)?\)|:(?P<gcc>\d+):\d+)")


def escape(message: str) -> str:
    return message.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")


def annotate(line: str) -> str:
    location = LOCATION.match(line)
    if not location:
        return f"::error::{escape(line.strip())}"
    number = location["msvc"] or location["gcc"]
    return f"::error file={location['file']},line={number}::{escape(line.strip())}"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    directory = parser.parse_args().directory
    for name in LOGS:
        log = directory / name
        if log.is_file():
            lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
            for line in [line for line in lines if ERROR.search(line)][:MAX_LINES_PER_LOG]:
                print(annotate(line))
    return 0


if __name__ == "__main__":
    sys.exit(main())
