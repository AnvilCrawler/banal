add_library(Banal STATIC
	Source/bspch.cpp
)
bs_set_compiler_options(Banal)
target_include_directories(Banal PUBLIC Source)
target_precompile_headers(Banal PRIVATE Source/bspch.h)

# PUBLIC: libraries whose types appear in public engine headers. Everything else stays PRIVATE.
target_link_libraries(Banal
	PUBLIC
		glm::glm
		EnTT::EnTT
		spdlog::spdlog
		nlohmann_json::nlohmann_json
		nvrhi
		nvrhi_vk
		Vulkan::Headers
	PRIVATE
		glfw
		Vulkan::Vulkan
		Jolt
		lua_static
		sol2
		miniaudio
		zstd_static
		stb
		xxhash
		ShaderMakeBlob
)
if(BS_ENABLE_PROFILING)
	target_link_libraries(Banal PRIVATE Tracy::TracyClient)
endif()
if(WIN32)
	# Delay-loading lets the engine report a missing Vulkan loader itself instead of Windows failing before main().
	target_link_libraries(Banal PRIVATE delayimp.lib)
	target_link_options(Banal INTERFACE /DELAYLOAD:vulkan-1.dll)
endif()

target_compile_definitions(Banal PRIVATE
	BS_VK_BINDING_SHIFT_T=${BS_VK_BINDING_SHIFT_T}
	BS_VK_BINDING_SHIFT_S=${BS_VK_BINDING_SHIFT_S}
	BS_VK_BINDING_SHIFT_B=${BS_VK_BINDING_SHIFT_B}
	BS_VK_BINDING_SHIFT_U=${BS_VK_BINDING_SHIFT_U}
)
