add_executable(BanalRuntime
	Source/RuntimeApp.cpp
)
bs_set_compiler_options(BanalRuntime)
target_link_libraries(BanalRuntime PRIVATE Banal)

if(CMAKE_BUILD_TYPE STREQUAL "Dist")
	set_target_properties(BanalRuntime PROPERTIES WIN32_EXECUTABLE ON)

	# Tools/check_dist_symbols.py reads this map to prove that no editor code was linked.
	set(map_file "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/BanalRuntime.map")
	if(MSVC)
		target_link_options(BanalRuntime PRIVATE "/MAP:${map_file}")
	elseif(APPLE)
		target_link_options(BanalRuntime PRIVATE "LINKER:-map,${map_file}")
	else()
		target_link_options(BanalRuntime PRIVATE "LINKER:-Map=${map_file}")
	endif()
endif()
