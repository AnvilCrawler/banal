# Tests (spec 13). doctest is the test framework; each ctest binary gets the
# pinned vendored header through the shared banal_doctest INTERFACE target.
banal_provide_doctest()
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

# Asset system (spec 04, milestone M2).
add_executable(banal_asset_tests
    test_main.cpp
    test_asset.cpp
)
target_include_directories(banal_asset_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_asset_tests PRIVATE banalasset)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banal_asset_tests PRIVATE BS_DIST=1)
endif()

add_test(NAME asset COMMAND banal_asset_tests)

# ECS + scene (spec 05): entities, hierarchy, components by name, deterministic
# update order, scene file round-trip and prefabs.
add_executable(banal_ecs_tests
    test_main.cpp
    test_ecs.cpp
)

target_include_directories(banal_ecs_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_ecs_tests PRIVATE banalecs)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banal_ecs_tests PRIVATE BS_DIST=1)
endif()

add_test(NAME ecs COMMAND banal_ecs_tests)

# Audio (spec 08, milestone M6): null-backend engine, VFS hook, groups,
# one-shot pool and ECS component sync — all headless and deterministic.
add_executable(banal_audio_tests
    test_main.cpp
    test_audio.cpp
)
target_include_directories(banal_audio_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_audio_tests PRIVATE banaudio)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banal_audio_tests PRIVATE BS_DIST=1)
endif()

add_test(NAME audio COMMAND banal_audio_tests)

# Scripting (spec 09): the Lua machine, sandbox, watchdog, coroutines, hot reload
# with preserved state, ECS sync and the coverage gate. Headless — no display, no
# device, no asset pipeline.
add_executable(banal_scripting_tests
    test_main.cpp
    test_scripting.cpp
)

target_include_directories(banal_scripting_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_scripting_tests PRIVATE banascript)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banal_scripting_tests PRIVATE BS_DIST=1)
endif()

add_test(NAME scripting COMMAND banal_scripting_tests)

# The headless runtime smoke test doubles as a ctest case, so `ctest` also
# covers the shipped binary's exit code (spec 12 export smoke test).
add_test(NAME runtime_smoke COMMAND banalRuntime)

# Physics tests
add_executable(banal_physics_tests
    test_main.cpp
    test_physics.cpp
)

target_include_directories(banal_physics_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../" "${CMAKE_SOURCE_DIR}/src")
target_link_directories(banal_physics_tests PRIVATE "${CMAKE_BINARY_DIR}/lib")
target_link_libraries(banal_physics_tests PRIVATE banalcore banalecs banalphysics)

add_test(NAME physics COMMAND banal_physics_tests)

# Cross-module bug regressions (report-driven): gravity integration, undo
# after destroy, JSON save/load fidelity, non-finite entity names.
add_executable(banal_bug_tests
    test_main.cpp
    test_bugs.cpp
)
target_include_directories(banal_bug_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../" "${CMAKE_SOURCE_DIR}/src")
target_link_directories(banal_bug_tests PRIVATE "${CMAKE_BINARY_DIR}/lib")
target_link_libraries(banal_bug_tests PRIVATE banalcore banalecs banalphysics banaleditor)
add_test(NAME bugs COMMAND banal_bug_tests)

# banal/editor — the headless editor command/play-mode surface (M8).
# Undoable command surface, undo/redo, selection, panel models and play-mode
# isolation. Headless.
add_executable(banal_editor_tests
    test_main.cpp
    test_editor.cpp
    test_editor_model.cpp
)


target_include_directories(banal_editor_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_directories(banal_editor_tests PRIVATE "${CMAKE_BINARY_DIR}/lib")
target_link_libraries(banal_editor_tests PRIVATE banalcore banalecs banaleditor)

add_test(NAME editor COMMAND banal_editor_tests)

# Renderer (spec 06, M4): NVRHI-style abstraction + headless null backend.
# The real backend is Vulkan; the null backend runs the whole pipeline on CPU so
# the renderer builds and tests headless.
add_executable(banal_renderer_tests
    test_main.cpp
    test_renderer.cpp
)

add_executable(banal_windowing_tests
    test_main.cpp
    test_windowing.cpp
)
target_include_directories(banal_renderer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(banal_renderer_tests PRIVATE
    BANAL_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
target_link_libraries(banal_renderer_tests PRIVATE banalrenderer)
target_link_libraries(banal_windowing_tests PRIVATE banalrenderer)
target_include_directories(banal_windowing_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

# Renderer lighting stack (spec 06, milestone M12): structural null-backend
# coverage plus a deterministic Vulkan/Lavapipe golden at test resolution.
add_executable(banal_renderer_lighting_tests
    test_main.cpp
    test_renderer_lighting.cpp
    test_descriptor_set_leak.cpp
)
target_include_directories(banal_renderer_lighting_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(banal_renderer_lighting_tests PRIVATE
    BANAL_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
target_link_libraries(banal_renderer_lighting_tests PRIVATE banalrenderer)

add_test(NAME renderer COMMAND banal_renderer_tests)
add_test(NAME renderer_lighting COMMAND banal_renderer_lighting_tests)
# The windowing ctest entry needs the windowing build option only: the
# swapchain case inside the binary is self-guarded by BS_RENDERER_HAS_VULKAN,
# so a windowing build on the null backend still runs the window abstraction
# headlessly (GLFW null platform). Both Linux CI jobs build with windowing ON
# so these tests always compile AND run.
if(BS_RENDERER_WINDOWING)
    add_test(NAME windowing COMMAND banal_windowing_tests)
endif()

# Agent-control layer (spec 09, M9): command registry, JSON-RPC 2.0 framing,
# authentication and the full request path through RpcServer. Headless.
add_executable(banal_rpc_tests
    test_main.cpp
    test_rpc.cpp
    test_rpc_http_case_insensitive.cpp
)
target_include_directories(banal_rpc_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_rpc_tests PRIVATE banalrpc banalecs)

add_test(NAME rpc COMMAND banal_rpc_tests)

# Export pipeline (spec 11, M10): validate → collect → deterministic .pak →
# platform layout → packaged runtime smoke.
add_executable(banal_export_tests
    test_main.cpp
    test_export.cpp
    test_export_selfcheck.cpp
)
target_include_directories(banal_export_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_export_tests PRIVATE banalcore banalecs banalasset banal_export)
target_compile_definitions(banal_export_tests PRIVATE
    BANAL_EXPORT_TEST_PROJECT_DIR="${CMAKE_CURRENT_BINARY_DIR}/banal_export_project"
    BANAL_RUNTIME_BINARY="$<TARGET_FILE:banalRuntime>")

add_test(NAME export COMMAND banal_export_tests)

add_test(NAME export_runtime_smoke
         COMMAND $<TARGET_FILE:banalRuntime> --pak
                 "${CMAKE_CURRENT_BINARY_DIR}/banal_export_project/out-a/ExportGame/Assets/ExportGame.bpak")
set_tests_properties(export_runtime_smoke PROPERTIES DEPENDS export)

# macOS .app bundle packaging (spec 11, M10): deterministic bundle layout,
# Info.plist, PkgInfo, executable/launcher/.bpak/runtime resources placement and
# MoltenVK framework bundling. Produced and verified headlessly on Linux — no
# Mach-O validation and no macOS runtime launch.
add_executable(banal_export_macos_tests
    test_main.cpp
    test_export_macos.cpp
)
target_include_directories(banal_export_macos_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_export_macos_tests PRIVATE banalcore banalecs banalasset banal_export)
target_compile_definitions(banal_export_macos_tests PRIVATE
    BANAL_EXPORT_MACOS_TEST_DIR="${CMAKE_CURRENT_BINARY_DIR}/banal_export_macos_test")

add_test(NAME export_macos COMMAND banal_export_macos_tests)

# Report-driven export safety regressions: output onto a source folder, onto
# a foreign folder, and the .app-named project must all be refused intact.
add_executable(banal_export_selfcheck_tests
    test_main.cpp
    test_export_selfcheck.cpp
)
target_include_directories(banal_export_selfcheck_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_export_selfcheck_tests PRIVATE banalcore banalecs banalasset banal_export)
target_compile_definitions(banal_export_selfcheck_tests PRIVATE
    BANAL_EXPORT_TEST_DIR="${CMAKE_CURRENT_BINARY_DIR}/banal_export_selfcheck")

add_test(NAME export_selfcheck COMMAND banal_export_selfcheck_tests)



add_executable(banal_feature_tests
    test_main.cpp
    test_feature.cpp
)
target_include_directories(banal_feature_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(banal_feature_tests PRIVATE banalrpc banalecs banal_export)
target_compile_definitions(banal_feature_tests PRIVATE
    BS_FEATURE_TEST_RUNTIME="$<TARGET_FILE:banalRuntime>")

add_test(NAME feature COMMAND banal_feature_tests)

# Interactive Dear ImGui editor UI (spec 10, M14): headless acceptance test that
# inits GLFW on the null platform, builds the ImGui Vulkan backend via
# EditorHost, renders >=1 frame, and asserts non-empty ImGui draw data. Only
# built when BS_EDITOR_IMGUI is ON (windowing + Vulkan both ON).
if(BS_EDITOR_IMGUI)
    add_executable(banal_imgui_tests
        test_main.cpp
        test_editor_imgui.cpp
    )
    target_include_directories(banal_imgui_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(banal_imgui_tests PRIVATE
        banal_doctest
        banalcore
        banalecs
        banaleditor
        banalrenderer
        banaleditorimgui
    )
    add_test(NAME imgui COMMAND banal_imgui_tests)
endif()

set(banal_test_targets
        banal_core_tests
        banal_asset_tests
        banal_ecs_tests
        banal_audio_tests
        banal_scripting_tests
        banal_physics_tests
        banal_editor_tests
        banal_renderer_tests
        banal_renderer_lighting_tests
        banal_windowing_tests
        banal_rpc_tests
        banal_export_tests
        banal_export_macos_tests
        banal_feature_tests)
if(BS_EDITOR_IMGUI)
    list(APPEND banal_test_targets banal_imgui_tests)
endif()
foreach(banal_test_target IN ITEMS ${banal_test_targets})
  target_link_libraries(${banal_test_target} PRIVATE banal_doctest)
endforeach()
