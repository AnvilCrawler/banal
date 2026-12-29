# Tests (spec 13). Uses a minimal dependency-free harness here; CI swaps in
# doctest. The core test target builds with only a C++20 compiler.
add_executable(banal_core_tests
    test_main.cpp
    test_core.cpp
)

target_include_directories(banal_core_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_core_tests PRIVATE banalcore)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banal_core_tests PRIVATE BS_DIST=1)
endif()

add_test(NAME core COMMAND banal_core_tests)
