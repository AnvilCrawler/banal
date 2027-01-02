# Upstream's CMake builds unrelated widgets and does not link ImGui, so only ImGuizmo.cpp is compiled here.
add_library(imguizmo STATIC "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp")
target_include_directories(imguizmo SYSTEM PUBLIC "${imguizmo_SOURCE_DIR}/src")
target_link_libraries(imguizmo PUBLIC imgui)
bs_silence_warnings(imguizmo)
