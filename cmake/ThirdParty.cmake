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

# --- Example pinned fetches (disabled until toolchain/network is present) ---
# include(FetchContent)
# set(NLOHMANN_JSON_SHA "…")   # 3.x release commit
# set(DOCTEST_SHA "…")         # 2.x release commit
# set(ENTT_SHA "…")            # 3.x release commit
# set(JOLT_PHYSICS_SHA "…")    # 5.x release commit
# function(fetch_one url sha target)
#   FetchContent_Declare(${target} URL ${url} GIT_TAG ${sha})
#   FetchContent_MakeAvailable(${target})
# endfunction()
