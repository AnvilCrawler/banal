# banal/editor — the headless editor core (spec 10, M8).
#
# This is the deterministic, CI-testable half of the editor: the undoable command
# surface, the undo/redo history, the selection, the hierarchy/inspector/console
# panel models and the play-mode controller. It has no GUI: the ImGui panels
# (spec 10) sit on top of these models in editor-app. The editor links the ECS
# because it mutates scenes; the runtime must never link this library (editor is
# a standalone executable, verified by the CI symbol check).
add_library(banaleditor STATIC
    src/EditorCommand.cpp
    src/EditorModel.cpp
    src/Panels.cpp
    src/PlayModeController.cpp
    src/EditorCommandSurface.cpp
)

target_include_directories(banaleditor PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(banaleditor PUBLIC cxx_std_20)
set_target_properties(banaleditor PROPERTIES CXX_EXTENSIONS OFF)

# banalcore and banalecs are PUBLIC: editor types embed core values and operate
# on the scene, so consumers need both.
target_link_libraries(banaleditor PUBLIC banalcore banalecs)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banaleditor PUBLIC BS_DIST=1)
endif()
