#!/usr/bin/env python3
"""Prints every failure in a directory of JUnit reports. Always exits 0: it reports, it does not judge."""

import argparse
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def print_failures(report: Path) -> None:
    try:
        root = ET.parse(report).getroot()
    except ET.ParseError as error:
        print(f"Could not parse {report}: {error}")
        return
    for test_case in root.iter("testcase"):
        for problem in [*test_case.findall("failure"), *test_case.findall("error")]:
            print(f"{test_case.get('name', 'unknown')}\n{problem.get('message', '')}\n{(problem.text or '').strip()}\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    directory = parser.parse_args().directory
    reports = sorted(directory.rglob("*.xml"))
    if not reports:
        print(f"No test reports in '{directory}'")
    for report in reports:
        print_failures(report)
    return 0


if __name__ == "__main__":
    sys.exit(main())
