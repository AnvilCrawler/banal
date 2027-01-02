add_executable(BanalCTL
	Source/Main.cpp
)
bs_set_compiler_options(BanalCTL)
target_link_libraries(BanalCTL PRIVATE nlohmann_json::nlohmann_json httplib::httplib)
