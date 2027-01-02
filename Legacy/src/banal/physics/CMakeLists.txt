# Physics subproject
# Adds the Physics library and tests
message(STATUS "banal/physics: configuring physics library")

add_library(banalphysics STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/PhysicsWorld.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/PhysicsWorld.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/PhysicsSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/PhysicsSystem.hpp
)
message(STATUS "banalphysics target created")

# Link against core + ECS to inherit their PUBLIC include dirs
target_link_libraries(banalphysics PRIVATE banalcore banalecs)

# Public include dirs
target_include_directories(banalphysics PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/banal/physics>
)
target_include_directories(banalphysics PRIVATE ${CMAKE_SOURCE_DIR}/src)

