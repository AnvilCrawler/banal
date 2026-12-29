# banal/audio — miniaudio engine, ECS sync, groups and one-shot pool (spec 08).
# miniaudio.h is vendored under third_party/single_file/miniaudio (single-file
# rule, spec 02) and compiled into this library by src/miniaudio_impl.cpp; the
# header itself stays PRIVATE so engine code only ever includes banal/audio/*.
add_library(banaudio
    src/AudioEngine.cpp
    src/AudioSystem.cpp
    src/miniaudio_impl.cpp
)

target_include_directories(banaudio PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_include_directories(banaudio PRIVATE
    "${PROJECT_SOURCE_DIR}/third_party/single_file/miniaudio"
)

target_compile_features(banaudio PUBLIC cxx_std_20)
set_target_properties(banaudio PROPERTIES CXX_EXTENSIONS OFF)

# banalecs is PUBLIC: AudioSystem derives from ecs::System and syncs the
# reflected AudioSource/AudioListener/AudioGroup components.
target_link_libraries(banaudio PUBLIC banalcore banalecs)

# miniaudio dlopens its backend libraries and spawns a timer thread on the
# null backend; pthread comes in through banalcore (Threads::Threads PUBLIC).
target_link_libraries(banaudio PRIVATE ${CMAKE_DL_LIBS})

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banaudio PUBLIC BS_DIST=1)
endif()