# banal/renderer — NVRHI-style rendering abstraction + headless null backend (spec 06, M4).
# The real backend is Vulkan; that is the one system dependency and is unavailable in
# the headless build, so this scaffold ships the null backend that runs the whole
# pipeline on CPU. A Vulkan backend implements IDevice/ICommandBuffer/IResource/
# IResourceView and is selected behind BS_RENDERER_VULKAN.
add_library(banalrenderer
    src/ShaderCompiler.cpp
    src/RendererLighting.cpp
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

option(BS_RENDERER_VULKAN "Build the real Vulkan renderer backend" OFF)
option(BS_RENDERER_WINDOWING "Enable windowing and swapchain support" OFF)

if(BS_RENDERER_WINDOWING)
  target_compile_definitions(banalrenderer PUBLIC BS_RENDERER_WINDOWING=1)
  target_sources(banalrenderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/RendererWindowGlfw.cpp")
  find_package(glfw3 CONFIG QUIET HINTS "$ENV{CONDA_PREFIX}/lib/cmake" "$ENV{CONDA_PREFIX}")
  if(NOT glfw3_FOUND)
    # Distro packaging (libglfw3-dev) ships no CONFIG file; resolve it manually.
    find_path(GLFW3_INCLUDE_DIR GLFW/glfw3.h REQUIRED)
    find_library(GLFW3_LIBRARY NAMES glfw3 glfw REQUIRED)
    add_library(glfw UNKNOWN IMPORTED)
    set_target_properties(glfw PROPERTIES
      IMPORTED_LOCATION "${GLFW3_LIBRARY}"
      INTERFACE_INCLUDE_DIRECTORIES "${GLFW3_INCLUDE_DIR}")
    set(glfw3_FOUND TRUE)
  endif()
  target_link_libraries(banalrenderer PUBLIC glfw)
  message(STATUS "banal/renderer: windowing enabled (GLFW ${glfw3_VERSION})")
endif()

if(BS_RENDERER_VULKAN)
  set(BANAL_VULKAN_SDK_HINT "$ENV{VULKAN_SDK}")

  find_path(Vulkan_INCLUDE_DIR NAMES vulkan/vulkan.h
    HINTS "${BANAL_VULKAN_SDK_HINT}/include" "${BANAL_VULKAN_SDK_HINT}"
    PATH_SUFFIXES include include/x86_64-linux-gnu)

  find_library(Vulkan_LIBRARY NAMES libvulkan.so libvulkan.so.1 vulkan vulkan-1
    HINTS "${BANAL_VULKAN_SDK_HINT}/lib/VulkanLoader/lib" "${BANAL_VULKAN_SDK_HINT}/lib"
    PATHS "${Vulkan_INCLUDE_DIR}/../lib/VulkanLoader/lib" "${Vulkan_INCLUDE_DIR}/../lib"
          "${Vulkan_INCLUDE_DIR}/../lib64" /usr/lib/x86_64-linux-gnu
    NO_DEFAULT_PATH)
  if(NOT Vulkan_LIBRARY)
    find_library(Vulkan_LIBRARY NAMES libvulkan.so libvulkan.so.1 vulkan vulkan-1)
  endif()

  if(NOT Vulkan_INCLUDE_DIR OR NOT Vulkan_LIBRARY)
    message(FATAL_ERROR "BS_RENDERER_VULKAN is ON but the Vulkan SDK was not found. "
                        "Set VULKAN_SDK or pass -DVulkan_INCLUDE_DIR=... -DVulkan_LIBRARY=...")
  endif()

  target_sources(banalrenderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/RendererVulkan.cpp")
  target_include_directories(banalrenderer PUBLIC "${Vulkan_INCLUDE_DIR}")
  target_link_libraries(banalrenderer PUBLIC "${Vulkan_LIBRARY}" "${CMAKE_DL_LIBS}")
  target_compile_definitions(banalrenderer PUBLIC BS_RENDERER_HAS_VULKAN=1)
  message(STATUS "banal/renderer: Vulkan backend enabled (${Vulkan_LIBRARY})")
endif()

# The renderer compiles GLSL -> SPIR-V at runtime. glslangValidator / glslc are
# optional at build time (detected at runtime from $VULKAN_SDK / $PATH), but we
# probe here so a missing compiler is reported clearly instead of at draw time.
find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslc)
if(GLSLANG_VALIDATOR)
  message(STATUS "banal/renderer: SPIR-V compiler found (${GLSLANG_VALIDATOR})")
else()
  message(STATUS "banal/renderer: no SPIR-V compiler on PATH; shader compile will fail at runtime")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalrenderer PUBLIC BS_DIST=1)
endif()
