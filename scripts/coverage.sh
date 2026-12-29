#!/usr/bin/env bash
set -euo pipefail

# Build coverage variant
cmake -S . -B build-cov -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="--coverage -O0" -DCMAKE_EXE_LINKER_FLAGS="--coverage"
cmake --build build-cov -j
# Run tests
ctest --test-dir build-cov --output-on-failure
# Generate coverage info
lcov --directory build-cov --capture --output-file coverage.info
# Remove system libraries
lcov --remove coverage.info '/usr/*' --output-file coverage.info
# Generate HTML report
genhtml coverage.info --output-directory coverage-report
# Get summary
pct=$(lcov --summary coverage.info | grep 'lines' | awk '{print $2}' | tr -d '%')
echo "Coverage: $pct%"
# Set threshold
threshold=84.9
# Compare
if (( $(echo "$pct < $threshold" | bc -l) )); then
  echo "Coverage $pct% is below threshold $threshold% - failing CI"
  exit 1
else
  echo "Coverage $pct% meets threshold $threshold%"
  exit 0
fi
