# Every third-party library, pinned by full commit SHA. Versions, licences and reasons are in
# Docs/design/02-RepoAndBuild.md section 2.3 and Docs/ThirdParty.md.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
# The presets share build/_deps. The newer direct mode keeps its download stamps in each preset's own build
# directory, so every preset would delete and download the shared sources again.
cmake_policy(SET CMP0168 OLD)

find_package(Vulkan 1.4 REQUIRED)
find_package(Threads REQUIRED)

# bs_fetch(<name> <repository> <sha> [extra FetchContent_Declare arguments...])
# A macro, so that the option variables set before each call stay visible to the subproject.
macro(bs_fetch name repository sha)
	FetchContent_Declare(${name}
		GIT_REPOSITORY ${repository}
		GIT_TAG ${sha}
		GIT_SHALLOW FALSE # a shallow fetch cannot check out an arbitrary SHA
		# Sources are shared between presets, object files must not be: Debug and Release would mix.
		BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/${name}-build"
		SYSTEM
		EXCLUDE_FROM_ALL
		${ARGN}
	)
	FetchContent_MakeAvailable(${name})
endmacro()

# bs_silence_warnings(<target>): third-party code is not ours to fix.
function(bs_silence_warnings target)
	target_compile_options(${target} PRIVATE $<IF:$<BOOL:${MSVC}>,/w,-w>)
endfunction()

# ---- NVRHI ----
set(NVRHI_WITH_VULKAN ON)
set(NVRHI_WITH_DX12 OFF)
set(NVRHI_WITH_VALIDATION ON)
set(NVRHI_WITH_RTXMU OFF)
set(NVRHI_WITH_AFTERMATH OFF)
set(NVRHI_WITH_NVAPI OFF)
set(NVRHI_BUILD_SHARED OFF)
set(NVRHI_INSTALL OFF)
set(NVRHI_BUILD_TESTS OFF)
set(NVRHI_FETCH_VULKAN_HEADERS OFF) # the SDK's headers, found above
bs_fetch(nvrhi https://github.com/NVIDIA-RTX/NVRHI.git 648f745142a929a1a61c91799a3be1f6969bbcf8 GIT_SUBMODULES "") # HEAD of main

# ---- ShaderMake (host tool) ----
set(SHADERMAKE_FIND_COMPILERS ON)
set(SHADERMAKE_FIND_DXC_VK ON)
set(SHADERMAKE_FIND_DXC OFF)
set(SHADERMAKE_FIND_FXC OFF)
set(SHADERMAKE_FIND_SLANG OFF)
set(SHADERMAKE_TOOL ON)
bs_fetch(shadermake https://github.com/NVIDIA-RTX/ShaderMake.git d7550f0fc69e724461eafbb0462467f2bec1b708) # HEAD of main

# ---- GLFW ----
set(BUILD_SHARED_LIBS OFF)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_INSTALL OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	set(GLFW_BUILD_X11 ON)
	set(GLFW_BUILD_WAYLAND ON)
endif()
bs_fetch(glfw https://github.com/glfw/glfw.git d9d6f0f1f967807ffade6598ea9a631ebaf37a56) # 3.5.1

# ---- glm ----
set(GLM_BUILD_LIBRARY OFF)
set(GLM_BUILD_TESTS OFF)
set(GLM_BUILD_INSTALL OFF)
bs_fetch(glm https://github.com/g-truc/glm.git 8d1fd52e5ab5590e2c81768ace50c72bae28f2ed) # 1.0.3
target_compile_definitions(glm INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL GLM_FORCE_SILENT_WARNINGS)

# ---- EnTT ----
set(ENTT_INCLUDE_HEADERS OFF)
set(ENTT_INSTALL OFF)
set(ENTT_BUILD_TESTING OFF)
bs_fetch(entt https://github.com/skypjack/entt.git b4e58bdd364ad72246c123a0c28538eab3252672) # v3.16.0

# ---- Jolt Physics ----
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)
set(OVERRIDE_CXX_FLAGS OFF)
if(CMAKE_BUILD_TYPE STREQUAL "Dist")
	set(INTERPROCEDURAL_OPTIMIZATION ON)
else()
	set(INTERPROCEDURAL_OPTIMIZATION OFF)
endif()
set(ENABLE_ALL_WARNINGS OFF)
set(ENABLE_INSTALL OFF)
set(ENABLE_OBJECT_STREAM OFF)
set(OBJECT_LAYER_BITS 16)
set(CPP_RTTI_ENABLED ON)
set(CPP_EXCEPTIONS_ENABLED OFF)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
set(DOUBLE_PRECISION OFF)
set(CROSS_PLATFORM_DETERMINISTIC OFF)
set(GENERATE_DEBUG_SYMBOLS ON)
set(JPH_BUILD_SHARED_LIBS OFF)
foreach(option JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE
		USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD)
	set(${option} OFF)
endforeach()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	set(USE_ASSERTS ON)
else()
	set(USE_ASSERTS OFF)
endif()
bs_fetch(JoltPhysics https://github.com/jrouwe/JoltPhysics.git cf16769bb0ede9c45d57d06068ff0689e9702f5c SOURCE_SUBDIR Build GIT_SUBMODULES "") # v5.7.0

# ---- Lua, compiled as C++ so that errors unwind through destructors ----
bs_fetch(lua https://github.com/lua/lua.git 312b9efaa1061c2c4cad08554dbc1351c3270eef) # v5.4.9
set(lua_sources lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldblib.c ldebug.c ldo.c ldump.c lfunc.c lgc.c linit.c liolib.c
	llex.c lmathlib.c lmem.c loadlib.c lobject.c lopcodes.c loslib.c lparser.c lstate.c lstring.c lstrlib.c ltable.c ltablib.c ltm.c
	lundump.c lutf8lib.c lvm.c lzio.c)
list(TRANSFORM lua_sources PREPEND "${lua_SOURCE_DIR}/")
add_library(lua_static STATIC ${lua_sources})
set_source_files_properties(${lua_sources} PROPERTIES LANGUAGE CXX)
target_compile_options(lua_static PRIVATE $<IF:$<BOOL:${MSVC}>,/TP,-xc++>)
target_include_directories(lua_static SYSTEM PUBLIC "${lua_SOURCE_DIR}")
target_compile_definitions(lua_static PUBLIC $<$<NOT:$<BOOL:${WIN32}>>:LUA_USE_POSIX> $<$<CONFIG:Debug>:LUA_USE_APICHECK>)
bs_silence_warnings(lua_static)

# ---- sol2: our own target, because its CMake would look for another Lua ----
bs_fetch(sol2 https://github.com/ThePhD/sol2.git 9190880c593dfb018ccf5cc9729ab87739709862 SOURCE_SUBDIR _no_cmake) # v3.5.0
add_library(sol2 INTERFACE)
target_include_directories(sol2 SYSTEM INTERFACE "${sol2_SOURCE_DIR}/include")
target_compile_definitions(sol2 INTERFACE SOL_USING_CXX_LUA=1 SOL_ALL_SAFETIES_ON=$<IF:$<CONFIG:Dist>,0,1> SOL_SAFE_NUMERICS=1 SOL_PRINT_ERRORS=0)
target_link_libraries(sol2 INTERFACE lua_static)

# ---- spdlog ----
set(SPDLOG_BUILD_SHARED OFF)
set(SPDLOG_BUILD_EXAMPLE OFF)
set(SPDLOG_BUILD_TESTS OFF)
set(SPDLOG_BUILD_BENCH OFF)
set(SPDLOG_INSTALL OFF)
set(SPDLOG_FMT_EXTERNAL OFF)
bs_fetch(spdlog https://github.com/gabime/spdlog.git 79524ddd08a4ec981b7fea76afd08ee05f83755d) # v1.17.0

# ---- nlohmann/json ----
set(JSON_BuildTests OFF)
set(JSON_Install OFF)
set(JSON_MultipleHeaders OFF)
set(JSON_ImplicitConversions OFF)
set(JSON_GlobalUDLs OFF)
bs_fetch(nlohmann_json https://github.com/nlohmann/json.git 55f93686c01528224f448c19128836e7df245f72) # v3.12.0

# ---- zstd ----
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_TESTS OFF)
set(ZSTD_BUILD_CONTRIB OFF)
set(ZSTD_USE_STATIC_RUNTIME OFF)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_STATIC ON)
set(ZSTD_BUILD_DICTBUILDER OFF)
set(ZSTD_BUILD_DEPRECATED OFF)
set(ZSTD_LEGACY_SUPPORT OFF)
set(ZSTD_MULTITHREAD_SUPPORT OFF)
bs_fetch(zstd https://github.com/facebook/zstd.git 916e8e70b33317d469a41ee837e47317807815c8 SOURCE_SUBDIR build/cmake) # v1.6.0
# Our own target: zstd's install rules reject a source path in libzstd_static's interface.
add_library(zstd_static INTERFACE)
target_include_directories(zstd_static SYSTEM INTERFACE "${zstd_SOURCE_DIR}/lib")
target_link_libraries(zstd_static INTERFACE libzstd_static)

# ---- Editor-only libraries. EXCLUDE_FROM_ALL keeps them out of builds that do not link them. ----
set(MESHOPT_BUILD_DEMO OFF)
set(MESHOPT_BUILD_GLTFPACK OFF)
set(MESHOPT_BUILD_SHARED_LIBS OFF)
set(MESHOPT_INSTALL OFF)
bs_fetch(meshoptimizer https://github.com/zeux/meshoptimizer.git 9e1f07b159d3cb777f1c67ed31fc11fd117986f4) # v1.3

bs_fetch(imgui https://github.com/ocornut/imgui.git 144727fad6ded3055d388dadc4072c9c25ee1891) # v1.93.1-docking
add_subdirectory("${PROJECT_SOURCE_DIR}/ThirdParty/imgui-cmake" EXCLUDE_FROM_ALL SYSTEM)
bs_fetch(imguizmo https://github.com/CedricGuillemet/ImGuizmo.git 5b473bc30438dc128520b90b688745bca85c4a91 SOURCE_SUBDIR _no_cmake) # HEAD of master
add_subdirectory("${PROJECT_SOURCE_DIR}/ThirdParty/imguizmo-cmake" EXCLUDE_FROM_ALL SYSTEM)

set(NFD_BUILD_TESTS OFF)
set(NFD_INSTALL OFF)
set(NFD_PORTAL ON)
bs_fetch(nfd https://github.com/btzy/nativefiledialog-extended.git 65b2f070a0fcfee0d453a64e770a217ab0b6ff4f) # v1.4.1

set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF)
set(HTTPLIB_REQUIRE_OPENSSL OFF)
set(HTTPLIB_COMPILE OFF)
set(HTTPLIB_INSTALL OFF)
set(HTTPLIB_TEST OFF)
bs_fetch(httplib https://github.com/yhirose/cpp-httplib.git 1f59c57662156cc07bd7638b68534d90b430dff1) # v0.70.0

# ---- Tracy ----
if(BS_ENABLE_PROFILING)
	set(TRACY_ENABLE ON)
	set(TRACY_ON_DEMAND ON)
	set(TRACY_ONLY_LOCALHOST ON)
	set(TRACY_NO_BROADCAST ON)
	set(TRACY_STATIC ON)
	bs_fetch(tracy https://github.com/wolfpld/tracy.git f2a4f2529e7e71844c9e434b877770a21ecf7587) # v0.15.0
endif()

# ---- Vendored libraries: each implementation is compiled exactly once ----
set(vendored "${PROJECT_SOURCE_DIR}/ThirdParty")

add_library(stb STATIC "${vendored}/stb/stb_impl.c")
target_include_directories(stb SYSTEM PUBLIC "${vendored}/stb")
# Formats we do not import: a smaller attack surface.
target_compile_definitions(stb PUBLIC STBI_NO_GIF STBI_NO_PIC STBI_NO_PNM STBI_NO_PSD)

add_library(miniaudio STATIC "${vendored}/miniaudio/miniaudio_impl.c")
target_include_directories(miniaudio SYSTEM PUBLIC "${vendored}/miniaudio")
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION)
if(APPLE)
	target_link_libraries(miniaudio PUBLIC "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
elseif(UNIX)
	target_link_libraries(miniaudio PUBLIC ${CMAKE_DL_LIBS} Threads::Threads m)
endif()

add_library(cgltf_impl STATIC "${vendored}/cgltf/cgltf_impl.c")
target_include_directories(cgltf_impl SYSTEM PUBLIC "${vendored}/cgltf")

add_library(mikktspace STATIC "${vendored}/mikktspace/mikktspace.c")
target_include_directories(mikktspace SYSTEM PUBLIC "${vendored}/mikktspace")
if(BS_ENABLE_SANITIZERS)
	# Its quicksort rotates a seed by uSeed & 31, which shifts by 32 when that is 0. The result is right on every
	# target we support, and vendored files are never modified (Docs/ThirdParty.md).
	target_compile_options(mikktspace PRIVATE -fno-sanitize=shift)
endif()

add_library(tinyexr_impl STATIC "${vendored}/tinyexr/tinyexr_impl.cpp")
target_include_directories(tinyexr_impl SYSTEM PUBLIC "${vendored}/tinyexr")
target_link_libraries(tinyexr_impl PUBLIC stb)

foreach(target stb miniaudio cgltf_impl mikktspace tinyexr_impl)
	set_target_properties(${target} PROPERTIES EXCLUDE_FROM_ALL ON)
	bs_silence_warnings(${target})
endforeach()

add_library(xxhash INTERFACE)
target_include_directories(xxhash SYSTEM INTERFACE "${vendored}/xxhash")
target_compile_definitions(xxhash INTERFACE XXH_INLINE_ALL)

add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE "${vendored}/doctest")
