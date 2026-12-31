#!/usr/bin/env bash
# Build and test with gcov instrumentation, then gate line coverage on the
# engine core. gcovr 7+ is used for report generation and the failure threshold.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

build_dir="${BANAL_COVERAGE_BUILD_DIR:-build-cov}"
min_line_coverage="${BANAL_COVERAGE_MIN:-85}"
gcov_executable="${GCOV_EXECUTABLE:-gcov}"

if ! command -v gcovr >/dev/null 2>&1; then
  echo "gcovr is required. Install it with 'pip install gcovr' or set PATH." >&2
  exit 127
fi
if ! command -v "$gcov_executable" >/dev/null 2>&1; then
  echo "gcov executable '$gcov_executable' was not found; set GCOV_EXECUTABLE to match the compiler." >&2
  exit 127
fi

cmake -S . -B "$build_dir" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBS_RENDERER_VULKAN=OFF \
  -DBS_ENABLE_COVERAGE=ON

cmake --build "$build_dir" -j"$(nproc)"
ctest --test-dir "$build_dir" --output-on-failure

mkdir -p "$root/coverage-report"

set +e
gcovr \
  --root "$root" \
  --filter '^src/banal/core/' \
  --exclude 'third_party/' \
  --exclude 'tests/' \
  --gcov-executable "$gcov_executable" \
  --exclude-unreachable-branches \
  --exclude-throw-branches \
  --txt "$root/coverage.txt" \
  --html-details "$root/coverage-report/index.html" \
  --json-summary "$root/coverage-summary.json" \
  --print-summary \
  --fail-under-line "$min_line_coverage"
status=$?
set -e

if [ "$status" -ne 0 ]; then
  echo "Core line coverage is below ${min_line_coverage}% - failing CI" >&2
  exit "$status"
fi

echo "Core line coverage meets the ${min_line_coverage}% threshold"
