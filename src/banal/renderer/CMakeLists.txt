# banal/renderer — NVRHI-style rendering abstraction + headless null backend (spec 06, M4).
# The real backend is Vulkan; that is the one system dependency and is unavailable in
# the headless build, so this scaffold ships the null backend that runs the whole
# pipeline on CPU. A Vulkan backend implements IDevice/ICommandBuffer/IResource/
# IResourceView and is selected behind BS_RENDERER_VULKAN.
add_library(banalrenderer
    src/RendererNull.cpp
    src/RendererPass.cpp
    src/RendererRenderer.cpp
)

target_include_directories(banalrenderer PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(banalrenderer PUBLIC cxx_std_20)
set_target_properties(banalrenderer PROPERTIES CXX_EXTENSIONS OFF)

# Only the core: math (Vec3/4, Color) lives in banalcore. ECS sync of Transform ->
# scene-graph draws is a later milestone; the scaffold references Mesh/Material
# directly so the renderer stays decoupled from the ECS.
target_link_libraries(banalrenderer PUBLIC banalcore)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalrenderer PUBLIC BS_DIST=1)
endif()
