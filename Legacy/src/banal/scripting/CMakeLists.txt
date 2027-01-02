# banal/scripting — Lua 5.4 + sol2 scripting layer (spec 09, milestone M7).
#
# Lua and sol2 are vendored single-file sources (spec 02), so the library
# configures and builds offline; see cmake/ThirdParty.cmake for the pins and
# the FetchContent fallback. Nothing here touches ECS, asset or core code: the
# scripting layer sits on top of Scene (spec 05) and reaches components through
# the reflection layer only.
banal_provide_lua()
banal_provide_sol2()

add_library(banascript
    src/ScriptEngine.cpp
    src/ScriptApi.cpp
    src/ScriptSystem.cpp
)

target_include_directories(banascript PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(banascript PUBLIC cxx_std_20)
set_target_properties(banascript PROPERTIES CXX_EXTENSIONS OFF)

# SOL_DEFAULT_PASS_ON_ERROR: sol2 must not throw on a script error. A script
# error is data (it goes to the log and the error list), not a C++ exception,
# so every protected call returns an invalid result the engine inspects itself.
target_compile_definitions(banascript PUBLIC SOL_DEFAULT_PASS_ON_ERROR=1)

# banalcore and banalecs are PUBLIC: ScriptComponent/ScriptVariables and the
# Scene appear in this module's public headers.
target_link_libraries(banascript PUBLIC banalcore banalecs banal_sol2)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banascript PUBLIC BS_DIST=1)
endif()
