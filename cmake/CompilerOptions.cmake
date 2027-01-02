# bs_set_compiler_options(<target>): language level, definitions and warnings for first-party targets.
# Third-party targets never call it.
function(bs_set_compiler_options target)
	target_compile_features(${target} PUBLIC cxx_std_20)

	target_compile_definitions(${target} PUBLIC
		$<$<CONFIG:Debug>:BS_DEBUG=1>
		$<$<CONFIG:Release>:BS_RELEASE=1>
		$<$<CONFIG:Dist>:BS_DIST=1>
		$<$<NOT:$<CONFIG:Dist>>:BS_ENABLE_ASSERTS=1>
	)
	if(WIN32)
		target_compile_definitions(${target} PUBLIC BS_PLATFORM_WINDOWS=1 NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
	elseif(APPLE)
		target_compile_definitions(${target} PUBLIC BS_PLATFORM_MACOS=1)
	else()
		target_compile_definitions(${target} PUBLIC BS_PLATFORM_LINUX=1)
	endif()
	if(BS_ENABLE_PROFILING)
		target_compile_definitions(${target} PUBLIC BS_ENABLE_PROFILING=1)
	endif()

	# Release and Dist keep debug information so crash dumps and stack traces symbolicate.
	set(optimized $<NOT:$<CONFIG:Debug>>)
	if(MSVC)
		target_compile_options(${target} PRIVATE
			/W4 /permissive- /Zc:__cplusplus /Zc:preprocessor /utf-8 /MP /EHsc /wd4100 /wd4201
			$<$<BOOL:${BS_WARNINGS_AS_ERRORS}>:/WX>
			$<${optimized}:/Zi>
			$<${optimized}:/O2>
		)
		target_link_options(${target} PRIVATE
			$<${optimized}:/DEBUG>
			$<${optimized}:/OPT:REF>
			$<${optimized}:/OPT:ICF>
		)
	else()
		target_compile_options(${target} PRIVATE
			-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -Wnon-virtual-dtor
			-Wold-style-cast -Woverloaded-virtual -Wnull-dereference -Wno-unused-parameter
			$<$<BOOL:${BS_WARNINGS_AS_ERRORS}>:-Werror>
			$<${optimized}:-g>
			$<${optimized}:-O2>
		)
	endif()
endfunction()
