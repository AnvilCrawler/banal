# banal/core — the dependency-free foundation (spec 03).
# Builds with only a C++20 compiler; no Vulkan or third-party deps required.
add_library(banalcore
    src/Json.cpp
    src/Logging.cpp
    src/Reflection.cpp
    src/Serialization.cpp
    src/Time.cpp
    src/App.cpp
)

target_include_directories(banalcore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(banalcore PUBLIC cxx_std_20)
set_target_properties(banalcore PROPERTIES CXX_EXTENSIONS OFF)

target_link_libraries(banalcore PUBLIC Threads::Threads)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalcore PUBLIC BS_DIST=1)
endif()
