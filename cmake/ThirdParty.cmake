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

# --- Lua 5.4 + sol2: the scripting layer (spec 02 dependency table, spec 09) -
# Lua is a small C library and sol2 is header-only, so both follow the same
# two-step rule as EnTT: the vendored copy under third_party/single_file wins
# (offline builds, spec 02), otherwise the pinned archive is fetched.
#
# Lua's own build is a plain Makefile, so the fetched case is compiled here
# from its src/*.c the same way the vendored case is; lua.c (the standalone
# interpreter) and luac.c (the standalone compiler) are excluded because a
# library must not define main().
set(BANAL_LUA_VERSION "5.4.6")
set(BANAL_LUA_URL "https://www.lua.org/ftp/lua-${BANAL_LUA_VERSION}.tar.gz")
set(BANAL_LUA_SHA256 "7d5ea1b9cb6aa0b59ca3dde1c6adcb57ef83a1ba8e5432c0ecd06bf439b3ad88")
# --- doctest: the testing framework (spec 02 dependency table, spec 13) -----
# doctest is the single-header test framework pinned under spec 02. Like EnTT,
# the vendored header wins for offline builds; otherwise the pinned archive is
# fetched and its include directory is used.
set(BANAL_DOCTEST_TAG "v2.4.11")
set(BANAL_DOCTEST_SHA "5149b1ab868b279fa7b3f60734840157fb86d44d")
set(BANAL_DOCTEST_URL "https://github.com/doctest/doctest/archive/refs/tags/${BANAL_DOCTEST_TAG}.tar.gz")
set(BANAL_DOCTEST_SHA256 "632ed2c05a7f53fa961381497bf8069093f0d6628c5f26286161fbd32a560186")

function(banal_provide_doctest)
  if(TARGET banal_doctest)
    return()
  endif()

  add_library(banal_doctest INTERFACE)
  target_compile_features(banal_doctest INTERFACE cxx_std_20)

  set(vendored_dir "${PROJECT_SOURCE_DIR}/third_party/single_file")
  if(EXISTS "${vendored_dir}/doctest/doctest.h")
    target_include_directories(banal_doctest INTERFACE "${vendored_dir}")
    message(STATUS "doctest: using vendored ${BANAL_DOCTEST_TAG} (${vendored_dir}/doctest/doctest.h)")
    return()
  endif()

  include(FetchContent)
  FetchContent_Declare(doctest
    URL      "${BANAL_DOCTEST_URL}"
    URL_HASH SHA256=${BANAL_DOCTEST_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_GetProperties(doctest)
  if(NOT doctest_POPULATED)
    FetchContent_Populate(doctest)
  endif()
  # Header-only use: doctest's own CMake package/tests/examples are never built.
  target_include_directories(banal_doctest INTERFACE "${doctest_SOURCE_DIR}")
  message(STATUS "doctest: fetched ${BANAL_DOCTEST_TAG} (${BANAL_DOCTEST_SHA})")
endfunction()

set(BANAL_SOL2_TAG "v3.5.0")
set(BANAL_SOL2_SHA "9190880c593dfb018ccf5cc9729ab87739709862")
set(BANAL_SOL2_URL "https://github.com/ThePhD/sol2/archive/refs/tags/${BANAL_SOL2_TAG}.tar.gz")
set(BANAL_SOL2_SHA256 "86c0f6d2836b184a250fc2907091c076bf53c9603dd291eaebade36cc342e13c")

function(banal_provide_lua)
  if(TARGET banal_lua)
    return()
  endif()

  # Lua is C: the project() line declares CXX only, so the top-level
  # CMakeLists.txt calls enable_language(C) next to this module's
  # add_subdirectory. It must stay there — enable_language only publishes its
  # compiler settings to the scope it is called from, and a function has its own.

  # PROJECT_SOURCE_DIR, not CMAKE_CURRENT_SOURCE_DIR (see banal_provide_entt).
  set(vendored_dir "${PROJECT_SOURCE_DIR}/third_party/single_file")
  if(EXISTS "${vendored_dir}/lua/lua.h")
    set(lua_src_dir "${vendored_dir}/lua")
    message(STATUS "Lua: using vendored ${BANAL_LUA_VERSION} (${lua_src_dir})")
  else()
    include(FetchContent)
    FetchContent_Declare(lua
      URL      "${BANAL_LUA_URL}"
      URL_HASH SHA256=${BANAL_LUA_SHA256}
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(lua)
    if(NOT lua_POPULATED)
      FetchContent_Populate(lua)
    endif()
    set(lua_src_dir "${lua_SOURCE_DIR}/src")
    message(STATUS "Lua: fetched ${BANAL_LUA_VERSION}")
  endif()

  file(GLOB lua_sources CONFIGURE_DEPENDS "${lua_src_dir}/*.c")
  list(FILTER lua_sources EXCLUDE REGEX "/(lua|luac)\\.c$")
  add_library(banal_lua STATIC ${lua_sources})
  target_include_directories(banal_lua PUBLIC "${lua_src_dir}")
  set_target_properties(banal_lua PROPERTIES POSITION_INDEPENDENT_CODE ON C_EXTENSIONS OFF)
  if(MSVC)
    # Lua's C uses fopen/strerror unconditionally; MSVC only warns, and the
    # engine does not want third-party noise in its build log.
    target_compile_definitions(banal_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
  # loadlib.c (pulled in only when the `package` library is opened) uses dlopen.
  target_link_libraries(banal_lua PUBLIC ${CMAKE_DL_LIBS})
endfunction()

function(banal_provide_sol2)
  if(TARGET banal_sol2)
    return()
  endif()

  add_library(banal_sol2 INTERFACE)
  target_compile_features(banal_sol2 INTERFACE cxx_std_20)

  set(vendored_dir "${PROJECT_SOURCE_DIR}/third_party/single_file")
  if(EXISTS "${vendored_dir}/sol/sol.hpp")
    target_include_directories(banal_sol2 INTERFACE "${vendored_dir}")
    message(STATUS "sol2: using vendored ${BANAL_SOL2_TAG} (${vendored_dir}/sol/sol.hpp)")
  else()
    include(FetchContent)
    FetchContent_Declare(sol2
      URL      "${BANAL_SOL2_URL}"
      URL_HASH SHA256=${BANAL_SOL2_SHA256}
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(sol2)
    if(NOT sol2_POPULATED)
      FetchContent_Populate(sol2)
    endif()
    # Header-only use: sol2's own CMakeLists would add its tests/examples.
    target_include_directories(banal_sol2 INTERFACE "${sol2_SOURCE_DIR}/include")
    message(STATUS "sol2: fetched ${BANAL_SOL2_TAG} (${BANAL_SOL2_SHA})")
  endif()

  target_link_libraries(banal_sol2 INTERFACE banal_lua)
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
