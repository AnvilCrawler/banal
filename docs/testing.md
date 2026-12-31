# Test Strategy for Banal Engine

## Overview

This document defines the unit, roundtrip, smoke, feature, golden-image, coverage,
and CI testing strategy for the Banal engine.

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
* Current full validation contains 14 ctest entries and 140 doctest cases in the
  null configuration (1679 assertions). The Vulkan configuration adds two real
  Vulkan golden cases, for 142 cases and 1773 assertions.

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

## Feature Tests

The `feature` ctest target covers end-to-end acceptance paths rather than
isolated subsystem behavior:

* RPC authentication, batching, and request/response behavior.
* Entity/component lifecycle through the editor and scene surfaces.
* Play-mode control advancing engine frames while preserving edit-mode state.
* Export package creation and `.bpak` round-trip behavior.

## Golden-Image Strategy

* Null backend goldens are stored under `tests/golden/`.
* The null renderer suite compares clear and triangle frames with a CPU
  reference rasterizer.
* The Vulkan/Lavapipe renderer suite additionally compares real Vulkan clear and
  triangle frames with the same CPU reference.
* Renderer tests fail on an unexplained golden-image diff. Platform-specific
  tolerances must be documented when a future GPU device requires them.

## Coverage Gates

* The coverage build uses `-DBS_ENABLE_COVERAGE=ON`, which adds gcov
  instrumentation to C++ sources.
* `scripts/coverage.sh` configures `build-coverage`, builds and runs the null-backend
  test suite, aggregates GCC gcov JSON data with `scripts/coverage_report.py`, and
  applies the production coverage gates.
* Coverage measures production code under `src/banal/`; tests, vendored libraries,
  and generated build outputs are excluded.
* Default gates are 80% line coverage and 80% function coverage. Branch coverage
  has a 40% gate to catch large regressions without making compiler-generated
  exception/RTTI paths brittle.
* Override gates with `LINE_COVERAGE_MIN`, `FUNCTION_COVERAGE_MIN`, and
  `BRANCH_COVERAGE_MIN`. Set `GCOV` when the compiler requires a matching gcov
  executable.

Example:

```sh
LINE_COVERAGE_MIN=80 FUNCTION_COVERAGE_MIN=80 BRANCH_COVERAGE_MIN=40 \
  ./scripts/coverage.sh build-coverage
```

## CI Contract

* GitHub Actions workflow: `.github/workflows/ci.yml`.
* Jobs:
  * `build-test` - null-backend build, full `ctest`, feature suite, renderer
    suite, and runtime symbol isolation.
  * `coverage` - coverage build, full `ctest`, dependency-free gcov report, and
    production coverage gates.
  * `vulkan-lavapipe` - future self-hosted job placeholder for Lavapipe validation
    with `-DBS_RENDERER_VULKAN=ON`.
* The null backend and coverage jobs run on `ubuntu-latest`.
* Vulkan/Lavapipe validation is currently executed on a rootless development host
  with the Vulkan SDK, GCC 14.2.0, CMake 3.31.6, and Ninja 1.12.1.

## Extending Tests

* New tests belong under `tests/` and must be registered in the matching ctest
  target in `tests/CMakeLists.txt`.
* Prefer a separate test executable for subsystems with heavy dependencies so a
  failure remains easy to identify in CI.
* Keep generated or regenerated golden images under `tests/golden/` and commit
  them only with the test that consumes them.
