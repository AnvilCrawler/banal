#pragma once
// tests/test_harness.hpp — minimal test harness.
// Spec 13 uses doctest; this keeps the core buildable standalone with only a
// C++20 compiler. Swap in doctest for CI by replacing this header.
#include <cstdio>
#include <string>
#include <functional>
#include <vector>

namespace test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> r;
    return r;
}
inline int& Failures() {
    static int f = 0;
    return f;
}
inline int& Checks() {
    static int c = 0;
    return c;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        Registry().push_back({name, std::move(fn)});
    }
};

inline void ReportFailure(const char* file, int line, const std::string& expr) {
    ++Failures();
    std::printf("    FAIL %s:%d: CHECK(%s)\n", file, line, expr.c_str());
}

inline int RunAll() {
    int passed = 0;
    for (auto& tc : Registry()) {
        int before = Failures();
        std::printf("[ RUN      ] %s\n", tc.name.c_str());
        std::fflush(stdout);
        tc.fn();
        std::fflush(stdout);
        if (Failures() == before) {
            ++passed;
            std::printf("[   PASSED  ] %s\n", tc.name.c_str());
        } else {
            std::printf("[   FAILED  ] %s\n", tc.name.c_str());
        }
    }
    std::printf("\n%d/%d test cases passed; %d checks, %d failure(s)\n",
                passed, static_cast<int>(Registry().size()), Checks(), Failures());
    return Failures() == 0 ? 0 : 1;
}

} // namespace test

#define BS_TEST_CASE(name)                                                    \
    static void bs_test_##name();                                             \
    static ::test::Registrar bs_reg_##name(#name, bs_test_##name);            \
    static void bs_test_##name()

#define BS_CHECK(cond)                                                        \
    do {                                                                      \
        ++::test::Checks();                                                   \
        if (!(cond)) {                                                        \
            ::test::ReportFailure(__FILE__, __LINE__, #cond);                 \
        }                                                                     \
    } while (0)

#define BS_CHECK_EQ(a, b)                                                     \
    do {                                                                      \
        ++::test::Checks();                                                   \
        if (!((a) == (b))) {                                                  \
            ::test::ReportFailure(__FILE__, __LINE__, #a " == " #b);          \
        }                                                                     \
    } while (0)
