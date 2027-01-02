add_library(banal_export STATIC
    src/Export.cpp
)
target_include_directories(banal_export PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(banal_export PUBLIC
    banalcore
    banalasset
    banalecs
)
