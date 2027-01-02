#include "Editor/EditorLayer.h"

#include <doctest.h>

#include <type_traits>

TEST_SUITE("Unit")
{
	TEST_CASE("Build: the editor library links")
	{
		const Banal::EditorLayer editorLayer;
		CHECK(std::is_class_v<std::remove_cvref_t<decltype(editorLayer)>>);
	}
}
