# banal/ecs — ECS, scene graph and prefabs on top of EnTT (spec 05).
# EnTT stays behind Scene/Entity wrappers: engine code includes banal/ecs/*,
# never entt directly, so the backend can be swapped without touching callers.
banal_provide_entt()

add_library(banalecs
    src/ComponentRegistry.cpp
    src/Prefab.cpp
    src/Reflection.cpp
    src/Scene.cpp
    src/SceneSerializer.cpp
)

target_include_directories(banalecs PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/src/banal/physics/include"
)

target_compile_features(banalecs PUBLIC cxx_std_20)
set_target_properties(banalecs PROPERTIES CXX_EXTENSIONS OFF)

# banalcore is PUBLIC: ECS types embed core values (Vec3, Color, Transform) and
# register through the core reflection registry, so consumers need core headers.
target_link_libraries(banalecs PUBLIC banalcore banal_entt)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalecs PUBLIC BS_DIST=1)
endif()
