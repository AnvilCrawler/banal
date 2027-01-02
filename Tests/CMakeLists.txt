set(common_sources
	Common/TestCommandLine.cpp
	Common/TestCommandLine.h
	Common/TestMain.cpp
	Common/TestMain.h
)

add_executable(BanalTests
	${common_sources}
	Banal/BuildTests.cpp
	Banal/Testing/TestCommandLineTests.cpp
	Banal/TestMain.cpp
)
target_include_directories(BanalTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# Banal hides most of its dependencies, so the test that calls into every library links them itself.
target_link_libraries(BanalTests PRIVATE
	Banal
	doctest
	glfw
	Vulkan::Vulkan
	Jolt
	sol2
	miniaudio
	zstd_static
	stb
	xxhash
	meshoptimizer
	tinyexr_impl
	cgltf_impl
	mikktspace
)
bs_add_test_executable(BanalTests)

if(BS_BUILD_EDITOR)
	add_executable(BanalEditorTests
		${common_sources}
		Editor/EditorLayerTests.cpp
		Editor/TestMain.cpp
	)
	target_include_directories(BanalEditorTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
	target_link_libraries(BanalEditorTests PRIVATE BanalEditorLib doctest Vulkan::Vulkan)
	bs_add_test_executable(BanalEditorTests)
endif()
