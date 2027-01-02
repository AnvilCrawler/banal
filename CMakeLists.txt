cmake_minimum_required(VERSION 3.30)

# Our plain set() calls must override option() defaults in old subprojects (NVRHI declares 3.11).
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

if(CMAKE_HOST_APPLE)
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "Minimum macOS version")
	set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "macOS architectures (arm64 only)")
	# nfd and GLFW ship Objective-C sources, and neither enables the language project-wide.
	set(banal_languages C CXX OBJC)
else()
	set(banal_languages C CXX)
endif()

project(Banal VERSION 0.1.0 DESCRIPTION "Banal - 3D game engine" LANGUAGES ${banal_languages})

# ---- Build type ----
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE)
	message(FATAL_ERROR "Use a preset: cmake --preset debug | release | dist | asan (see CMakePresets.json)")
endif()
if(NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|Release|Dist)$")
	message(FATAL_ERROR "CMAKE_BUILD_TYPE must be one of: Debug;Release;Dist")
endif()

# ---- Options ----
option(BS_BUILD_EDITOR "Build the editor, BanalCTL and the editor tests" ON)
option(BS_BUILD_TESTS "Build the test executables and register them with CTest" ON)
option(BS_ENABLE_PROFILING "Build with the Tracy profiler" OFF)
option(BS_WARNINGS_AS_ERRORS "Treat warnings in first-party targets as errors" ON)
option(BS_ENABLE_SANITIZERS "ASan and UBSan on every target (Linux/macOS, Debug)" OFF)
option(BS_ENABLE_TSAN "ThreadSanitizer on every target (Clang on Linux, Debug)" OFF)
option(BS_BUILD_FUZZERS "Build the libFuzzer targets" OFF)
option(BS_TEST_SELF_TEST_PROBES "Compile the probe tests that check the test harness itself" ON)

if(CMAKE_BUILD_TYPE STREQUAL "Dist" AND (BS_BUILD_EDITOR OR BS_BUILD_TESTS))
	message(FATAL_ERROR "Dist builds only BanalRuntime: configure with -DBS_BUILD_EDITOR=OFF -DBS_BUILD_TESTS=OFF (the 'dist' preset does this)")
endif()

# ---- Global settings ----
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20 modules here, and the dependency scan for them breaks on paths with spaces under MSVC.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---- Dist configuration: Release flags plus LTO. Must precede every target. ----
foreach(lang C CXX)
	set(CMAKE_${lang}_FLAGS_DIST "${CMAKE_${lang}_FLAGS_RELEASE}" CACHE STRING "${lang} flags for Dist" FORCE)
endforeach()
foreach(kind EXE SHARED MODULE STATIC)
	set(CMAKE_${kind}_LINKER_FLAGS_DIST "${CMAKE_${kind}_LINKER_FLAGS_RELEASE}" CACHE STRING "${kind} linker flags for Dist" FORCE)
endforeach()
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DIST ON)
# The empty last entry falls back to the imported target's untyped location.
set(CMAKE_MAP_IMPORTED_CONFIG_DIST "Release;RelWithDebInfo;")

# ---- Sanitizers ----
if(BS_ENABLE_SANITIZERS)
	if(MSVC OR NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
		message(FATAL_ERROR "BS_ENABLE_SANITIZERS requires Linux/macOS and CMAKE_BUILD_TYPE=Debug")
	endif()
	add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
	add_link_options(-fsanitize=address,undefined)
endif()
if(BS_ENABLE_TSAN)
	if(BS_ENABLE_SANITIZERS)
		message(FATAL_ERROR "BS_ENABLE_TSAN cannot be combined with BS_ENABLE_SANITIZERS")
	endif()
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
		message(FATAL_ERROR "BS_ENABLE_TSAN requires Clang on Linux and CMAKE_BUILD_TYPE=Debug")
	endif()
	add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
	add_link_options(-fsanitize=thread)
endif()
if(BS_BUILD_FUZZERS)
	if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT BS_ENABLE_SANITIZERS OR NOT BS_BUILD_EDITOR)
		message(FATAL_ERROR "BS_BUILD_FUZZERS requires Clang, BS_ENABLE_SANITIZERS=ON and BS_BUILD_EDITOR=ON")
	endif()
	add_compile_options(-fsanitize=fuzzer-no-link)
endif()

# ---- Modules and targets ----
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(Platform)
include(Dependencies)
include(Shaders)

add_subdirectory(Banal)
add_subdirectory(Runtime)
if(BS_BUILD_EDITOR)
	add_subdirectory(Editor)
	add_subdirectory(Tools/BanalCTL)
endif()
if(BS_BUILD_TESTS)
	enable_testing()
	include(Testing)
	add_subdirectory(Tests)
endif()
