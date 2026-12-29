# cmake/ThirdParty.cmake
# FetchContent helpers + vendored single-file headers.
#
# Per spec 02: dependencies are FetchContent pinned to commit SHAs; single-file
# libraries are vendored under third_party/single_file; the Vulkan SDK is the
# only system dependency. Nothing is fetched at configure time here so the core
# library builds with just a C++20 compiler. When the network/toolchain is
# available, pin each SHA in the tables below and call fetch_<name>().

find_package(Threads REQUIRED)

# Vendored single-file headers (tracked in git, no fetch needed).
add_library(banal_third_party INTERFACE)
target_include_directories(banal_third_party INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/single_file")
target_compile_features(banal_third_party INTERFACE cxx_std_20)

# --- EnTT: the ECS backend (spec 02 dependency table, spec 05 ECS) ----------
# Pinned to the v3.14.0 release commit so builds are reproducible (spec 02:
# "FetchContent pinned to commit SHAs"). EnTT is header-only: the only thing
# banalecs needs is its include dir. banal_provide_entt() defines the INTERFACE
# target banal_entt, which is what engine code links, so the source of the
# headers stays a build detail:
#   1. a vendored copy at third_party/single_file/entt/entt.hpp wins (offline
#      /air-gapped builds; spec 02 single-file rule), else
#   2. FetchContent pulls the pinned archive (hashed, so a tampered archive or
#      an upstream rewrite fails configure instead of silently changing code), else
#   3. an existing EnTT package is used (distro/conda installs).
# Nothing is downloaded unless a target actually calls banal_provide_entt(), so
# the core library remains buildable with just a C++20 compiler.
set(BANAL_ENTT_TAG "v3.14.0")
set(BANAL_ENTT_SHA "4a2d1a8541228a90e02a873dba6a980506c42c03")
# The tag archive (its SHA256 is the one below); the commit archive that GitHub
# serves for /archive/<sha>.tar.gz has a different hash for the same content.
set(BANAL_ENTT_URL "https://github.com/skypjack/entt/archive/refs/tags/${BANAL_ENTT_TAG}.tar.gz")
set(BANAL_ENTT_SHA256 "e31f6e95a30e2977a50449ef9a607a9ff40febe6f9da2a8144a183f8606f7719")
# third_party/single_file/entt/entt.hpp (the single_include file of that same
# release) is what a normal checkout builds against:
#   sha256 31be51708c7325ecb7877182fa9ee68a20fb2121ce6bcd6c1687506f0fb1c8b5

function(banal_provide_entt)
  if(TARGET banal_entt)
    return()
  endif()

  add_library(banal_entt INTERFACE)
  target_compile_features(banal_entt INTERFACE cxx_std_20)

  # PROJECT_SOURCE_DIR, not CMAKE_CURRENT_SOURCE_DIR: inside a function the
  # latter is the *caller's* dir (src/banal/ecs), not the repo root.
  set(vendored_dir "${PROJECT_SOURCE_DIR}/third_party/single_file")
  if(EXISTS "${vendored_dir}/entt/entt.hpp")
    target_include_directories(banal_entt INTERFACE "${vendored_dir}")
    message(STATUS "EnTT: using vendored single header (${vendored_dir}/entt/entt.hpp)")
    return()
  endif()

  include(FetchContent)
  FetchContent_Declare(entt
    URL      "${BANAL_ENTT_URL}"
    URL_HASH SHA256=${BANAL_ENTT_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  # Header-only use: EnTT's own tests/examples/benchmarks/libs are never built.
  set(ENTT_BUILD_TESTING   OFF CACHE BOOL "" FORCE)
  set(ENTT_BUILD_EXAMPLES  OFF CACHE BOOL "" FORCE)
  set(ENTT_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
  set(ENTT_BUILD_LIBS      OFF CACHE BOOL "" FORCE)
  set(ENTT_BUILD_SHARED    OFF CACHE BOOL "" FORCE)
  # ENTT_ID_TYPE stays the default (uint32 identifiers); banal's Entity stores
  # the raw 32-bit id plus generation, so a change here must be mirrored there.
  FetchContent_MakeAvailable(entt)
  target_link_libraries(banal_entt INTERFACE EnTT::EnTT)
  message(STATUS "EnTT: fetched ${BANAL_ENTT_TAG} (${BANAL_ENTT_SHA})")
endfunction()

# --- Example pinned fetches (disabled until their milestone needs them) -----
# include(FetchContent)
# set(NLOHMANN_JSON_SHA "…")   # 3.x release commit
# set(DOCTEST_SHA "…")         # 2.x release commit
# set(JOLT_PHYSICS_SHA "…")    # 5.x release commit
# function(fetch_one url sha target)
#   FetchContent_Declare(${target} URL ${url} GIT_TAG ${sha})
#   FetchContent_MakeAvailable(${target})
# endfunction()
