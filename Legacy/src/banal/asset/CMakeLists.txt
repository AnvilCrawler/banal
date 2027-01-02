# banal/asset — asset system (spec 04): UUID handles, sidecar .meta,
# AssetManager, importers, derived-data cache, pak packer.
add_library(banalasset
    src/UUID.cpp
    src/AssetMeta.cpp
    src/Importers.cpp
    src/DerivedDataCache.cpp
    src/PakPacker.cpp
    src/AssetManager.cpp
)

target_include_directories(banalasset PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(banalasset PUBLIC cxx_std_20)
set_target_properties(banalasset PROPERTIES CXX_EXTENSIONS OFF)

target_link_libraries(banalasset PUBLIC banalcore)

# zstd is optional: use it for .pak compression when the toolchain provides
# it (conda env ships libzstd); otherwise the pak stores plain payloads.
find_path(BANAL_ZSTD_INCLUDE_DIR zstd.h)
find_library(BANAL_ZSTD_LIBRARY NAMES zstd libzstd)
if(BANAL_ZSTD_INCLUDE_DIR AND BANAL_ZSTD_LIBRARY)
    target_compile_definitions(banalasset PRIVATE BANAL_USE_ZSTD=1)
    target_include_directories(banalasset PRIVATE "${BANAL_ZSTD_INCLUDE_DIR}")
    target_link_libraries(banalasset PRIVATE "${BANAL_ZSTD_LIBRARY}")
    message(STATUS "banal/asset: zstd found, paks will be compressed")
else()
    message(STATUS "banal/asset: zstd not found, paks will be plain archives")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
  target_compile_definitions(banalasset PUBLIC BS_DIST=1)
endif()