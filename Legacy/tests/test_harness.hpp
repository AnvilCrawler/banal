#pragma once
// tests/test_harness.hpp — doctest compatibility shim.
// Spec 13 uses doctest; the BS_* macros remain the engine's stable test
// vocabulary while the implementation is the pinned vendored doctest header.
#include <doctest/doctest.h>

#define BS_TEST_CASE(name) TEST_CASE(#name)
#define BS_CHECK(cond) CHECK(cond)
#define BS_CHECK_EQ(a, b) CHECK((a) == (b))
