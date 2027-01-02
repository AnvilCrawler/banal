# banal/editor/imgui/CMakeLists.txt — the interactive Dear ImGui editor UI
# (spec 10, M14). Gated on BS_EDITOR_IMGUI, which requires BS_RENDERER_WINDOWING
# (and BS_RENDERER_VULKAN for the Vulkan backend). All ImGui/GLFW/Vulkan code
# lives here so the runtime and the headless editor never link it.

add_library(banaleditorimgui STATIC
    src/EditorHost.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui_widgets.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui_tables.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui_draw.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui_impl_glfw.cpp
    ${CMAKE_SOURCE_DIR}/third_party/imgui/imgui_impl_vulkan.cpp
)

target_include_directories(banaleditorimgui
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/imgui>
    PRIVATE
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src/banal/editor/include>
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src/banal/renderer/include>
)

target_compile_features(banaleditorimgui PUBLIC cxx_std_20)

# Vulkan owns the pixels: GLFW must not pull in GL/gl.h (not shipped here).
target_compile_definitions(banaleditorimgui PRIVATE GLFW_INCLUDE_NONE=1)

# The model (banaleditor) + renderer (device handles, GLFW window API) are the
# only runtime dependencies; glfw + Vulkan come in transitively from the
# renderer's windowing/Vulkan setup.
target_link_libraries(banaleditorimgui
    PUBLIC
        banalcore
        banalecs
        banaleditor
        # PUBLIC: consumers (banalEditor, banal_imgui_tests) include
        # RendererDevice.hpp / vulkan headers for EditorHost; the renderer
        # propagates its Vulkan/GLFW include dirs and libraries transitively.
        banalrenderer
)

if(BS_DIST)
    target_compile_definitions(banaleditorimgui PRIVATE BS_DIST=1)
endif()
