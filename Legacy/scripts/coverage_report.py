#!/usr/bin/env python3
"""Aggregate GCC gcov JSON output for banal production source and apply gates.

This is intentionally dependency-free: CI and local developers can run it with
the system Python that ships with the rootless toolchain. It only measures code
under src/banal; tests, vendored libraries and generated build files are not
part of production coverage.
"""
from __future__ import annotations

import argparse
import gzip
import json
import os
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path
from typing import Dict, Iterable, List, Set, Tuple

LineKey = Tuple[str, int]
FuncKey = Tuple[str, str, int]
BranchKey = Tuple[str, int, int]


def real(path: Path) -> Path:
    try:
        return path.resolve()
    except OSError:
        return path


def relevant(path: Path, source_root: Path) -> bool:
    p = str(real(path))
    parts = Path(p).parts
    if "third_party" in parts or "_deps" in parts or ".worktrees" in parts:
        return False
    if "/tests/" in p or p.endswith("/tests"):
        return False
    try:
        real(path).relative_to(source_root)
    except ValueError:
        return False
    return path.suffix in {".cpp", ".hpp", ".cc", ".cxx", ".h"}


def find_gcda_files(build_root: Path) -> List[Path]:
    out: List[Path] = []
    for path in build_root.rglob("*.gcda"):
        if "third_party" in path.parts or "_deps" in path.parts:
            continue
        if "single_file" in path.parts or "lua" in path.parts:
            continue
        out.append(path)
    return sorted(out)


def run_gcov_json(gcda: Path, gcov: str) -> Iterable[Path]:
    obj_dir = gcda.parent
    before = {p.name for p in obj_dir.glob("*.gcov.json.gz")}
    for old in before:
        (obj_dir / old).unlink(missing_ok=True)

    completed = subprocess.run(
        [gcov, "-j", "-f", "-b", "-m", str(gcda)],
        cwd=obj_dir,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=False,
    )
    produced = [p for p in obj_dir.glob("*.gcov.json.gz") if p.name not in before]
    if completed.returncode != 0 or not produced:
        # Some headers/templates generate gcov noise; one failed object must not
        # make the whole run uninterpretable. Return whatever was produced.
        return obj_dir.glob("*.gcov.json.gz")
    return produced


def iter_json_files(paths: Iterable[Path]) -> Iterable[dict]:
    for path in paths:
        try:
            with gzip.open(path, "rt", encoding="utf-8") as handle:
                yield json.load(handle)
        except (OSError, json.JSONDecodeError):
            continue


def add_line(lines: Dict[LineKey, int], path: Path, line: int, count: int) -> None:
    lines[(str(real(path)), line)] = max(lines.get((str(real(path)), line), 0), count)


def add_function(functions: Dict[FuncKey, int], key: FuncKey, executed: bool) -> None:
    functions[key] = max(functions.get(key, 0), 1 if executed else 0)


def add_branch(branches: Dict[BranchKey, int], key: BranchKey, count: int) -> None:
    branches[key] = max(branches.get(key, 0), count)


def consume_document(
    document: dict,
    source_root: Path,
    lines: Dict[LineKey, int],
    functions: Dict[FuncKey, int],
    branches: Dict[BranchKey, int],
) -> None:
    for file_data in document.get("files", []):
        source = Path(str(file_data.get("file", "")))
        if not source.is_absolute():
            source = source_root.parent / source
        if not relevant(source, source_root):
            continue

        for line in file_data.get("lines", []):
            if not isinstance(line, dict):
                continue
            count = line.get("count")
            if not isinstance(count, int):
                continue
            line_number = int(line.get("line_number", 0))
            if line_number > 0:
                add_line(lines, source, line_number, count)

        for function in file_data.get("functions", []):
            if not isinstance(function, dict):
                continue
            definition_file = str(function.get("definition_file", str(source)))
            fpath = Path(definition_file)
            if not fpath.is_absolute():
                fpath = source.parent / fpath
            if not relevant(fpath, source_root):
                continue
            name = str(function.get("demangled_name") or function.get("name", "?"))
            start_line = int(function.get("start_line", 0))
            executed_count = int(function.get("execution_count", function.get("executed_count", 0)) or 0)
            returned = int(function.get("returned", 0) or 0)
            executed = executed_count > 0 or returned > 0
            add_function(functions, (str(real(fpath)), name, start_line), executed)

        for line in file_data.get("lines", []):
            if not isinstance(line, dict):
                continue
            line_number = int(line.get("line_number", 0))
            for index, branch in enumerate(line.get("branches", []) or []):
                if not isinstance(branch, dict):
                    continue
                count = branch.get("count")
                if not isinstance(count, int):
                    continue
                add_branch(branches, (str(real(source)), line_number, index), count)


def summarize(items: Dict[object, int], minimum: float, label: str) -> Tuple[float, int, int, bool]:
    total = len(items)
    covered = sum(1 for count in items.values() if count > 0)
    percent = (covered * 100.0 / total) if total else 100.0
    passed = percent + 1e-9 >= minimum
    return percent, covered, total, passed


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-root", required=True, type=Path)
    parser.add_argument("--source-root", required=True, type=Path)
    parser.add_argument("--gcov", default=os.environ.get("GCOV", "gcov"))
    parser.add_argument("--line-min", type=float, default=float(os.environ.get("LINE_COVERAGE_MIN", "70")))
    parser.add_argument("--function-min", type=float, default=float(os.environ.get("FUNCTION_COVERAGE_MIN", "70")))
    parser.add_argument("--branch-min", type=float, default=float(os.environ.get("BRANCH_COVERAGE_MIN", "0")))
    parser.add_argument("--top", type=int, default=20)
    args = parser.parse_args()

    build_root = args.build_root.resolve()
    source_root = args.source_root.resolve()
    gcda_files = find_gcda_files(build_root)
    if not gcda_files:
        print(f"ERROR: no coverage data under {build_root}", file=sys.stderr)
        return 2

    lines: Dict[LineKey, int] = {}
    functions: Dict[FuncKey, int] = {}
    branches: Dict[BranchKey, int] = {}
    parsed_files = 0

    for gcda in gcda_files:
        produced = list(run_gcov_json(gcda, args.gcov))
        parsed_files += len(produced)
        for document in iter_json_files(produced):
            consume_document(document, source_root, lines, functions, branches)

    if not lines:
        print("ERROR: gcov produced no production-source line data", file=sys.stderr)
        return 2

    line_pct, line_cov, line_total, line_ok = summarize(lines, args.line_min, "lines")
    func_pct, func_cov, func_total, func_ok = summarize(functions, args.function_min, "functions")
    branch_pct, branch_cov, branch_total, branch_ok = summarize(branches, args.branch_min, "branches")

    print("banal coverage gates")
    print(f"  gcov objects: {len(gcda_files)}")
    print(f"  gcov reports: {parsed_files}")
    print(f"  line:     {line_cov}/{line_total} = {line_pct:.2f}% (gate {args.line_min:.2f}%) {'PASS' if line_ok else 'FAIL'}")
    print(f"  function: {func_cov}/{func_total} = {func_pct:.2f}% (gate {args.function_min:.2f}%) {'PASS' if func_ok else 'FAIL'}")
    if args.branch_min > 0:
        print(f"  branch:   {branch_cov}/{branch_total} = {branch_pct:.2f}% (gate {args.branch_min:.2f}%) {'PASS' if branch_ok else 'FAIL'}")
    else:
        print(f"  branch:   {branch_cov}/{branch_total} = {branch_pct:.2f}% (informational)")

    if line_ok and func_ok and branch_ok:
        print("COVERAGE GATES: PASS")
        return 0

    print("COVERAGE GATES: FAIL", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
