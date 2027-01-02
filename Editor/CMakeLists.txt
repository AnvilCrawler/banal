add_library(BanalEditorLib STATIC
	Source/Editor/EditorLayer.cpp
)
bs_set_compiler_options(BanalEditorLib)
target_include_directories(BanalEditorLib PUBLIC Source)
target_link_libraries(BanalEditorLib
	PUBLIC
		Banal
	PRIVATE
		imgui
		imguizmo
		nfd
		httplib::httplib
		meshoptimizer
		tinyexr_impl
		cgltf_impl
		mikktspace
)

add_executable(BanalEditor
	Source/EditorApp.cpp
)
bs_set_compiler_options(BanalEditor)
target_link_libraries(BanalEditor PRIVATE BanalEditorLib)
