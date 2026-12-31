# Test Strategy for Banal Engine

## Overview

The Banal engine is a C++20 library that provides a minimal, high-performance core engine for game logic. This document defines the unit, roundtrip, smoke, golden‑image testing strategy, coverage gates, CI contract, and future renderer milestone testing plan.

## Unit Tests

* Focus on small, isolated functions and classes in `src/banal/core`.
* Use the new `TestKit.hpp` harness for fail‑fast, timing, and test listing.
* Compile with `-Wall -Wextra -Werror -std=c++20`.
* Measure line/branch coverage with `gcov/lcov`.

## Round‑Trip Tests

* Verify that data structures can be serialized to a binary format and deserialized back to the same state.
* Use the `tests/harness` harness to run each round‑trip test case and record timing.

## Smoke Tests

* `runtime_smoke` launches the binary `./build/bin/banalRuntime` and checks basic functionality.
* Add a new smoke test that validates the command‑line interface and help output.

## Golden‑Image Strategy (Future Renderer M6+)

* For each renderer milestone, capture a reference screenshot of the default scene.
* Store golden images in `docs/goldens/`.
* Compare screenshots with `compare_images.py` that uses pixel‑wise diff and tolerates minor anti‑aliasing variations.
* Flag regression if pixel difference exceeds 0.01%.

## Coverage Gates

* **Core coverage target:** ≥ 85 % (line coverage) on `src/banal/core`.
* **Gate value:** 84.9 % – set slightly below the measured value.
* The `scripts/coverage.sh` script fails the CI job if coverage drops below this gate.

## CI Contract

* GitHub Actions workflow in `.github/workflows/ci.yml`.
* Jobs:
  * `build` – compile and run tests.
  * `coverage` – build with `--coverage`, run tests, publish artifact, and gate.
  * `ubsan` – compile with `-fsanitize=undefined` and run tests.
* All jobs run on `ubuntu‑latest`.
* No external dependencies beyond `g++`, `cmake`, and `lcov`.

## Extending Tests

* New tests should be placed under `tests/` and added to `tests/CMakeLists.txt`.
* Use the `TestKit.hpp` harness for new unit tests.
* Golden‑image tests for renderer milestones will be added under `tests/goldens/`.
