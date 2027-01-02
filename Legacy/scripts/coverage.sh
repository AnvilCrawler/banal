#!/usr/bin/env bash
# Build with GCC coverage instrumentation, run the full null-backend ctest suite,
# then enforce line/function coverage gates for production source only.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-${BUILD_COVERAGE_DIR:-$ROOT/build-coverage}}"

LINE_COVERAGE_MIN="${LINE_COVERAGE_MIN:-80}"
FUNCTION_COVERAGE_MIN="${FUNCTION_COVERAGE_MIN:-80}"
BRANCH_COVERAGE_MIN="${BRANCH_COVERAGE_MIN:-40}"

if [[ -n "${DEV_ENV:-}" ]]; then
  # shellcheck disable=SC1090
  source "$DEV_ENV"
elif [[ -f "$HOME/dev-env.sh" ]]; then
  # shellcheck disable=SC1090
  source "$HOME/dev-env.sh"
fi

cmake -S "$ROOT" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBS_RENDERER_VULKAN=OFF \
  -DBS_ENABLE_COVERAGE=ON \
  -DCMAKE_CXX_FLAGS="--coverage -Og -g" \
  -DCMAKE_EXE_LINKER_FLAGS="--coverage"

cmake --build "$BUILD" -j"$(nproc)"
ctest --test-dir "$BUILD" --output-on-failure

python3 "$ROOT/scripts/coverage_report.py" \
  --build-root "$BUILD" \
  --source-root "$ROOT/src/banal" \
  --gcov "${GCOV:-gcov}" \
  --line-min "$LINE_COVERAGE_MIN" \
  --function-min "$FUNCTION_COVERAGE_MIN" \
  --branch-min "$BRANCH_COVERAGE_MIN"
