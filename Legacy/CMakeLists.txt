# Banal engine — top-level build.
# Spec: 02-RepositoryLayout.md. Style: Hazel conventions (see 14-CodeStyle.md).
cmake_minimum_required(VERSION 3.20)

# ---------------------------------------------------------------------------
# Project + language standard. C++20 is mandatory for the whole engine.
# ---------------------------------------------------------------------------
project(banal
  VERSION 0.1.0
  DESCRIPTION "A production-grade, simple 3D game engine"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The test macros need the conforming preprocessor.
if(MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/Zc:preprocessor> $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release Dist)
endif()

# "Dist" is the runtime-only shipping config: no asserts, no editor, no RPC.
if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  add_compile_definitions(BS_DIST=1)
endif()

# Single global build folder keeps the editor/runtime/tools side by side.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ---------------------------------------------------------------------------
# Dependencies. Per spec 02: FetchContent pinned to commit SHAs; single-file
# libs vendored under third_party/single_file; the Vulkan SDK is the only
# system dependency. Nothing below is fetched at configure time so the core
# library stays buildable with just a C++20 compiler.
# ---------------------------------------------------------------------------
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(ThirdParty)   # FetchContent helpers + vendored single-file headers

# ---------------------------------------------------------------------------
# Libraries and executables. The runtime never links editor code (editor is a
# standalone executable; stripping is verified by a CI symbol check).
# ---------------------------------------------------------------------------
option(BS_ENABLE_COVERAGE "Instrument C++ sources with gcov coverage flags" OFF)
if(BS_ENABLE_COVERAGE)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:--coverage>)
  add_link_options(--coverage)
endif()

add_subdirectory(src/banal/core)
add_subdirectory(src/banal/asset)
add_subdirectory(src/banal/ecs)      # spec 05 — ECS + scene (EnTT behind Scene)
add_subdirectory(src/banal/physics)  # M3
add_subdirectory(src/banal/audio)    # spec 08 — miniaudio engine + ECS sync
# Scripting (spec 09) vendors Lua 5.4, which ships as C sources, so the C
# language is enabled right here — enable_language only publishes its compiler
# settings to the scope it is called from, and this is the scope that builds the
# module. Everything above still needs nothing but a C++20 compiler (spec 03).
enable_language(C)
add_subdirectory(src/banal/scripting) # spec 09 — Lua 5.4 + sol2 scripting
# Renderer (spec 06, M4): NVRHI-style abstraction + headless null backend. The real
# Vulkan backend is the one system dependency; the null backend runs the pipeline
# on CPU so the renderer builds and tests headless.
add_subdirectory(src/banal/renderer)
add_subdirectory(src/banal/editor)   # M8 — headless editor command/play-mode surface
add_subdirectory(src/banal/rpc)      # M9 — agent-control JSON-RPC server + CLI/MCP
add_subdirectory(src/banal/export)   # M10 — one-shot export pipeline

# Interactive Dear ImGui editor UI (spec 10, M14). Gated on top of the renderer
# windowing + Vulkan options so the headless build never links ImGui/GLFW.
option(BS_EDITOR_IMGUI "Build the interactive Dear ImGui editor (requires BS_RENDERER_WINDOWING + BS_RENDERER_VULKAN)" OFF)
if(BS_EDITOR_IMGUI)
    if(NOT BS_RENDERER_WINDOWING)
        message(FATAL_ERROR "BS_EDITOR_IMGUI requires BS_RENDERER_WINDOWING")
    endif()
    if(NOT BS_RENDERER_VULKAN)
        message(FATAL_ERROR "BS_EDITOR_IMGUI requires BS_RENDERER_VULKAN")
    endif()
    add_subdirectory(src/banal/editor/imgui)
endif()

add_executable(banalRuntime src/runtime/main.cpp)     # M1
add_executable(banalEditor src/editor-app/main.cpp)   # M8
add_executable(banalExport src/export-app/main.cpp)   # M10

# Both executables consume the core (logging, app loop, clock), so they must
# link it — that also propagates the core's PUBLIC include dir to them. The
# The runtime additionally owns the scene, so it links the ECS (spec 05).
# The editor links the editor core (which brings banalcore + banalecs transitively);
# the runtime must never link the editor (editor is a standalone executable).
target_link_libraries(banalRuntime PRIVATE banalcore banalecs banalasset)
target_link_libraries(banalEditor  PRIVATE banalcore banalecs banaleditor)
# M14: the interactive ImGui editor host is wired into the editor app so
# `banalEditor --ui` opens a window and draws frames. Gated by the option so
# headless/null builds keep the previous binary exactly.
if(BS_EDITOR_IMGUI)
    target_link_libraries(banalEditor PRIVATE banaleditorimgui)
    target_compile_definitions(banalEditor PRIVATE BS_EDITOR_IMGUI=1)
endif()
target_link_libraries(banalExport  PRIVATE banal_export banalcore banalasset banalecs)

# ---------------------------------------------------------------------------
# Tests. doctest; 5 layers; coverage gates live in CI (see 13-Testing.md).
# ---------------------------------------------------------------------------
enable_testing()
add_subdirectory(tests)
