#pragma once
// banal/core/Asserts.hpp — assertion + failure handling.
// Spec 03 (asserts). In Dist builds asserts are compiled out.
#include <banal/core/Base.hpp>
#include <banal/core/Logging.hpp>
#include <string>
#include <cstdlib>

#ifndef BS_DIST
// The file:line suffix is built with std::string concatenation — you cannot
// juxtapose a string literal against a function call.
#define BS_ASSERT(expr)                                                            \
    do {                                                                           \
        if (!(expr)) {                                                             \
            ::banal::bs_error(std::string("ASSERT FAILED: ") + #expr + " @ "       \
                              + __FILE__ + ":" + std::to_string(__LINE__));        \
            std::abort();                                                          \
        }                                                                          \
    } while (false)

#define BS_ASSERT_MSG(expr, msg)                                                   \
    do {                                                                           \
        if (!(expr)) {                                                             \
            ::banal::bs_error(std::string("ASSERT FAILED: ") + #expr + " — " +     \
                              (msg) + " @ " + __FILE__ + ":" +                     \
                              std::to_string(__LINE__));                           \
            std::abort();                                                          \
        }                                                                          \
    } while (false)

#define BS_UNREACHABLE()                                                           \
    do {                                                                           \
        ::banal::bs_error(std::string("UNREACHABLE CODE @ ") + __FILE__ + ":" +    \
                          std::to_string(__LINE__));                               \
        std::abort();                                                              \
    } while (false)
#else
#define BS_ASSERT(expr) ((void)(expr))
#define BS_ASSERT_MSG(expr, msg) ((void)(expr))
#define BS_UNREACHABLE() ((void)0)
#endif
