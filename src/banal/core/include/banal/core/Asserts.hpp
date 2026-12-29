#pragma once
// banal/core/Asserts.hpp — assertion + failure handling.
// Spec 03 (asserts). In Dist builds asserts are compiled out.
#include <banal/core/Base.hpp>
#include <banal/core/Logging.hpp>
#include <string>

#ifndef BS_DIST
#define BS_ASSERT(expr)                                                            \
    do {                                                                           \
        if (!(expr)) {                                                             \
            ::banal::bs_error("ASSERT FAILED: " #expr " @ " __FILE__ ":"          \
                              std::to_string(__LINE__));                           \
            std::abort();                                                          \
        }                                                                          \
    } while (false)

#define BS_ASSERT_MSG(expr, msg)                                                   \
    do {                                                                           \
        if (!(expr)) {                                                             \
            ::banal::bs_error("ASSERT FAILED: " #expr " — " msg " @ " __FILE__    \
                              ":" std::to_string(__LINE__));                       \
            std::abort();                                                          \
        }                                                                          \
    } while (false)

#define BS_UNREACHABLE()                                                           \
    do {                                                                           \
        ::banal::bs_error("UNREACHABLE CODE @ " __FILE__ ":" std::to_string(__LINE__)); \
        std::abort();                                                              \
    } while (false)
#else
#define BS_ASSERT(expr) (void)0
#define BS_ASSERT_MSG(expr, msg) (void)0
#define BS_UNREACHABLE() (void)0
#endif
