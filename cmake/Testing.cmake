include("${PROJECT_SOURCE_DIR}/ThirdParty/doctest/doctest.cmake")

# bs_add_test_executable(<target>): what every doctest executable shares.
function(bs_add_test_executable target)
	bs_set_compiler_options(${target})
	target_compile_definitions(${target} PRIVATE BS_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/Tests/Data")
	# ADD_LABELS turns doctest suite names into CTest labels (Unit, Gpu, Editor, Slow).
	doctest_discover_tests(${target} ADD_LABELS 1 JUNIT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/test-results")
endfunction()
