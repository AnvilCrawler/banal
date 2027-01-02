#!/usr/bin/env bash
# Runs every test layer in CI order (Docs/design/13-Testing.md section 13.7.1).
set -euo pipefail

usage()
{
    echo "Usage: $0 [--preset <name>] [--skip-gpu] [--skip-slow] [--keep-going]"
}

preset=debug
skip_gpu=0
skip_slow=0
keep_going=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --preset)
            [[ $# -ge 2 ]] || { usage >&2; exit 2; }
            preset="$2"
            shift
            ;;
        --skip-gpu) skip_gpu=1 ;;
        --skip-slow) skip_slow=1 ;;
        --keep-going) keep_going=1 ;;
        --help) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
    shift
done

cd "$(dirname "${BASH_SOURCE[0]}")/.."
build="build/$preset"
editor="$build/bin/BanalEditor"
summary=()
failed=0

print_summary()
{
    printf '\n%-16s %-8s %s\n' Step Result Duration
    printf '%s\n' "${summary[@]}"
}

skip()
{
    summary+=("$(printf '%-16s %-8s %s' "$1" SKIPPED "$2")")
}

# run <name> <command...>: bash ignores set -e inside a tested function, so steps chain with &&.
run()
{
    local name="$1" start=$SECONDS result=PASSED
    shift
    echo "==== $name"
    "$@" || result=FAILED
    summary+=("$(printf '%-16s %-8s %ds' "$name" "$result" $((SECONDS - start)))")
    if [[ $result == FAILED ]]; then
        failed=1
        if [[ $keep_going -eq 0 ]]; then
            print_summary
            exit 1
        fi
    fi
}

build_step()
{
    cmake --preset "$preset" && cmake --build --preset "$preset"
}

static_checks()
{
    local formatter=clang-format
    if command -v clang-format-18 >/dev/null; then formatter=clang-format-18; fi
    find Banal Editor Runtime Tools/BanalCTL Tests -path Tests/Data -prune -o \( -name '*.h' -o -name '*.cpp' \) -print0 |
        xargs -0 "$formatter" --dry-run --Werror &&
        python3 Tools/check_includes.py &&
        python3 Tools/ci/check_test_labels.py "$build"
}

label()
{
    ctest --test-dir "$build" -L "^$1\$" --output-on-failure
}

# run_label <name>: a layer without tests must not look as if it had passed.
run_label()
{
    if [[ "$(ctest --test-dir "$build" -N -L "^$1\$")" == *"Total Tests: 0"* ]]; then
        skip "$1" "no tests have this label yet"
    else
        run "$1" label "$1"
    fi
}

project_tests()
{
    local project
    "$editor" --headless --project Tests/Projects/FeatureTest/FeatureTest.bsproj --run-tests --coverage || return 1
    for project in Tests/Projects/Samples/*/*.bsproj; do
        [[ -f $project ]] || continue
        "$editor" --headless --project "$project" --run-tests || return 1
    done
}

run Build build_step
run "Static checks" static_checks
run_label Unit
if [[ $skip_gpu -eq 1 ]]; then
    skip Gpu "--skip-gpu"
    skip Editor "--skip-gpu"
    skip Projects "--skip-gpu"
else
    run_label Gpu
    run_label Editor
    help="$("$editor" --help 2>&1 || true)"
    if [[ $help == *--run-tests* ]]; then
        run Projects project_tests
    else
        skip Projects "BanalEditor has no --run-tests yet"
    fi
fi
if [[ $skip_slow -eq 1 || $skip_gpu -eq 1 ]]; then
    skip Slow "--skip-slow or --skip-gpu"
else
    run_label Slow
fi

print_summary
exit $failed
