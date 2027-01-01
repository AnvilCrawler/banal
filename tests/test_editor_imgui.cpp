// test_editor_imgui.cpp — M14 ImGui editor acceptance test.
//
// Compiled into banal_imgui_tests, which only exists when BS_EDITOR_IMGUI is ON
// (i.e. BS_RENDERER_WINDOWING + BS_RENDERER_VULKAN both ON). It inits GLFW on
// the null platform, builds the ImGui Vulkan backend via EditorHost, renders
// >=1 frame, and asserts no error + non-empty ImGui draw data.
#include <banal/editor/EditorHost.hpp>
#include <banal/editor/EditorModel.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererWindow.hpp>
#include <doctest/doctest.h>

#include <banal/ecs/Components.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

#include <memory>
#include <string>

#if defined(BS_RENDERER_WINDOWING) && defined(BS_RENDERER_HAS_VULKAN)
using namespace banal;
using namespace banal::editor;
using namespace banal::ecs;

TEST_CASE("imgui editor renders a headless frame") {
    // Build a small scene the editor can render.
    auto scene = Ref<Scene>::Create("EditorScene");
    auto model = std::make_unique<EditorModel>(scene);
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("Root") == CommandError::None);
    Entity root = surface.Scene().GetEntities()[0];
    BS_CHECK(surface.CreateEntity("Child") == CommandError::None);
    Entity child = surface.Scene().GetEntities().back();
    BS_CHECK(surface.SetParent(child, root) == CommandError::None);
    BS_CHECK(surface.Select(root) == CommandError::None);
    model->Update(0.016, 1);

    auto device = CreateVulkanDevice();
    if (device == nullptr) return;  // no Vulkan available in this environment

    // windowing=true -> GLFW null platform + ImGui Vulkan backend.
    EditorHost host(std::move(model), /*windowing=*/true, *device);
    INFO("editor host: " << (host.Ready() ? "ready" : host.Error()));
    REQUIRE(host.Ready());

    bool rendered = false;
    for (int i = 0; i < 3; ++i) {
        rendered = host.RunFrame(0.016);
        host.PollEvents();
    }
    INFO("editor host rendered=" << rendered);
    REQUIRE(rendered);

    const ImDrawData* data = host.DrawData();
    REQUIRE(data != nullptr);
    CHECK(data->CmdListsCount > 0);
    CHECK(data->TotalVtxCount > 0);
}
#endif // BS_RENDERER_WINDOWING && BS_RENDERER_HAS_VULKAN
