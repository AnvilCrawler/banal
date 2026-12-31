# Test Strategy for Banal Engine

## Overview

This document defines the unit, roundtrip, smoke, and golden-image testing
strategy, coverage gates, and CI contract for the Banal engine.

## Unit Tests

* Focus on small, isolated behaviors in `src/banal/core` and each subsystem.
* Tests use doctest v2.4.11. The engine's stable `BS_TEST_CASE`, `BS_CHECK`, and
  `BS_CHECK_EQ` vocabulary is defined in `tests/test_harness.hpp` as a thin shim
  over doctest, so existing test bodies remain readable and portable.
* Each subsystem is built as its own ctest executable. Add new test files under
  `tests/` and link them to the relevant target in `tests/CMakeLists.txt`.
* The default validation configuration is the null renderer backend:
  `-DBS_RENDERER_VULKAN=OFF`. Vulkan validation uses `-DBS_RENDERER_VULKAN=ON`
  and a CPU Lavapipe or GPU device.

## Round-Trip Tests

* Verify that scenes, prefabs, assets, packages, and reflected components
  serialize and deserialize without losing state.
* Round-trip tests must assert byte-stable re-serialization where the format is
  specified to be deterministic.

## Smoke Tests

* `runtime_smoke` launches the built `banalRuntime` executable and checks that
  the packaged application loop starts and exits cleanly.
* `export_runtime_smoke` validates the export artifact against the copied runtime.
* The CI job also verifies that `banalRuntime` contains no `banal::editor`
  symbols, preserving the runtime/editor separation.

## Golden-Image Strategy (Future Renderer Work)

* For each renderer milestone, capture a reference screenshot from the default
  test scene.
* Store accepted goldens under `docs/goldens/`.
* Compare screenshots with a pixel-wise diff and a small documented tolerance for
  anti-aliasing or platform sampling differences.
* Renderer tests should fail on an unexplained golden-image diff.

## Coverage Gates

* The coverage build uses `-DBS_ENABLE_COVERAGE=ON`, which adds gcov
  instrumentation to C++ sources.
* `scripts/coverage.sh` configures `build-cov`, builds and runs the null-backend
  test suite, and generates a gcovr text, HTML, and JSON summary report.
* The gate is core line coverage on `src/banal/core`, with a minimum of 85%.
  Override it with `BANAL_COVERAGE_MIN` when evaluating a new target.
* `gcovr` must be available on `PATH`. If the compiler is not the default
  `g++`, set `GCOV_EXECUTABLE` to the matching `gcov` executable.

Example:

```sh
BANAL_COVERAGE_MIN=85 GCOV_EXECUTABLE=gcov ./scripts/coverage.sh
```

## CI Contract

* GitHub Actions workflow: `.github/workflows/ci.yml`.
* Jobs:
  * `build-test` - null-backend build, full `ctest`, renderer suite, and runtime
    symbol isolation.
  * `coverage` - coverage build, full `ctest`, gcovr reports, and the 85% core
    line-coverage gate.
* The null backend and coverage jobs run on `ubuntu-latest`.
* Vulkan/Lavapipe validation is available locally or on a self-hosted runner
  with the Vulkan SDK and `-DBS_RENDERER_VULKAN=ON`.

## Extending Tests

* New tests belong under `tests/` and must be registered in the matching ctest
  target in `tests/CMakeLists.txt`.
* Prefer a separate test executable for subsystems with heavy dependencies so a
  failure remains easy to identify in CI.
* Keep golden-image tests under `tests/goldens/` when they are added.
